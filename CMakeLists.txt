cmake_minimum_required(VERSION 3.24)

project(nse
  VERSION 0.1.0
  DESCRIPTION "Monte Carlo nuclear shielding engine"
  LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(NSE_BUILD_APP "Build the GUI application (pulls in GLFW/ImGui/ImPlot)" ON)
option(NSE_BUILD_TESTS "Build the engine unit tests" ON)
option(NSE_WERROR "Treat warnings as errors (ON in CI)" OFF)

# Warning flags for OUR targets only — never applied to FetchContent'd
# third-party code, which is consumed via SYSTEM includes.
add_library(nse_warnings INTERFACE)
if(MSVC)
  target_compile_options(nse_warnings INTERFACE /W4 $<$<BOOL:${NSE_WERROR}>:/WX>)
else()
  # -Wno-psabi silences GCC's purely-informational note about the C++17
  # std::pair<double,double> parameter-passing ABI change (fixed in GCC 10.1).
  # It only fires on AArch64 (e.g. the arm64 CI Docker container on Apple
  # Silicon), floods the build log, and describes an ABI break that cannot
  # occur here — every TU is built with one compiler. No effect on x86_64.
  target_compile_options(nse_warnings INTERFACE -Wall -Wextra -Wno-psabi $<$<BOOL:${NSE_WERROR}>:-Werror>)
endif()

add_subdirectory(engine)

# nse_cli (Phase 9 D14): engine-only, so it is built in EVERY configuration —
# including NSE_BUILD_APP=OFF, where it is the headless exercise of the exact
# run path the GUI drives.
add_subdirectory(cli)

if(NSE_BUILD_APP)
  # GUI dependencies are declared only inside this branch: with
  # NSE_BUILD_APP=OFF they are never even downloaded, which is the
  # structural guarantee that the engine has no GUI dependencies.
  include(cmake/glfw.cmake)
  include(cmake/imgui.cmake)
  include(cmake/implot.cmake)
  add_subdirectory(app)
endif()

if(NSE_BUILD_TESTS)
  enable_testing()
  include(cmake/catch2.cmake)
  add_subdirectory(tests)
endif()
