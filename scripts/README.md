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
  custom bracing). Applied under `engine/`, `app/`, and `tests/`.
- **Python** → `ruff format` using `tools/data_pipeline/pyproject.toml`
  (`[tool.ruff]`, PEP-8 **4-space** indent). Applied under `tools/data_pipeline/`.

```sh
./scripts/format.sh            # format everything in place
./scripts/format.sh --check    # don't write; nonzero exit if anything differs
./scripts/format.sh --cpp      # C++ only    (--py for Python only)
./scripts/format.sh --help
```

`--check` is the CI/pre-push gate — it reports unformatted files without editing,
and it is what the `lint` job runs.

**Both formatter versions are PINNED**, because a formatter's version is part of
the style: two clang-format majors reading one `.clang-format` produce different
bytes. `format.sh` refuses a wrong one rather than reformatting the tree to it.
The versions live with the styles they belong to (`.clang-format`,
`tools/data_pipeline/pyproject.toml`), and the pip wheels are the same binary on
every OS — including Windows on ARM, where the system package managers are the
problem:

```sh
pip install clang-format==22.1.8 ruff==0.16.1
```

A system `clang-format` 22 or `ruff` 0.16 does just as well; the pin is on the
version, not the install route. `CLANG_FORMAT=<path>` and `RUFF=<path>` pick a
binary that isn't on `PATH`.

## `ci-linux.sh` — run the Linux CI jobs natively on Linux

Runs the five `ubuntu-latest` CI jobs (`build-test`, `engine-headless`,
`app-smoke`, `debug-build`, `lint`) **directly on a Linux host** — no Docker, no image
build, no bind-mount — so it's the fastest way to gate a push when you're
already on Linux. Build dirs are `build-ci/linux*`, separate from your dev
trees. The `app-smoke` job is headless (xvfb + software GL), so it works over
SSH or in a TTY; it needs `xvfb` and `libgl1-mesa-dri` installed (the script's
`--help` prints the full apt line). The `lint` job needs the two pinned
formatters above — the container runner carries them in the image instead, which
is the one job where a native run can differ from CI by version.

```sh
./scripts/ci-linux.sh             # all five Linux jobs, natively
./scripts/ci-linux.sh test debug  # a subset (aliases accepted)
./scripts/ci-linux.sh --clean     # hermetic: fresh configure + re-fetch
./scripts/ci-linux.sh --help
```

## `ci-linux-docker.sh` — run the Linux CI jobs in a Docker container

Reproduces the same five jobs inside one Ubuntu container, so you can gate a
push from **any** host — Mac, Windows, or Linux — in CI's exact pinned
`ubuntu:24.04` environment. Slower to start than `ci-linux.sh` (it builds an
image the first time) but host-independent. See **`../docker/README.md`** for
usage, the job table, and caveats.

```sh
./scripts/ci-linux-docker.sh          # all five Linux jobs
./scripts/ci-linux-docker.sh smoke    # just one (aliases accepted)
./scripts/ci-linux-docker.sh --help
```

Cross-platform coverage: **Linux** natively (`ci-linux.sh`) or in a container
(`ci-linux-docker.sh`), **macOS** with `ci-mac.sh` natively on a Mac, and
**Windows** with `ci-windows.bat` natively on a Windows machine — the native
mac/windows scripts exist because neither OS can run in Docker from a Mac
(macOS containers don't exist; Windows containers need a Windows host). With no
Windows machine at hand, the GitHub `workflow_dispatch` run remains the Windows
backstop.

## `ci-mac.sh` — run the CI jobs natively on macOS

No Docker involved — and deliberately so: there are no macOS containers, and
native is higher fidelity anyway (Apple clang + libc++ + real GL is exactly the
combination that has caught bugs the Linux jobs are structurally blind to:
libc++-only link errors, newer-CMake test discovery). Runs all four macOS jobs
natively: `build-test` (Release + `-Werror`), `engine-headless`, `debug-build`
— the three ci.yml runs on macOS — plus `app-smoke` (a real window opens for 60
frames, so it needs a logged-in GUI session), which ci.yml declares as a
local-only macOS gap. `lint` is ubuntu-only and so is not here. Build dirs are
`build-ci/mac*`, separate from your dev trees.

```sh
./scripts/ci-mac.sh              # all four jobs, natively
./scripts/ci-mac.sh test debug   # a subset (same aliases as the other ci-* scripts)
./scripts/ci-mac.sh --clean      # hermetic: fresh configure + re-fetch
./scripts/ci-mac.sh --help
```

## `ci-windows.bat` — run the CI jobs natively on Windows (MSVC)

Run **on a Windows machine** with Visual Studio ("Desktop development with
C++") and CMake on `PATH` — Windows containers require a Windows host, so this
cannot run in Docker from a Mac. Reproduces the `windows-latest` CI leg
(`build-test`: Release + `/WX`) plus `debug-build` (sharing one
multi-config build tree) and `engine-headless`. Build dirs are
`build-ci\win*`. There is no app-smoke job (CI doesn't run one on Windows
either); smoke by hand with `build-ci\win\app\Release\nse_app.exe --frames 60`.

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
