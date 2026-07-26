# nse_cli: the headless front end (Phase 9 D14). A THIRD top-level target,
# linking nse::engine and nothing else — no GUI dependency, so it builds and
# runs in the NSE_BUILD_APP=OFF CI job. That job is what keeps the run path the
# GUI drives exercised headlessly.
add_executable(nse_cli
  src/main.cpp
)
target_link_libraries(nse_cli PRIVATE nse::engine nse_warnings)

# Default nuclear-data directory, resolved at startup unless --data-dir or
# NSE_DATA_DIR overrides it — the same pattern as the app's NSE_DATA_DIR and
# the tests' NSE_TEST_DATA_DIR, so a dev build "just runs".
target_compile_definitions(nse_cli PRIVATE
  NSE_DATA_DIR="${CMAKE_SOURCE_DIR}/data"
)
