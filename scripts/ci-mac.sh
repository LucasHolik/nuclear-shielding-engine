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
# Jobs (default: all four — the three ci.yml runs on macOS, plus app-smoke,
# which ci.yml declares as a local-only macOS gap because a hosted Mac runner
# has no logged-in GUI session. `lint` is NOT here: ci.yml runs it on ubuntu
# alone, since both formatters read committed text and give the same verdict
# on every OS):
#     build-test       Release + -Werror, engine + app + tests  (the macOS CI leg)
#     engine-headless  NSE_BUILD_APP=OFF   (Dependency-Inversion enforcement)
#     app-smoke        60-frame windowed GL smoke run (needs a logged-in GUI
#                      session — it opens a real window briefly)
#     debug-build      Debug + -Werror (per-history energy-conservation audit)
#
# Build dirs are nested under build-ci/ (build-ci/mac*), matching the
# gitignored build*/ pattern, so this never clobbers build/ or build-debug/
# and keeps the repo root uncluttered.
#
# Usage:
#     scripts/ci-mac.sh [options] [job ...]
#
# Jobs (default: all four):  build-test  engine-headless  app-smoke  debug-build
# ('smoke' / 'headless' / 'debug' / 'test' are accepted as short aliases.)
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
    -h|--help)   sed -n '2,35p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; exit 0 ;;
    # Job selectors (with friendly aliases, matching the other ci-* scripts).
    build-test|test)          SELECTED="$SELECTED build-test" ;;
    engine-headless|headless) SELECTED="$SELECTED engine-headless" ;;
    app-smoke|smoke)          SELECTED="$SELECTED app-smoke" ;;
    debug-build|debug)        SELECTED="$SELECTED debug-build" ;;
    *) echo "ci-mac.sh: unknown option/job '$1' (try --help)" >&2; exit 2 ;;
  esac
  shift
done

# Default: run every job, in CI order.
if [[ -z "$SELECTED" ]]; then
  SELECTED="build-test engine-headless app-smoke debug-build"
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

run_engine_headless() {
  echo "::: engine-headless (NSE_BUILD_APP=OFF — GUI deps never fetched) :::"
  cmake -B "$DIR_HEADLESS" -DNSE_BUILD_APP=OFF -DCMAKE_BUILD_TYPE=Release -DNSE_WERROR=ON
  cmake --build "$DIR_HEADLESS" --parallel "$N"
  ctest --test-dir "$DIR_HEADLESS" --output-on-failure --parallel "$N"
  run_cli_checks "$DIR_HEADLESS"
}

run_app_smoke() {
  echo "::: app-smoke (60 frames, native GL — a window opens briefly) :::"
  # Reuse the build-test tree if present; otherwise build it (same config).
  if [[ ! -x "$DIR_MAIN/app/nse_app" ]]; then
    cmake -B "$DIR_MAIN" -DCMAKE_BUILD_TYPE=Release -DNSE_WERROR=ON
    cmake --build "$DIR_MAIN" --config Release --parallel "$N"
  fi
  "./$DIR_MAIN/app/nse_app" --frames 60
}

run_debug_build() {
  echo "::: debug-build (Debug, -Werror — energy-conservation assertion) :::"
  cmake -B "$DIR_DEBUG" -DCMAKE_BUILD_TYPE=Debug -DNSE_WERROR=ON
  cmake --build "$DIR_DEBUG" --parallel "$N"
  ctest --test-dir "$DIR_DEBUG" --output-on-failure --parallel "$N"
}

# shellcheck disable=SC2086  # deliberate word splitting of the job list
for job in $SELECTED; do
  case "$job" in
    build-test)      run_build_test ;;
    engine-headless) run_engine_headless ;;
    app-smoke)       run_app_smoke ;;
    debug-build)     run_debug_build ;;
  esac
done
echo "==> all selected jobs passed."
