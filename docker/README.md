# `docker/` - run the Linux CI jobs locally

Reproduces all six Linux CI jobs from [`.github/workflows/ci.yml`](../.github/workflows/ci.yml)
locally inside a pinned `ubuntu:24.04` container so day-to-day validation consumes
zero GitHub Actions minutes.

- [`Dockerfile`](Dockerfile): `ubuntu:24.04` image (`nse-ci-linux-docker`) carrying
  GCC/CMake/Ninja/Git, GLFW and native-dialog dev headers, `xvfb` + `libgl1-mesa-dri`,
  `clang` + `libclang-rt-dev`, pinned formatters/bindings (`clang-format==22.1.8`,
  `ruff==0.16.1`, `libclang==18.1.1`), and the `pipeline` Python 3.12 stack
  (`numpy`, `pandas`, `openmc`, `endf`, `pytest`).
- [`scripts/ci-linux-docker.sh`](../scripts/ci-linux-docker.sh) /
  [`scripts/ci-linux-docker.bat`](../scripts/ci-linux-docker.bat): host wrappers that
  build the image once and bind-mount the repo at `/work`. The `.bat` ports only
  the host half and re-enters the `.sh` inside the container, keeping one job definition.
- Also reused by [`scripts/sanitiser/README.md`](../scripts/sanitiser/README.md)
  (`--docker`, with `--cap-add=SYS_PTRACE`) and
  [`scripts/thread-safety-docker.sh`](../scripts/thread-safety-docker.sh) /
  [`.bat`](../scripts/thread-safety-docker.bat).

> Already on Linux? [`scripts/ci-linux.sh`](../scripts/ci-linux.sh) runs the same
> six jobs natively with no image build or container.

## Usage

```sh
scripts/ci-linux-docker.sh                 # all six Linux jobs, in CI order
scripts/ci-linux-docker.sh smoke           # subset (aliases: test, headless, smoke, debug, fmt, pytest)
scripts/ci-linux-docker.sh --clean         # delete container build dirs and re-fetch deps
scripts/ci-linux-docker.sh --amd64         # emulate x86_64 (hosted ubuntu-latest)
scripts/ci-linux-docker.sh --rebuild-image # rebuild after editing docker/Dockerfile
scripts/ci-linux-docker.sh --help
```

On Windows (Docker Desktop in Linux-container mode), pass the same flags to
`scripts\ci-linux-docker.bat`. Build trees persist on the host under
`build-ci/linux-docker`, `build-ci/linux-docker-headless`, and
`build-ci/linux-docker-debug`, isolated from native `build/`.

## The six Linux CI jobs

| Job | What it checks |
| --- | --- |
| `build-test` | Release + `-DNSE_WERROR=ON`, engine + app + `ctest`, plus `nse_cli` (`validate`, `print`, `run`). |
| `engine-headless` | `NSE_BUILD_APP=OFF` (Dependency-Inversion enforcement), `nse_cli` checks, plus cross-thread-count CSV comparison (`--threads 1` vs `4`). |
| `app-smoke` | Headless `xvfb` + software GL (`llvmpipe`) scripted pass across four arms (data present, data absent, `--camera-smoke`, and real run drawn). |
| `debug-build` | Debug + `-DNSE_WERROR=ON` (assertions and per-history energy-conservation audit live). |
| `lint` | `scripts/format.sh --check`, `ruff check tools/data_pipeline scripts/lint scripts/fetch_data.py`, and `scripts/lint/check_thread_safety_all.py`. |
| `pipeline` | `tools/data_pipeline/tests/run_suite.py` against `data/processed/*.bin` (fetched via [`scripts/fetch_data.py`](../scripts/fetch_data.py)). |

To run only the AST thread-safety checks from macOS or Windows without running the
rest of `lint`, use `scripts/thread-safety-docker.sh` / `.bat`; see
[`scripts/lint/README.md`](../scripts/lint/README.md) for the Mac-AST vs Linux
rationale, selectors, and exit codes.

## Caveats

- **Windows & macOS legs:** Docker on macOS/Linux runs Linux containers only, and
  macOS containers do not exist. Run [`scripts/ci-windows.bat`](../scripts/ci-windows.bat)
  natively on Windows and [`scripts/ci-mac.sh`](../scripts/ci-mac.sh) (all **five**
  macOS jobs natively) on macOS, or use GitHub `workflow_dispatch`. Conversely, a
  Windows host can run all six Linux jobs here via `ci-linux-docker.bat`.
- **Windows VMs & nested virtualisation:** Docker Desktop needs WSL2 or Hyper-V,
  which many hypervisors do not expose inside a Windows-on-ARM guest on Apple Silicon.
  Run Linux jobs from the macOS host (`ci-linux-docker.sh`) and Windows jobs natively
  (`ci-windows.bat`, no Docker required).
- **`arm64` vs `x86_64`:** Container architecture matches the host by default (`arm64`
  on Apple Silicon / Windows-on-ARM, matching `ubuntu-24.04-arm`); pass `--amd64` to
  emulate `ubuntu-latest`.
- **Windows CRLF checkouts:** Clones predating `.gitattributes` LF pins can leave
  `.sh`/`.py` files with CRLF, causing `/usr/bin/env: 'bash\r'` errors inside the
  container. `ci-linux-docker.sh` detects this up front; refresh once in PowerShell
  from the repo root:
  ```powershell
  Remove-Item scripts\*.sh,scripts\*.py,scripts\lint\*.py; git checkout -- scripts
  ```
- **Network, image staleness & third-party warnings:** The first configure fetches
  FetchContent deps into `build-ci/linux-docker*/_deps`. Pass `--rebuild-image` after
  updating `Dockerfile` or `tools/data_pipeline/pyproject.toml` pins. GCC C++20
  `-Wdeprecated-enum-enum-conversion` notices from ImGui/ImPlot are expected
  (`nse_warnings` applies to our targets only). Data binaries are fetched via
  `scripts/fetch_data.py`, not regenerated by build jobs.
