cmake_minimum_required(VERSION 3.24)

project(nse
  VERSION 0.1.0
  DESCRIPTION "Monte Carlo nuclear shielding engine"
  LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Write <build>/compile_commands.json for clangd (the committed `.clangd` names
# build/, the default tree of scripts/build.sh). Set HERE, once, rather than in
# each runner or script, so every tree on every host has it. It is an editor
# aid and nothing reads it in the build: the Makefile and Ninja generators
# honour it, the Visual Studio and Xcode generators ignore it, and no target's
# flags change.
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# OFF means "no GUI code is compiled", NOT "no app code is compiled" (G5-D1,
# and G5-O6 is the note about what that costs the name). What this switch
# decides is whether the window, the panels and the renderer are built and
# whether GLFW/ImGui/ImPlot are fetched at all. The app's GUI-free core is
# built whenever something links it — the GUI, or the tests — so with both
# switches OFF no app code is compiled at all; see the branch further down.
option(NSE_BUILD_APP "Build the GUI application (pulls in GLFW/ImGui/ImPlot; the app's GUI-free core in app/core/ is also built when the tests are)" ON)
option(NSE_BUILD_TESTS "Build the engine unit tests" ON)
option(NSE_WERROR "Treat warnings as errors (ON in CI)" OFF)
option(NSE_SANITIZE "Build with AddressSanitizer + UndefinedBehaviorSanitizer" OFF)
option(NSE_SANITIZE_THREAD "Build with ThreadSanitizer (a SEPARATE build from NSE_SANITIZE)" OFF)

# TSAN IS A SEPARATE BUILD, AND THIS IS THE HONEST VERSION OF SAYING SO.
# ThreadSanitizer and AddressSanitizer claim the same shadow memory and cannot
# be combined; a build asking for both would either fail obscurely at link or,
# worse, quietly drop one. Refused here, at the one place both options are
# defined, so the two halves of the sanitiser leg cannot disagree about it
# either.
#
# TESTED, because in this project a thing that is accepted-and-refused gets a
# case: `sanitiser options refuse to be combined` (tests/CMakeLists.txt)
# configures a throwaway directory with both and expects this message.
if(NSE_SANITIZE AND NSE_SANITIZE_THREAD)
  message(FATAL_ERROR
    "NSE_SANITIZE and NSE_SANITIZE_THREAD cannot both be ON: ThreadSanitizer "
    "and AddressSanitizer claim the same shadow memory, so they are two builds "
    "and two build directories, not two flags. Run the leg's jobs separately "
    "(scripts/sanitiser/sanitise-linux.sh asan-ubsan / tsan), which is what "
    "they already do.")
endif()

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

# ThreadSanitizer - the second job of the sanitiser leg (Phase 9 G2-D14),
# arriving with the code it is for: before G2b there was not a thread in the
# project for it to have an opinion about.
#
# The flags live HERE for the reason NSE_SANITIZE's do, which is the whole
# argument one block up: the leg is defined in two files, and if each spelled
# `-fsanitize=thread` out then they could agree on the job name while
# sanitising different things. Both say -DNSE_SANITIZE_THREAD=ON instead.
#
# GLOBAL for a reason ASan's block only half shares. ASan wants the runtime in
# every executable; TSan wants EVERY TRANSLATION UNIT INSTRUMENTED, including
# the ones it did not write - an uninstrumented library that takes a lock
# leaves TSan blind to that lock and reporting races it has already excluded.
# Catch2 is compiled into the test binary, so it is one of those.
if(NSE_SANITIZE_THREAD)
  if(MSVC)
    # MSVC has /fsanitize=address and nothing else - no TSan at all - so this
    # option could not mean here what it means everywhere else. Refused rather
    # than papered over, exactly as NSE_SANITIZE is.
    message(FATAL_ERROR
      "NSE_SANITIZE_THREAD=ON is not supported with MSVC: it has no "
      "ThreadSanitizer. The leg is Linux-only and says so (sanitisers.yml); "
      "from a Windows host run scripts\\sanitiser\\sanitise-linux-docker.bat, "
      "which runs it in the container.")
  endif()
  # -fno-omit-frame-pointer is for the stack traces, which ARE the report: a
  # TSan finding is two stacks and a lock set, and without frame pointers the
  # two stacks are the part that goes missing. There is no
  # -fno-sanitize-recover for TSan - a race is a report, not a trap - so
  # "a reported race is a RED run" is TSAN_OPTIONS' halt_on_error, stated at
  # the runners beside ASAN_OPTIONS and UBSAN_OPTIONS.
  add_compile_options(-fsanitize=thread -fno-omit-frame-pointer)
  add_link_options(-fsanitize=thread)
endif()

# HOW MANY FILES AT ONCE — on the one toolchain where the number the build
# was invoked with does not answer that.
#
# Nobody in this project passes -G, so Windows gets the Visual Studio
# generator, and there `cmake --build --parallel N` becomes MSBuild's `/m:N`,
# which runs N PROJECTS at once and says nothing about the files inside one.
# The tree is two big projects of ours — nse_engine (42 TUs) and nse_tests
# (59) — and one bigger one that is not (Catch2, 105); ours are serialised
# against each other by dependency. So without /MP the bulk of a Windows build
# compiles ONE FILE AT A TIME, however many cores the machine has and however
# large a number the runner script passed it. Every runner does pass one
# (`%NUMBER_OF_PROCESSORS%`, `nproc`), which is exactly what makes this hard to
# see: the command line looks right and the build is serial anyway.
#
# MSVC-only because it is an MSVC-only problem: Make and Ninja take -jN as
# per-file already, so Linux and macOS need nothing here.
#
# GLOBAL rather than on nse_warnings, for the reason the sanitiser block above
# gives at more length: nse_warnings deliberately stops at our own targets, and
# Catch2 is the single largest compile in the tree, so hanging this there would
# leave the biggest piece serial. /MP is a scheduling flag, not a warning, and
# carries none of the reason warnings stop where they do.
#
# BOUNDED AT 4, matching ci.yml's NSE_BUILD_JOBS and bounded for the same
# reason it is bounded there: a bare /MP takes a process per core, and an
# unbounded compile fan-out has already killed a hosted runner on memory once
# (ci.yml says so, at that job). Note the two numbers MULTIPLY — MSBuild runs
# /m:N projects and each runs cl /MP4 — so the ceiling is N*4 compilers, not 4.
# That is survivable on the 4-core runners this matrix uses, because the
# dependency graph lets only a couple of projects overlap; it is nevertheless
# the first number to revisit if a Windows leg ever dies the way the arm64
# Linux one did.
if(MSVC)
  add_compile_options(/MP4)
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

# MISSING OR UNFETCHED NUCLEAR DATA IS CAUGHT HERE BEFORE BUILDING.
#
# Processed binaries (data/processed/*.bin) are distributed via GitHub Releases
# rather than tracked in git, while their manifests (data/processed/*.json)
# remain in git. An older checkout may also still hold ~130-byte Git LFS
# pointer files in place of the objects. Without an early check, everything
# builds and the failure surfaces much later at runtime inside DataLibrary's
# file-open or SHA-256 verification.
#
# Caught HERE, at configure time, because this is the last moment the answer is
# still cheap: before a full build, and with a message naming the actual remedy.
# Checked by manifest presence and by the LFS pointer's magic string rather than
# by file size alone, so a genuinely truncated binary is not mistaken for an
# LFS pointer, and validation report JSONs are ignored.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/data/processed")
  set(_nse_missing_bins "")
  file(GLOB _nse_data_jsons "${CMAKE_CURRENT_SOURCE_DIR}/data/processed/*.json")
  foreach(_json_path IN LISTS _nse_data_jsons)
    if(IS_DIRECTORY "${_json_path}")
      continue()
    endif()
    file(READ "${_json_path}" _nse_json)
    string(JSON _nse_lib ERROR_VARIABLE _nse_lib_err GET "${_nse_json}" "library")
    string(JSON _nse_sha ERROR_VARIABLE _nse_sha_err GET "${_nse_json}" "payload_sha256")
    string(JSON _nse_lib_type ERROR_VARIABLE _nse_lib_type_err TYPE "${_nse_json}" "library")
    string(JSON _nse_sha_type ERROR_VARIABLE _nse_sha_type_err TYPE "${_nse_json}" "payload_sha256")
    if(NOT _nse_lib_err AND NOT _nse_sha_err
       AND NOT _nse_lib_type_err AND NOT _nse_sha_type_err
       AND _nse_lib_type STREQUAL "STRING" AND _nse_sha_type STREQUAL "STRING"
       AND NOT "${_nse_lib}" STREQUAL "")
      if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/data/processed/${_nse_lib}.bin")
        list(APPEND _nse_missing_bins "${_nse_lib}.bin")
      endif()
    endif()
  endforeach()

  set(_nse_lfs_pointers "")
  file(GLOB _nse_data_bins "${CMAKE_CURRENT_SOURCE_DIR}/data/processed/*.bin")
  foreach(_bin IN LISTS _nse_data_bins)
    if(IS_DIRECTORY "${_bin}")
      continue()
    endif()
    file(SIZE "${_bin}" _bin_size)
    if(_bin_size LESS 4096)
      file(READ "${_bin}" _bin_head LIMIT 42)
      if(_bin_head MATCHES "^version https://git-lfs")
        get_filename_component(_bin_name "${_bin}" NAME)
        list(APPEND _nse_lfs_pointers "${_bin_name}")
      endif()
    endif()
  endforeach()

  if(_nse_missing_bins)
    list(SORT _nse_missing_bins)
  endif()
  if(_nse_lfs_pointers)
    list(SORT _nse_lfs_pointers)
  endif()

  if(_nse_missing_bins OR _nse_lfs_pointers)
    set(_nse_data_problems "")
    if(_nse_missing_bins)
      string(REPLACE ";" ", " _nse_missing_str "${_nse_missing_bins}")
      string(APPEND _nse_data_problems "  Missing binaries: ${_nse_missing_str}\n")
    endif()
    if(_nse_lfs_pointers)
      string(REPLACE ";" ", " _nse_pointers_str "${_nse_lfs_pointers}")
      string(APPEND _nse_data_problems "  Leftover Git LFS pointer files: ${_nse_pointers_str}\n")
    endif()
    message(FATAL_ERROR
      "Nuclear data missing or invalid.\n"
      "${_nse_data_problems}"
      "Processed nuclear-data binaries are distributed via GitHub Releases rather\n"
      "than stored directly in git.\n"
      "  Fetch and verify:  python3 scripts/fetch_data.py\n"
      "  (Windows:          python scripts\\fetch_data.py;\n"
      "   add --force if replacing leftover Git LFS pointer files.)\n"
      "  Offline rebuild:   python -m data_pipeline all (see tools/data_pipeline/README.md)\n"
      "In GitHub Actions, ensure the job fetches data/processed/*.bin via\n"
      "scripts/fetch_data.py (see .github/workflows/ci.yml).")
  endif()
endif()

add_subdirectory(engine)

# nse_cli (Phase 9 D14): engine-only, so it is built in EVERY configuration —
# including NSE_BUILD_APP=OFF, where it is the headless exercise of the exact
# run path the GUI drives.
add_subdirectory(cli)

# nse_app_core (Phase 9 G5-D1): the app's LOGIC, with no GUI in it. OUTSIDE the
# GUI branch below, because the thing that needs it there is the SANITISER LEG:
# both of its jobs configure NSE_BUILD_APP=OFF, deliberately, and the app's
# snapshot publisher is the only new threaded object in stage G5 — so a core
# hidden behind that switch would be the one piece of threaded code in the
# project TSan could never see. It also keeps tests/app/ inside the test floors
# in every configuration that has tests at all.
#
# BUILT WHEN SOMETHING LINKS IT, WHICH IS THE GUI OR THE TESTS, and not
# otherwise. `nse_cli` does not link it — its link line is the engine and
# nse_cli_io, and nothing else — so a CLI-only build
# (-DNSE_BUILD_APP=OFF -DNSE_BUILD_TESTS=OFF) compiles no app code at all,
# rather than compiling four translation units nothing in that build consumes.
# The condition is therefore the two consumers, spelled out: adding a third
# means naming it here.
#
# app/core/CMakeLists.txt says the rest, and CHECKS the GUI-free claim rather
# than stating it.
if(NSE_BUILD_APP OR NSE_BUILD_TESTS)
  add_subdirectory(app/core)
endif()

if(NSE_BUILD_APP)
  # GUI dependencies are declared only inside this branch: with
  # NSE_BUILD_APP=OFF they are never even downloaded, which is the
  # structural guarantee that the engine has no GUI dependencies — and, since
  # G5-D1, what makes app/core's GUI-freedom structural too: a library compiled
  # outside this branch cannot include a header that was never fetched.
  include(cmake/glfw.cmake)
  include(cmake/imgui.cmake)
  include(cmake/implot.cmake)
  include(cmake/nfd.cmake)
  add_subdirectory(app)
endif()

if(NSE_BUILD_TESTS)
  enable_testing()
  include(cmake/catch2.cmake)
  add_subdirectory(tests)
endif()
