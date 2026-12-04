#!/usr/bin/env bash
#
# ci-linux-docker.sh — run the GitHub Actions Linux CI jobs in a Docker container.
#
# This is the *containerised* Linux runner: it reproduces the Linux CI jobs
# inside an Ubuntu image, so it works on any host machine — Mac, Windows, or
# Linux — because Docker abstracts the host away. If you are already on Linux
# and just want the jobs run natively (no container, faster, no image build),
# use scripts/ci-linux.sh instead; reach for this one when you want the exact
# ubuntu:24.04 environment CI uses, or when you are not on Linux at all.
#
# THIS FILE IS BASH, so a Windows host invokes it through
# scripts\ci-linux-docker.bat, which ports the HOST half only (image build,
# docker run) and then re-enters THIS script inside the container with
# NSE_IN_CI_CONTAINER=1. The job bodies below are therefore the only copy that
# exists, on every platform — change them here and both front ends follow.
#
# The CI workflow (.github/workflows/ci.yml) has six Linux jobs:
#     build-test       Release + -Werror, engine + app + tests   (ubuntu leg)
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
# This script reproduces all six inside one Ubuntu container, so you can gate
# every push locally instead of burning GitHub minutes. The container carries
# the PINNED formatters, so the lint job needs nothing installed on the host -
# which is the one job where a native run can differ from CI by version. It
# carries pipeline's dependency set (numpy, pandas, openmc, endf, pytest) for
# the same reason, which is why a stale image needs --rebuild-image (the job
# says so rather than failing obscurely).
#
# What it does NOT cover (see docker/README.md "Caveats"):
#   - the macOS jobs   -> run natively on a Mac:         scripts/ci-mac.sh
#   - the Windows jobs -> run natively on a Windows box: scripts\ci-windows.bat
#     (Neither can run in Docker from here: macOS containers don't exist, and
#     Windows containers need a Windows host. With no Windows machine handy,
#     the GitHub workflow_dispatch job remains the Windows backstop. Note the
#     asymmetry: a Windows host CAN run everything in THIS file, via the .bat
#     above — what it cannot do is host the macOS or the MSVC jobs.)
#
# Usage:
#     scripts/ci-linux-docker.sh [options] [job ...]
#
# Jobs (default: all six):
#     build-test  engine-headless  app-smoke  debug-build  lint  pipeline
# ('test' / 'headless' / 'smoke' / 'debug' / 'fmt' / 'format' / 'pytest' are
# accepted as short aliases.)
#
# Options:
#     --rebuild-image   Force a rebuild of the local-CI Docker image.
#     --amd64           Run the container as linux/amd64 instead of the host's
#                       native arch. BOTH are hosted CI runners now
#                       (ubuntu-latest and ubuntu-24.04-arm), so on an
#                       Apple-Silicon host the default already reproduces the
#                       arm64 Linux jobs and this reproduces the x86-64 ones,
#                       under emulation and so slower.
#     -c, --clean       Delete the container build dirs first (fresh configure
#                       + re-fetch of the pinned deps). Slower but hermetic.
#     -h, --help        Show this help.
#
# Exit status is the first failing job's status (fail-fast), matching a red CI.

set -euo pipefail

IMAGE="nse-ci-linux-docker"

# The container build dirs are deliberately NOT the host's build/ tree: Linux
# object files must never clobber your native macOS build. They nest under
# build-ci/, which matches build*/ so .gitignore already ignores them and the
# repo root stays uncluttered.
DIR_MAIN="build-ci/linux-docker"          # build-test AND app-smoke share this (same config)
DIR_HEADLESS="build-ci/linux-docker-headless"
DIR_DEBUG="build-ci/linux-docker-debug"

