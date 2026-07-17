#!/usr/bin/env bash
#
# ci-local.sh — run the GitHub Actions Linux CI jobs locally, in Docker.
#
# Named for the *mechanism*, not the OS: this is the one script in the trio
# (ci-local.sh / ci-mac.sh / ci-windows.bat) that runs in a container instead
# of natively, so it's the only one that works on any host machine — Mac,
# Windows, or Linux — Docker abstracts the host away. It happens to reproduce
# the Linux CI jobs specifically (Ubuntu image), but the point of the name is
# "runs locally regardless of what you're sitting on," not "runs Linux jobs."
#
# The CI workflow (.github/workflows/ci.yml) has four Linux jobs:
#     build-test       Release + -Werror, engine + app + tests   (ubuntu leg)
#     engine-headless  NSE_BUILD_APP=OFF   (Dependency-Inversion enforcement)
#     app-smoke        60-frame headless-X GL smoke run (xvfb + software GL)
#     debug-build      Debug + -Werror (per-history energy-conservation audit)
# This script reproduces all four inside one Ubuntu container, so you can gate
# every push locally instead of burning GitHub minutes.
#
# What it does NOT cover (see docker/README.md "Caveats"):
#   - the macOS jobs   -> run natively on a Mac:         scripts/ci-mac.sh
#   - the Windows jobs -> run natively on a Windows box: scripts\ci-windows.bat
#     (Neither can run in Docker from here: macOS containers don't exist, and
#     Windows containers need a Windows host. With no Windows machine handy,
#     the GitHub workflow_dispatch job remains the Windows backstop.)
#
# Usage:
#     scripts/ci-local.sh [options] [job ...]
#
# Jobs (default: all four):  build-test  engine-headless  app-smoke  debug-build
# ('smoke' / 'headless' / 'debug' / 'test' are accepted as short aliases.)
#
# Options:
#     --rebuild-image   Force a rebuild of the local-CI Docker image.
#     --amd64           Run the container as linux/amd64 (matches the x86_64 CI
#                       runner via emulation) instead of the host's native arch.
#     -c, --clean       Delete the container build dirs first (fresh configure
#                       + re-fetch of the pinned deps). Slower but hermetic.
#     -h, --help        Show this help.
#
# Exit status is the first failing job's status (fail-fast), matching a red CI.

set -euo pipefail

IMAGE="nse-ci-local"

# The container build dirs are deliberately NOT the host's build/ tree: Linux
# object files must never clobber your native macOS build. They match build*/ so
# .gitignore already ignores them.
DIR_MAIN="build-ci"          # build-test AND app-smoke share this (same config)
DIR_HEADLESS="build-ci-headless"
DIR_DEBUG="build-ci-debug"

