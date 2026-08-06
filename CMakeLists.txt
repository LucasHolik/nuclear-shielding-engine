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
option(NSE_SANITIZE "Build with AddressSanitizer + UndefinedBehaviorSanitizer" OFF)

# The sanitiser flag set lives HERE and nowhere else. It is the same argument
# the CI-parity rule makes about jobs, one level down: the sanitiser leg is
# defined in two places (.github/workflows/sanitisers.yml and
# scripts/sanitiser/sanitise-linux.sh), and if each spelled the flags out then
# a leg could be "the same job" in both while sanitising different things.
# Both say -DNSE_SANITIZE=ON instead, so there is one answer to what that means.
#
# GLOBAL, not on nse_warnings, and deliberately: ASan's runtime has to be
# linked into every executable, and instrumenting the FetchContent'd code too
# is what makes container-overflow reporting work across a Catch2 or GLFW
# boundary. add_compile_options/add_link_options at this point in the file
# reach every add_subdirectory below, including the ones FetchContent makes.
if(NSE_SANITIZE)
  if(MSVC)
    # Not a gap to paper over: MSVC ships /fsanitize=address but has no UBSan
    # at all, so an "MSVC sanitiser build" would be a different check wearing
    # the same name. The leg is Linux-only and says so (sanitisers.yml).
    message(FATAL_ERROR
      "NSE_SANITIZE=ON is not supported with MSVC: it has AddressSanitizer but "
      "no UndefinedBehaviorSanitizer, so this option cannot mean here what it "
      "means everywhere else. Run the sanitiser leg on Linux "
      "(scripts/sanitiser/sanitise-linux.sh).")
  endif()
  # GCC's ASan RUNTIME ON AARCH64 IS PATHOLOGICAL ON ALLOCATION-HEAVY CODE,
  # which a Monte Carlo transport suite entirely is. Warned about rather than
  # refused, because it is a performance cliff and not a wrong answer - and
  # because on x86-64 gcc is perfectly good (4.1x), so this is one runtime on
  # one architecture, not a verdict on gcc. Measured on an Apple-Silicon Mac
  # running the leg in the local-CI container, one allocation-churn benchmark,
  # same machine and flags throughout:
  #
  #     no sanitiser        0.21 s
  #     gcc  ASan+UBSan    39.98 s     189x
  #     clang ASan+UBSan    0.65 s       3.0x
  #
  # Both were run on the same M5: under gcc the leg was still 150 tests short
  # after FOUR HOURS, where clang finishes it in about 17 minutes. It is
  # not the ASan tunables (malloc_context_size and detect_leaks change nothing),
  # not the bind mount, not memory, and not emulation - all measured and
  # cleared. scripts/sanitiser/ therefore builds this leg with clang on every
  # host; docs/edge_cases.txt has the full account.
  if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU"
     AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)")
    message(WARNING
      "NSE_SANITIZE=ON with GCC on ${CMAKE_SYSTEM_PROCESSOR}: gcc's "
      "AddressSanitizer runtime is ~189x on allocation-heavy code here "
      "(clang is ~3x), which turns a ~17 minute sanitiser suite into one that "
      "was still 150 tests short after four hours. Configure with "
      "-DCMAKE_CXX_COMPILER=clang++, or use "
      "scripts/sanitiser/sanitise-linux.sh, which does. See "
      "docs/edge_cases.txt for the measurement.")
  endif()
  # -fno-sanitize-recover=undefined is what makes UB FAIL rather than log: by
  # default UBSan prints and carries on, so a red run needs no reading.
  # -fno-omit-frame-pointer is for the stack traces, which are the whole
  # report; Debug already supplies -g.
  add_compile_options(
    -fsanitize=address,undefined
    -fno-sanitize-recover=undefined
    -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address,undefined)
endif()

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
