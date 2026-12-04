#!/usr/bin/env bash
#
# ci-mac.sh — run the CI jobs natively on macOS.
#
# The macOS leg cannot run in Docker: there are no macOS containers (Docker
# on a Mac runs a Linux VM, and Apple's licence forbids containerising
# macOS anyway), so this script runs the jobs directly on the host. That is
# also HIGHER fidelity than any container: it exercises Apple clang, libc++,
# and real GL — exactly the combination that has caught bugs the Linux jobs
# are structurally blind to (libc++-only link errors, newer-CMake test
# discovery).
#
# Jobs (default: all five — the four ci.yml runs on macOS, plus app-smoke,
# which ci.yml declares as a local-only macOS gap because a hosted Mac runner
# has no logged-in GUI session. `lint` is NOT here: ci.yml runs it on ubuntu
# alone, since its tools read committed text and give the same verdict on
# every OS. `pipeline` IS, for the opposite reason: the suite's answer depends
# on the host's libm, numpy's build and the text encoding, so the Mac is a
# platform under test there, not a second copy of a Linux verdict):
#     build-test       Release + -Werror, engine + app + tests  (the macOS CI leg)
#     engine-headless  NSE_BUILD_APP=OFF   (Dependency-Inversion enforcement),
#                      plus the cross-thread-count CSV comparison (~16 s)
#     app-smoke        scripted windowed GL pass in four arms - data present,
#                      data absent, the camera content fixture, and a real run
#                      drawn (needs a logged-in GUI session: it opens a real
#                      window briefly)
#     debug-build      Debug + -Werror (per-history energy-conservation audit)
#     pipeline         the offline data pipeline's own pytest suite, against the
#                      nuclear-data binaries (~13 s without the raw data; a few
#                      minutes more with it, when the rebuild cases run)
#
# pipeline needs Python 3.12 - the ONE version the package declares
# (tools/data_pipeline/pyproject.toml, Phase 10 P4-D1) - with the package's
# whole dependency set installed, openmc included: since Phase 10 P4a that
# installs with no compiler. Set PYTHON=<path> to choose it; the default is
# `python3`, and a relative path resolves against the repo root. The STOCK
# `python3` is the Command Line Tools' 3.9 and is REFUSED with the remedy -
# that is the intended first run, not a bug. The route past it is a conda env,
# from the repo root (pip builds openmc from a git tag, so `git` must be on
# PATH); while it is active the job runs its python ($CONDA_PREFIX/bin/python),
# whatever `python3` is first on PATH (with a venv active as well, whichever of
# the two was activated last):
#     conda create -n nse python=3.12 && conda activate nse
#     pip install -e "tools/data_pipeline[test]"
#     scripts/ci-mac.sh pipeline
# An existing env built for openmc 0.13.3 is refused until that install is
# re-run. It also needs `data/processed/*.bin` fetched from GitHub Releases
# (`python3 scripts/fetch_data.py`).
#
# Build dirs are nested under build-ci/ (build-ci/mac*), matching the
# gitignored build*/ pattern, so this never clobbers build/ or build-debug/
# and keeps the repo root uncluttered.
#
# Usage:
#     scripts/ci-mac.sh [options] [job ...]
#
# Jobs (default: all five):  build-test  engine-headless  app-smoke  debug-build
#                            pipeline
# ('smoke' / 'headless' / 'debug' / 'test' / 'pytest' are accepted as short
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

DIR_MAIN="build-ci/mac"          # build-test AND app-smoke share this (same config)
DIR_HEADLESS="build-ci/mac-headless"
DIR_DEBUG="build-ci/mac-debug"

CLEAN=0
# A space-separated string, not an array: Apple's stock /bin/bash is 3.2,
# where empty arrays and `set -u` interact badly. Job names contain no
# spaces, so plain word splitting is exact.
SELECTED=""

