#!/usr/bin/env bash
#
# sanitise-linux.sh — run the sanitiser leg on Linux, natively or in a container.
#
# The local counterpart of .github/workflows/sanitisers.yml, exactly as
# scripts/ci-linux.sh is the local counterpart of ci.yml. The two definitions
# describe the same jobs and the `ci parity` ctest case holds them to it.
#
# WHY THIS IS ITS OWN LEG, and not a sixth job in ci.yml and the ci-* runners.
# Cost, measured on three machines: asan-ubsan is ~1000 s (~17 min) on an Apple
# M5 with 10 container cores, and ~50 min on a 4-core x86-64 box (2816 s of
# ctest; 2520 s for the same suite during the G1 review). Against ~120 s for the
# whole suite in Release. Quote the 17 for what to expect on current hardware
# and the 50 for the floor. tsan is a fraction of its sibling, because it runs
# 16 cases rather than 500: on the same 4-core box, ~90 s to rebuild the
# project's own targets, 175 s of ctest and 28 s of CLI - about five minutes,
# and it needs its own build because the two options cannot share one.
# The ci-* runners are the gate people
# actually run before a push, and a job of tens of minutes dropped into a 2-minute gate
# is not run - it is skipped by hand, every time, until "the runners reproduce
# CI" quietly stops being true. Different cadence, different leg: this one runs
# ON DEMAND (it was a nightly until G2b, when hosted runs became manual-only
# across both workflows), and it is separated so that both halves can stay
# honest rather than one of them being ignored.
#
# The jobs (default: both):
#     asan-ubsan   Debug + NSE_BUILD_APP=OFF, -fsanitize=address,undefined with
#                  -fno-sanitize-recover=undefined, over the whole ctest suite
#                  and then nse_cli against the reference scenario.
#     tsan         Debug + NSE_BUILD_APP=OFF, -fsanitize=thread, over the
#                  THREADED cases alone and then a short threaded nse_cli run.
#
# TWO JOBS AND TWO BUILD DIRECTORIES, not one build with two flag sets. TSan and
# ASan claim the same shadow memory and cannot be combined; the root CMakeLists
# refuses -DNSE_SANITIZE=ON -DNSE_SANITIZE_THREAD=ON outright, and separate
# directories are what keeps the second `cmake -B` of a default run from finding
# the first job's option still in the cache and tripping that refusal.
#
# WHY tsan RUNS A SELECTION AND asan-ubsan RUNS EVERYTHING
# (plan_finished.txt G2-D14):
# TSan sees interleavings, and a single-threaded test has none. The whole suite
# under TSan would cost this leg's budget twice over to instrument runs that
# cannot race. The selection is by TAG (`-L threads`) with --no-tests=error, so
# a case that stops being tagged makes this job RED rather than quietly
# shrinking it - and the suite itself asserts the tag's population (the
# [threads] floor in tests/CMakeLists.txt), so the drop is caught on every
# ordinary run too, not only when someone dispatches this leg.
#
# The flags themselves live in the root CMakeLists.txt behind -DNSE_SANITIZE=ON
# and -DNSE_SANITIZE_THREAD=ON, not in this file and not in the workflow, so the
# two cannot drift into sanitising different things while agreeing on the job
# name.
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
# Build dirs are build-ci/sanitise and build-ci/tsan (each with a -docker
# sibling under --docker), matching the gitignored build*/ pattern, so this
# never clobbers build/ or build-debug/. Kept separate from the ci-* trees too:
# a sanitised object file must never be linked into an ordinary one - and kept
# separate from EACH OTHER because the two jobs' options are mutually exclusive
# by construction.
#
# Prerequisites (native):
#   - clang AND its compiler-rt sanitiser runtimes, plus CMake. They are
#     SEPARATE packages and the second is easy to miss - libclang-rt-dev is not
#     a dependency of clang, only a Recommends, so a box with clang alone
#     compiles the whole tree and then fails at the first link. That is not
#     hypothetical: it is exactly how the first clang image shipped broken.
#         sudo apt-get install -y clang libclang-rt-dev
#     One package carries both jobs' runtimes (libclang_rt.asan* and
#     libclang_rt.tsan*), so there is nothing extra to install for `tsan` - but
#     each job still probes for ITS OWN, by LINKING, so you learn about a
#     missing one in a second rather than 70% into a build. No GUI deps and no
#     display - the leg is NSE_BUILD_APP=OFF.
#
# Usage:
#     scripts/sanitiser/sanitise-linux.sh [options] [job ...]
#
# Jobs (default: both):  asan-ubsan   ('asan' / 'sanitise' are aliases.)
#                        tsan         ('threads' is an alias.)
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
#
# ONE DIRECTORY PER JOB, for a reason beyond tidiness: NSE_SANITIZE and
# NSE_SANITIZE_THREAD are a hard configure error together, and a CMake cache
# REMEMBERS an option. A default run does both jobs, so a shared directory
# would configure the second one straight into that refusal - and the failure
# would land on whoever ran the leg the ordinary way rather than on whoever
# wrote the job.
if [[ "${NSE_SANITISE_IN_CONTAINER:-0}" == "1" ]]; then
  DIR_ASAN="build-ci/sanitise-docker"
  DIR_TSAN="build-ci/tsan-docker"
