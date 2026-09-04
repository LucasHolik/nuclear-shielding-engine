# run_process_case.cmake - drive an executable as a PROCESS and assert its
# contract: exit status, streams, side effects.
#
# nse_cli's contract is a process contract - an exit status from the documented
# table (0 ok / 1 unreadable-unparsable-or-failed / 2 usage / 3 scenario
# invalid), results on stdout, diagnostics on stderr, and no side effect it did
# not announce - and so is the part of nse_app's that decides whether it
# terminates at all. None of it can be asserted from nse_tests, because neither
# main() is linked there, so these cases run under ctest as separate processes,
# which is also how a user meets the tools.
#
# Invoked from tests/CMakeLists.txt (nse_add_process_test) as
#     cmake -DNSE_EXE=<exe> -DNSE_CASK=<file> -DCASE_ARGS=<;-list>
#           -DEXPECT_CODE=<n> [-DEXPECT_STDOUT_HAS=<regex>]
#           [-DEXPECT_STDERR_HAS=<regex>] [-DEXPECT_STDOUT_EMPTY=1]
#           [-DEXPECT_STDERR_EMPTY=1] [-DEXPECT_STDOUT_NONEMPTY=1]
#           [-DSTDOUT_TO=<path>] [-DCOMPARE_STDOUT_TO=<file>]
#           [-DFORBID_PATH=<name>] [-DEXPECT_PATH=<relpath>]
#           [-DEXPECT_FILE=<relpath> -DEXPECT_FILE_HAS=<regex>
#            -DEXPECT_FILE_LINES=<n>]
#           -DWORKDIR=<dir> -P run_process_case.cmake
#
# THE FILE CHECKS ARRIVED AT G4e AND THEY CLOSE A HOLE, so what they are for is
# worth stating rather than leaving to the key names. Until then this harness
# could see an exit code, four things about the two streams, one byte
# comparison OF STDOUT, and FORBID_PATH - a file that must NOT exist. There was
# no positive existence check and no way to read a file a case had produced, so
# "cli writes a header-only mesh slice when there is no mesh" asserted exit 0,
# an empty stderr and a non-empty stdout AND NOTHING WHATEVER about
# mesh_slice.csv: its NAME claimed a file was written with a header and no rows,
# and what it checked was that the run finished. That is the class of defect the
# SUCCEED() scan and the two anti-vanishing floors in this suite exist to keep
# out, arriving through a case name instead of through a macro.
#
# EXPECT_PATH is the positive mirror of FORBID_PATH and is the whole claim where
# existence is the whole claim. EXPECT_FILE plus EXPECT_FILE_HAS /
# EXPECT_FILE_LINES is the content pair: one names the file, the others say what
# must be true of it. ONE KEY ONE THING, which is what every check above already
# follows - a `<name>:<regex>` compound value is the spelling a Windows path
# breaks, and this harness runs on three OSes.
#
# AND THE KEY NAMES THEMSELVES ARE CHECKED, which is the same argument one level
# up and arrived one review later: a key this script does not read is a claim
# the case never makes, so a misspelled one is a FATAL_ERROR before the process
# runs rather than a silently smaller check. See the list at the head of the
# body; adding a key means adding a name there.
#
# CASE_ARGS is a CMake list. Two spellings survive the round trip through -D
# that a bare value would not: <EMPTY> is an empty argument (a CMake list drops
# an empty element, and an empty one is exactly what three of these cases are
# about) and <CASK> is the committed reference scenario. NSE_CASK is unused by
# cases that name no scenario, which is every nse_app case.

if(NOT DEFINED NSE_EXE OR NOT DEFINED EXPECT_CODE OR NOT DEFINED WORKDIR)
  message(FATAL_ERROR
    "run_process_case.cmake: NSE_EXE, EXPECT_CODE and WORKDIR are required")
endif()

