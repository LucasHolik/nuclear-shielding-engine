#!/usr/bin/env bash
#
# ci-linux.sh — run the Linux CI jobs natively (no Docker) on a Linux host.
#
# The native sibling of ci-linux-docker.sh: the same six Linux CI jobs (on
# THIS box's architecture), run directly on the host toolchain rather than in an
# Ubuntu image. Use this when you are already on Linux and want a fast gate —
# no image build, no container, no bind-mount. Reach for ci-linux-docker.sh
# instead when you want the exact pinned ubuntu:24.04 environment CI uses, or
# when you are not on Linux at all.
#
# Jobs (default: all six — the ubuntu CI leg, run natively):
#     build-test       Release + -Werror, engine + app + tests
#     engine-headless  NSE_BUILD_APP=OFF   (Dependency-Inversion enforcement),
#                      plus the cross-thread-count CSV comparison (~16 s)
#     app-smoke        scripted headless-X GL pass (xvfb + software GL), four
#                      arms: data present, data absent, the camera content
#                      fixture, and a real run drawn (~8 s)
#     debug-build      Debug + -Werror (per-history energy-conservation audit)
#     lint             formatting (C++ AND Python) + the Python lint rules
#     pipeline         the offline data pipeline's own pytest suite, against the
#                      nuclear-data binaries, in the package's whole declared
#                      environment, openmc included (~13 s)
#
# Build dirs are nested under build-ci/ (build-ci/linux*), matching the
# gitignored build*/ pattern, so this never clobbers build/ or build-debug/
# and keeps the repo root uncluttered.
#
# Prerequisites (native, not fetched by the build):
#   - a C++20 toolchain + CMake (build-essential or clang; cmake; ninja optional)
#   - the GLFW and native-dialog build deps for the app (xorg-dev
#     libwayland-dev libxkbcommon-dev wayland-protocols libdbus-1-dev
#     pkg-config) — needed only for build-test / app-smoke, not headless
#   - for app-smoke: xvfb + a software GL driver (libgl1-mesa-dri)
#   - for lint: the PINNED formatters, which are not system packages - the
#     versions are the style (see .clang-format and tools/data_pipeline/
#     pyproject.toml), and the pip wheels are the same binary on every OS:
#         pip install clang-format==22.1.8 ruff==0.16.1
#     Set CLANG_FORMAT=<path> / RUFF=<path> if they are not on PATH.
#   - for lint's thread-safety check: libclang's Python bindings AND a clang
#     installation. The wheel ships the library but not the builtin headers
#     (stddef.h and friends), which is what the clang binary is asked for:
#         pip install libclang==18.1.1 && sudo apt-get install -y clang
#     Set CLANG=<path> to point at a clang, or NSE_CLANG_RESOURCE_DIR=<dir> to
#     name its resource directory outright.
#   - for pipeline: Python 3.12, the ONE version the package declares
#     (tools/data_pipeline/pyproject.toml, Phase 10 P4-D1), with the package's
#     whole dependency set installed - openmc included, since Phase 10 P4a,
#     because from openmc 0.15.1 it installs with no compiler. A conda env,
#     from the repo root (pip builds openmc from a git tag, so `git` must be on
#     PATH):
#         conda create -n nse python=3.12 && conda activate nse
#         pip install -e "tools/data_pipeline[test]"
#         scripts/ci-linux.sh pipeline
#     While the env is active the job runs its python; otherwise set
#     PYTHON=<path> (a relative path resolves against the repo root). The job
#     REFUSES another Python, or a numpy,
#     openmc or endf other than the pin, rather than running under it, on
#     format.sh's precedent: a suite that passes on 3.13 or numpy 2 is not
#     evidence about the environment this package declares. The checks are
#     tools/data_pipeline/tests/run_suite.py's, shared by every runner. It also
#     needs `data/processed/*.bin` fetched from GitHub Releases
#     (`python3 scripts/fetch_data.py`).
#   On Debian/Ubuntu:
#     sudo apt-get install -y build-essential cmake xorg-dev libwayland-dev \
#       libxkbcommon-dev wayland-protocols libdbus-1-dev pkg-config xvfb \
#       libgl1-mesa-dri clang
#
# Usage:
#     scripts/ci-linux.sh [options] [job ...]
#
# Jobs (default: all six):  build-test  engine-headless  app-smoke
#                           debug-build  lint  pipeline
# ('smoke' / 'headless' / 'debug' / 'test' / 'fmt' / 'pytest' are short
# aliases.)
#
# Options:
#     -c, --clean       Delete the ci build dirs first (fresh configure
#                       + re-fetch of the pinned deps). Slower but hermetic.
#     -h, --help        Show this help.
#
# Exit status is the first failing job's status (fail-fast), matching a red CI.

