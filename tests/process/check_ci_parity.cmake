# check_ci_parity.cmake - ci.yml and the local runners describe the same jobs.
#
# THE RULE (CLAUDE.md, "CI is one definition in two places"): a runner's job
# must reproduce the ci.yml job of the same name ON THE SAME OS, including
# which platforms it runs on. The local runners are the only CI most changes
# ever see, so a job present in one place and absent from the other is a check
# nobody runs. That is not hypothetical - `debug-build` and `engine-headless`
# ran on macOS and Windows in the runners while ci.yml had them on ubuntu
# alone, which is how a macOS-only failure sat green in CI.
#
# A DELIBERATE gap is still allowed, but it has to be DECLARED, in ci.yml, at
# the job it is about:
#
#     # ci-parity: local-only macos
#     # ci-parity: ci-only windows
#
# `local-only <os>...` - that OS's runner has this job and ci.yml does not.
# `ci-only <os>...`    - ci.yml runs this job on that OS and the runner does
#                        not. Put the REASON in an ordinary comment beside it.
#
# EVERY parse below fails loudly rather than defaulting. A checker that reads
# an empty job set out of a file it did not understand would report parity by
# finding nothing to compare - the exact failure shape this file exists to
# prevent.
#
# Invoked from tests/CMakeLists.txt as
#     cmake -DREPO=<source dir> -P check_ci_parity.cmake

# Script mode sets no policies of its own, and this file uses if(IN_LIST),
# which needs CMP0057 NEW. Matches the project's floor.
cmake_minimum_required(VERSION 3.24)

if(NOT DEFINED REPO)
  message(FATAL_ERROR "check_ci_parity.cmake: REPO is required")
endif()

# Read a file as a list of lines, keeping literal semicolons intact - a line
# with a `;` would otherwise split into two and quietly shift every match.
function(read_lines path out_var)
  if(NOT EXISTS "${path}")
    message(FATAL_ERROR "check_ci_parity.cmake: no such file: ${path}")
  endif()
  file(READ "${path}" content)
  string(REPLACE ";" "\\;" content "${content}")
  string(REPLACE "\n" ";" content "${content}")
  set(${out_var} "${content}" PARENT_SCOPE)
endfunction()

# GitHub's runner labels, as the OS names used throughout this file.
function(os_of_label label out_var)
  if(label MATCHES "^ubuntu")
    set(${out_var} "linux" PARENT_SCOPE)
  elseif(label MATCHES "^macos")
    set(${out_var} "macos" PARENT_SCOPE)
  elseif(label MATCHES "^windows")
    set(${out_var} "windows" PARENT_SCOPE)
  else()
    message(FATAL_ERROR
      "ci.yml names runner label '${label}', which this check does not know. "
      "Teach os_of_label() in tests/process/check_ci_parity.cmake about it.")
  endif()
endfunction()

# --- 1. ci.yml: every job, and the OSes it runs on -------------------------
set(ci_yml "${REPO}/.github/workflows/ci.yml")
read_lines("${ci_yml}" ci_lines)

set(ci_jobs "")             # job names, in file order
set(in_jobs FALSE)
set(job "")                 # the job currently being read
set(matrix_os "")           # `os: [...]` seen inside it
set(runs_on "")             # `runs-on:` seen inside it

# Close off the job just read: work out its OS set and record it.
macro(finish_job)
  if(NOT job STREQUAL "")
    if(runs_on STREQUAL "")
      message(FATAL_ERROR "ci.yml job '${job}' has no runs-on")
    endif()
    set(labels "")
    if(runs_on MATCHES "matrix\\.os")
      if(matrix_os STREQUAL "")
        message(FATAL_ERROR
          "ci.yml job '${job}' says runs-on: ${runs_on} but declares no "
          "matrix os: [...] list")
      endif()
      string(REPLACE "," ";" labels "${matrix_os}")
    else()
      set(labels "${runs_on}")
    endif()
    set(job_os_${job} "")
    foreach(label IN LISTS labels)
      string(STRIP "${label}" label)
      os_of_label("${label}" os)
      list(APPEND job_os_${job} "${os}")
    endforeach()
    list(REMOVE_DUPLICATES job_os_${job})
    list(APPEND ci_jobs "${job}")
  endif()
  set(job "")
  set(matrix_os "")
  set(runs_on "")
endmacro()

foreach(line IN LISTS ci_lines)
  if(line MATCHES "^jobs:")
    set(in_jobs TRUE)
  elseif(in_jobs)
    if(line MATCHES "^  ([A-Za-z][A-Za-z0-9_-]*):[ \t]*$")
      # A new job header at two-space indent closes the previous one. Read the
      # name out FIRST: finish_job() runs regexes of its own, and CMAKE_MATCH_1
      # is global - reading it after the macro would hand every job but the
      # first a name left over from inside the macro.
      set(next_job "${CMAKE_MATCH_1}")
      finish_job()
      set(job "${next_job}")
    elseif(line MATCHES "^[^ \t#]")
      # Back to column zero: out of `jobs:` entirely.
      finish_job()
      set(in_jobs FALSE)
    elseif(NOT job STREQUAL "")
      if(line MATCHES "^[ \t]+os:[ \t]*\\[([^]]*)\\]")
        set(matrix_os "${CMAKE_MATCH_1}")
      elseif(line MATCHES "^[ \t]+runs-on:[ \t]*(.+)$")
        set(runs_on "${CMAKE_MATCH_1}")
      elseif(line MATCHES "#[ \t]*ci-parity:[ \t]*(local-only|ci-only)[ \t]+(.+)$")
        set(kind "${CMAKE_MATCH_1}")
        string(STRIP "${CMAKE_MATCH_2}" declared)
        string(REPLACE " " ";" declared "${declared}")
        foreach(os IN LISTS declared)
          list(APPEND ${kind}_${job} "${os}")
        endforeach()
      endif()
    endif()
  endif()