# ---------------------------------------------------------------------------
# Container-side: actually run the jobs. Re-entered via the self-exec below.
# ---------------------------------------------------------------------------
if [[ "${NSE_IN_CI_CONTAINER:-0}" == "1" ]]; then
  # JOBS and CLEAN arrive as env vars set by the host side below.
  CLEAN="${CLEAN:-0}"
  N="$(nproc)"

  [[ "$CLEAN" == "1" ]] && { echo "==> cleaning build dirs"; rm -rf "$DIR_MAIN" "$DIR_HEADLESS" "$DIR_DEBUG"; }

  run_build_test() {
    echo "::: build-test (Release, -Werror, engine+app+tests) :::"
    cmake -B "$DIR_MAIN" -DCMAKE_BUILD_TYPE=Release -DNSE_WERROR=ON
    cmake --build "$DIR_MAIN" --config Release --parallel "$N"
    ctest --test-dir "$DIR_MAIN" -C Release --output-on-failure --parallel "$N"
  }

  run_engine_headless() {
    echo "::: engine-headless (NSE_BUILD_APP=OFF — GUI deps never fetched) :::"
    cmake -B "$DIR_HEADLESS" -DNSE_BUILD_APP=OFF -DCMAKE_BUILD_TYPE=Release -DNSE_WERROR=ON
    cmake --build "$DIR_HEADLESS" --parallel "$N"
    ctest --test-dir "$DIR_HEADLESS" --output-on-failure --parallel "$N"
  }

  run_app_smoke() {
    echo "::: app-smoke (60 frames, headless X, software GL) :::"
    # Reuse the build-test tree if present; otherwise build it (same config).
    if [[ ! -x "$DIR_MAIN/app/nse_app" ]]; then
      cmake -B "$DIR_MAIN" -DCMAKE_BUILD_TYPE=Release -DNSE_WERROR=ON
      cmake --build "$DIR_MAIN" --config Release --parallel "$N"
    fi
    # Give libwayland a valid runtime dir so its probe stays quiet; GLFW still
    # uses X11 via the DISPLAY xvfb-run sets (no compositor -> no Wayland).
    export XDG_RUNTIME_DIR="${XDG_RUNTIME_DIR:-/tmp/xdg-runtime-nse}"
    mkdir -p "$XDG_RUNTIME_DIR" && chmod 700 "$XDG_RUNTIME_DIR"
    LIBGL_ALWAYS_SOFTWARE=1 xvfb-run -a "./$DIR_MAIN/app/nse_app" --frames 60
  }

  run_debug_build() {
    echo "::: debug-build (Debug, -Werror — energy-conservation assertion) :::"
    cmake -B "$DIR_DEBUG" -DCMAKE_BUILD_TYPE=Debug -DNSE_WERROR=ON
    cmake --build "$DIR_DEBUG" --parallel "$N"
    ctest --test-dir "$DIR_DEBUG" --output-on-failure --parallel "$N"
  }

  for job in $JOBS; do
    case "$job" in
      build-test)      run_build_test ;;
      engine-headless) run_engine_headless ;;
      app-smoke)       run_app_smoke ;;
      debug-build)     run_debug_build ;;
      *) echo "ci-local.sh: unknown job '$job'" >&2; exit 2 ;;
    esac
  done
  echo "==> all selected jobs passed."
  exit 0
fi

# ---------------------------------------------------------------------------
# Host-side: parse args, build the image, re-exec this script in a container.
# ---------------------------------------------------------------------------
SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" >/dev/null 2>&1 && pwd)"
REPO_ROOT="$(cd -- "${SCRIPT_DIR}/.." >/dev/null 2>&1 && pwd)"

REBUILD=0
CLEAN=0
PLATFORM_ARGS=()
SELECTED=()

while [[ $# -gt 0 ]]; do
  case "$1" in
    --rebuild-image) REBUILD=1 ;;
    --amd64)         PLATFORM_ARGS=(--platform linux/amd64) ;;
    -c|--clean)      CLEAN=1 ;;
    -h|--help)       sed -n '2,31p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; exit 0 ;;
    # Job selectors (with friendly aliases).
    build-test|test)          SELECTED+=(build-test) ;;
    engine-headless|headless) SELECTED+=(engine-headless) ;;
    app-smoke|smoke)          SELECTED+=(app-smoke) ;;
    debug-build|debug)        SELECTED+=(debug-build) ;;
    *) echo "ci-local.sh: unknown option/job '$1' (try --help)" >&2; exit 2 ;;
  esac
  shift
done

# Default: run every job, in CI order.
if [[ ${#SELECTED[@]} -eq 0 ]]; then
  SELECTED=(build-test engine-headless app-smoke debug-build)
fi

command -v docker >/dev/null 2>&1 || { echo "ci-local.sh: docker not found on PATH" >&2; exit 1; }

# Build the image if it's missing or a rebuild was requested.
if [[ "$REBUILD" -eq 1 ]] || ! docker image inspect "$IMAGE" >/dev/null 2>&1; then
  echo "==> building image '$IMAGE'"
  docker build ${PLATFORM_ARGS[@]+"${PLATFORM_ARGS[@]}"} -t "$IMAGE" -f "${REPO_ROOT}/docker/Dockerfile" "${REPO_ROOT}/docker"
fi

echo "==> running jobs in container: ${SELECTED[*]}"
# Bind-mount the repo read-write so the container build dirs (build-ci*)
# persist on the host between runs -> incremental, deps fetched only once.
docker run --rm ${PLATFORM_ARGS[@]+"${PLATFORM_ARGS[@]}"} \
  -v "${REPO_ROOT}:/work" \
  -w /work \
  -e NSE_IN_CI_CONTAINER=1 \
  -e "JOBS=${SELECTED[*]}" \
  -e "CLEAN=${CLEAN}" \
  "$IMAGE" \
  bash scripts/ci-local.sh