set -euo pipefail

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" >/dev/null 2>&1 && pwd)"
REPO_ROOT="$(cd -- "${SCRIPT_DIR}/.." >/dev/null 2>&1 && pwd)"
cd "${REPO_ROOT}"

DIR_MAIN="build-ci/linux"          # build-test AND app-smoke share this (same config)
DIR_HEADLESS="build-ci/linux-headless"
DIR_DEBUG="build-ci/linux-debug"

CLEAN=0
SELECTED=()

while [[ $# -gt 0 ]]; do
  case "$1" in
    -c|--clean)  CLEAN=1 ;;
    # The whole header block, FOUND rather than numbered. It was `sed -n
    # '2,41p'`, and a line range drifts the moment the header grows a line -
    # which is what ci-linux-docker.sh's did twice before it was given this
    # form, and what this one's did the first time a job description was added
    # to it. Same expression as sanitise-linux.sh's, deliberately.
    -h|--help)
      awk 'NR == 1 { next } /^#/ { sub(/^# ?/, ""); print; next } { exit }' \
        "${BASH_SOURCE[0]}"
      exit 0 ;;
    # Job selectors (with friendly aliases, matching the other ci-* scripts).
    build-test|test)          SELECTED+=(build-test) ;;
    engine-headless|headless) SELECTED+=(engine-headless) ;;
    app-smoke|smoke)          SELECTED+=(app-smoke) ;;
    debug-build|debug)        SELECTED+=(debug-build) ;;
    lint|fmt|format)          SELECTED+=(lint) ;;
    pipeline|pytest)          SELECTED+=(pipeline) ;;
    *) echo "ci-linux.sh: unknown option/job '$1' (try --help)" >&2; exit 2 ;;
  esac
  shift
done