# EVERY CHECK KEY IS A KEY THIS SCRIPT KNOWS, and a misspelled one is refused
# rather than ignored. nse_add_process_test forwards CHECKS VERBATIM as -D
# arguments and this script reads each by name, so until here
# `EXPECT_STDERR_HSA=...` or `EXPECT_PATH2=...` set a variable nothing ever
# looked at and the case PASSED having checked one thing less than its author
# wrote - which is the same defect as the half-spelled content pair below, and
# the same defect the file checks were added to close in the first place. G4e
# added four keys to this set in one change; a set that grows is a set where a
# typo has somewhere to hide.
#
# Matched on the PREFIXES the keys use rather than against a pattern per key,
# so a new key is a name in the list below and nothing else. The four names the
# caller always passes are in it because two of them share those prefixes.
set(nse_known_keys
    NSE_EXE NSE_CASK CASE_ARGS WORKDIR
    EXPECT_CODE
    EXPECT_STDOUT_HAS EXPECT_STDERR_HAS
    EXPECT_STDOUT_EMPTY EXPECT_STDERR_EMPTY EXPECT_STDOUT_NONEMPTY
    STDOUT_TO COMPARE_STDOUT_TO
    FORBID_PATH EXPECT_PATH
    EXPECT_FILE EXPECT_FILE_HAS EXPECT_FILE_LINES)
get_cmake_property(nse_all_variables VARIABLES)
set(nse_unknown_keys "")
foreach(nse_var IN LISTS nse_all_variables)
  if(nse_var MATCHES "^(EXPECT|FORBID|COMPARE|STDOUT|CASE)_")
    # list(FIND) rather than `IN_LIST`, and not by preference: this script is
    # run with `cmake -P` and states no cmake_minimum_required, so CMP0057 is
    # unset and IN_LIST is not an operator here - it parses as three stray
    # arguments and the `if` is an error on every case.
    list(FIND nse_known_keys "${nse_var}" nse_found)
    if(nse_found EQUAL -1)
      list(APPEND nse_unknown_keys "${nse_var}")
    endif()
  endif()
endforeach()
if(NOT nse_unknown_keys STREQUAL "")
  string(REPLACE ";" ", " nse_unknown_keys "${nse_unknown_keys}")
  string(REPLACE ";" ", " nse_known_keys "${nse_known_keys}")
  message(FATAL_ERROR
    "run_process_case.cmake: nothing here reads ${nse_unknown_keys}. A check "
    "key this script does not know is a claim the case never makes, so it is "
    "refused rather than ignored - fix the spelling, or add the key to this "
    "script and to nse_add_process_test's documented list.\n"
    "  known: ${nse_known_keys}")
endif()

# THE CONTENT PAIR IS A PAIR, and a half-spelled one is refused HERE rather than
# passed vacuously. Both halves of this are the same failure the file checks
# themselves exist to stop: a content check with no file to read, or a file
# named with nothing claimed about it, is a case that reports a pass having
# looked at nothing.
if((DEFINED EXPECT_FILE_HAS OR DEFINED EXPECT_FILE_LINES)
   AND NOT DEFINED EXPECT_FILE)
  message(FATAL_ERROR
    "run_process_case.cmake: EXPECT_FILE_HAS/EXPECT_FILE_LINES name no file - "
    "add EXPECT_FILE=<relpath>.")
endif()
if(DEFINED EXPECT_FILE
   AND NOT DEFINED EXPECT_FILE_HAS AND NOT DEFINED EXPECT_FILE_LINES)
  message(FATAL_ERROR
    "run_process_case.cmake: EXPECT_FILE=${EXPECT_FILE} claims nothing about "
    "that file - add EXPECT_FILE_HAS and/or EXPECT_FILE_LINES, or use "
    "EXPECT_PATH if its existence is the whole claim.")
endif()