else
  DIR_ASAN="build-ci/sanitise"
  DIR_TSAN="build-ci/tsan"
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
    tsan|threads)             SELECTED+=(tsan) ;;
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
  SELECTED=(asan-ubsan tsan)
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

# ASLR ENTROPY vs THE SHADOW MAPPINGS, checked before the whole run rather than
# after them. A kernel configured with more than 28 bits of mmap randomisation
# (Ubuntu 24.04 shipped 32 for a while, and it is a boot-time sysctl, so a
# container inherits its HOST's value) puts mappings where a sanitiser wants its
# shadow, and every sanitised binary dies at startup naming no file, no test and
# no remedy.
#
# BOTH JOBS DIE OF THIS, IN DIFFERENT WORDS, which is why the check names both
# rather than quoting one. ASan says
#     ==N==ERROR: AddressSanitizer: failed to allocate 0x... bytes
#     Shadow memory range interleaves with an existing memory mapping
# and TSan says
#     FATAL: ThreadSanitizer: unexpected memory mapping
# TSan is the LESS forgiving of the two about where its shadow goes - its
# mapping is fixed rather than negotiated - so a box that gets away with it on
# the ASan job may still lose the tsan one. A warning that quoted ASan's
# sentence alone would read as "not this" to the next person whose container
# inherited a host `vm.mmap_rnd_bits` of 32, and this leg is explicitly run from
# Macs and Windows boxes through the container, so that path is not
# hypothetical.
#
# Warn, do not refuse: newer runtimes cope, so this is "if it dies at startup,
# this is why", not a gate.
if [[ -r /proc/sys/vm/mmap_rnd_bits ]]; then
  rnd_bits="$(cat /proc/sys/vm/mmap_rnd_bits)"
  if [[ "$rnd_bits" -gt 28 ]]; then
    echo "sanitise-linux.sh: warning - vm.mmap_rnd_bits is ${rnd_bits}." >&2
    echo "  If the sanitised binaries die at startup - ASan complaining that" >&2
    echo "  the shadow memory range interleaves with an existing mapping, or" >&2
    echo "  TSan with 'unexpected memory mapping' - that is this and not your" >&2
    echo "  change. Remedy on the HOST kernel (a container inherits it):" >&2
    echo "      sudo sysctl -w vm.mmap_rnd_bits=28" >&2
  fi
fi

N="$(nproc)"

# Both directories, whichever jobs were selected: --clean means "fresh
# configure", and a job left out of this run is a job whose stale tree would
# otherwise survive the one command whose whole purpose is that nothing does.
[[ "$CLEAN" -eq 1 ]] && { echo "==> cleaning $DIR_ASAN $DIR_TSAN"; rm -rf "$DIR_ASAN" "$DIR_TSAN"; }

# What the sanitisers are told, in one place, used by every command below.
#   detect_leaks       LeakSanitizer on. It is the default on Linux/x86-64 and
#                      NOT on every target, so it is stated rather than assumed.
#   print_stacktrace   a UBSan report without one names a source line and
#                      nothing about how it was reached.
#   halt_on_error      ASan stops at the first fault. The build already makes
#                      UB fatal (-fno-sanitize-recover=undefined); this is the
#                      matching statement for ASan, which has no such flag.
# The TSan three are the same idea for the other job, and the FIRST of them is
# the sentence -fno-sanitize-recover=undefined writes for UBSan in the build:
#   exitcode=66        A REPORTED RACE IS A RED RUN. 66 is already TSan's
#                      default (verified on clang 18: a two-thread unsynchronised
#                      counter exits 66 with and without these options), so this
#                      states it rather than changes it - which is this file's
#                      rule for detect_leaks one line up. What it buys is that
#                      the day someone adds an option string of their own, the
#                      thing that makes this job able to fail is written down
#                      instead of inherited.
#   halt_on_error      stop at the FIRST report. TSan otherwise runs to
#                      completion and reports every occurrence, which for one
#                      racing line inside a Monte Carlo loop is a log nobody
#                      reads and minutes of a leg that is already the slow one.
#   second_deadlock_stack  a report names the OTHER access as a stack too - the
#                      half that says what the race is WITH. Off by default
#                      because it costs memory to keep.
export ASAN_OPTIONS="detect_leaks=1:halt_on_error=1"
export UBSAN_OPTIONS="print_stacktrace=1"
export TSAN_OPTIONS="exitcode=66:halt_on_error=1:second_deadlock_stack=1"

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

