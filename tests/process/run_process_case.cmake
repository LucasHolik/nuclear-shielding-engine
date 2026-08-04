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
#           [-DFORBID_PATH=<name>] -DWORKDIR=<dir> -P run_process_case.cmake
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

if(NOT failures STREQUAL "")
  string(REPLACE ";" "\n  - " report "${failures}")
  message(FATAL_ERROR
    "process case failed:\n  - ${report}\n"
    "  command: ${shown}\n"
    "  exit   : ${code}\n"
    "  stdout : ${out}\n"
    "  stderr : ${err}")
endif()