while [[ $# -gt 0 ]]; do
  case "$1" in
    -c|--clean)  CLEAN=1 ;;
    # The whole header block, FOUND rather than numbered - a line range drifts
    # the moment the header grows a line, which is what ci-linux-docker.sh's
    # did twice and what this one's did when engine-headless gained its second
    # line. Apple's stock awk is fine with this; it is the same expression
    # sanitise-linux.sh uses.
    -h|--help)
      awk 'NR == 1 { next } /^#/ { sub(/^# ?/, ""); print; next } { exit }' \
        "${BASH_SOURCE[0]}"
      exit 0 ;;
    # Job selectors (with friendly aliases, matching the other ci-* scripts).
    build-test|test)          SELECTED="$SELECTED build-test" ;;
    engine-headless|headless) SELECTED="$SELECTED engine-headless" ;;
    app-smoke|smoke)          SELECTED="$SELECTED app-smoke" ;;
    debug-build|debug)        SELECTED="$SELECTED debug-build" ;;
    pipeline|pytest)          SELECTED="$SELECTED pipeline" ;;
    *) echo "ci-mac.sh: unknown option/job '$1' (try --help)" >&2; exit 2 ;;
  esac
  shift
done

# Default: run every job, in CI order.
if [[ -z "$SELECTED" ]]; then
  SELECTED="build-test engine-headless app-smoke debug-build pipeline"
fi

# After --help so the usage is readable anywhere; the jobs are macOS-only.
if [[ "$(uname -s)" != "Darwin" ]]; then
  echo "ci-mac.sh: this script runs the NATIVE macOS jobs — run it on a Mac." >&2
  echo "           (Linux: scripts/ci-linux.sh natively, or scripts/ci-linux-docker.sh" >&2
  echo "            in a container; Windows: scripts\\ci-windows.bat)" >&2
  exit 2
fi

N="$(sysctl -n hw.ncpu)"

[[ "$CLEAN" -eq 1 ]] && { echo "==> cleaning ci build dirs"; rm -rf "$DIR_MAIN" "$DIR_HEADLESS" "$DIR_DEBUG"; }

run_cli_checks() {
  # nse_cli against the committed reference scenario (Phase 9 G1-D10):
  # validate, print-idempotence (byte for byte), and a short real run. Run from
  # BOTH jobs, matching ci.yml - build-test is the macOS CI leg, and macOS is
  # one of the two platforms the byte comparison is there for.
  echo "::: nse_cli (examples/cask.nse) :::"
  "$1/cli/nse_cli" validate examples/cask.nse
  "$1/cli/nse_cli" print examples/cask.nse | diff - examples/cask.nse
  "$1/cli/nse_cli" run examples/cask.nse --histories 20 --quiet > /dev/null
}

run_build_test() {
  echo "::: build-test (Release, -Werror, engine+app+tests — the macOS CI leg) :::"
  cmake -B "$DIR_MAIN" -DCMAKE_BUILD_TYPE=Release -DNSE_WERROR=ON
  cmake --build "$DIR_MAIN" --config Release --parallel "$N"
  ctest --test-dir "$DIR_MAIN" -C Release --output-on-failure --parallel "$N"
  run_cli_checks "$DIR_MAIN"
}