# ---------------------------------------------------------------------------
# Container-side: actually run the jobs. Re-entered via the self-exec below.
# ---------------------------------------------------------------------------
if [[ "${NSE_IN_CI_CONTAINER:-0}" == "1" ]]; then
  # JOBS and CLEAN arrive as env vars set by the host side below.
  CLEAN="${CLEAN:-0}"
  N="$(nproc)"

  [[ "$CLEAN" == "1" ]] && { echo "==> cleaning build dirs"; rm -rf "$DIR_MAIN" "$DIR_HEADLESS" "$DIR_DEBUG"; }

  # CRLF GUARD. A Windows checkout can hand this container carriage-returned
  # scripts, and they fail on something that cannot be named:
  #     /usr/bin/env: 'bash\r': No such file or directory
  # which says nothing about line endings and points at no file. .gitattributes
  # pins *.sh to LF, but a git attribute only applies when a file is CHECKED
  # OUT, so a clone made before that pin keeps its CRLF copies indefinitely -
  # and only for the files no later commit happened to rewrite, which is why
  # this surfaced in `lint` (it runs format.sh) while every other job passed.
  # Checked up front rather than where it bites: the alternative is discovering
  # it after the eight minutes the earlier jobs take.
  #
  # THE PYTHON THE LINT JOB RUNS IS CHECKED FOR THE SAME REASON, and it is the
  # same defect rather than a related one: run_lint starts
  # scripts/lint/check_thread_safety_all.py BY PATH, so the kernel reads its
  # shebang and `python3\r` is as unstartable as `bash\r`. CPython would read
  # the source itself quite happily; nothing gets that far.
  crlf=""
  for f in scripts/*.sh scripts/*.py scripts/lint/*.py; do
    [[ -f "$f" ]] || continue
    grep -q $'\r' "$f" && crlf="$crlf $f"
  done
  if [[ -n "$crlf" ]]; then
    echo "ci-linux-docker.sh: CRLF line endings in:$crlf" >&2
    echo "  These cannot be STARTED here - the CR rides the shebang. The" >&2
    echo "  checkout predates the *.sh / *.py pins in .gitattributes, and a" >&2
    echo "  git attribute applies only when a file is CHECKED OUT, so these" >&2
    echo "  kept the CRLF they were cloned with." >&2
    echo "  Re-check them out once, from the repo root:" >&2
    echo "      rm -f scripts/*.sh scripts/*.py scripts/lint/*.py && git checkout -- scripts   (bash)" >&2
    echo "      Remove-Item scripts\\*.sh,scripts\\*.py,scripts\\lint\\*.py; git checkout -- scripts  (PowerShell)" >&2
    echo "  Nothing is committed and no content changes - the files are already" >&2
    echo "  LF in git, it is only the working copy that is not. Deleting first" >&2
    echo "  is what forces the re-checkout: git sees no difference to restore," >&2
    echo "  because its own copy already matches after the CRLF is stripped." >&2
    exit 1
  fi

  run_cli_checks() {
    # nse_cli against the committed reference scenario (Phase 9 G1-D10):
    # validate, print-idempotence (byte for byte), and a short real run. Run
    # from BOTH jobs, matching ci.yml - build-test is the only job that exists
    # on macOS and Windows, and those are the platforms the byte comparison is
    # there for.
    echo "::: nse_cli (examples/cask.nse) :::"
    "$1/cli/nse_cli" validate examples/cask.nse
    "$1/cli/nse_cli" print examples/cask.nse | diff - examples/cask.nse
    "$1/cli/nse_cli" run examples/cask.nse --histories 20 --quiet > /dev/null
  }

  run_build_test() {
    echo "::: build-test (Release, -Werror, engine+app+tests) :::"
    cmake -B "$DIR_MAIN" -DCMAKE_BUILD_TYPE=Release -DNSE_WERROR=ON
    cmake --build "$DIR_MAIN" --config Release --parallel "$N"
    ctest --test-dir "$DIR_MAIN" -C Release --output-on-failure --parallel "$N"
    run_cli_checks "$DIR_MAIN"
  }

  run_cross_thread_csv() {
    # V-P9a AT THE PROCESS LEVEL (Phase 9 G2-D13): the committed scenario run
    # at --threads 1 and --threads 4, everything else identical, must emit
    # byte-identical CSVs. The arms, the comparison set, the exclusions and the
    # "not empty, not all zeros" assertions live in the script - one definition
    # over the five files this step exists in, since `ci parity` compares job
    # NAMES and never a job's body. ~16 s (11.5 s + 4.1 s, 4-core x86-64).
    echo "::: cross-thread-count CSV comparison (--threads 1 vs 4) :::"
    # Relative to the repository root, which the container half runs in
    # (/work, the bind mount), exactly as run_cli_checks above is. The script
    # resolves them - it runs the CLI in a working directory of its own.
    cmake -DNSE_CLI="$1/cli/nse_cli" \
          -DNSE_CASK=examples/cask.nse \
          -DWORKDIR="$1/cross-thread-csv" \
          -P scripts/check_cross_thread_csv.cmake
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
    # ci.yml's app-smoke step for step. `--autorun` starts a real run through
    # the same start() the Run button calls; the app prints a frame-coverage
    # line per panel at exit (calls AND bodies - ImGui skips a docked window
    # that is not the selected tab, so a count of calls alone would come back
    # green over panels that drew nothing). `--frames` stays the HARD BOUND and
    # --autorun never extends it: exit 0 whether the run finished or not. THE
    # COVERAGE IS ASSERTED BY THE BINARY (G5f-D1): a panel that never drew in
    # the docked layout is a stderr line and exit 1 from app/src/main.cpp, so
    # this body holds no grep and stays byte-for-byte ci.yml's.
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
    # tracks-enabled COPY of the cask at 8 histories and waits 400 frames for
    # it, and `--require-drawn` makes the BINARY exit 1 unless that run's tracks
    # and its dose slice both reached the renderer. The fixture, its four rules
    # and the arithmetic live in the script, once, since `ci parity` compares
    # job NAMES and never a body. It runs LAST, so it meets the layout the three
    # before it left. Paths relative to the repository root, which the container
    # half runs in, exactly as the CSV comparison above is.
    LIBGL_ALWAYS_SOFTWARE=1 cmake -DNSE_APP="$DIR_MAIN/app/nse_app" \
          -DNSE_CLI="$DIR_MAIN/cli/nse_cli" \
          -DNSE_CASK=examples/cask.nse \
          -DWORKDIR="$DIR_MAIN/draws-result" \
          "-DLAUNCHER=xvfb-run;-a" \
          -P scripts/check_app_draws_result.cmake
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
    #           formatters (.clang-format and tools/data_pipeline/pyproject.toml
    #           each say why the version is part of the style). format.sh
    #           REFUSES a wrong one, so green here means the pinned pair ran.
    #   LINT    the rule set pyproject NAMES, not ruff's version-dependent
    #           defaults. The data pipeline is Phase 0's project gate; since
    #           Phase 10 P2 this is no longer the only automated check it has -
    #           the `pipeline` job below runs its pytest suite. scripts/lint
    #           gets that same
    #           rule set from scripts/lint/.ruff.toml, which extends the
    #           pipeline's pyproject rather than restating it.
    #   THREADS the engine still declares no shared mutable state (plan.txt D16
    #           / plan_finished.txt G2-D1(b)), asked of clang's AST rather than
    #           of the source
    #           text. The image carries libclang and clang for it (see
    #           docker/Dockerfile), which is also what the sanitiser leg builds
    #           with.
    scripts/format.sh --check
    echo "==> ruff check tools/data_pipeline scripts/lint scripts/fetch_data.py"
    ruff check tools/data_pipeline scripts/lint scripts/fetch_data.py
    # ONE CALL, and which three drivers that is - cheapest first, stopping at
    # the first failure - is that file's business rather than this one's. The
    # same call is in ci.yml and ci-linux.sh, which is what stops the three
    # copies of a command list drifting apart while `ci parity`, which compares
    # job NAMES, stays green.
    scripts/lint/check_thread_safety_all.py
  }

  run_pipeline() {
    echo "::: pipeline (the offline data pipeline's own pytest suite) :::"
    # Phase 0 is a PROJECT GATE (CLAUDE.md) - tools/data_pipeline is the ONE
    # place raw ENDF-6/ACE/HDF5 is ever read - and before Phase 10 P2 it was
    # verified by whoever remembered to type `pytest`. This is future_work.txt
    # FW-1 Part B.
    #
    # THE JOB BODY IS ONE COMMAND AND ASSERTS NOTHING ITSELF. How many cases
    # must pass, and which skip reasons are legitimate, are asserted by the
    # SUITE (tools/data_pipeline/tests/conftest.py), so they fire on an ordinary
    # `pytest` too and the five copies of this command have no rule in them to
    # drift apart.
    #
    # A STALE IMAGE IS REFUSED RATHER THAN MYSTERIOUS, and this is the check
    # worth having: the host half below builds the image only when it is
    # MISSING or --rebuild-image is given, so every developer holding an image
    # built before numpy and pytest were added to docker/Dockerfile - or before
    # openmc was, at Phase 10 P4a - would otherwise get `No module named ...`
    # or a refusal naming a pip install the container cannot do, from a job
    # that is perfectly correct. THE SAME HOLDS FOR A PIN THAT MOVED: an image
    # built at P4a has numpy 1.26.4, imports everything, and would reach
    # run_suite.py's refusal with its conda remedy. So this asks run_suite.py's
    # own reader for the pins and compares the PACKAGES only - not the
    # interpreter, whose refusal below is the right one (a rebuild cannot fix
    # an ubuntu bump that brings 3.13; docker/Dockerfile has to change).
    python3 - >/dev/null 2>&1 <<'PY' || {
import sys
sys.path.insert(0, "tools/data_pipeline/tests")
import run_suite as rs
pins = rs.declared(rs.PYPROJECT.read_text(encoding="utf-8"))
want = {"numpy": pins.numpy, "openmc": pins.openmc, "endf": pins.endf}
stale = any(rs._installed(n) != v for n, v in want.items())
sys.exit(1 if stale or rs._installed("pytest") is None else 0)
PY
      echo "ci-linux-docker.sh: this image predates the pipeline job's current" >&2
      echo "  environment - a package is missing or not at the version" >&2
      echo "  tools/data_pipeline/pyproject.toml pins. Rebuild it once:" >&2
      echo "      scripts/ci-linux-docker.sh --rebuild-image" >&2
      echo "  (still refused after that: docker/Dockerfile's pins are out of" >&2
      echo "  step with pyproject.toml)" >&2
      exit 1
    }
    # EVERYTHING ELSE ABOUT THE ENVIRONMENT is tools/data_pipeline/tests/
    # run_suite.py's, shared with every other runner and ci.yml (Phase 10
    # P3-D5): the interpreter against the range pyproject.toml declares - which
    # is what catches the docker/Dockerfile ubuntu bump that brings python 3.13
    # - numpy, openmc and endf against their pins, and the one line saying what
    # ran. It also puts
    # the tree on PYTHONPATH rather than installing: the container has no
    # network to fetch a build backend with, and an editable install would
    # write egg-info into the bind-mounted tree and then vanish with the
    # container.
    python3 tools/data_pipeline/tests/run_suite.py
  }

  for job in $JOBS; do
    case "$job" in
      build-test)      run_build_test ;;
      engine-headless) run_engine_headless ;;
      app-smoke)       run_app_smoke ;;
      debug-build)     run_debug_build ;;
      lint)            run_lint ;;
      pipeline)        run_pipeline ;;
      *) echo "ci-linux-docker.sh: unknown job '$job'" >&2; exit 2 ;;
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
    # The WHOLE header block, found rather than numbered. A line range is what
    # this help has already got wrong twice: it once stopped at 31, one line
    # before "# Options:", hiding the two flags only this runner has; and it
    # stopped mid-option again the moment the header grew. The rule "print the
    # comment block, stop at the first line that is not one" cannot drift,
    # because it is stated in terms of the thing it is describing. (The sibling
    # runners still use ranges; they are shorter and have not moved.)
    -h|--help)
      awk 'NR == 1 { next } /^#/ { sub(/^# ?/, ""); print; next } { exit }' \
        "${BASH_SOURCE[0]}"
      exit 0 ;;
    # Job selectors (with friendly aliases).
    build-test|test)          SELECTED+=(build-test) ;;
    engine-headless|headless) SELECTED+=(engine-headless) ;;
    app-smoke|smoke)          SELECTED+=(app-smoke) ;;
    debug-build|debug)        SELECTED+=(debug-build) ;;
    lint|fmt|format)          SELECTED+=(lint) ;;
    pipeline|pytest)          SELECTED+=(pipeline) ;;
    *) echo "ci-linux-docker.sh: unknown option/job '$1' (try --help)" >&2; exit 2 ;;
  esac
  shift
done

# Default: run every job, in CI order.
if [[ ${#SELECTED[@]} -eq 0 ]]; then
  SELECTED=(build-test engine-headless app-smoke debug-build lint pipeline)
fi

command -v docker >/dev/null 2>&1 || { echo "ci-linux-docker.sh: docker not found on PATH" >&2; exit 1; }

# Build the image if it's missing or a rebuild was requested.
if [[ "$REBUILD" -eq 1 ]] || ! docker image inspect "$IMAGE" >/dev/null 2>&1; then
  echo "==> building image '$IMAGE'"
  docker build ${PLATFORM_ARGS[@]+"${PLATFORM_ARGS[@]}"} -t "$IMAGE" -f "${REPO_ROOT}/docker/Dockerfile" "${REPO_ROOT}/docker"
fi

echo "==> running jobs in container: ${SELECTED[*]}"
# Bind-mount the repo read-write so the container build dirs (build-ci/*)
# persist on the host between runs -> incremental, deps fetched only once.
docker run --rm ${PLATFORM_ARGS[@]+"${PLATFORM_ARGS[@]}"} \
  -v "${REPO_ROOT}:/work" \
  -w /work \
  -e NSE_IN_CI_CONTAINER=1 \
  -e "JOBS=${SELECTED[*]}" \
  -e "CLEAN=${CLEAN}" \
  "$IMAGE" \
  bash scripts/ci-linux-docker.sh