# Every argument becomes its own BRACKET LITERAL in a generated script, which
# is what lets an EMPTY one reach argv.
#
# The difficulty is real but was misdiagnosed: what drops an empty argument is
# unquoted LIST EXPANSION (`${args}`), not execute_process, which passes a
# literal empty argument through perfectly well. The three cases that need one
# used to go through `/bin/sh -c` and were registered UNIX-only for that reason
# alone, which cost Windows all three. A generated script needs no shell and
# runs identically on all three platforms.
#
# Bracket syntax rather than quotes because it needs no escaping whatsoever -
# no argument here contains `]==]`, and several contain characters a quoted
# spelling would have to care about. include() rather than a nested `cmake -P`
# so the results land in THIS scope: no second process, no temp result files.
set(literals "")
set(shown "'${NSE_EXE}'")
foreach(arg IN LISTS CASE_ARGS)
  if(arg STREQUAL "<CASK>")
    set(arg "${NSE_CASK}")
  elseif(arg STREQUAL "<EMPTY>")
    set(arg "")
  endif()
  string(APPEND literals "\n    [==[${arg}]==]")
  string(APPEND shown " '${arg}'")
endforeach()

# A private, EMPTIED working directory per case, so a case that creates a file
# cannot be satisfied - or confused - by what another case left behind.
file(REMOVE_RECURSE "${WORKDIR}")
file(MAKE_DIRECTORY "${WORKDIR}")

# Byte comparisons go through a file, never through a captured string: the
# capture is where a newline translation could creep in, and newline
# translation is the thing being tested.
if(DEFINED COMPARE_STDOUT_TO AND NOT DEFINED STDOUT_TO)
  set(STDOUT_TO "${WORKDIR}/printed.nse")
endif()

set(out "")
if(DEFINED STDOUT_TO)
  # Also the hook for the "stdout cannot be written" cases: /dev/full accepts
  # the open and fails the write, which is the only way to reach that path.
  set(capture_out "OUTPUT_FILE [==[${STDOUT_TO}]==]")
else()
  set(capture_out "OUTPUT_VARIABLE out")
endif()

# The generated invocation, beside the working directory rather than inside it,
# so the case's own directory stays exactly as the case left it. include() runs
# it in this scope, so `code`, `err` and `out` come straight back.
set(invocation_script "${WORKDIR}.invoke.cmake")
file(WRITE "${invocation_script}" "execute_process(
  COMMAND [==[${NSE_EXE}]==]${literals}
  WORKING_DIRECTORY [==[${WORKDIR}]==]
  RESULT_VARIABLE code
  ERROR_VARIABLE err
  ${capture_out})
")
include("${invocation_script}")

set(failures "")

if(NOT code STREQUAL "${EXPECT_CODE}")
  list(APPEND failures "expected exit ${EXPECT_CODE}, got ${code}")
endif()
if(DEFINED EXPECT_STDOUT_HAS AND NOT out MATCHES "${EXPECT_STDOUT_HAS}")
  list(APPEND failures "stdout does not match '${EXPECT_STDOUT_HAS}'")
endif()
if(DEFINED EXPECT_STDERR_HAS AND NOT err MATCHES "${EXPECT_STDERR_HAS}")
  list(APPEND failures "stderr does not match '${EXPECT_STDERR_HAS}'")
endif()
if(DEFINED EXPECT_STDOUT_EMPTY AND NOT out STREQUAL "")
  list(APPEND failures "stdout should have been empty")
endif()
if(DEFINED EXPECT_STDERR_EMPTY AND NOT err STREQUAL "")
  list(APPEND failures "stderr should have been empty")
endif()
if(DEFINED EXPECT_STDOUT_NONEMPTY AND out STREQUAL "")
  list(APPEND failures "stdout should not have been empty")
