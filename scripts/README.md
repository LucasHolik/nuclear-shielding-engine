# scripts/

Developer helper scripts. Portable across macOS and Linux (POSIX tools, bash
3.2-safe — runs on Apple's stock `/bin/bash` as well as Linux bash 4/5).

## `build.sh` — configure, build, and test in one step

One-shot wrapper around the flow in the top-level README: **configure
(CMake/FetchContent) → build (parallel) → ctest**. It builds out-of-source
(`build*/` is gitignored), locates the repo root itself (run it from anywhere),
and uses **all CPU cores** by default (`nproc` on Linux, `sysctl -n hw.ncpu`
on macOS).

```sh
./scripts/build.sh                    # Release, engine + app + tests, all cores
./scripts/build.sh --debug            # Debug: assertions on (energy-conservation audit)
./scripts/build.sh --no-app           # engine + tests only; no GUI deps fetched
./scripts/build.sh --clean --werror   # fresh, warnings-as-errors (matches CI)
./scripts/build.sh --run              # build, then launch the GUI app
./scripts/build.sh --help             # full option list
```

| Option              | Effect                                                                                         |
| ------------------- | ---------------------------------------------------------------------------------------------- |
| `-d, --debug`       | Debug build (assertions on, incl. per-history energy-conservation audit). Uses `build-debug/`. |
| `-r, --release`     | Release build (default).                                                                       |
| `--no-app`          | Engine + tests only (`-DNSE_BUILD_APP=OFF`); GUI deps are never fetched.                       |
| `--no-tests`        | Skip building/running the Catch2 suite.                                                        |
| `--werror`          | Warnings-as-errors (`-DNSE_WERROR=ON`), as CI runs.                                            |
| `-c, --clean`       | Delete the build dir first (fresh configure + re-fetch).                                       |
| `-j, --jobs N`      | Parallel job count (default: all cores).                                                       |
| `-b, --build-dir D` | Build directory (default: `build`, or `build-debug` for `--debug`).                            |
| `--run`             | Launch the GUI app after a successful build.                                                   |
| `-v, --verbose`     | Verbose compiler command lines.                                                                |

Exit status is nonzero if any step (configure/build/test) fails.

## `format.sh` — format all source in place (the repo's "prettier")

Runs both formatters from their committed configs, so a plain
`./scripts/format.sh` normalises the whole tree the same way on every machine:

- **C++** → `clang-format` using `.clang-format` (LLVM base, **2-space** indent,
  custom bracing). Applied under `engine/`, `app/`, and `tests/`; the legacy
  prototype (`cpp/`, root `main.cpp`) is left untouched.
- **Python** → `ruff format` using `tools/data_pipeline/pyproject.toml`
  (`[tool.ruff]`, PEP-8 **4-space** indent). Applied under `tools/data_pipeline/`.

```sh
./scripts/format.sh            # format everything in place
./scripts/format.sh --check    # don't write; nonzero exit if anything differs
./scripts/format.sh --cpp      # C++ only    (--py for Python only)
./scripts/format.sh --help
```

`--check` is the CI/pre-push gate — it reports unformatted files without editing.
The formatters aren't fetched by the build; install them once.
`clang-format`: `brew install clang-format` (or `apt-get install clang-format`).
`ruff`: `pipx install ruff` (global, reusable), or get it with the pipeline's
dev extra — `pip install -e 'tools/data_pipeline[dev]'`.

## `ci-local.sh` — run the GitHub Linux CI jobs locally, in Docker

Reproduces every `ubuntu-latest` CI job (`build-test`, `engine-headless`,
`app-smoke`, `debug-build`) inside one Ubuntu container, so you can gate a push
locally instead of spending GitHub minutes. See **`../docker/README.md`** for
usage, the job table, and caveats.

Cross-platform coverage in one line: **Linux** here (Docker), **macOS** with
`ci-mac.sh` natively on a Mac, **Windows** with `ci-windows.bat` natively on a
Windows machine — the two native scripts exist because neither OS can run in
Docker from a Mac (macOS containers don't exist; Windows containers need a
Windows host). With no Windows machine at hand, the GitHub `workflow_dispatch`
run remains the Windows backstop.

```sh
./scripts/ci-local.sh            # all four Linux jobs
./scripts/ci-local.sh smoke      # just one (aliases accepted)
./scripts/ci-local.sh --help
```

## `ci-mac.sh` — run the CI jobs natively on macOS

No Docker involved — and deliberately so: there are no macOS containers, and
native is higher fidelity anyway (Apple clang + libc++ + real GL is exactly the
combination that has caught bugs the Linux jobs are structurally blind to:
libc++-only link errors, newer-CMake test discovery). Runs the macOS CI leg
plus the three ubuntu-only jobs, all natively: `build-test` (Release +
`-Werror`), `engine-headless`, `app-smoke` (a real window opens for 60 frames —
needs a logged-in GUI session), and `debug-build`. Build dirs are
`build-ci-mac*`, separate from your dev trees.

```sh
./scripts/ci-mac.sh              # all four jobs, natively
./scripts/ci-mac.sh test debug   # a subset (same aliases as ci-local.sh)
./scripts/ci-mac.sh --clean      # hermetic: fresh configure + re-fetch
./scripts/ci-mac.sh --help
```

## `ci-windows.bat` — run the CI jobs natively on Windows (MSVC)

Run **on a Windows machine** with Visual Studio ("Desktop development with
C++") and CMake on `PATH` — Windows containers require a Windows host, so this
cannot run in Docker from a Mac. Reproduces the `windows-latest` CI leg
(`build-test`: Release + `/WX`) plus `debug-build` (sharing one
multi-config build tree) and `engine-headless`. Build dirs are
`build-ci-win*`. There is no app-smoke job (CI doesn't run one on Windows
either); smoke by hand with `build-ci-win\app\Release\nse_app.exe --frames 60`.

```bat
scripts\ci-windows.bat            :: build-test + engine-headless + debug-build
scripts\ci-windows.bat test       :: a subset (test / headless / debug)
scripts\ci-windows.bat --clean
scripts\ci-windows.bat --help
```

### Caveats

- **First configure needs network.** FetchContent downloads the pinned
  GLFW/ImGui/ImPlot/Catch2 the first time a build dir is configured, then
  caches them under `build*/_deps`. `--clean` re-fetches; `--no-app` skips the
  GUI downloads entirely (only Catch2).
- **Linux GUI build deps** (for the app) are system packages, not fetched —
  see _Prerequisites_ in the top-level README. `--no-app` needs none of them.
- **Debug and Release use separate build dirs** (`build-debug/` vs `build/`) so
  a single-config generator doesn't reconfigure the whole tree when you switch.
- **Data binaries are not regenerated here** — `data/processed/*.bin` is a
  committed, regenerable cache validated by `ctest` (SHA-256). Regenerate via
  the offline Python pipeline in `tools/data_pipeline/`, not this script.
- **`--run` needs a display.** For a headless smoke check use
  `./build/app/nse_app --frames N` instead.