run_cross_thread_csv() {
  # V-P9a AT THE PROCESS LEVEL (Phase 9 G2-D13): the committed scenario run at
  # --threads 1 and --threads 4, everything else identical, must emit
  # byte-identical CSVs. The arms, the comparison set, the exclusions and the
  # "not empty, not all zeros" assertions live in the script - one definition
  # over the five files this step exists in, since `ci parity` compares job
  # NAMES and never a job's body. ~16 s (11.5 s + 4.1 s, 4-core x86-64).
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
  echo "::: app-smoke (scripted pass, native GL — a window opens briefly) :::"
  # Reuse the build-test tree if present; otherwise build it (same config).
  if [[ ! -x "$DIR_MAIN/app/nse_app" ]]; then
    cmake -B "$DIR_MAIN" -DCMAKE_BUILD_TYPE=Release -DNSE_WERROR=ON
    cmake --build "$DIR_MAIN" --config Release --parallel "$N"
  fi
  # THE SCRIPTED PASS (Phase 9 G5-D8), in BOTH DATA ARMS, and it reproduces
  # ci.yml's app-smoke step for step - which is what makes this the macOS
  # coverage of a job ci.yml declares as a local-only gap. `--autorun` starts a
  # real run through the same start() the Run button calls; the app prints a
  # frame-coverage line per panel at exit (calls AND bodies - ImGui skips a
  # docked window that is not the selected tab, so a count of calls alone would
  # come back green over panels that drew nothing). `--frames` stays the HARD
  # BOUND and --autorun never extends it: exit 0 whether the run finished or
  # not. THE COVERAGE IS ASSERTED BY THE BINARY (G5f-D1): a panel that never
  # drew in the docked layout is a stderr line and exit 1 from
  # app/src/main.cpp, so this body holds no grep and stays byte-for-byte
  # ci.yml's - which is what gives the by-hand platforms the assertion too.
  #
  # AND THE THREE ARMS ARE ALSO THE TWO LAYOUT ARMS (Phase 9 G6f-D8, O7). They
  # share a working directory and ImGui writes its `imgui.ini` there, so the
  # first meets a FRESH layout and the two after it meet the one it left - which
  # is what exercises the stored layout version rather than only the first-run
  # path. Which of them is the fresh one is a fact about the order they run in,
  # so it is DECLARED: the delete makes the first arm fresh by construction
  # instead of by whatever this tree happened to hold.
  rm -f imgui.ini
  "./$DIR_MAIN/app/nse_app" --frames 200 --scenario examples/cask.nse \
    --autorun 200
  # And the arm the non-fatal load contract is about (G1-D2): no data at all,
  # the window still opens, every panel still draws.
  "./$DIR_MAIN/app/nse_app" --frames 200 --scenario examples/cask.nse \
    --autorun 200 --data-dir no-such-data-dir
  "./$DIR_MAIN/app/nse_app" --frames 200 --camera-smoke \
    --data-dir no-such-data-dir
  # AND A FOURTH ARM, WHICH IS THE ONLY ONE THAT EVER DRAWS A RESULT (Phase 9
  # G6g-D1). The three above run 200 histories against a 200-frame budget, and
  # at the default chunk that is ONE publisher callback arriving after the
  # window has closed - so every frame of every one of them runs the no-data
  # path, which is what they were written to assert. This one opens a
  # tracks-enabled COPY of the cask at 8 histories and waits 400 frames for it,
  # and `--require-drawn` makes the BINARY exit 1 unless that run's tracks and
  # its dose slice both reached the renderer. The fixture, its four rules and
  # the arithmetic live in the script, once, for the reason the cross-thread CSV
  # comparison does: `ci parity` compares job NAMES and never a body, so four
  # hand-written copies of this could have drifted apart in green. It runs LAST,
  # so it meets the layout the three before it left.
  #
  # NO LAUNCHER HERE, and that is the whole of the platform difference: the
  # Linux callers put `xvfb-run -a` in front of the binary and export
  # LIBGL_ALWAYS_SOFTWARE=1 because they have no display and no hardware GL.
  # This Mac has both, so the parameter is simply absent.
  cmake -DNSE_APP="$DIR_MAIN/app/nse_app" \
        -DNSE_CLI="$DIR_MAIN/cli/nse_cli" \
        -DNSE_CASK=examples/cask.nse \
        -DWORKDIR="$DIR_MAIN/draws-result" \
        -P "${SCRIPT_DIR}/check_app_draws_result.cmake"
}

run_debug_build() {
  echo "::: debug-build (Debug, -Werror — energy-conservation assertion) :::"
  cmake -B "$DIR_DEBUG" -DCMAKE_BUILD_TYPE=Debug -DNSE_WERROR=ON
  cmake --build "$DIR_DEBUG" --parallel "$N"
  ctest --test-dir "$DIR_DEBUG" --output-on-failure --parallel "$N"
}

run_pipeline() {
  echo "::: pipeline (the offline data pipeline's own pytest suite) :::"
  # Phase 0 is a PROJECT GATE (CLAUDE.md), and since Phase 10 P3 its suite is
  # a job on this OS too. THE BODY IS ONE CALL: how many cases must pass and
  # which skips are legitimate are the SUITE's assertions (conftest.py), and
  # the interpreter range, the pins and the one line saying what ran are
  # tools/data_pipeline/tests/run_suite.py's - shared with ci.yml and every
  # other runner, because `ci parity` compares job NAMES and five copies of
  # those checks could drift apart in green. What is this script's own is
  # which interpreter, and saying so when it does not exist.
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
    echo "ci-mac.sh: pipeline needs a Python interpreter ('$py' not found)" >&2
    echo "           (set PYTHON=<path> to choose one; see --help)" >&2
    exit 1
  }
  "$py" tools/data_pipeline/tests/run_suite.py
}

# shellcheck disable=SC2086  # deliberate word splitting of the job list
for job in $SELECTED; do
  case "$job" in
    build-test)      run_build_test ;;
    engine-headless) run_engine_headless ;;
    app-smoke)       run_app_smoke ;;
    debug-build)     run_debug_build ;;
    pipeline)        run_pipeline ;;
  esac
done
echo "==> all selected jobs passed."
