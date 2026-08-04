# nse_cli: the headless front end (Phase 9 D14). A THIRD top-level target,
# linking nse::engine and nothing else — no GUI dependency, so it builds and
# runs in the NSE_BUILD_APP=OFF CI job. That job is what keeps the run path the
# GUI drives exercised headlessly.

# The CLI's I/O-failure POLICY, split out of main.cpp so the unit suite can
# link it. Everything in main.cpp is unreachable from nse_tests (no main() is
# linked there), which left "a failed write to stdout is exit 1" testable only
# through a process case against /dev/full - a Linux device, so on macOS and
# Windows the rule had no test at all. See src/cli_io.hpp.
add_library(nse_cli_io STATIC
  src/cli_io.cpp
)
target_include_directories(nse_cli_io PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(nse_cli_io PRIVATE nse_warnings)

add_executable(nse_cli
  src/main.cpp
)
target_link_libraries(nse_cli PRIVATE nse::engine nse_cli_io nse_warnings)

# Default nuclear-data directory, resolved at startup unless --data-dir or
# NSE_DATA_DIR overrides it — the same pattern as the app's NSE_DATA_DIR and
# the tests' NSE_TEST_DATA_DIR, so a dev build "just runs".
target_compile_definitions(nse_cli PRIVATE
  NSE_DATA_DIR="${CMAKE_SOURCE_DIR}/data"
)
