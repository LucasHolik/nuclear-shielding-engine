#!/usr/bin/env bash
#
# thread-safety-docker.sh — run the thread-safety checks in the local-CI image.
#
# The container route to scripts/lint/check_thread_safety_all.py, for hosts that
# should not run it natively. The checks need libclang AND a clang installation,
# and the `lint` job they belong to is Linux-only (CLAUDE.md: the tools read
# committed source and answer the same on every OS, so the other platforms buy
# nothing). On Windows that is the whole story — there is no clang installation
# to put the question to. On a MAC there is one, and `pip install libclang`
# works, so a native run would appear to succeed and answer about a DIFFERENT
# TREE: the verdict is one host's AST, so Apple's `#if` branches are live where
# CI's Linux ones are not, and thread_safety/scan.py names a macOS /tmp (a
# symlink to /private/tmp) as exactly the shape of fault its path handling
# guards against. The image is how either host gets the answer CI gets.
#
# THIS IS A FRONT END AND NOT A CHECK. It builds no code, decides nothing, and
# adds nothing to the checks: what runs inside the container is exactly the one
# command CI runs, whose own header is where the trio is defined. If this script
# and the `lint` job ever disagree, this script is wrong.
#
# WHY IT IS NOT A FLAG ON ci-linux-docker.sh, and why it is not called ci-*:
# that runner's words are CI's JOB names, and a runner that accepts a word
# ci.yml has no job for is exactly the drift the `ci parity` ctest case exists
# to refuse. The check reads its runners out of scripts/ci-*.{sh,bat} — a
# deliberately broad glob, so that an unrecognised file there is an error rather
# than a silent skip — which is the other half of the same reason for the name:
# this is not a CI runner, it must not be globbed as one, and it has no job list
# for the check to read.
#
# On Linux, prefer the native command — same checks, no container, no image:
#     scripts/lint/check_thread_safety_all.py
#
# Requires Docker (on Windows: Docker Desktop in Linux-container mode, through
# the .bat twin beside this file).
#
# Usage:
#     scripts/thread-safety-docker.sh [options] [units|engine|selftest]
#
# With no selector all three checks run, cheapest first, stopping at the first
# failure. A selector runs one of them. Anything finer — a driver's own flags —
# is that driver, run directly; see scripts/lint/README.md.
#
# Options:
#     --rebuild-image   Rebuild the local-CI image first (after editing
#                       docker/Dockerfile). Neither this nor any other front end
#                       rebuilds a cached image on its own.
#     --amd64           Run as linux/amd64 instead of the host's native
#                       architecture. The hosted `lint` job is x86-64 Linux
#                       alone, so this is what reproduces it exactly from an
#                       Apple-Silicon Mac or an ARM Windows box.
#     -h, --help        Show this help.
#
# Exit status is the checker's, unchanged and unflattened: 0 clean, 1 the tree
# has findings, 2 the checker could not run. Keeping the last two apart is what
# lets a caller tell a red engine from a broken check, and a front end that
# collapsed them would throw away the distinction the checker works to keep.
# This script's OWN failures - no docker, a bad argument, an image that will not
# build - are 2 for the same reason: none of them is a finding about the tree.

set -euo pipefail

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" >/dev/null 2>&1 && pwd)"
REPO_ROOT="$(cd -- "${SCRIPT_DIR}/.." >/dev/null 2>&1 && pwd)"

# The SAME image scripts/ci-linux-docker.sh builds, from the same
# docker/Dockerfile — a second image would be a second gigabyte and a second
# thing to keep in step. Nothing enforces this name matching the other front
# ends' (ci-linux-docker.sh, ci-linux-docker.bat, sanitiser/sanitise-linux.sh,
# and this file's own .bat twin): if you change it there, change it here.
# future_work.txt FW-5 is that duplication written down.
IMAGE="nse-ci-linux-docker"

