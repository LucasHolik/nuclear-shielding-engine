#!/bin/bash
#
# setup-cloud-env.sh - prepare a coding agent's cloud container for this repo.
#
# Installs what the Linux CI jobs need (scripts/ci-linux.sh's prerequisites,
# mirroring docker/Dockerfile) so builds, tests, lint and the pipeline suite
# all run. Run it BY HAND, once per container, before the first build or test;
# it is not a start-up hook. See README.md in this directory.
#
# It installs system packages as root and pip packages with
# --break-system-packages, which is right for a disposable container and wrong
# for a workstation, so it refuses to run unless it is in a Claude Code cloud
# session (CLAUDE_CODE_REMOTE=true) or is told --force.
#
# Idempotent and non-interactive: a second run finds everything present and
# takes a couple of seconds. Keep the pinned versions in step with
# docker/Dockerfile, .clang-format and tools/data_pipeline/pyproject.toml -
# scripts/format.sh and tools/data_pipeline/tests/run_suite.py refuse anything
# else.
#
# Usage:
#     scripts/agents/setup-cloud-env.sh [--force]
set -euo pipefail

FORCE=0
case "${1:-}" in
  "") ;;
  --force) FORCE=1 ;;
  -h|--help)
    awk 'NR == 1 { next } /^#/ { sub(/^# ?/, ""); print; next } { exit }' "$0"
    exit 0 ;;
  *) echo "setup-cloud-env.sh: unknown option '$1' (try --help)" >&2; exit 2 ;;
esac

if [ "${CLAUDE_CODE_REMOTE:-}" != "true" ] && [ "$FORCE" -ne 1 ]; then
  echo "setup-cloud-env.sh: not a Claude Code cloud session (CLAUDE_CODE_REMOTE" >&2
  echo "  is not 'true'). This script installs system packages as root and is" >&2
  echo "  meant for a disposable container; pass --force if this is one." >&2
  exit 2
fi

cd "$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"

# System packages: GLFW's and NFD's build deps (build-test / app-smoke),
# xvfb + software GL (app-smoke), clang + compiler-rt (thread-safety check,
# sanitiser leg). Skip apt entirely when all present.
APT_PKGS=(build-essential cmake ninja-build xorg-dev libwayland-dev
  libxkbcommon-dev wayland-protocols libdbus-1-dev pkg-config xvfb
  libgl1-mesa-dri clang libclang-rt-dev)
missing=()
for p in "${APT_PKGS[@]}"; do
  dpkg -s "$p" >/dev/null 2>&1 || missing+=("$p")
done
if [ ${#missing[@]} -gt 0 ]; then
  echo "setup-cloud-env: apt-get install ${missing[*]}"
  apt-get update -qq
  DEBIAN_FRONTEND=noninteractive apt-get install -y -qq \
    --no-install-recommends "${missing[@]}"
fi

# Fetch and verify the processed nuclear-data binaries (distributed as a GitHub
# Release asset, not tracked in git). Succeeds offline in < 1 s when all five
# binaries are already present and valid.
python3 scripts/fetch_data.py

# Pinned Python tools: the lint job's formatters and libclang bindings, and the
# typst package for rebuilding docs/physics_and_simulation.pdf.
python3 -m pip install -q --break-system-packages --root-user-action=ignore \
  clang-format==22.1.8 \
  ruff==0.16.1 \
  libclang==18.1.1 \
  typst

# The pipeline job's environment: a venv at .venv (gitignored) holding
# tools/data_pipeline's WHOLE declared dependency set, openmc included (Phase
# 10 P4a - it installs with no compiler since openmc 0.15.1). A venv rather
# than the system python3, because the package declares ONE Python, 3.12
# (P4-D1), and the Claude Code image's python3 is another; Ubuntu 24.04's own
# /usr/bin/python3.12 is the one used. The pins are read from pyproject.toml by
# pip itself, so none of them is repeated here. Skipped when the venv already
# passes run_suite.py's own environment check - the same function the job
# runs, so "ready" here means exactly what the job means by it.
PIPELINE_VENV=.venv
venv_ready() {
  [ -x "$PIPELINE_VENV/bin/python" ] && "$PIPELINE_VENV/bin/python" - <<'PY' 2>/dev/null
import platform, sys
sys.path.insert(0, "tools/data_pipeline/tests")
import run_suite
pins = run_suite.declared(run_suite.PYPROJECT.read_text(encoding="utf-8"))
have = {n: run_suite._installed(n) for n in ("numpy", "pytest", "openmc", "endf")}
sys.exit(1 if run_suite.environment_complaints(
    tuple(sys.version_info[:3]), have, pins, platform.system()) else 0)
PY
}
if ! venv_ready; then
  echo "setup-cloud-env: building $PIPELINE_VENV for the pipeline job"
  /usr/bin/python3.12 -m venv "$PIPELINE_VENV"
  "$PIPELINE_VENV/bin/pip" install -q --only-binary=:all: \
    -e "tools/data_pipeline[test]"
fi

# The pinned formatters must be the FIRST ones on PATH, because format.sh and
# the CI runners call plain `clang-format` / `ruff` and refuse a wrong version.
# The Claude Code image puts ~/.local/bin (where uv installs a ruff 0.15 tool)
# ahead of the pip scripts directory, so bring a uv-managed ruff to the pin
# with uv itself rather than editing PATH: an exported variable would reach
# only this script's own shell, not the agent's later commands.
if command -v uv >/dev/null 2>&1 && uv tool list 2>/dev/null | grep -q '^ruff '; then
  uv tool list 2>/dev/null | grep -q '^ruff v0\.16\.1$' ||
    uv tool install --quiet --force ruff==0.16.1
fi

# Then say plainly if either still resolves to the wrong version, with the
# variables format.sh accepts as the way round it.
SCRIPTS_DIR="$(python3 -c 'import sysconfig; print(sysconfig.get_path("scripts"))')"
ok=1
clang-format --version 2>/dev/null | grep -q 'version 22\.1\.8' || ok=0
ruff --version 2>/dev/null | grep -q '^ruff 0\.16\.1$' || ok=0
if [ "$ok" -ne 1 ]; then
  echo "setup-cloud-env: WARNING - the first clang-format / ruff on PATH is not" >&2
  echo "  the pinned version. Run the lint job with:" >&2
  echo "    CLANG_FORMAT=${SCRIPTS_DIR}/clang-format RUFF=${SCRIPTS_DIR}/ruff" >&2
fi

echo "setup-cloud-env: environment ready"
echo "  (the pipeline job: PYTHON=$PIPELINE_VENV/bin/python scripts/ci-linux.sh pipeline)"
