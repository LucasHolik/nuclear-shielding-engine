# check_inventory.cmake - the suite did not silently shrink.
#
# WHY THIS EXISTS. Twice now a check has reported success on a platform where
# it never ran: a locale-gated section that called SUCCEED() on hosts without
# the locale, and a /dev/full process pair that was registered `if(UNIX)` on a
# platform with no /dev/full. A test that vanishes is invisible - ctest reports
# "100% tests passed" over a smaller suite, and nothing anywhere says the
# number moved. This case makes the SIZE of the suite an assertion.
#
# It pins two different failures:
#
#   * DISCOVERY LOSS. Every case nse_tests lists for itself must be registered
#     with ctest. catch_discover_tests parses the binary's `--list-tests` output
#     with string(JSON), and CLAUDE.md records two ways to break that parse - a
#     non-ASCII byte (which fails only on AArch64, because jsoncpp's UTF-8
#     handling depends on `char` signedness) and a semicolon (which fails on
#     whichever build Catch2's shuffle happens to put it in). Both lose cases
#     SILENTLY. Comparing the two counts catches either, on whatever platform
#     it actually happens, without a source-level byte scan that CMake cannot
#     portably do anyway.
#   * REGISTRATION LOSS. The process cases are counted by tests/CMakeLists.txt
#     itself and checked against a floor there; what this adds is that they all
#     reach ctest.
#
# Invoked from tests/CMakeLists.txt as
#     cmake -DNSE_TESTS_EXE=<exe> -DBUILD_DIR=<dir> -DCTEST_EXE=<ctest>
#           -DPROCESS_COUNT=<n> -DCATCH_FLOOR=<n> -P check_inventory.cmake

foreach(required NSE_TESTS_EXE BUILD_DIR CTEST_EXE PROCESS_COUNT CATCH_FLOOR)
  if(NOT DEFINED ${required})
    message(FATAL_ERROR "check_inventory.cmake: ${required} is required")
  endif()
endforeach()

# What the test binary says it holds.
execute_process(COMMAND "${NSE_TESTS_EXE}" --list-tests
                OUTPUT_VARIABLE listing
                RESULT_VARIABLE code
                ERROR_VARIABLE listing_err)
if(NOT code EQUAL 0)
  message(FATAL_ERROR "nse_tests --list-tests failed (${code}): ${listing_err}")
endif()
# Catch2 ends the listing with "N test cases" (or "1 test case").
if(NOT listing MATCHES "([0-9]+) test cases?")
  message(FATAL_ERROR
    "could not read a case count out of --list-tests output:\n${listing}")
endif()
set(listed "${CMAKE_MATCH_1}")

# What ctest actually registered.
execute_process(COMMAND "${CTEST_EXE}" --test-dir "${BUILD_DIR}" -N
                OUTPUT_VARIABLE registered_out
                RESULT_VARIABLE code
                ERROR_VARIABLE registered_err)
if(NOT code EQUAL 0)
  message(FATAL_ERROR "ctest -N failed (${code}): ${registered_err}")
endif()
if(NOT registered_out MATCHES "Total Tests: ([0-9]+)")
  message(FATAL_ERROR
    "could not read a total out of ctest -N output:\n${registered_out}")
endif()
set(registered "${CMAKE_MATCH_1}")

# +1 for this case, which is registered with ctest and is not a Catch2 case.
math(EXPR expected "${listed} + ${PROCESS_COUNT} + 1")

set(failures "")
if(listed LESS CATCH_FLOOR)
  list(APPEND failures
    "nse_tests lists ${listed} cases, below the floor of ${CATCH_FLOOR} - if \
this is a deliberate removal, lower NSE_CATCH_CASE_FLOOR in tests/CMakeLists.txt")
endif()
if(NOT registered EQUAL expected)
  list(APPEND failures
    "ctest registered ${registered} tests, expected ${expected} \
(${listed} listed by nse_tests + ${PROCESS_COUNT} process cases + this one). \
A SHORTFALL is usually catch_discover_tests losing cases to a test name it \
could not parse - see the TEST_CASE naming rules in CLAUDE.md")
endif()

if(NOT failures STREQUAL "")
  string(REPLACE ";" "\n  - " report "${failures}")
  message(FATAL_ERROR "test inventory check failed:\n  - ${report}")
endif()

message(STATUS
  "inventory ok: ${listed} unit + ${PROCESS_COUNT} process = ${registered}")
