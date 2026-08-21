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
#   * SELECTION LOSS. The [threads] label is the sanitiser leg's `tsan` job in
#     its entirety - that job runs `ctest -L threads` and nothing else - so a
#     case that stopped carrying the tag would thin the only check in this
#     project that can see a data race, silently. The job's own
#     `--no-tests=error` catches the selection going EMPTY and cannot see it
#     going from 16 cases to 3. This is where that is caught, on every ordinary
#     run rather than in a leg dispatched by hand every few weeks.
#
# Invoked from tests/CMakeLists.txt as
#     cmake -DNSE_TESTS_EXE=<exe> -DBUILD_DIR=<dir> -DCTEST_EXE=<ctest>
#           -DNON_CATCH_COUNT=<n> -DCATCH_FLOOR=<n> -DTHREADS_LABEL_FLOOR=<n>
#           [-DCONFIG=<cfg>] -P check_inventory.cmake

foreach(required NSE_TESTS_EXE BUILD_DIR CTEST_EXE NON_CATCH_COUNT CATCH_FLOOR
                 THREADS_LABEL_FLOOR)
  if(NOT DEFINED ${required})
    message(FATAL_ERROR "check_inventory.cmake: ${required} is required")
  endif()
endforeach()
# CONFIG may legitimately be empty (single-config, no CMAKE_BUILD_TYPE), so it
# is defaulted rather than required.
if(NOT DEFINED CONFIG)
  set(CONFIG "")
endif()

# What the test binary says it holds.
execute_process(COMMAND "${NSE_TESTS_EXE}" --list-tests
                OUTPUT_VARIABLE listing
                RESULT_VARIABLE code
                ERROR_VARIABLE listing_err)
if(NOT code EQUAL 0)
  message(FATAL_ERROR "nse_tests --list-tests failed (${code}): ${listing_err}")
endif()
# Catch2 ends the listing with "N test cases" (or "1 test case"). Anchored to
# the END of the output on purpose: the listing prints every test NAME first,
# and string(REGEX MATCH) returns the FIRST match, so an unanchored pattern
# would read its count out of any case called something like "3 test cases".
# That would be this file failing in exactly the way it exists to catch.
if(NOT listing MATCHES "([0-9]+) test cases?[ \t\r\n]*$")
  message(FATAL_ERROR
    "could not read a case count out of --list-tests output:\n${listing}")
endif()
set(listed "${CMAKE_MATCH_1}")

# What ctest actually registered. -C matters on MULTI-CONFIG generators (Visual
# Studio, Ninja Multi-Config), where the per-configuration test list is included
# by configuration: listing without one can enumerate a different set than the
# run this case belongs to. CONFIG is $<CONFIG> from the caller, so it is
# whichever configuration is being generated, and empty on a single-config
# generator with no CMAKE_BUILD_TYPE - where -C would be meaningless anyway.
set(config_arg "")
if(NOT CONFIG STREQUAL "")
  set(config_arg -C "${CONFIG}")
endif()
execute_process(COMMAND "${CTEST_EXE}" --test-dir "${BUILD_DIR}" ${config_arg} -N
                OUTPUT_VARIABLE registered_out
                RESULT_VARIABLE code
                ERROR_VARIABLE registered_err)
if(NOT code EQUAL 0)
  message(FATAL_ERROR "ctest -N failed (${code}): ${registered_err}")
endif()
# Anchored for the same reason the case count is - a test NAME could otherwise
# supply the number.
if(NOT registered_out MATCHES "Total Tests: ([0-9]+)[ \t\r\n]*$")
  message(FATAL_ERROR
    "could not read a total out of ctest -N output:\n${registered_out}")
endif()
set(registered "${CMAKE_MATCH_1}")

# And how many of them carry the [threads] label, which reaches ctest only
# because catch_discover_tests is called with ADD_TAGS_AS_LABELS. `-L` is a
# REGEX, so this matches a label spelled `threads` or `[threads]`, whichever
# Catch2's listing hands over - the count is what is being asserted, not the
# spelling. A selector matching nothing exits 0, so an empty selection would
# arrive here as a total of 0 rather than as an error, which is precisely the
# case this is here to fail on.
execute_process(COMMAND "${CTEST_EXE}" --test-dir "${BUILD_DIR}" ${config_arg}
                        -N -L threads
                OUTPUT_VARIABLE threads_out
                RESULT_VARIABLE code
                ERROR_VARIABLE threads_err)
if(NOT code EQUAL 0)
  message(FATAL_ERROR "ctest -N -L threads failed (${code}): ${threads_err}")
endif()
if(NOT threads_out MATCHES "Total Tests: ([0-9]+)[ \t\r\n]*$")
  message(FATAL_ERROR
    "could not read a total out of ctest -N -L threads output:\n${threads_out}")
endif()
set(threads_labelled "${CMAKE_MATCH_1}")

# NON_CATCH_COUNT is every ctest test tests/CMakeLists.txt registered itself -
# the process cases plus the script cases, THIS one included. It is computed
# there rather than spelled as a literal here, because a literal is exactly
# what goes stale the day someone adds a case.
math(EXPR expected "${listed} + ${NON_CATCH_COUNT}")

set(failures "")
if(listed LESS CATCH_FLOOR)
  list(APPEND failures
    "nse_tests lists ${listed} cases, below the floor of ${CATCH_FLOOR} - if \
this is a deliberate removal, lower NSE_CATCH_CASE_FLOOR in tests/CMakeLists.txt")
endif()
if(NOT registered EQUAL expected)
  list(APPEND failures
    "ctest registered ${registered} tests, expected ${expected} \
(${listed} listed by nse_tests + ${NON_CATCH_COUNT} registered directly). \
A SHORTFALL is usually catch_discover_tests losing cases to a test name it \
could not parse - see the TEST_CASE naming rules in CLAUDE.md")
endif()
if(threads_labelled LESS THREADS_LABEL_FLOOR)
  list(APPEND failures
    "only ${threads_labelled} tests carry the [threads] label, floor is \
${THREADS_LABEL_FLOOR}. That label IS the sanitiser leg's tsan job - it runs \
`ctest -L threads` and nothing else - so cases losing the tag shrink the only \
check here that can see a data race. Zero means ADD_TAGS_AS_LABELS stopped \
reaching catch_discover_tests - a smaller non-zero number means cases lost the \
tag. If the removal is deliberate, lower NSE_THREADS_CASE_FLOOR in \
tests/CMakeLists.txt and say which case went")
endif()

# NO SEMICOLON IN A FAILURE MESSAGE. `failures` is a CMake list and the report
# below turns each element into a bullet, but the split happens at
# `list(APPEND)`, not here: a `;` inside a message makes it two elements, and
# one thing going wrong is then reported as two. Use `-` or `,`. Same seam as
# CLAUDE.md's rule about a semicolon in a TEST_CASE name, one file over.
if(NOT failures STREQUAL "")
  string(REPLACE ";" "\n  - " report "${failures}")
  message(FATAL_ERROR "test inventory check failed:\n  - ${report}")
endif()

message(STATUS
  "inventory ok: ${listed} unit + ${NON_CATCH_COUNT} registered = ${registered}"
  ", ${threads_labelled} of them labelled [threads]")
