#!/bin/bash
#
# SessionStart hook for Claude Code on the web: installs what the Linux CI jobs
# need (scripts/ci-linux.sh's prerequisites, mirroring docker/Dockerfile) so
# builds, tests, lint and the pipeline suite all run in a remote session.
# Registered in .claude/settings.json; see README.md in this directory.
#
# Remote sessions only; idempotent; non-interactive. Keep the pinned versions
# in step with docker/Dockerfile, .clang-format and
# tools/data_pipeline/pyproject.toml - scripts/format.sh and
# tools/data_pipeline/tests/run_suite.py refuse anything else.
set -euo pipefail

if [ "${CLAUDE_CODE_REMOTE:-}" != "true" ]; then
  exit 0
fi

cd "${CLAUDE_PROJECT_DIR:-$(git rev-parse --show-toplevel)}"

# System packages: GLFW's build deps (build-test / app-smoke), xvfb + software
# GL (app-smoke), clang + compiler-rt (thread-safety check, sanitiser leg),
# git-lfs (the committed data binaries). Skip apt entirely when all present.
APT_PKGS=(build-essential cmake ninja-build xorg-dev libwayland-dev
  libxkbcommon-dev wayland-protocols xvfb libgl1-mesa-dri clang
  libclang-rt-dev git-lfs)
missing=()
for p in "${APT_PKGS[@]}"; do
  dpkg -s "$p" >/dev/null 2>&1 || missing+=("$p")
done
if [ ${#missing[@]} -gt 0 ]; then
  echo "session-start: apt-get install ${missing[*]}"
  apt-get update -qq
  DEBIAN_FRONTEND=noninteractive apt-get install -y -qq \
    --no-install-recommends "${missing[@]}"
fi

# The committed data binaries are LFS objects; without them the tests and the
# pipeline suite see pointer files.
git lfs install --local >/dev/null
git lfs pull

# Pinned Python tools: the lint job's formatters and libclang bindings, the
# pipeline job's numpy + pytest (no openmc - see docker/Dockerfile), and the
# typst package for rebuilding docs/physics_and_simulation.pdf.
python3 -m pip install -q --break-system-packages --root-user-action=ignore \
  clang-format==22.1.8 \
  ruff==0.16.1 \
  libclang==18.1.1 \
  numpy==1.26.4 \
  pytest \
  typst

# Older clang-format / ruff binaries elsewhere on PATH (apt's clang-format 18,
# a ~/.local ruff) can shadow the pinned ones; point format.sh and the CI
# runners at the ones just installed.
SCRIPTS_DIR="$(python3 -c 'import sysconfig; print(sysconfig.get_path("scripts"))')"
if [ -n "${CLAUDE_ENV_FILE:-}" ]; then
  {
    echo "export CLANG_FORMAT=\"${SCRIPTS_DIR}/clang-format\""
    echo "export RUFF=\"${SCRIPTS_DIR}/ruff\""
    echo "export PYTHON=python3"
  } >>"$CLAUDE_ENV_FILE"
fi

echo "session-start: environment ready"
