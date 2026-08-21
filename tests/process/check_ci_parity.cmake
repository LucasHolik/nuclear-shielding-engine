# check_ci_parity.cmake - every CI workflow and its local runners describe the
# same jobs.
#
# THE RULE (CLAUDE.md, "CI is one definition in two places"): a runner's job
# must reproduce the workflow job of the same name ON THE SAME OS, including
# which platforms it runs on. The local runners are the only CI most changes
# ever see, so a job present in one place and absent from the other is a check
# nobody runs. That is not hypothetical - `debug-build` and `engine-headless`
# ran on macOS and Windows in the runners while ci.yml had them on ubuntu
# alone, which is how a macOS-only failure sat green in CI.
#
# LEGS. There is more than one pair of files to hold to that rule, so the pairs
# are DECLARED below rather than hardcoded, and everything after the
# declarations is a loop:
#
#     main       .github/workflows/ci.yml       <-> scripts/ci-*.{sh,bat}
#     sanitiser  .github/workflows/sanitisers.yml <-> scripts/sanitiser/*.{sh,bat}
#
# They are separate legs because they run on different cadences: the main leg
# is the gate before a push, the sanitiser leg an on-demand run that costs ~17
# minutes on current hardware and ~50 on a 4-core box (sanitisers.yml's own
# header carries the measurement). Merging them would put a job of tens of
# minutes in a 2-minute gate, which is how a gate stops being run. Adding a leg
# is adding a declaration - not editing the parser below.
#
# A DELIBERATE gap is still allowed, but it has to be DECLARED, in the
# workflow, at the job it is about:
#
#     # ci-parity: local-only macos
#     # ci-parity: ci-only windows
#
# `local-only <os>...` - that OS's runner has this job and the workflow does
#                        not.
# `ci-only <os>...`    - the workflow runs this job on that OS and the runner
#                        does not. Put the REASON in an ordinary comment
#                        beside it.
#
# EVERY parse below fails loudly rather than defaulting. A checker that read an
# empty job set out of a file it did not understand would report parity by
# finding nothing to compare - the exact failure shape this file exists to
# prevent. That extends to the legs themselves: a workflow under
# .github/workflows/ that belongs to no declared leg is an ERROR, because the
# quiet way to lose this check entirely is to add a third workflow and never
# tell anything about it.
#
# Invoked from tests/CMakeLists.txt as
#     cmake -DREPO=<source dir> -P check_ci_parity.cmake

# Script mode sets no policies of its own, and this file uses if(IN_LIST),
# which needs CMP0057 NEW. Matches the project's floor.
cmake_minimum_required(VERSION 3.24)

if(NOT DEFINED REPO)
  message(FATAL_ERROR "check_ci_parity.cmake: REPO is required")
endif()
# Normalised to an absolute path before anything is built out of it. file(GLOB)
# always returns absolute paths, so a relative REPO would leave the DECLARED
# workflow paths relative, the leg-coverage check below would match none of
# them, and the report would be "ci.yml belongs to no leg" - a confident,
# specific and entirely wrong answer. ctest passes CMAKE_SOURCE_DIR, which is
# absolute; a human running this by hand may well pass ".".
get_filename_component(REPO "${REPO}" ABSOLUTE)

# --- the legs ---------------------------------------------------------------
#
# Each leg is a workflow, the glob(s) that find its runners, and the rules that
# read an OS out of a runner's filename. The runner globs are deliberately
# WIDE (every .sh/.bat in the sanitiser directory, not just the ones named
# today) so that a new runner is either recognised by a name rule or refused -
# a narrow glob would skip an unrecognised file in silence, which is the same
# hole as an unrecognised workflow.
set(legs main sanitiser)

set(leg_workflow_main ".github/workflows/ci.yml")
set(leg_runners_main "scripts/ci-*.sh" "scripts/ci-*.bat")
set(leg_os_rules_main "^ci-linux=linux" "^ci-mac=macos" "^ci-windows=windows")

set(leg_workflow_sanitiser ".github/workflows/sanitisers.yml")
set(leg_runners_sanitiser "scripts/sanitiser/*.sh" "scripts/sanitiser/*.bat")
set(leg_os_rules_sanitiser
    "^sanitise-linux=linux" "^sanitise-mac=macos" "^sanitise-windows=windows")