# Default: run every job, in CI order.
if [[ ${#SELECTED[@]} -eq 0 ]]; then
  SELECTED=(build-test engine-headless app-smoke debug-build lint pipeline)
fi

# After --help so the usage is readable anywhere; the jobs are Linux-native.
if [[ "$(uname -s)" != "Linux" ]]; then
  echo "ci-linux.sh: this script runs the NATIVE Linux jobs — run it on Linux." >&2
  echo "           (macOS: scripts/ci-mac.sh; Windows: scripts\\ci-windows.bat;" >&2
  echo "            any host, in a container: scripts/ci-linux-docker.sh)" >&2
  exit 2
fi

N="$(nproc)"

[[ "$CLEAN" -eq 1 ]] && { echo "==> cleaning ci build dirs"; rm -rf "$DIR_MAIN" "$DIR_HEADLESS" "$DIR_DEBUG"; }

run_cli_checks() {
  # nse_cli against the committed reference scenario (Phase 9 G1-D10). This is
  # the answer to "how do you test a GUI phase": the exact run path the GUI
  # drives is exercised headlessly here.
  #   validate  the scenario is semantically clean against the committed data
  #   print     canonical form is a FIXED POINT, compared byte for byte, so any
  #             accidental locale or newline dependence fails here first
  #   run       a short real run, end to end, exit code checked
  # Run from BOTH build-test and engine-headless, because ci.yml runs them in
  # both too - build-test is the only job that exists on macOS and Windows,
  # and those are the platforms the byte comparison is there for.
  echo "::: nse_cli (examples/cask.nse) :::"
  "$1/cli/nse_cli" validate examples/cask.nse
  "$1/cli/nse_cli" print examples/cask.nse | diff - examples/cask.nse
  "$1/cli/nse_cli" run examples/cask.nse --histories 20 --quiet > /dev/null
}

run_build_test() {
  echo "::: build-test (Release, -Werror, engine+app+tests — the ubuntu CI leg) :::"
  cmake -B "$DIR_MAIN" -DCMAKE_BUILD_TYPE=Release -DNSE_WERROR=ON
  cmake --build "$DIR_MAIN" --config Release --parallel "$N"
  ctest --test-dir "$DIR_MAIN" -C Release --output-on-failure --parallel "$N"
  run_cli_checks "$DIR_MAIN"
}

run_cross_thread_csv() {
  # V-P9a AT THE PROCESS LEVEL (Phase 9 G2-D13): the committed scenario run at
  # --threads 1 and --threads 4, with everything else identical, must emit
  # byte-identical CSVs. The suite pins the moments across thread counts inside
  # the test binary; this asks the same question of the shipped tool.
  #
  # The arms, the comparison set, the exclusions and the "these files are not
  # empty and not all zeros" assertions are in the script, once, because this
  # step exists in five files and `ci parity` compares job NAMES rather than
  # job bodies - so five hand-written copies could have drifted apart in green.
  # ~16 s here (11.5 s + 4.1 s, 4-core x86-64).
  echo "::: cross-thread-count CSV comparison (--threads 1 vs 4) :::"
  cmake -DNSE_CLI="$1/cli/nse_cli" \
        -DNSE_CASK=examples/cask.nse \
        -DWORKDIR="$1/cross-thread-csv" \
        -P "${SCRIPT_DIR}/check_cross_thread_csv.cmake"
}

run_engine_headless() {
  echo "::: engine-headless (NSE_BUILD_APP=OFF — GUI deps never fetched) :::"
  cmake -B "$DIR_HEADLESS" -DNSE_BUILD_APP=OFF -DCMAKE_BUILD_TYPE=Release -DNSE_WERROR=ON
  cmake --build "$DIR_HEADLESS" --parallel "$N"
  ctest --test-dir "$DIR_HEADLESS" --output-on-failure --parallel "$N"
  run_cli_checks "$DIR_HEADLESS"
  run_cross_thread_csv "$DIR_HEADLESS"
}

run_app_smoke() {
  echo "::: app-smoke (scripted pass, headless X, software GL) :::"
  # The smoke run is headless by design (matches the CI job): xvfb provides a
  # display and llvmpipe provides GL 3.3 core, so it works over SSH / in a TTY.
  command -v xvfb-run >/dev/null 2>&1 || {
    echo "ci-linux.sh: app-smoke needs xvfb + software GL" >&2
    echo "           (sudo apt-get install -y xvfb libgl1-mesa-dri)" >&2
    exit 1
  }
  # Reuse the build-test tree if present; otherwise build it (same config).
  if [[ ! -x "$DIR_MAIN/app/nse_app" ]]; then
    cmake -B "$DIR_MAIN" -DCMAKE_BUILD_TYPE=Release -DNSE_WERROR=ON
    cmake --build "$DIR_MAIN" --config Release --parallel "$N"
  fi
  # Give libwayland a valid runtime dir so its probe stays quiet; GLFW still
  # uses X11 via the DISPLAY xvfb-run sets (no compositor -> no Wayland).
  export XDG_RUNTIME_DIR="${XDG_RUNTIME_DIR:-/tmp/xdg-runtime-nse}"
  mkdir -p "$XDG_RUNTIME_DIR" && chmod 700 "$XDG_RUNTIME_DIR"
  # THE SCRIPTED PASS (Phase 9 G5-D8), in BOTH DATA ARMS, and it reproduces
  # ci.yml's app-smoke step for step. `--autorun` starts a real run through the
  # same start() the Run button calls; the app prints a frame-coverage line per
  # panel at exit (calls AND bodies - ImGui skips a docked window that is not
  # the selected tab, so a count of calls alone would come back green over
  # panels that drew nothing). `--frames` stays the HARD BOUND and --autorun
  # never extends it: exit 0 whether the run finished or not. THE COVERAGE IS
  # ASSERTED BY THE BINARY (G5f-D1): a panel that never drew in the docked
  # layout is a stderr line and exit 1 from app/src/main.cpp, so this body
  # holds no grep and stays byte-for-byte ci.yml's.
  #
  # AND THE THREE ARMS ARE ALSO THE TWO LAYOUT ARMS (Phase 9 G6f-D8, O7). They
  # share a working directory and ImGui writes its `imgui.ini` there, so the
  # first meets a FRESH layout and the two after it meet the one it left - which
  # is what exercises the stored layout version rather than only the first-run
  # path. Which of them is the fresh one is a fact about the order they run in,
  # so it is DECLARED: the delete makes the first arm fresh by construction
  # instead of by whatever this tree happened to hold.
  rm -f imgui.ini
  LIBGL_ALWAYS_SOFTWARE=1 xvfb-run -a "./$DIR_MAIN/app/nse_app" \
    --frames 200 --scenario examples/cask.nse --autorun 200
  # And the arm the non-fatal load contract is about (G1-D2): no data at all,
  # the window still opens, every panel still draws.
  LIBGL_ALWAYS_SOFTWARE=1 xvfb-run -a "./$DIR_MAIN/app/nse_app" \
    --frames 200 --scenario examples/cask.nse --autorun 200 \
    --data-dir no-such-data-dir
  LIBGL_ALWAYS_SOFTWARE=1 xvfb-run -a "./$DIR_MAIN/app/nse_app" \
    --frames 200 --camera-smoke --data-dir no-such-data-dir
  # AND A FOURTH ARM, WHICH IS THE ONLY ONE THAT EVER DRAWS A RESULT (Phase 9
  # G6g-D1). The three above run 200 histories against a 200-frame budget, and
  # at the default chunk that is ONE publisher callback arriving after the
  # window has closed - so every frame of every one of them runs the no-data
  # path, which is what they were written to assert. This one opens a
  # tracks-enabled COPY of the cask at 8 histories and waits 400 frames for it,
  # and `--require-drawn` makes the BINARY exit 1 unless that run's tracks and
  # its dose slice both reached the renderer. The fixture, its four rules and
  # the arithmetic live in the script, once, for the reason the cross-thread
  # CSV comparison does: `ci parity` compares job NAMES and never a body, so
  # four hand-written copies of this could have drifted apart in green. It runs
  # LAST, so it meets the layout the three before it left.
  LIBGL_ALWAYS_SOFTWARE=1 cmake -DNSE_APP="$DIR_MAIN/app/nse_app" \
        -DNSE_CLI="$DIR_MAIN/cli/nse_cli" \
        -DNSE_CASK=examples/cask.nse \
        -DWORKDIR="$DIR_MAIN/draws-result" \
        "-DLAUNCHER=xvfb-run;-a" \
        -P "${SCRIPT_DIR}/check_app_draws_result.cmake"
}

run_debug_build() {
  echo "::: debug-build (Debug, -Werror — energy-conservation assertion) :::"
  cmake -B "$DIR_DEBUG" -DCMAKE_BUILD_TYPE=Debug -DNSE_WERROR=ON
  cmake --build "$DIR_DEBUG" --parallel "$N"
  ctest --test-dir "$DIR_DEBUG" --output-on-failure --parallel "$N"
}

run_lint() {
  echo "::: lint (formatting, the Python lint rules, and thread safety) :::"
  # Two different questions, and the job asks both:
  #   FORMAT  every C++ and Python file is a fixed point under the PINNED
  #           formatters. The version is part of the style (.clang-format and
  #           tools/data_pipeline/pyproject.toml both say why), and format.sh
  #           REFUSES a wrong one, so a green run here means the pinned pair
  #           ran - not merely that something ran.
  #   LINT    the rule set tools/data_pipeline/pyproject.toml NAMES, rather
  #           than whatever ruff's defaults are in the installed version. The
  #           data pipeline is Phase 0's project gate; since Phase 10 P2 this
  #           is no longer the only automated check it has - the `pipeline` job
  #           below runs its pytest suite. scripts/lint is linted under the SAME
  #           rule set, which it gets from scripts/lint/.ruff.toml extending
  #           that pyproject - ruff searches upward, and nothing above this
  #           directory configures it.
  #   THREADS the engine still declares no shared mutable state (plan.txt D16 /
  #           plan_finished.txt G2-D1(b)). This one is not a formatter and not
  #           a text scan: it
  #           puts the question to clang's AST, so it needs libclang and a
  #           clang installation. It lives here rather than in ctest because
  #           that dependency has no business in the build - and because the
  #           text scan it replaced spent five review passes learning C++
  #           declaration syntax and never finished.
  "${SCRIPT_DIR}/format.sh" --check
  RUFF_BIN="${RUFF:-ruff}"
  echo "==> ${RUFF_BIN} check tools/data_pipeline scripts/lint scripts/fetch_data.py"
  "${RUFF_BIN}" check tools/data_pipeline scripts/lint scripts/fetch_data.py
  # ONE CALL, and the three drivers it runs - cheapest first, stopping at the
  # first failure - are that file's business rather than this one's. Written out
  # here, they were written out in ci.yml and ci-linux-docker.sh too, and `ci
  # parity` compares job NAMES, so all three could have drifted apart in green.
  "${SCRIPT_DIR}/lint/check_thread_safety_all.py"
}

run_pipeline() {
  echo "::: pipeline (the offline data pipeline's own pytest suite) :::"
  # Phase 0 is a PROJECT GATE (CLAUDE.md) - tools/data_pipeline is the ONE place
  # raw ENDF-6/ACE/HDF5 is ever read - and before Phase 10 P2 it was verified by
  # whoever remembered to type `pytest`. This is future_work.txt FW-1 Part B.
  #
  # THE JOB BODY IS ONE COMMAND AND ASSERTS NOTHING ITSELF. How many cases must
  # pass, and which skip reasons are legitimate, are asserted by the SUITE
  # (tools/data_pipeline/tests/conftest.py), so they fire on an ordinary
  # `pytest` too and the five copies of this command have no rule in them to
  # drift apart.
  #
  # THE ENVIRONMENT CHECKS ARE ONE FILE TOO, since Phase 10 P3-D5:
  # tools/data_pipeline/tests/run_suite.py refuses an interpreter outside the
  # range pyproject.toml declares, a numpy, openmc or endf other than its pin
  # and a missing pytest, says what it is about to test in one line, and runs
  # the suite with the tree on PYTHONPATH. Written out here they were written
  # out in five places in two shell languages, and `ci parity` compares job
  # NAMES, so they could have drifted apart in green. What stays here is only
  # this script's business: which interpreter, and saying so when it does not
  # exist.
  # An ACTIVE conda env's own python, when PYTHON is unset - not whatever
  # `python3` comes first on PATH, which a shell start-up file that re-adds
  # Homebrew (or any other Python) after conda can make a different one.
  # Measured on a Mac: `(nse)` active, and `python3` was Homebrew's 3.14.
  # An ACTIVATED venv's python likewise. WITH BOTH ACTIVE, the one activated
  # LAST wins - whichever env's bin/ comes first on PATH, since activating
  # either prepends it. Neither order is safe as a fixed rule: conda activates
  # `base` in every shell by default, so a venv on top of base is the user's
  # choice, and an editor that auto-activates a repo .venv in every terminal
  # (VS Code does) puts a `conda activate nse` on top of a venv the user never
  # chose. With neither env's bin/ on PATH, the venv's.
  local default_py=python3
  if [ -n "${VIRTUAL_ENV:-}" ] && [ -n "${CONDA_PREFIX:-}" ]; then
    default_py="$VIRTUAL_ENV/bin/python"
    local dir dirs
    IFS=: read -r -a dirs <<<"$PATH"
    for dir in ${dirs[@]+"${dirs[@]}"}; do
      if [ "$dir" = "$VIRTUAL_ENV/bin" ]; then
        break
      elif [ "$dir" = "$CONDA_PREFIX/bin" ]; then
        default_py="$CONDA_PREFIX/bin/python"
        break
      fi
    done
  elif [ -n "${VIRTUAL_ENV:-}" ]; then
    default_py="$VIRTUAL_ENV/bin/python"
  elif [ -n "${CONDA_PREFIX:-}" ]; then
    default_py="$CONDA_PREFIX/bin/python"
  fi
  local py="${PYTHON:-$default_py}"
  command -v "$py" >/dev/null 2>&1 || {
    echo "ci-linux.sh: pipeline needs a Python interpreter ('$py' not found)" >&2
    echo "           (set PYTHON=<path> to choose one)" >&2
    exit 1
  }
  "$py" tools/data_pipeline/tests/run_suite.py
}

for job in "${SELECTED[@]}"; do
  case "$job" in
    build-test)      run_build_test ;;
    engine-headless) run_engine_headless ;;
    app-smoke)       run_app_smoke ;;
    debug-build)     run_debug_build ;;
    lint)            run_lint ;;
    pipeline)        run_pipeline ;;
  esac
done
echo "==> all selected jobs passed."