endif()
if(DEFINED COMPARE_STDOUT_TO)
  # The same guarantee the CI runners check with `diff` and `fc /b`: canonical
  # form is a FIXED POINT of the writer, byte for byte. Running it under ctest
  # means a CRLF checkout of the scenario fails for every developer, not only
  # in the one CI job that pipes the two together.
  execute_process(COMMAND "${CMAKE_COMMAND}" -E compare_files
                    "${STDOUT_TO}" "${COMPARE_STDOUT_TO}"
                  RESULT_VARIABLE same
                  OUTPUT_QUIET ERROR_QUIET)
  if(NOT same EQUAL 0)
    list(APPEND failures "stdout is not byte-identical to ${COMPARE_STDOUT_TO}")
  endif()
endif()
if(DEFINED FORBID_PATH AND EXISTS "${WORKDIR}/${FORBID_PATH}")
  list(APPEND failures "'${FORBID_PATH}' was created and should not have been")
endif()
if(DEFINED EXPECT_PATH AND NOT EXISTS "${WORKDIR}/${EXPECT_PATH}")
  list(APPEND failures "'${EXPECT_PATH}' was not created and should have been")
endif()
if(DEFINED EXPECT_FILE)
  if(NOT EXISTS "${WORKDIR}/${EXPECT_FILE}")
    # Said as its own failure rather than left to a file(READ) error, because
    # "the file is not there" and "the file says the wrong thing" are two
    # different defects and a case should not have to be re-run to tell them
    # apart.
    list(APPEND failures
      "'${EXPECT_FILE}' was not created, so nothing in it could be checked")
  else()
    file(READ "${WORKDIR}/${EXPECT_FILE}" file_content)
    if(DEFINED EXPECT_FILE_HAS AND NOT file_content MATCHES "${EXPECT_FILE_HAS}")
      list(APPEND failures
        "'${EXPECT_FILE}' does not match '${EXPECT_FILE_HAS}'")
    endif()
    if(DEFINED EXPECT_FILE_LINES)
      # COUNTED FROM THE NEWLINES, by subtracting the length with them removed
      # from the length with them - not by turning the file into a CMake list. A
      # list drops empty elements, and "the header and no rows" is exactly the
      # count a swallowed trailing element would get wrong. It also needs no
      # regex, so a file holding a `;` or a `]==]` cannot disturb it.
      string(LENGTH "${file_content}" nse_bytes)
      string(REPLACE "\n" "" file_without_newlines "${file_content}")
      string(LENGTH "${file_without_newlines}" nse_bytes_without_newlines)
      math(EXPR nse_lines "${nse_bytes} - ${nse_bytes_without_newlines}")
      # PLUS AN UNTERMINATED LAST LINE, which the newline count alone cannot
      # see. Every writer in this tree ends its last row with '\n', so today
      # this branch never fires - but the file this key exists to inspect is a
      # file a PROCESS wrote, and a run cut off mid-row is precisely one of the
      # things it should catch. Without this, a truncated final line is invisible
      # and the check reads a damaged file as the right length, which is the
      # weaker-than-it-looks shape the whole block was added to stop.
      if(NOT file_content STREQUAL "")
        math(EXPR nse_last "${nse_bytes} - 1")
        string(SUBSTRING "${file_content}" ${nse_last} 1 nse_last_byte)
        if(NOT nse_last_byte STREQUAL "\n")
          math(EXPR nse_lines "${nse_lines} + 1")
        endif()
      endif()
      if(NOT nse_lines EQUAL EXPECT_FILE_LINES)
        list(APPEND failures
          "'${EXPECT_FILE}' has ${nse_lines} line(s), expected ${EXPECT_FILE_LINES}")
      endif()
    endif()
  endif()
endif()

if(NOT failures STREQUAL "")
  string(REPLACE ";" "\n  - " report "${failures}")
  message(FATAL_ERROR
    "process case failed:\n  - ${report}\n"
    "  command: ${shown}\n"
    "  exit   : ${code}\n"
    "  stdout : ${out}\n"
    "  stderr : ${err}")
endif()