# The one command this exists to run, inside the container. Spelled once here
# and once in the .bat, for the reason the .bat's header gives: there is no job
# body to re-enter, only a path.
CHECKER="scripts/lint/check_thread_safety_all.py"

REBUILD=0
PLATFORM_ARGS=()
SELECTOR=()

while [[ $# -gt 0 ]]; do
  case "$1" in
    --rebuild-image) REBUILD=1 ;;
    --amd64)         PLATFORM_ARGS=(--platform linux/amd64) ;;
    # The WHOLE header block, found rather than numbered, on
    # ci-linux-docker.sh's precedent: a line range is what that help has
    # already got wrong twice.
    -h|--help)
      awk 'NR == 1 { next } /^#/ { sub(/^# ?/, ""); print; next } { exit }' \
        "${BASH_SOURCE[0]}"
      exit 0 ;;
    # The checker's own selectors, passed through unchanged. NOT job names and
    # not aliases for any: these are the three words check_thread_safety_all.py
    # itself takes, and it is the thing that rejects a wrong one.
    units|engine|selftest)
      # Refused rather than last-one-wins: the checker takes ONE, so silently
      # dropping the first of two would run something other than what was
      # asked for - and it is the only way this front end could change the
      # question without saying so.
      if [[ ${#SELECTOR[@]} -gt 0 ]]; then
        echo "thread-safety-docker.sh: one selector at a time (got '${SELECTOR[0]}' and '$1')" >&2
        exit 2
      fi
      SELECTOR=("$1") ;;
    *) echo "thread-safety-docker.sh: unknown option '$1' (try --help)" >&2; exit 2 ;;
  esac
  shift
done

command -v docker >/dev/null 2>&1 || {
  echo "thread-safety-docker.sh: docker not found on PATH" >&2
  echo "  (on a Linux host you do not need it: run" >&2
  echo "   scripts/lint/check_thread_safety_all.py directly)" >&2
  exit 2
}

if [[ "$REBUILD" -eq 1 ]] || ! docker image inspect "$IMAGE" >/dev/null 2>&1; then
  echo "==> building image '$IMAGE'"
  # EXIT 2, NOT DOCKER'S 1. A failed image build is "the checker could not run"
  # and must not be reported as 1, which this script's own contract spends a
  # paragraph defining as "the tree has findings".
  docker build ${PLATFORM_ARGS[@]+"${PLATFORM_ARGS[@]}"} \
    -t "$IMAGE" -f "${REPO_ROOT}/docker/Dockerfile" "${REPO_ROOT}/docker" || {
    echo "thread-safety-docker.sh: could not build the image '$IMAGE'" >&2
    exit 2
  }
fi

# Bind-mounted read-write like every other front end here. The checks read
# source and build nothing, and the temporary trees the self-test needs live in
# the container's own /tmp - but "reads only" would be too strong: importing
# thread_safety leaves __pycache__ beside it, which is why this is not a :ro
# mount.
#
# `python3 <path>` RATHER THAN THE PATH ALONE, which is the same argument
# check_thread_safety_all.py makes for starting its own drivers through
# sys.executable, and here it is load-bearing rather than tidy: this front end
# exists to be run from Windows, Git for Windows defaults to core.autocrlf=true,
# and the kernel - not Python - is what reads a shebang, so a `#!/usr/bin/env
# python3` with a CR on the end gives `env: 'python3\r': No such file or
# directory` from a file nobody has touched. .gitattributes pins *.py to LF, but
# a git attribute only applies at CHECKOUT, so a clone older than that pin still
# carries CRLF; naming the interpreter does not care either way, and drops the
# dependency on the mount preserving an executable bit at the same time.
exec docker run --rm ${PLATFORM_ARGS[@]+"${PLATFORM_ARGS[@]}"} \
  -v "${REPO_ROOT}:/work" \
  -w /work \
  "$IMAGE" \
  python3 "$CHECKER" ${SELECTOR[@]+"${SELECTOR[@]}"}
