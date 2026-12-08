# `scripts/`

Developer helper scripts for building, testing, fetching nuclear data, formatting,
and running local CI:

- **`.sh` (Linux and macOS):** POSIX tools, bash 3.2-safe (works with Apple's stock `/bin/bash`).
- **`.bat` (Windows):** Native `cmd` counterparts (`build.bat`, `build_and_test.bat`,
  `ci-windows.bat`, `ci-linux-docker.bat`, `thread-safety-docker.bat`,
  `sanitiser\sanitise-linux-docker.bat`).
- **`.py` (Cross-platform Python):** [`fetch_data.py`](fetch_data.py) and
  [`lint/`](lint/README.md).

## Script index

| Task | Linux / macOS | Windows |
| --- | --- | --- |
| Fetch / verify `data/processed/*.bin` | `python3 scripts/fetch_data.py` | `python scripts\fetch_data.py` |
| Configure + build only | `build.sh` | `build.bat` |
| Configure + build + `ctest` | `build_and_test.sh` | `build_and_test.bat` |
| Format / `--check` C++ & Python | `format.sh` | via `ci-linux-docker.bat lint` |
| Linux CI jobs, natively | `ci-linux.sh` | - |
| Linux CI jobs, container ([`docker/`](../docker/README.md)) | `ci-linux-docker.sh` | `ci-linux-docker.bat` |
| macOS CI jobs, natively | `ci-mac.sh` (Mac) | - (needs a Mac) |
| Windows CI jobs, natively (MSVC) | - | `ci-windows.bat` |
| AST thread-safety checks ([`lint/`](lint/README.md)) | `lint/check_thread_safety_all.py` (Linux) / `thread-safety-docker.sh` | `thread-safety-docker.bat` |
| Sanitiser leg ([`sanitiser/`](sanitiser/README.md)) | `sanitiser/sanitise-linux.sh` (`--docker` on Mac) | `sanitiser/sanitise-linux-docker.bat` |
| Cloud agent container setup | [`agents/setup-cloud-env.sh`](agents/README.md) | - |

---

## `build.sh` / `build_and_test.sh` and `build.bat` / `build_and_test.bat`

Configure (CMake + FetchContent) and build out-of-source using all CPU cores
(`nproc` / `sysctl -n hw.ncpu` / `NUMBER_OF_PROCESSORS`). The `build_and_test.*`
wrappers delegate configure + build to `build.*` and then run `ctest`.

```sh
./scripts/build.sh                    # Release configure + build
./scripts/build_and_test.sh           # Release configure + build + ctest
./scripts/build.sh --debug --run      # Debug build (energy audit), then launch GUI
./scripts/build_and_test.sh --no-app --clean --werror
```

```bat
scripts\build.bat                     :: Release configure + build
scripts\build_and_test.bat            :: Release configure + build + ctest
scripts\build.bat --debug --run       :: Debug build, then launch GUI
scripts\build_and_test.bat --no-app --clean --werror
```

| Option | Effect |
| --- | --- |
| `-d, --debug` | Debug build (assertions on, incl. per-history energy-conservation audit). |
| `-r, --release` | Release build (default). |
| `--no-app` | Engine + CLI + tests only (`-DNSE_BUILD_APP=OFF`); GUI deps never fetched. |
| `--no-tests` | Skip building the Catch2 suite (and skip `ctest` in `build_and_test.*`). |
| `--werror` | Warnings as errors (`-DNSE_WERROR=ON`, `/WX` on MSVC). |
| `-c, --clean` | Delete the build directory first (fresh configure + re-fetch). |
| `-j, --jobs N` | Parallel job count (default: all cores). |
| `-b, --build-dir D` | Custom build directory. |
| `--run` | Launch `nse_app` after a successful build (and after `ctest` in `build_and_test.*`). |
| `-v, --verbose` | Verbose compiler command lines. |
| `-h, --help` | Show full help and exit. |

**Windows (`.bat`) differences:** Requires MSVC (*Desktop development with C++*)
and `cmake` on `PATH` (use a *Developer Command Prompt* or install CMake separately).
Because Visual Studio is a multi-config generator:
1. Release and Debug share one `build\` tree (whereas `.sh` uses `build/` vs `build-debug/`), with binaries under `build\app\Release\nse_app.exe`, `build\cli\Release\nse_cli.exe`.
2. `.bat` omits `-DCMAKE_BUILD_TYPE` (ignored by VS and warns if passed).

---

## `fetch_data.py` - nuclear-data binaries

Downloads, extracts, and SHA-256-verifies `data/processed/*.bin` (~171 MB) from the
pinned GitHub Release asset against the committed `data/processed/*.json` manifests
(Python >= 3.9 standard library only):

```sh
python3 scripts/fetch_data.py                  # fetch (default) + verify
python3 scripts/fetch_data.py --archive FILE   # install from a local .tar.gz offline
python3 scripts/fetch_data.py check            # verify existing binaries only
python3 scripts/fetch_data.py package          # build deterministic release .tar.gz
```

---

## `format.sh` - C++ and Python formatter

Runs both pinned formatters from their committed configs (refuses mismatched versions):

- **C++** (`clang-format` 22, ref `22.1.8`, `.clang-format`): `engine/`, `cli/`, `app/`, `tests/`.
- **Python** (`ruff format` 0.16, ref `0.16.1`, `tools/data_pipeline/pyproject.toml`): `tools/data_pipeline/`, `scripts/lint/`, `scripts/fetch_data.py`.

```sh
./scripts/format.sh            # format everything in place
./scripts/format.sh --check    # CI / pre-push check; nonzero if anything differs
./scripts/format.sh --cpp      # C++ only (--py for Python only)
```

Install the pinned wheels on any OS with `pip install clang-format==22.1.8 ruff==0.16.1`,
or set `CLANG_FORMAT=<path>` / `RUFF=<path>`.

---

## Local CI runners

All `ci-*` runners store isolated build trees under `build-ci/` (gitignored) and
accept `--clean` (`-c`) plus job names or aliases (`test`, `headless`, `smoke`,
`debug`, `fmt`, `pytest`).

### Cross-platform coverage

| Leg | Linux | macOS | Windows |
| --- | --- | --- | --- |
| Linux (6 jobs) | `ci-linux.sh`, `ci-linux-docker.sh` | `ci-linux-docker.sh` | `ci-linux-docker.bat` |
| macOS (5 jobs) | - | `ci-mac.sh` | - |
| Windows (4 jobs) | - | - | `ci-windows.bat` |
| Sanitiser (2 jobs) | `sanitiser/sanitise-linux.sh` | `sanitiser/sanitise-linux.sh --docker` | `sanitiser/sanitise-linux-docker.bat` |

Only macOS has no local route from another OS. On GitHub Actions, manual dispatch
([`.github/workflows/ci.yml`](../.github/workflows/ci.yml)) accepts `jobs` (`all`,
`build-test`, `engine-headless`, `app-smoke`, `debug-build`, `lint`, `pipeline`) and
`platforms` (`all`, `linux-all`, `linux-x64`, `linux-arm64`, `macos`, `windows-all`,
`windows-x64`, `windows-arm64`). Tag pushes (`v*`) run the full sweep.

### Shared Python 3.12 setup for `pipeline`

The containerised `ci-linux-docker.*` runner already bundles the `pipeline`
environment. When running `pipeline` natively (`ci-linux.sh`, `ci-mac.sh`, or
`ci-windows.bat`), `tools/data_pipeline/tests/run_suite.py` requires **Python 3.12**
(`>= 3.12, < 3.13`), `data/processed/*.bin` fetched via `fetch_data.py`, and the
declared dependencies (`openmc` builds from a git tag, needing `git` on `PATH` and
no compiler):

```sh
conda create -n nse python=3.12 && conda activate nse
pip install -e "tools/data_pipeline[test]"
```

Set `PYTHON=<path>` to override; otherwise the runners pick the active `VIRTUAL_ENV`
or `CONDA_PREFIX` (whichever was activated last), then `python3`/`python`.
`run_suite.py` refuses wrong Python/package pins, Apple's stock 3.9, and the
Microsoft Store stub. On **Windows on ARM**, use a native `ARM64` Python (the
wrapper prints `ARM64` vs `AMD64`). Runs in ~13 s without raw ENDF data, or a few
minutes when raw data is present.

### Per-runner notes

- **`ci-linux.sh`:** Runs all six Linux jobs (`build-test`, `engine-headless`,
  `app-smoke`, `debug-build`, `lint`, `pipeline`) natively in `build-ci/linux*`.
  `app-smoke` needs `xvfb` + `libgl1-mesa-dri`; `lint` needs the pinned formatters
  plus `pip install libclang==18.1.1` and `clang` (see `--help` for the full `apt` line).
- **`ci-linux-docker.sh` / `ci-linux-docker.bat`:** Runs the same six Linux jobs in a
  pinned `ubuntu:24.04` container (`build-ci/linux-docker*`) from Linux, macOS, or
  Windows. See [`../docker/README.md`](../docker/README.md) for usage, job details,
  and Docker/VM/CRLF caveats.
- **`ci-mac.sh`:** Runs all five macOS jobs natively (`build-test`, `engine-headless`,
  `app-smoke`, `debug-build`, `pipeline`) in `build-ci/mac*`. `app-smoke` opens a
  real window briefly (needs a logged-in GUI session); `lint` is Linux-only.
- **`ci-windows.bat`:** Runs the four MSVC jobs (`build-test`, `engine-headless`,
  `debug-build`, `pipeline`) in `build-ci\win*`. No `app-smoke` job; smoke by hand
  with `build-ci\win\app\Release\nse_app.exe --frames 200 --scenario examples\cask.nse --autorun 200`.
- **`thread-safety-docker.sh` / `.bat`:** Runs only
  [`lint/check_thread_safety_all.py`](lint/README.md) (`units`, `engine`, or
  `selftest`; exit `0` clean, `1` findings, `2` checker error) inside the Docker
  image from macOS/Windows. On Linux, run `scripts/lint/check_thread_safety_all.py`
  directly. See [`lint/README.md`](lint/README.md).
- **`sanitiser/sanitise-linux.sh` / `.bat`:** Separate on-demand sanitiser leg
  (`asan-ubsan`, `tsan`; ~17 min on M5, ~50 min on 4 cores). See
  [`sanitiser/README.md`](sanitiser/README.md).

---

## Caveats

- **First configure needs network:** CMake FetchContent caches GLFW/ImGui/ImPlot/Catch2
  under `build*/_deps`. `--no-app` skips GUI downloads entirely.
- **Linux GUI build deps:** System X11/Wayland/D-Bus packages are required unless
  passing `--no-app`; see *Prerequisites* in [`../README.md`](../README.md).
- **Data binaries are not regenerated by CMake:** Fetch `data/processed/*.bin` via
  `scripts/fetch_data.py`, or regenerate via [`../tools/data_pipeline/README.md`](../tools/data_pipeline/README.md).
- **`--run` needs a display:** For scripted headless smoke checks, run
  `./build/app/nse_app --frames N --autorun N`. The binary verifies that every
  docked panel drew its body and exits `1` otherwise (`9` primary panels, `41`
  frames for one full focus cycle; CI uses `200`).
