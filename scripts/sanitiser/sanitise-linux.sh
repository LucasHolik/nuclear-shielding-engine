#!/usr/bin/env bash
#
# sanitise-linux.sh — run the sanitiser leg on Linux, natively or in a container.
#
# The local counterpart of .github/workflows/sanitisers.yml, exactly as
# scripts/ci-linux.sh is the local counterpart of ci.yml. The two definitions
# describe the same jobs and the `ci parity` ctest case holds them to it.
#
# WHY THIS IS ITS OWN LEG, and not a sixth job in ci.yml and the ci-* runners.
# Cost, measured on three machines: ~1000 s (~17 min) on an Apple M5 with 10
# container cores, and ~50 min on a 4-core x86-64 box (2816 s of ctest; 2520 s
# for the same suite during the G1 review). Against ~120 s for the whole suite
# in Release. Quote the 17 for what to expect on current hardware and the 50 for
# the floor. The ci-* runners are the gate people
# actually run before a push, and a job of tens of minutes dropped into a 2-minute gate
# is not run - it is skipped by hand, every time, until "the runners reproduce
# CI" quietly stops being true. Different cadence, different leg: this one is
# NIGHTLY and on demand, and it is separated so that both halves can stay
# honest rather than one of them being ignored.
#
# The jobs (default: the only one there is):
#     asan-ubsan   Debug + NSE_BUILD_APP=OFF, -fsanitize=address,undefined with
#                  -fno-sanitize-recover=undefined, over the whole ctest suite
#                  and then nse_cli against the reference scenario.
#
# TSan is NOT here. It cannot combine with ASan (they claim the same shadow
# memory), so it is a separate build, and it has nothing to find until stage G2
# introduces the first thread - plan.txt D15 owns it.
#
# The flags themselves live in the root CMakeLists.txt behind -DNSE_SANITIZE=ON,
# not in this file and not in the workflow, so the two cannot drift into
# sanitising different things while agreeing on the job name.
#
# THIS LEG IS A CLANG BUILD, and it is the ONLY thing in the project that is.
# Every other job keeps its platform's compiler, because for those the compiler
# IS the thing under test - MSVC's /W4 /WX, Apple clang's libc++, the third
# standard library that caught the restrict_to_cone bug. This leg is the
# opposite: it looks for memory errors and UB in OUR SOURCE, and a use-after-
# free is one under either compiler. ASan is LLVM's own project; gcc carries a
# periodically-merged port of it.
#
# The reason it is not gcc is measured, not aesthetic. On aarch64 - an
# Apple-Silicon Mac running this leg in the container - gcc's ASan runtime is
# PATHOLOGICAL on allocation-heavy code, which is exactly what a Monte Carlo
# transport suite is. One allocation-churn benchmark, same machine, same flags:
#
#     no sanitiser        0.21 s
#     gcc  ASan+UBSan    39.98 s     189x
#     clang ASan+UBSan    0.65 s       3.0x
#
# The whole suite showed the same thing end to end: individual tests ran 37-60x
# slower under gcc/aarch64 than on a slower x86-64 box. The clearest statement
# of it needs no extrapolation, because both were run on the SAME M5: under gcc
# the leg was still 150 tests short after FOUR HOURS; under clang it finishes in
# about 17 minutes. It is not the tunables - malloc_context_size and
# detect_leaks make no difference - and not the bind mount, the memory, or
# emulation, all of which were measured and cleared. On x86-64 gcc is fine
# (4.1x), so this is not gcc being bad; it is one runtime on one architecture.
#
# clang costs ~8% over gcc on x86-64 (3038 s against 2816 s for the full suite
# on the same 4-core box) and builds the tree clean under -Werror. Both halves
# of the leg name the compiler, and they must agree; the root CMakeLists warns
# if it sees the gcc + aarch64 + sanitisers combination, so a hand-run configure
# is told rather than left to discover it. CXX overrides the choice.
#
# Build dir is build-ci/sanitise (build-ci/sanitise-docker under --docker),
# matching the gitignored build*/ pattern, so this never clobbers build/ or
# build-debug/. Kept separate from the ci-* trees too: a sanitised object file
# must never be linked into an ordinary one.
#
# Prerequisites (native):
#   - clang AND its compiler-rt sanitiser runtimes, plus CMake. They are
#     SEPARATE packages and the second is easy to miss - libclang-rt-dev is not
#     a dependency of clang, only a Recommends, so a box with clang alone
#     compiles the whole tree and then fails at the first link. That is not
#     hypothetical: it is exactly how the first clang image shipped broken.
#         sudo apt-get install -y clang libclang-rt-dev
#     The preflight below checks by LINKING, so you learn this in a second
#     rather than 70% into a build. No GUI deps and no display - the leg is
#     NSE_BUILD_APP=OFF.
#
# Usage:
#     scripts/sanitiser/sanitise-linux.sh [options] [job ...]
#
# Jobs (default: all of them):  asan-ubsan   ('asan' / 'sanitise' are aliases.)
#
# Options:
#     --docker          Run inside the local-CI Ubuntu image instead of on this
#                       host - the route for a Mac or a Windows box, where the
#                       Linux sanitiser runtimes are not what CI uses (and
#                       LeakSanitizer is not available on Darwin/arm64 at all).
#     --rebuild-image   Force a rebuild of that image (implies --docker).
#     -c, --clean       Delete the build dir first (fresh configure + re-fetch
#                       of the pinned deps). Slower but hermetic.
#     -h, --help        Show this help.
#
# Exit status is the first failing job's status (fail-fast), matching a red CI.

