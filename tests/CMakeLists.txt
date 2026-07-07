# Engine unit tests: offline and headless. Nothing in tests/ may create a
# window or GL context.
add_executable(nse_tests
  engine/test_version.cpp
)
target_link_libraries(nse_tests PRIVATE nse::engine nse_warnings Catch2::Catch2WithMain)

# The configured project version, compiled into the test only, so the test
# can cross-check it against the value compiled into the engine.
target_compile_definitions(nse_tests PRIVATE
  NSE_CMAKE_PROJECT_VERSION="${PROJECT_VERSION}"
  NSE_CMAKE_PROJECT_VERSION_MAJOR=${PROJECT_VERSION_MAJOR}
  NSE_CMAKE_PROJECT_VERSION_MINOR=${PROJECT_VERSION_MINOR}
  NSE_CMAKE_PROJECT_VERSION_PATCH=${PROJECT_VERSION_PATCH}
)

include(Catch)
catch_discover_tests(nse_tests)