# The compiler must exist AND the sanitiser runtime this job needs must LINK.
# Checking only that clang++ is on PATH is not enough, and that is not a
# hypothetical: libclang-rt-dev carries the compiler-rt runtimes and is not a
# dependency of `clang`, so a box with clang installed compiles the entire tree
# - minutes of it - and then dies at the first link with
#     cannot find .../libclang_rt.<san>-<arch>.a
# This is one trivial compile-and-link, under a second, and it happens before
# the configure rather than 70% into the build. $1 is the -fsanitize= argument
# the job about to run will build with, so each job probes for ITS OWN runtime:
# they ship in one package today, and "today" is not something a preflight
# should assume.
require_sanitised_link() {
  local flag="$1"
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
  if ! "$cxx" "$flag" "$probe/p.cpp" -o "$probe/p" 2>"$probe/err"; then
    echo "sanitise-linux.sh: $cxx cannot link a binary with $flag." >&2
    sed 's/^/      /' "$probe/err" >&2
    echo "  If that names libclang_rt, the COMPILER is installed but its" >&2
    echo "  sanitiser RUNTIME is not - they are separate packages, and the" >&2
    echo "  runtime is only a Recommends of clang. On Debian/Ubuntu:" >&2
    echo "      sudo apt-get install -y libclang-rt-dev" >&2
    echo "  In the container this is the image's job: rebuild it with" >&2
    echo "  --rebuild-image after pulling, since docker/Dockerfile carries it." >&2
    rm -rf "$probe"
    exit 1
  fi
  rm -rf "$probe"
}

run_asan_ubsan() {
  echo "::: asan-ubsan (Debug, no GUI, clang, -fsanitize=address,undefined) :::"
  echo "::: the slow leg - ~17 min on 10 recent cores, ~50 min on 4 :::"
  require_sanitised_link -fsanitize=address,undefined
  # NSE_BUILD_APP=OFF for two reasons, not one: the GUI's driver stack is not
  # ours to sanitise (a software GL driver leaks by design and would bury the
  # report), and it keeps the leg to the code a race in G2 could ever reach.
  cmake -B "$DIR_ASAN" \
    -DCMAKE_CXX_COMPILER="${CXX:-clang++}" \
    -DCMAKE_BUILD_TYPE=Debug \
    -DNSE_BUILD_APP=OFF \
    -DNSE_WERROR=ON \
    -DNSE_SANITIZE=ON
  cmake --build "$DIR_ASAN" --parallel "$N"
  ctest --test-dir "$DIR_ASAN" --output-on-failure --parallel "$N"
  run_cli_checks "$DIR_ASAN"
}

run_tsan() {
  echo "::: tsan (Debug, no GUI, clang, -fsanitize=thread) :::"
  echo "::: the THREADED cases only - a sequential test has no interleavings :::"
  require_sanitised_link -fsanitize=thread
  # Its own directory, never asan-ubsan's: the two options are a hard configure
  # error together and a CMake cache remembers an option, so sharing one would
  # make a default run configure straight into that refusal.
  cmake -B "$DIR_TSAN" \
    -DCMAKE_CXX_COMPILER="${CXX:-clang++}" \
    -DCMAKE_BUILD_TYPE=Debug \
    -DNSE_BUILD_APP=OFF \
    -DNSE_WERROR=ON \
    -DNSE_SANITIZE_THREAD=ON
  cmake --build "$DIR_TSAN" --parallel "$N"
  # SELECTED BY TAG, AND --no-tests=error IS NOT OPTIONAL. A ctest `-L` selector
  # that matches nothing exits 0 (measured on ctest 3.28.3), so without this the
  # day the [threads] tag stopped reaching ctest would be the day this job went
  # green over zero tests - the same sin as SUCCEED("not supported here"), one
  # level up, in the job whose whole point is that a race is invisible to
  # ordinary tests.
  #
  # The tag reaches ctest as a LABEL because tests/CMakeLists.txt passes
  # ADD_TAGS_AS_LABELS to catch_discover_tests; how many cases carry it is
  # asserted by the suite itself (the [threads] floor there), so a case that
  # loses the tag is caught on every ordinary run rather than only here.
  #
  # NOT --parallel: TSan's shadow is ~4x the application's memory per process,
  # and the point of this job is the interleavings inside one process rather
  # than throughput across several.
  ctest --test-dir "$DIR_TSAN" -L threads --no-tests=error --output-on-failure
  # AND THE CLI'S OWN main(), which the suite never sees. It needs the explicit
  # --chunk for the reason the cross-thread CSV check does: workers are capped
  # at the chunk count, so at the default chunk this would instrument a
  # sequential run and the one part of the job that exercises the executable
  # would exercise nothing.
  #
  # The history count is NOT that check's 400, and the difference is measured
  # rather than assumed: this command - 40 histories, 8 chunks, 4 threads -
  # takes 28 s in this build on a 4-core x86-64 box, where the same command
  # unsanitised in Release takes about 1.3 s. Debug and TSan together, so the
  # multiplier is not TSan's alone; what matters for the budget is the 28 s,
  # and that 400 histories would be minutes of a leg that is already the slow
  # one.
  echo "::: nse_cli under TSan, threaded (examples/cask.nse) :::"
  "$DIR_TSAN/cli/nse_cli" run examples/cask.nse \
    --histories 40 --chunk 5 --threads 4 --quiet > /dev/null
}

for job in "${SELECTED[@]}"; do
  case "$job" in
    asan-ubsan) run_asan_ubsan ;;
    tsan)       run_tsan ;;
  esac
done
echo "==> all selected jobs passed."
