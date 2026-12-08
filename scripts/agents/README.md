# scripts/agents/

Scripts for **coding agents working in a cloud container**, not for people's
own machines or for CI. Today that is one script: the environment setup.

Nothing here is a CI job. `ci parity` reads `scripts/ci-*` and
`scripts/sanitiser/*` only, so this directory is outside the parity check by
construction, and a script here must never become the only place a check runs.

## `setup-cloud-env.sh` - prepare a cloud container for this repo

A Claude Code on the web container starts as a stock Ubuntu 24.04 image with a
fresh clone. Several things the CI jobs need are missing there: GLFW's build
deps, clang's sanitiser runtimes, the processed nuclear-data binaries
(`data/processed/*.bin`, fetched from GitHub Releases), and the pinned formatter
versions. This script installs everything
[`ci-linux.sh`](../ci-linux.sh) lists as its prerequisites, so every Linux CI
job (`build-test`, `engine-headless`, `app-smoke`, `debug-build`, `lint`,
`pipeline`) can run.

```sh
scripts/agents/setup-cloud-env.sh            # in a Claude Code cloud session
scripts/agents/setup-cloud-env.sh --force    # any other disposable container
```

### When to run it

**Once per container, before the first build or test.** It is a manual step,
not a start-up hook: nothing runs it automatically. What it installs lasts as
long as the container does, so a reused or resumed session that already ran
it does not need it again. When unsure, run it anyway. It is idempotent: when
everything is already present it changes nothing and finishes in about a
second.

A sign that it has not been run: `format.sh` refuses clang-format 18 or
ruff 0.15, `data/processed/*.bin` are missing, or the
configure step cannot find the X11/Wayland headers.

### What it does

1. **Refuses to run outside a cloud session** unless given `--force`. It
   installs system packages as root and pip packages with
   `--break-system-packages`, which is fine in a disposable container and not
   on a workstation. "Cloud session" means `CLAUDE_CODE_REMOTE=true`, which
   Claude Code on the web sets.
2. **Installs missing apt packages**: the toolchain, GLFW's build deps, xvfb
   and software GL, and clang + `libclang-rt-dev`. Packages already
   present are skipped, and apt is not run at all when nothing is missing.
3. **Fetches and verifies the nuclear-data binaries** (`python3 scripts/fetch_data.py`, writing `data/processed/*.bin`).
4. **Installs the pinned Python tools**: `clang-format==22.1.8`,
   `ruff==0.16.1`, `libclang==18.1.1`, plus the `typst` package for
   rebuilding the physics write-up ([`AGENTS.md`](../../AGENTS.md): the network policy blocks the
   Typst release binary).
5. **Builds `.venv` for the `pipeline` job** (gitignored): Ubuntu's
   `/usr/bin/python3.12` with `pip install -e "tools/data_pipeline[test]"` -
   the package's whole dependency set, openmc included, which installs with
   no compiler since Phase 10 P4a. A venv because the package declares one
   Python, 3.12, and the image's `python3` is another. Skipped when the venv
   already passes `run_suite.py`'s own environment check. Run the job with
   `PYTHON=.venv/bin/python scripts/ci-linux.sh pipeline`.
6. **Makes the pinned formatters the ones on `PATH`.** The Claude Code image
   ships a `uv`-managed ruff 0.15 in `~/.local/bin`, which comes before the
   pip scripts directory, so the script moves that uv tool to 0.16.1. It then
   checks the `clang-format` and `ruff` that `PATH` finds first. If either is
   still wrong, it prints the `CLANG_FORMAT=` / `RUFF=` settings `format.sh`
   accepts instead.

### What it deliberately does not do

- **Build anything.** A full Release build (engine, app and tests) takes a few
  minutes on the 4-core cloud container, and not every task needs one.
- **Edit shell start-up files.** An exported variable would only reach the
  script's own shell. `~/.bashrc` returns early for the non-interactive
  shells agents run commands in, so fixing `PATH` order at the source is the
  only change that reaches every later command.

### Keeping it in step

The pinned versions appear here, in `docker/Dockerfile`, in `.clang-format`
and in `tools/data_pipeline/pyproject.toml`. When a pin moves, move it here
too. A stale pin is not silent: `format.sh` and
`tools/data_pipeline/tests/run_suite.py` refuse the wrong version, so the
first `lint` or `pipeline` run says so.