# Optional per leg: the leg's two halves must configure with the SAME compiler.
#
# Job names and OSes are not the only thing that can drift between a workflow
# and the runners reproducing it. The sanitiser leg is the one place in this
# project that names a compiler at all - it is a clang build everywhere, because
# gcc's ASan runtime costs ~189x on aarch64 (docs/edge_cases.txt) - and it names
# it TWICE, once per half. If those two disagreed, "it passed locally" and "it
# passed in CI" would stop being the same claim, which is the whole point of the
# rule; and here they would not even take the same TIME. Nothing above catches
# that, because the job name would still match.
#
# Declared per leg rather than globally: the `main` leg deliberately uses each
# platform's own compiler and names none, so demanding a compiler there would be
# wrong. A leg that sets this must name the compiler in every half; a leg that
# does not is not checked.
set(leg_compiler_sanitiser "clang++")

# --- helpers ----------------------------------------------------------------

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
function(os_of_label label workflow out_var)
  if(label MATCHES "^ubuntu")
    set(${out_var} "linux" PARENT_SCOPE)
  elseif(label MATCHES "^macos")
    set(${out_var} "macos" PARENT_SCOPE)
  elseif(label MATCHES "^windows")
    set(${out_var} "windows" PARENT_SCOPE)
  else()
    message(FATAL_ERROR
      "${workflow} names runner label '${label}', which this check does not "
      "know. Teach os_of_label() in tests/process/check_ci_parity.cmake "
      "about it.")
  endif()
endfunction()

# --- 0. every workflow belongs to a leg -------------------------------------
#
# Discovered by GLOB, so a third workflow cannot appear without this check
# either covering it or refusing. Declared first, before any parsing, because
# it is the one failure that would otherwise look like success.
set(declared_workflows "")
foreach(leg IN LISTS legs)
  if(NOT DEFINED leg_workflow_${leg})
    message(FATAL_ERROR "check_ci_parity.cmake: leg '${leg}' declares no workflow")
  endif()
  list(APPEND declared_workflows "${REPO}/${leg_workflow_${leg}}")
endforeach()

file(GLOB workflow_files "${REPO}/.github/workflows/*.yml"
                         "${REPO}/.github/workflows/*.yaml")
if(workflow_files STREQUAL "")
  message(FATAL_ERROR "no workflows found under ${REPO}/.github/workflows")
endif()
foreach(wf IN LISTS workflow_files)
  if(NOT wf IN_LIST declared_workflows)
    get_filename_component(base "${wf}" NAME)
    message(FATAL_ERROR
      ".github/workflows/${base} is a workflow no leg in "
      "tests/process/check_ci_parity.cmake declares, so nothing checks that it "
      "has local runners at all. Add it as a leg beside `main` and "
      "`sanitiser`, with the runners that reproduce it.")
  endif()
endforeach()

# --- the per-leg comparison -------------------------------------------------
#
# Everything from here is per leg. Names are prefixed with the leg so two legs
# cannot see each other's jobs - the parse is a macro, which has no scope of
# its own, and two legs may legitimately hold jobs of the same name.

set(failures "")
set(total_jobs 0)
set(total_runners 0)

# Close off the job just read: work out its OS set and record it.
macro(finish_job)
  if(NOT job STREQUAL "")
    if(runs_on STREQUAL "")
      message(FATAL_ERROR "${workflow} job '${job}' has no runs-on")
    endif()
    set(labels "")
    if(runs_on MATCHES "matrix\\.os")
      if(matrix_os STREQUAL "")
        message(FATAL_ERROR
          "${workflow} job '${job}' says runs-on: ${runs_on} but declares no "
          "matrix os: [...] list")
      endif()
      string(REPLACE "," ";" labels "${matrix_os}")
    else()
      set(labels "${runs_on}")
    endif()
    set(${leg}_job_os_${job} "")
    foreach(label IN LISTS labels)
      string(STRIP "${label}" label)
      os_of_label("${label}" "${workflow}" os)
      list(APPEND ${leg}_job_os_${job} "${os}")
    endforeach()
    list(REMOVE_DUPLICATES ${leg}_job_os_${job})
    list(APPEND ci_jobs "${job}")
  endif()
  set(job "")
  set(matrix_os "")
  set(runs_on "")
endmacro()