set -euo pipefail

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" >/dev/null 2>&1 && pwd)"
REPO_ROOT="$(cd -- "${SCRIPT_DIR}/../.." >/dev/null 2>&1 && pwd)"

# Deliberately the SAME image scripts/ci-linux-docker.sh builds, from the same
# docker/Dockerfile, which carries clang and libclang-rt-dev for this leg and
# nothing else it does not already need - so a second image would be a second
# gigabyte and a second thing to keep in step. Nothing enforces this name
# matching the other runner's - if you change it there, change it here.
# A Dockerfile change needs --rebuild-image: neither front end rebuilds a
# cached image on its own, which is how the broken first clang image survived
# a `git pull`.
IMAGE="nse-ci-linux-docker"

# Native and container runs must NOT share a build tree. A CMake cache holds
# absolute paths and an absolute compiler, and the same directory is /work/...
# under the container's clang one minute and /home/... under the host's the next -
# which reconfigures the world at best and links two toolchains' object files
# at worst. ci-linux-docker.sh keeps the same split for the same reason. The
# host half sets the variable below when it re-enters this script inside the
# image; nothing else sets it.
if [[ "${NSE_SANITISE_IN_CONTAINER:-0}" == "1" ]]; then
  BUILD_DIR="build-ci/sanitise-docker"
else
  BUILD_DIR="build-ci/sanitise"
fi

CLEAN=0
DOCKER=0
REBUILD=0
SELECTED=()

while [[ $# -gt 0 ]]; do
  case "$1" in
    --docker)         DOCKER=1 ;;
    --rebuild-image)  DOCKER=1; REBUILD=1 ;;
    -c|--clean)       CLEAN=1 ;;
    # The whole header block, found rather than numbered, so it cannot drift
    # the way a line range does (ci-linux-docker.sh's did, twice).
    -h|--help)
      awk 'NR == 1 { next } /^#/ { sub(/^# ?/, ""); print; next } { exit }' \
        "${BASH_SOURCE[0]}"
      exit 0 ;;
    # Job selectors (with friendly aliases, matching the ci-* scripts).
    asan-ubsan|asan|sanitise) SELECTED+=(asan-ubsan) ;;
    *) echo "sanitise-linux.sh: unknown option/job '$1' (try --help)" >&2; exit 2 ;;
  esac
  shift
done

