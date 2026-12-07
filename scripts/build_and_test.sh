#!/usr/bin/env bash
#
# build_and_test.sh - configure, build, and test the nuclear-shielding-engine.
#
# Runs:
#     configure + build (via scripts/build.sh) -> ctest
#
# All work happens in an out-of-source build tree (build*/ is gitignored).
# Every step uses all detected CPU cores unless you pass --jobs N.
#
# Usage:
#     scripts/build_and_test.sh [options]
#
# Options:
#     -d, --debug       Debug build (assertions on, incl. the per-history
#                       energy-conservation audit). Default is Release.
#     -r, --release     Release build (default).
#         --no-app      Engine + tests only; GUI deps are never fetched
#                       (-DNSE_BUILD_APP=OFF). Faster, no network for GLFW/ImGui.
#         --no-tests    Skip building and running the Catch2 test suite.
#         --werror      Treat warnings as errors (matches CI: -DNSE_WERROR=ON).
#     -c, --clean       Delete the build dir first (fresh configure).
#     -j, --jobs N      Parallel job count (default: all cores).
#     -b, --build-dir D Build directory (default: build, or build-debug for -d).
#         --run         Launch the GUI app after tests pass.
#     -v, --verbose     Verbose compiler command lines.
#     -h, --help        Show this help.
#
# Exit status is nonzero if any step (configure/build/test) fails.

set -euo pipefail

# --- locate the repo root so the script works from any cwd -------------------
SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" >/dev/null 2>&1 && pwd)"
REPO_ROOT="$(cd -- "${SCRIPT_DIR}/.." >/dev/null 2>&1 && pwd)"
cd "${REPO_ROOT}"

# --- defaults ----------------------------------------------------------------
BUILD_TYPE="Release"
BUILD_APP="ON"
BUILD_TESTS="ON"
RUN_APP=0
BUILD_DIR=""
JOBS=""
BUILD_ARGS=()

# --- portable core count -----------------------------------------------------
detect_jobs() {
  if command -v nproc >/dev/null 2>&1; then
    nproc
  elif command -v sysctl >/dev/null 2>&1; then
    sysctl -n hw.ncpu
  else
    echo 1
  fi
}

# --- arg parsing -------------------------------------------------------------
while [[ $# -gt 0 ]]; do
  case "$1" in
    -d|--debug)
      BUILD_TYPE="Debug"
      BUILD_ARGS+=("$1") ;;
    -r|--release)
      BUILD_TYPE="Release"
      BUILD_ARGS+=("$1") ;;
    --no-app)
      BUILD_APP="OFF" ;;
    --no-tests)
      BUILD_TESTS="OFF"
      BUILD_ARGS+=("$1") ;;
    --werror|-c|--clean|-v|--verbose)
      BUILD_ARGS+=("$1") ;;
    --run)
      RUN_APP=1 ;;
    -j|--jobs)
      [[ $# -ge 2 ]] || { echo "build_and_test.sh: --jobs needs a number" >&2; exit 2; }
      JOBS="$2"
      BUILD_ARGS+=("$1" "$2")
      shift ;;
    -b|--build-dir)
      [[ $# -ge 2 ]] || { echo "build_and_test.sh: --build-dir needs a path" >&2; exit 2; }
      BUILD_DIR="$2"
      BUILD_ARGS+=("$1" "$2")
      shift ;;
    -h|--help)
      sed -n '2,29p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'
      exit 0 ;;
    *)
      echo "build_and_test.sh: unknown option '$1' (try --help)" >&2
      exit 2 ;;
  esac
  shift
done

# Default build dir depends on config so Debug/Release trees don't clobber
# each other's configure cache.
if [[ -z "${BUILD_DIR}" ]]; then
  if [[ "${BUILD_TYPE}" == "Debug" ]]; then BUILD_DIR="build-debug"; else BUILD_DIR="build"; fi
fi
[[ -z "${JOBS}" ]] && JOBS="$(detect_jobs)"

# --run implies the app is built.
if [[ "${RUN_APP}" -eq 1 && "${BUILD_APP}" == "OFF" ]]; then
  echo "build_and_test.sh: --run needs the app; ignoring --no-app" >&2
  BUILD_APP="ON"
fi
if [[ "${BUILD_APP}" == "OFF" ]]; then
  BUILD_ARGS+=("--no-app")
fi

# --- configure and build -----------------------------------------------------
"${SCRIPT_DIR}/build.sh" ${BUILD_ARGS[@]+"${BUILD_ARGS[@]}"}

# --- test --------------------------------------------------------------------
if [[ "${BUILD_TESTS}" == "ON" ]]; then
  echo "==> testing"
  ctest --test-dir "${BUILD_DIR}" -C "${BUILD_TYPE}" --output-on-failure --parallel "${JOBS}"
else
  echo "==> tests disabled (--no-tests); skipping ctest"
fi

# --- run ---------------------------------------------------------------------
if [[ "${RUN_APP}" -eq 1 ]]; then
  APP="${BUILD_DIR}/app/nse_app"
  echo "==> launching ${APP}"
  "${APP}"
fi

echo "==> done."