foreach(leg IN LISTS legs)
  set(workflow "${leg_workflow_${leg}}")

  # --- 1. the workflow: every job, and the OSes it runs on ------------------
  read_lines("${REPO}/${workflow}" ci_lines)

  set(ci_jobs "")           # job names, in file order
  set(in_jobs FALSE)
  set(job "")               # the job currently being read
  set(matrix_os "")         # `os: [...]` seen inside it
  set(runs_on "")           # `runs-on:` seen inside it

  foreach(line IN LISTS ci_lines)
    if(line MATCHES "^jobs:")
      set(in_jobs TRUE)
    elseif(in_jobs)
      if(line MATCHES "^  ([A-Za-z][A-Za-z0-9_-]*):[ \t]*$")
        # A new job header at two-space indent closes the previous one. Read
        # the name out FIRST: finish_job() runs regexes of its own, and
        # CMAKE_MATCH_1 is global - reading it after the macro would hand every
        # job but the first a name left over from inside the macro.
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
            list(APPEND ${leg}_${kind}_${job} "${os}")
          endforeach()
        endif()
      endif()
    endif()
  endforeach()
  finish_job()

  if(ci_jobs STREQUAL "")
    message(FATAL_ERROR
      "no jobs parsed out of ${workflow} - the parser and the file have "
      "diverged")
  endif()
  list(LENGTH ci_jobs n)
  math(EXPR total_jobs "${total_jobs} + ${n}")

  # --- 2. the runners: which OS each is for, and its default job list -------
  # Anchored to REPO, every one of them. file(GLOB) resolves a RELATIVE pattern
  # against the working directory, which in script mode is wherever ctest
  # happened to be - so a bare "scripts/ci-*.sh" reads whatever tree you are
  # standing in rather than the one under test, and the check silently grades
  # the wrong repository.
  set(patterns "")
  foreach(pattern IN LISTS leg_runners_${leg})
    list(APPEND patterns "${REPO}/${pattern}")
  endforeach()
  file(GLOB runners ${patterns})
  if(runners STREQUAL "")
    message(FATAL_ERROR
      "leg '${leg}' has no runners: nothing matches ${patterns}, so "
      "${workflow} is reproduced by nothing")
  endif()
  list(LENGTH runners n)
  math(EXPR total_runners "${total_runners} + ${n}")

  set(runner_oses "")
  foreach(runner IN LISTS runners)
    get_filename_component(base "${runner}" NAME)
    set(os "")
    foreach(rule IN LISTS leg_os_rules_${leg})
      if(rule MATCHES "^([^=]+)=(.+)$")
        # Both captures read out BEFORE the next regex runs: CMAKE_MATCH_n is
        # global, so `if(base MATCHES "${CMAKE_MATCH_1}")` overwrites the very
        # groups this rule is made of, and CMAKE_MATCH_2 would come back empty.
        set(rule_regex "${CMAKE_MATCH_1}")
        set(rule_os "${CMAKE_MATCH_2}")
        if(base MATCHES "${rule_regex}")
          set(os "${rule_os}")
          break()
        endif()
      else()
        message(FATAL_ERROR
          "leg '${leg}' has a malformed name rule '${rule}' (want <regex>=<os>)")
      endif()
    endforeach()
    if(os STREQUAL "")
      message(FATAL_ERROR
        "${runner} is a CI runner this check does not recognise. Add it to "
        "leg_os_rules_${leg} in tests/process/check_ci_parity.cmake.")
    endif()

    # The DEFAULT job list - the one spelling in each runner that names every
    # job it runs with no arguments. Three shapes, one per script language:
    #     SELECTED=(a b c)     bash array   (ci-linux*.sh, sanitise-linux.sh)
    #     SELECTED="a b c"     bash string  (ci-mac.sh, /bin/bash 3.2)
    #     set "JOBS=a b c"     cmd          (ci-windows.bat)
    # The leading [a-z] is what keeps the EMPTY initialisers and the $SELECTED
    # / %JOBS% accumulator lines out; exactly one line may match, so a runner
    # that grows a second default is an error rather than a coin toss.
    # One regex per branch, never `if(A MATCHES x OR A MATCHES y)`: CMake
    # leaves CMAKE_MATCH_1 from the LAST regex it evaluated, not the one that
    # matched, so an OR chain silently captures the empty string.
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
        "found ${n} default job lists in ${runner}, expected exactly 1 "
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

  # --- 2b. the leg's compiler, where it declares one ------------------------
  #
  # Only legs that set leg_compiler_<leg> are checked, and only the files that
  # actually configure are required to name it: sanitise-linux-docker.bat
  # invokes no cmake at all - it runs the .sh inside the container - so
  # demanding a compiler there would be demanding a second copy of the very
  # thing the .bat exists to avoid duplicating.
  #
  # PER CONFIGURE SITE, NOT PER FILE, and the difference only started to matter
  # when the sanitiser leg grew its second job. While each half of the leg
  # configured once, "this file names the compiler" and "every build in this
  # file names it" were the same sentence, and a pair of booleans said it. They
  # stopped being the same sentence at G2c: sanitisers.yml and
  # sanitise-linux.sh each configure TWICE now, and a boolean set by the
  # asan-ubsan job answers on behalf of the tsan one. Measured, not feared -
  # dropping -DCMAKE_CXX_COMPILER from the tsan job in BOTH files left this
  # case green, which would have let the job the compiler pin exists for (the
  # gcc/aarch64 measurement in docs/edge_cases.txt) build with whatever the
  # image ships. So: count the configures, count the namings, require them
  # equal.
  #
  # A CONFIGURE IS `cmake ... -B`, and `cmake --build` is not one - both files
  # spell both, one after the other. The flag may sit on the configure's own
  # line or on a continuation of it (`run: >` folds in YAML, `\` continues in
  # bash), so counting is what keeps this out of the business of joining
  # continuations.
  if(DEFINED leg_compiler_${leg})
    set(want "${leg_compiler_${leg}}")
    set(workflow_named FALSE)
    set(runner_named FALSE)
    set(sources "${REPO}/${workflow}" ${runners})
    foreach(src IN LISTS sources)
      get_filename_component(src_base "${src}" NAME)
      read_lines("${src}" src_lines)
      set(configures 0)
      set(namings 0)
      foreach(line IN LISTS src_lines)
        # A COMMENT DOES NOT CONFIGURE ANYTHING. Every half of a leg discusses
        # its compiler in prose directly beside the command that sets it, so
        # without this a half that DROPS -DCMAKE_CXX_COMPILER from its real
        # configure still reads as naming one, purely on the strength of a
        # sentence about it. The two halves then build with different compilers
        # and the check reports parity - the exact drift this section exists to
        # catch. Skipped BEFORE the match rather than filtered after it.
        #
        # All three comment syntaxes this check can meet, because the file set
        # is a workflow plus every runner in the leg: `#` for YAML and bash,
        # `rem` for cmd. The .bat is exempt from having to name a compiler (it
        # configures nothing), which is exactly why a `rem` naming one must not
        # count - it would satisfy `runner_named` on behalf of the .sh that had
        # quietly stopped naming it.
        #
        # ONE regex, not an OR chain, per the note at the default-job-list parse
        # below: CMake leaves CMAKE_MATCH_n from the LAST branch it evaluated
        # rather than the one that matched. Nothing here reads a capture, but
        # the next `if` does, and the habit is what keeps that true.
        if(line MATCHES "^[ \t]*(#|[Rr][Ee][Mm][ \t])")
          continue()
        endif()
        # A CONFIGURE, counted. `cmake --build <dir>` is excluded explicitly:
        # it is on the very next line in both halves of this leg, and counting
        # it would demand a compiler on a command that takes none.
        if(line MATCHES "cmake[ \t]" AND NOT line MATCHES "cmake[ \t]+--build")
          if(line MATCHES "[ \t]-B[ \t]")
            math(EXPR configures "${configures} + 1")
          endif()
        endif()
        if(line MATCHES "-DCMAKE_CXX_COMPILER=([^ \t]+)")
          set(token "${CMAKE_MATCH_1}")
          math(EXPR namings "${namings} + 1")
          # Substring, not regex: the runner spells it "${CXX:-clang++}" so an
          # override stays possible, and `+` is a regex metacharacter anyway.
          string(FIND "${token}" "${want}" pos)
          if(pos EQUAL -1)
            list(APPEND failures
              "leg '${leg}' is declared a ${want} build, but ${src_base} \
configures with -DCMAKE_CXX_COMPILER=${token}. Both halves of a leg compile the \
same job: if they disagree then 'it passed locally' and 'it passed in CI' are \
different claims")
          endif()
          if(src STREQUAL "${REPO}/${workflow}")
            set(workflow_named TRUE)
          else()
            set(runner_named TRUE)
          endif()
        endif()
      endforeach()
      # EVERY configure in this file, not just one of them. A file that
      # configures twice and names the compiler once has a build going out
      # under whatever the image ships, and the two booleans below cannot see
      # it - they were written when each half of a leg configured exactly once.
      if(configures GREATER namings)
        list(APPEND failures
          "leg '${leg}' is declared a ${want} build, and ${src_base} \
configures ${configures} times but names -DCMAKE_CXX_COMPILER on only \
${namings} of them. A job that does not name it builds with whatever the \
machine ships, which for this leg is the thing the declaration exists to stop")
      endif()
    endforeach()
    if(NOT workflow_named)
      list(APPEND failures
        "leg '${leg}' is declared a ${want} build, but ${workflow} names no \
-DCMAKE_CXX_COMPILER at all, so the hosted half would use whatever the runner \
image ships")
    endif()
    if(NOT runner_named)
      # Rendered to text FIRST, because the patterns are a LIST. Interpolated
      # raw, its `;` separators survive into the string, list(APPEND) splits
      # that one failure back into two elements, and the report below - which
      # turns `;` into a bullet - prints them as two findings whose second half
      # ("scripts/sanitiser/*.bat names -DCMAKE_CXX_COMPILER") asserts the
      # opposite of what is wrong. Same trap read_lines() guards against, from
      # the other direction.
      string(REPLACE ";" ", " runner_patterns "${leg_runners_${leg}}")
      list(APPEND failures
        "leg '${leg}' is declared a ${want} build, but no runner under \
${runner_patterns} names -DCMAKE_CXX_COMPILER, so a local run would not \
reproduce the hosted one")
    endif()
  endif()

  # Every OS the workflow builds on must have a runner, or the rule is vacuous
  # there.
  foreach(name IN LISTS ci_jobs)
    foreach(os IN LISTS ${leg}_job_os_${name})
      if(NOT os IN_LIST runner_oses)
        message(FATAL_ERROR
          "${workflow} runs jobs on ${os} but this leg has no runner for it")
      endif()
    endforeach()
  endforeach()

  # --- 3. compare, per OS, per runner --------------------------------------
  foreach(os IN LISTS runner_oses)
    # What the workflow says should run on this OS.
    set(expected "")
    foreach(name IN LISTS ci_jobs)
      if(os IN_LIST ${leg}_job_os_${name})
        list(APPEND expected "${name}")
      endif()
    endforeach()

    foreach(base IN LISTS runners_for_${os})
      set(actual "${runner_jobs_${os}_${base}}")
      foreach(name IN LISTS expected)
        if(NOT name IN_LIST actual)
          if(os IN_LIST ${leg}_ci-only_${name})
            continue() # declared
          endif()
          list(APPEND failures
            "${workflow} runs '${name}' on ${os}, but ${base} does not. Add it \
there, or declare the gap in ${workflow} at that job with '# ci-parity: \
ci-only ${os}'")
        endif()
      endforeach()
      foreach(name IN LISTS actual)
        if(NOT name IN_LIST expected)
          if(os IN_LIST ${leg}_local-only_${name})
            continue() # declared
          endif()
          list(APPEND failures
            "${base} runs '${name}', but ${workflow} does not run it on ${os}. \
Add ${os} to that job in ${workflow}, or declare the gap there with \
'# ci-parity: local-only ${os}'")
        endif()
      endforeach()
    endforeach()
  endforeach()

  # Per-leg state that the next leg must not inherit. The job/OS sets are
  # already leg-prefixed; these are not, because they are keyed by OS and
  # runner name, which two legs can share.
  foreach(os IN LISTS runner_oses)
    foreach(base IN LISTS runners_for_${os})
      unset(runner_jobs_${os}_${base})
    endforeach()
    unset(runners_for_${os})
  endforeach()
endforeach()

if(NOT failures STREQUAL "")
  string(REPLACE ";" "\n  - " report "${failures}")
  message(FATAL_ERROR
    "CI parity check failed - a workflow and its runners disagree:\n  - ${report}")
endif()

list(LENGTH legs n_legs)
message(STATUS
  "ci parity ok: ${n_legs} legs, ${total_jobs} workflow jobs agreeing with "
  "${total_runners} runners")