# Default: run every job. The `ci parity` ctest case reads the job names out of
# the assignment below - the one bash-array default in the file - so there must
# stay exactly one such line, and it must list every job this runner runs.
# (Do not spell that shape out again in a comment: the check looks for the
# pattern, not for the assignment, and a second match is an error.)
if [[ ${#SELECTED[@]} -eq 0 ]]; then
  SELECTED=(asan-ubsan)
fi

cd "${REPO_ROOT}"

# ---------------------------------------------------------------------------
# --docker: hand the same job list to the same script inside the Ubuntu image.
# ---------------------------------------------------------------------------
# No re-entry sentinel and no second copy of the job bodies: inside the
# container this IS a Linux host, so the native path below simply runs. The
# only thing not passed through is --docker itself, which is what stops the
# recursion.
if [[ "$DOCKER" -eq 1 ]]; then
  command -v docker >/dev/null 2>&1 || {
    echo "sanitise-linux.sh: docker not found on PATH" >&2
    echo "  (on a Linux host, drop --docker and run the leg natively)" >&2
    exit 1
  }
  if [[ "$REBUILD" -eq 1 ]] || ! docker image inspect "$IMAGE" >/dev/null 2>&1; then
    echo "==> building image '$IMAGE'"
    docker build -t "$IMAGE" -f "${REPO_ROOT}/docker/Dockerfile" "${REPO_ROOT}/docker"
  fi
  INNER=()
  [[ "$CLEAN" -eq 1 ]] && INNER+=(--clean)
  INNER+=("${SELECTED[@]}")
  echo "==> running in container: ${SELECTED[*]}"
  # SYS_PTRACE: LeakSanitizer stops the process and walks its threads through
  # ptrace at exit. Docker's default seccomp profile allows that on current
  # versions, and this makes it not depend on the host's docker being current -
  # a leak check that silently cannot run is the failure mode worth paying one
  # flag to avoid.
  exec docker run --rm \
    --cap-add=SYS_PTRACE \
    -v "${REPO_ROOT}:/work" \
    -w /work \
    -e NSE_SANITISE_IN_CONTAINER=1 \
    "$IMAGE" \
    bash scripts/sanitiser/sanitise-linux.sh "${INNER[@]}"
fi

# ---------------------------------------------------------------------------
# Native.
# ---------------------------------------------------------------------------
if [[ "$(uname -s)" != "Linux" ]]; then
  echo "sanitise-linux.sh: this leg is Linux - run it on Linux, or pass --docker" >&2
  echo "  to run it in the local-CI Ubuntu image from any host." >&2
  exit 2
fi

# ASLR ENTROPY vs ASan's SHADOW MAPPING, checked before the whole run rather
# than after them. A kernel configured with more than 28 bits of mmap
# randomisation (Ubuntu 24.04 shipped 32 for a while, and it is a boot-time
# sysctl, so a container inherits its HOST's value) puts mappings where ASan
# wants its shadow, and every sanitised binary dies at startup with
#     ==N==ERROR: AddressSanitizer: failed to allocate 0x... bytes
#     Shadow memory range interleaves with an existing memory mapping
# which names no file, no test and no remedy. Warn, do not refuse: newer
# runtimes cope, so this is "if it dies at startup, this is why", not a gate.
if [[ -r /proc/sys/vm/mmap_rnd_bits ]]; then
  rnd_bits="$(cat /proc/sys/vm/mmap_rnd_bits)"
  if [[ "$rnd_bits" -gt 28 ]]; then
    echo "sanitise-linux.sh: warning - vm.mmap_rnd_bits is ${rnd_bits}." >&2
    echo "  If the sanitised binaries die at startup complaining that the" >&2
    echo "  shadow memory range interleaves with an existing mapping, that is" >&2
    echo "  this and not your change. Remedy on the HOST kernel (a container" >&2
    echo "  inherits it):  sudo sysctl -w vm.mmap_rnd_bits=28" >&2
  fi
fi

N="$(nproc)"

[[ "$CLEAN" -eq 1 ]] && { echo "==> cleaning $BUILD_DIR"; rm -rf "$BUILD_DIR"; }

# What the sanitisers are told, in one place, used by every command below.
#   detect_leaks       LeakSanitizer on. It is the default on Linux/x86-64 and
#                      NOT on every target, so it is stated rather than assumed.
#   print_stacktrace   a UBSan report without one names a source line and
#                      nothing about how it was reached.
#   halt_on_error      ASan stops at the first fault. The build already makes
#                      UB fatal (-fno-sanitize-recover=undefined); this is the
#                      matching statement for ASan, which has no such flag.
export ASAN_OPTIONS="detect_leaks=1:halt_on_error=1"
export UBSAN_OPTIONS="print_stacktrace=1"

run_cli_checks() {
  # The same three nse_cli checks the ci-* runners make (Phase 9 G1-D10) -
  # validate, print-idempotence byte for byte, and a short real run - except
  # that here they are the only place the CLI's own main(), argument handling
  # and file I/O are seen by a sanitiser at all. The ctest suite covers
  # nse_cli_io; it does not cover the executable.
  echo "::: nse_cli under ASan+UBSan (examples/cask.nse) :::"
  "$1/cli/nse_cli" validate examples/cask.nse
  "$1/cli/nse_cli" print examples/cask.nse | diff - examples/cask.nse
  "$1/cli/nse_cli" run examples/cask.nse --histories 20 --quiet > /dev/null
}

run_asan_ubsan() {
  echo "::: asan-ubsan (Debug, no GUI, clang, -fsanitize=address,undefined) :::"
  echo "::: the slow leg - ~17 min on 10 recent cores, ~50 min on 4 :::"
  # PREFLIGHT: the compiler must exist AND its sanitiser runtime must LINK.
  # Checking only that clang++ is on PATH is not enough, and that is not a
  # hypothetical: libclang-rt-dev carries the compiler-rt runtimes and is not a
  # dependency of `clang`, so a box with clang installed compiles the entire
  # tree - minutes of it - and then dies at the first link with
  #     cannot find .../libclang_rt.asan-<arch>.a
  # This is one trivial compile-and-link, under a second, and it happens before
  # the configure rather than 70% into the build.
  local cxx="${CXX:-clang++}"
  command -v "$cxx" >/dev/null 2>&1 || {
    echo "sanitise-linux.sh: $cxx not found - this leg is a CLANG build (see" >&2
    echo "  the header for why). On Debian/Ubuntu:" >&2
    echo "      sudo apt-get install -y clang libclang-rt-dev" >&2
    echo "  Or set CXX to another clang." >&2
    exit 1
  }
  local probe; probe="$(mktemp -d)"
  echo 'int main() { return 0; }' > "$probe/p.cpp"
  if ! "$cxx" -fsanitize=address,undefined "$probe/p.cpp" -o "$probe/p" 2>"$probe/err"; then
    echo "sanitise-linux.sh: $cxx cannot link a sanitised binary." >&2
    sed 's/^/      /' "$probe/err" >&2
    echo "  If that names libclang_rt.asan, the COMPILER is installed but its" >&2
    echo "  sanitiser RUNTIME is not - they are separate packages, and the" >&2
    echo "  runtime is only a Recommends of clang. On Debian/Ubuntu:" >&2
    echo "      sudo apt-get install -y libclang-rt-dev" >&2
    echo "  In the container this is the image's job: rebuild it with" >&2
    echo "  --rebuild-image after pulling, since docker/Dockerfile carries it." >&2
    rm -rf "$probe"
    exit 1
  fi
  rm -rf "$probe"
  # NSE_BUILD_APP=OFF for two reasons, not one: the GUI's driver stack is not
  # ours to sanitise (a software GL driver leaks by design and would bury the
  # report), and it keeps the leg to the code a race in G2 could ever reach.
  cmake -B "$BUILD_DIR" \
    -DCMAKE_CXX_COMPILER="${CXX:-clang++}" \
    -DCMAKE_BUILD_TYPE=Debug \
    -DNSE_BUILD_APP=OFF \
    -DNSE_WERROR=ON \
    -DNSE_SANITIZE=ON
  cmake --build "$BUILD_DIR" --parallel "$N"
  ctest --test-dir "$BUILD_DIR" --output-on-failure --parallel "$N"
  run_cli_checks "$BUILD_DIR"
}

for job in "${SELECTED[@]}"; do
  case "$job" in
    asan-ubsan) run_asan_ubsan ;;
  esac
done
echo "==> all selected jobs passed."
