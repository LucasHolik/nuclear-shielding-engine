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

## `ci-local.sh` — run the GitHub Linux CI jobs locally, in Docker

Reproduces every `ubuntu-latest` CI job (`build-test`, `engine-headless`,
`app-smoke`, `debug-build`) inside one Ubuntu container, so you can gate a push
locally instead of spending GitHub minutes. See **`../docker/README.md`** for
usage, the job table, and caveats (the short version: Linux is fully covered
here, macOS is covered natively by `build.sh --werror`, and Windows is the one
leg that still needs the GitHub runner).

```sh
./scripts/ci-local.sh            # all four Linux jobs
./scripts/ci-local.sh smoke      # just one (aliases accepted)
./scripts/ci-local.sh --help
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