endforeach()
finish_job()

if(ci_jobs STREQUAL "")
  message(FATAL_ERROR
    "no jobs parsed out of ${ci_yml} - the parser and the file have diverged")
endif()

# --- 2. the runners: which OS each is for, and the jobs it runs by default --
#
# Discovered by GLOB rather than listed, so a NEW runner cannot be added
# without this check either recognising it or refusing.
file(GLOB runners "${REPO}/scripts/ci-*.sh" "${REPO}/scripts/ci-*.bat")
if(runners STREQUAL "")
  message(FATAL_ERROR "no scripts/ci-* runners found under ${REPO}")
endif()

set(runner_oses "")
foreach(runner IN LISTS runners)
  get_filename_component(base "${runner}" NAME)
  if(base MATCHES "^ci-linux")
    set(os "linux")
  elseif(base MATCHES "^ci-mac")
    set(os "macos")
  elseif(base MATCHES "^ci-windows")
    set(os "windows")
  else()
    message(FATAL_ERROR
      "scripts/${base} is a CI runner this check does not recognise. Add it "
      "to the name mapping in tests/process/check_ci_parity.cmake.")
  endif()

  # The DEFAULT job list - the one spelling in each runner that names every
  # job it runs with no arguments. Three shapes, one per script language:
  #     SELECTED=(a b c)     bash array   (ci-linux*.sh)
  #     SELECTED="a b c"     bash string  (ci-mac.sh, /bin/bash 3.2)
  #     set "JOBS=a b c"     cmd          (ci-windows.bat)
  # The leading [a-z] is what keeps the EMPTY initialisers and the `$SELECTED`
  # / `%JOBS%` accumulator lines out; exactly one line may match, so a runner
  # that grows a second default is an error rather than a coin toss.
  # One regex per branch, never `if(A MATCHES x OR A MATCHES y)`: CMake leaves
  # CMAKE_MATCH_1 from the LAST regex it evaluated, not the one that matched,
  # so an OR chain silently captures the empty string.
  read_lines("${runner}" runner_lines)
  set(found "")
  foreach(line IN LISTS runner_lines)
    set(hit "")
    if(line MATCHES "SELECTED=\\(([a-z][a-z0-9 -]*)\\)")
      set(hit "${CMAKE_MATCH_1}")
    elseif(line MATCHES "SELECTED=\"([a-z][a-z0-9 -]*)\"")
      set(hit "${CMAKE_MATCH_1}")
    elseif(line MATCHES "set \"JOBS=([a-z][a-z0-9 -]*)\"")
      set(hit "${CMAKE_MATCH_1}")
    endif()
    if(NOT hit STREQUAL "")
      list(APPEND found "${hit}")
    endif()
  endforeach()
  list(LENGTH found n)
  if(NOT n EQUAL 1)
    message(FATAL_ERROR
      "found ${n} default job lists in scripts/${base}, expected exactly 1 "
      "(matched: ${found}). The runner and the parser in "
      "tests/process/check_ci_parity.cmake have diverged.")
  endif()
  string(REPLACE " " ";" jobs "${found}")
  list(REMOVE_DUPLICATES jobs)
  set(runner_jobs_${os}_${base} "${jobs}")
  list(APPEND runner_oses "${os}")
  list(APPEND runners_for_${os} "${base}")
endforeach()
list(REMOVE_DUPLICATES runner_oses)

# Every OS ci.yml builds on must have a runner, or the rule is vacuous there.
foreach(name IN LISTS ci_jobs)
  foreach(os IN LISTS job_os_${name})
    if(NOT os IN_LIST runner_oses)
      message(FATAL_ERROR
        "ci.yml runs jobs on ${os} but scripts/ has no runner for it")
    endif()
  endforeach()
endforeach()

# --- 3. compare, per OS, per runner ----------------------------------------
set(failures "")
foreach(os IN LISTS runner_oses)
  # What ci.yml says should run on this OS.
  set(expected "")
  foreach(name IN LISTS ci_jobs)
    if(os IN_LIST job_os_${name})
      list(APPEND expected "${name}")
    endif()
  endforeach()

  foreach(base IN LISTS runners_for_${os})
    set(actual "${runner_jobs_${os}_${base}}")
    foreach(name IN LISTS expected)
      if(NOT name IN_LIST actual)
        if(os IN_LIST ci-only_${name})
          continue() # declared
        endif()
        list(APPEND failures
          "ci.yml runs '${name}' on ${os}, but scripts/${base} does not. Add \
it there, or declare the gap in ci.yml at that job with '# ci-parity: ci-only \
${os}'")
      endif()
    endforeach()
    foreach(name IN LISTS actual)
      if(NOT name IN_LIST expected)
        if(os IN_LIST local-only_${name})
          continue() # declared
        endif()
        list(APPEND failures
          "scripts/${base} runs '${name}', but ci.yml does not run it on \
${os}. Add ${os} to that job in ci.yml, or declare the gap there with \
'# ci-parity: local-only ${os}'")
      endif()
    endforeach()
  endforeach()
endforeach()

if(NOT failures STREQUAL "")
  string(REPLACE ";" "\n  - " report "${failures}")
  message(FATAL_ERROR
    "CI parity check failed - ci.yml and scripts/ci-* disagree:\n  - ${report}")
endif()

list(LENGTH ci_jobs n_jobs)
list(LENGTH runners n_runners)
message(STATUS
  "ci parity ok: ${n_jobs} jobs in ci.yml agree with ${n_runners} runners")
