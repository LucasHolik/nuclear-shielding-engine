# Nuclear Shielding Engine

[![CI](https://github.com/LucasHolik/nuclear-shielding-engine/actions/workflows/ci.yml/badge.svg)](https://github.com/LucasHolik/nuclear-shielding-engine/actions/workflows/ci.yml)

A cross-platform Monte Carlo radiation-transport and shielding simulator written
in C++20. It transports coupled **photons, electrons/positrons, and neutrons**
through constructive solid geometry (CSG) with evaluated nuclear data, statistical
tallies, variance reduction, a headless CLI, and an interactive 3D GUI.

The project builds three CMake targets:

- **`nse_engine`** (`nse::engine`) - pure C++20 library with no GUI dependencies.
- **`nse_cli`** - headless command-line runner linking the engine alone.
- **`nse_app`** - interactive desktop GUI (GLFW, OpenGL 3.3, Dear ImGui, ImPlot).

Every simulation is fully described by a self-contained `.nse` scenario file
(internal units: **MeV** and **cm**), and the GUI, CLI, and test suite all share
the same `Scenario → validate → compile → run` execution path.

---

## Quick Start

### 1. Prerequisites

All platforms require **CMake ≥ 3.24**, a **C++20 compiler**, and **Python 3**
(≥ 3.9, standard library only, to fetch the nuclear data once). All C++
dependencies are fetched and pinned automatically by CMake FetchContent.

- **macOS:** Xcode command-line tools (`xcode-select --install`).
- **Linux:** GCC ≥ 12 or Clang ≥ 15, plus windowing/dialog dev packages:
  ```sh
  sudo apt-get install xorg-dev libwayland-dev libxkbcommon-dev wayland-protocols libdbus-1-dev pkg-config
  ```
- **Windows:** Visual Studio 2022+ (*Desktop development with C++*) and `cmake`
  on `PATH` (either from a VS Developer Command Prompt or installed separately).

> **GUI runtime notes:** `nse_app` requires an **OpenGL 3.3 core** driver (the
> engine, CLI, and tests are completely headless). On **Windows on ARM** or VMs
> without OpenGL, install Microsoft's
> [OpenCL and OpenGL Compatibility Pack](https://apps.microsoft.com/detail/9nqpsl29bfff).
> On **Linux Wayland**, launch `nse_app` from a non-Snap terminal so window
> decorations load normally (or fall back to `XDG_SESSION_TYPE=x11 ./build/app/nse_app`).

### 2. Fetch the Nuclear Data

The preprocessed runtime binaries (`data/processed/*.bin`, ~171 MB) are hosted as
a pinned GitHub Release asset rather than tracked in git, and verified against
the committed SHA-256 manifests (`data/processed/*.json`):

```sh
python3 scripts/fetch_data.py        # Windows: python scripts\fetch_data.py
```

### 3. Build, Test, and Run

**Linux / macOS:**
```sh
./scripts/build_and_test.sh          # Release build + unit tests
./scripts/build.sh --run             # Build and launch the GUI
```

**Windows:**
```bat
scripts\build_and_test.bat           :: Release build + unit tests
scripts\build.bat --run              :: Build and launch the GUI
```

Or invoke CMake directly:
```sh
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release
```

For build flags (`--debug`, `--no-app`, `--werror`, `--clean`, local CI and
sanitiser runners), see [`scripts/README.md`](scripts/README.md).

---

## Using the GUI (`nse_app`)

Launching `nse_app` opens the reference storage-cask scenario
(`examples/cask.nse`) while verifying nuclear data in the background:

- **Scenario Builder (left):** Edit `Geometry`, `Source`, `Physics & VR`, and
  `Tallies`.
- **Workspace (centre):** Interactive 3D `Viewport` (left-drag orbit,
  right/middle/Shift-drag pan, scroll zoom, click a heatmap slice to inspect a
  voxel) and `Results` (*Overview*, *Cell Tallies*, *Spectra*).
- **Run & Overlays (right):** Configure `Run` parameters (defaults to all CPU
  cores), 3D dose/flux `Heatmap` mesh slices, and particle `Tracks` recording.
- **Shortcuts & Tools:** `F5` / `Ctrl+R` / `Cmd+R` to run, `Ctrl+.` / `Cmd+.` to
  stop with prefix-exact partial results, `Cmd+,` / `Ctrl+,` for Settings, plus
  `Tools -> Attenuation Calculator` and `File -> Export Results CSV...`.

Optional CLI flags and environment overrides (`--data-dir` / `NSE_DATA_DIR`,
`--scenario` / `NSE_SCENARIO`, `NSE_MEMORY_BUDGET_MIB`, `NSE_RECENT_FILE`) let
you override startup paths and memory ceilings per session.

---

## Using the CLI (`nse_cli`)

`nse_cli` runs the exact same simulation pipeline headlessly and produces
bit-identical results across thread counts (`--threads 0` uses all cores):

```sh
./build/cli/nse_cli validate examples/cask.nse
./build/cli/nse_cli print    examples/cask.nse
./build/cli/nse_cli run      examples/cask.nse --histories 2000 --threads 0

# Export summary, cell tallies, spectra, mesh slice, and tracks to CSV:
./build/cli/nse_cli run examples/cask.nse \
    --histories 2000 --seed 12345 --threads 0 --csv out/ --mesh-slice x:3 --quiet
```

On Windows, the executable is `build\cli\Release\nse_cli.exe`. Exit codes: `0`
success, `1` I/O or syntax error, `2` usage error, `3` semantic validation error.
See [`docs/scenario_format.md`](docs/scenario_format.md) for the `.nse` format
specification.

---

## Headless Builds & Nuclear Data

- **Engine-only / headless build:** Pass `--no-app` to the build scripts (or
  `-DNSE_BUILD_APP=OFF` to CMake) to build `nse_engine`, `nse_cli`, and tests
  with no GUI dependencies fetched or linked. Add `-DNSE_BUILD_TESTS=OFF` for a
  zero-dependency engine + CLI build.
- **Regenerating nuclear data offline:** The runtime binaries in
  `data/processed/` are a regenerable cache derived from EPICS2017 and
  ENDF/B-VIII.0. To rebuild them bit-for-bit from upstream sources, see
  [`tools/data_pipeline/README.md`](tools/data_pipeline/README.md) and
  [`docs/data_format.md`](docs/data_format.md).

---

## Repository Layout & Documentation

| Path | Description |
| --- | --- |
| `engine/` | `nse::engine` C++20 transport library (public headers in `engine/include/nse/`) |
| `cli/` | `nse_cli` headless command-line front end |
| `app/` | `nse_app` GUI application (GLFW/OpenGL/ImGui/ImPlot) |
| `examples/` | Reference `.nse` scenarios (`cask.nse`) |
| `tests/` | Offline, headless Catch2 unit & physics validation suite |
| `scripts/` | Build, data-fetch, lint, local CI, and sanitiser scripts ([`scripts/README.md`](scripts/README.md)) |
| `tools/data_pipeline/` | Offline Python nuclear-data preprocessor ([`tools/data_pipeline/README.md`](tools/data_pipeline/README.md)) |
| [`ARCHITECTURE.md`](ARCHITECTURE.md) | Module responsibilities, seams, and data flow |
| [`docs/physics_and_simulation.pdf`](docs/physics_and_simulation.pdf) | Full physics models, algorithms, and validation ladder |
| [`docs/scenario_format.md`](docs/scenario_format.md) | `.nse` scenario file contract |
| [`docs/data_format.md`](docs/data_format.md) | Binary NSDB nuclear-data format contract |
| [`docs/rough_plan.md`](docs/rough_plan.md) | Project roadmap, locked decisions, and milestones |
| [`THIRD_PARTY.md`](THIRD_PARTY.md) | Vendored code, fonts, build deps, and nuclear-data terms & citations |

Additional project logs live under `docs/` (`plan.md`, `completed_plan.md`,
`decisions.md`, `bugs.md`, `edge_cases.md`, `future_work.md`).

---

## Licence & Disclaimer

Project code and documentation are released under **[0BSD](LICENSE)** (public
domain equivalent, no attribution required).

0BSD covers **only** this project's own code and documentation - not the
vendored `glad` loader, bundled OFL-1.1 fonts, fetched libraries, nuclear data,
or transcribed reference tables, each of which carries its own terms documented
in [`THIRD_PARTY.md`](THIRD_PARTY.md). In particular, the NIST XCOM (SRD 8)
and ESTAR (SRD 124) validation-reference tables under `data/photon/` and
`data/electron/` are NIST Standard Reference Data (never read at runtime)
included with written NIST permission for non-commercial offline validation use
in a public repository; see [`THIRD_PARTY.md`](THIRD_PARTY.md) for citations.

**Not qualified for radiation safety:** Nothing in this repository has been
qualified against any regulatory standard. See chapter 13 of
[`docs/physics_and_simulation.pdf`](docs/physics_and_simulation.pdf) for what has
been validated; do not rely on outputs for radiation-safety decisions without
independent verification.
