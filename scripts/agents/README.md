# scripts/agents/

Scripts run **by coding agents' tooling**, not by people or CI. Today that is
one script: the start-up hook for Claude Code on the web.

Nothing here is a CI job. `ci parity` reads `scripts/ci-*` and
`scripts/sanitiser/*` only, so this directory is outside the parity check by
construction, and a script here must never become the only place a check runs.

## `session-start.sh` — prepare a Claude Code cloud session

Claude Code on the web starts each session in a fresh Ubuntu 24.04 container
with a fresh clone. This hook brings that container up to what
[`ci-linux.sh`](../ci-linux.sh) lists as its prerequisites, so every Linux CI
job (`build-test`, `engine-headless`, `app-smoke`, `debug-build`, `lint`,
`pipeline`) can run in the session without further setup.

It is registered in [`.claude/settings.json`](../../.claude/settings.json) as a
`SessionStart` hook. That file has to live under `.claude/`, because that is
where Claude Code looks for it; the script it points to lives here.

### What it does

1. **Exits at once unless `CLAUDE_CODE_REMOTE=true`**, so it never touches a
   developer's own machine.
2. **Installs missing apt packages**: the toolchain, GLFW's build deps, xvfb
   and software GL, clang + `libclang-rt-dev`, and `git-lfs`. Packages already
   present are skipped, and apt is not run at all when nothing is missing.
3. **Fetches the Git LFS objects** (`data/processed/*.bin`). Without this the
   data binaries are pointer files and the tests that need data fail.
4. **Installs the pinned Python tools**: `clang-format==22.1.8`,
   `ruff==0.16.1`, `libclang==18.1.1`, `numpy==1.26.4`, `pytest`, plus the
   `typst` package for rebuilding the physics write-up (CLAUDE.md: the network
   policy blocks the Typst release binary). No `openmc`, for the reason
   [`docker/Dockerfile`](../../docker/Dockerfile) gives.
5. **Sets `CLANG_FORMAT`, `RUFF` and `PYTHON` for the session** through
   `$CLAUDE_ENV_FILE`. The container image has older copies of both formatters
   (apt's clang-format 18, a ruff 0.15 in `~/.local/bin`) ahead of the pinned
   ones on `PATH`, and `format.sh` refuses the wrong version, so the variables
   point at the pinned binaries explicitly.

It is idempotent and non-interactive: a second run finds everything installed
and takes a couple of seconds.

### What it deliberately does not do

- **Build anything.** A full Release build (engine, app and tests) takes a few
  minutes on the 4-core cloud container. Running it in the hook would hold up
  every session start, including sessions that never compile.
- **Run in async mode.** The hook is synchronous, so the session only starts
  once the dependencies are there. Tests and lint can never race the install;
  the cost is a slower first start. Adding `echo '{"async": true}'` as the
  script's first output would switch it.

### Keeping it in step

The pinned versions appear here, in `docker/Dockerfile`, in `.clang-format`
and in `tools/data_pipeline/pyproject.toml`. When a pin moves, move it here
too. A stale pin is not silent: `format.sh` and
`tools/data_pipeline/tests/run_suite.py` refuse the wrong version, so the
first `lint` or `pipeline` run in a session says so.

### Running it by hand

```sh
CLAUDE_CODE_REMOTE=true scripts/agents/session-start.sh
```
