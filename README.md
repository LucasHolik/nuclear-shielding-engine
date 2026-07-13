# Nuclear Shielding Engine

[![CI](https://github.com/LucasHolik/nuclear-shielding-engine/actions/workflows/ci.yml/badge.svg)](https://github.com/LucasHolik/nuclear-shielding-engine/actions/workflows/ci.yml)

A Monte Carlo nuclear shielding simulator with an interactive GUI: a
universal multi-particle transport harness (photons first, then
electrons/positrons, then neutrons) with CSG geometry, tallies with
statistical uncertainties, and variance reduction.

- `rough_plan.txt` — locked decisions and the milestone ladder.
- `docs/physics_and_simulation.pdf` — full physics and algorithms write-up.
- Internal units: **MeV** (energy), **cm** (length).

The project is two separate CMake targets: `nse_engine` (`nse::engine`), a
pure C++ static library with **no GUI dependencies**, and `nse_app`, the
GLFW/Dear ImGui/ImPlot GUI. The GUI dependencies are pinned via CMake
FetchContent — no system installs are needed beyond a compiler, CMake, and
(on Linux) the X11/Wayland dev packages below.

## Prerequisites

All platforms: **CMake ≥ 3.24** and a C++20 compiler.

- **Linux**: GCC ≥ 12 or Clang ≥ 15, plus the GLFW build deps:
  `sudo apt-get install xorg-dev libwayland-dev libxkbcommon-dev wayland-protocols`
  (package names for Debian/Ubuntu; equivalents elsewhere).
- **macOS**: Xcode command-line tools (`xcode-select --install`).
- **Windows**: Visual Studio 2022 (Desktop development with C++).

## Build, test, run

The quickest path is the helper script, which runs the whole
configure → build → test flow in parallel across all cores:

```sh
./scripts/build.sh          # Release: build engine + app + tests, then ctest
./scripts/build.sh --run    # ...and launch the GUI afterwards
```

See [`scripts/README.md`](scripts/README.md) for all options (`--debug`,
`--no-app`, `--clean`, `--werror`, `--jobs N`, …). The equivalent raw commands:

```sh
cmake -B build -DCMAKE_BUILD_TYPE=Release   # configure (fetches pinned deps)
cmake --build build --config Release        # build engine + app + tests
ctest --test-dir build -C Release           # run the unit tests
./build/app/nse_app                         # open the GUI
```

On Windows the app lands at `build\app\Release\nse_app.exe`.

`nse_app --frames N` renders exactly N frames and exits (the headless CI
smoke hook; also handy for quick sanity checks).

## Headless / engine-only mode

```sh
./scripts/build.sh --no-app   # or, the raw commands:

cmake -B build -DNSE_BUILD_APP=OFF
cmake --build build
ctest --test-dir build
```

With `NSE_BUILD_APP=OFF` the GUI dependencies are never even downloaded;
only Catch2 is fetched, for the tests (`NSE_BUILD_TESTS=OFF` disables that
too). CI runs this configuration as its own job, which is what structurally
guarantees the engine stays free of GUI dependencies. If a sandbox blocks
GitHub downloads entirely, point FetchContent at local mirrors with
`-DFETCHCONTENT_SOURCE_DIR_<DEP>=/path/to/checkout` (DEP one of `GLFW`,
`IMGUI`, `IMPLOT`, `CATCH2`).

Useful CMake options: `NSE_BUILD_APP` (default ON), `NSE_BUILD_TESTS`
(default ON), `NSE_WERROR` (warnings-as-errors, ON in CI, default OFF).

## Data

At runtime the engine memory-maps the preprocessed nuclear-data binaries in
`data/processed/` (`photon.bin`, `electron.bin`, `relaxation.bin`) and reads
their log-log cross-section grids in place — no parsing or transformation at
load time. The one and only contract for that binary format is
[`docs/data_format.md`](docs/data_format.md); the C++ loader (`nse::data::DataLibrary`,
`CrossSectionTable`, `Material`) is written against that document alone and
never sees an evaluated nuclear-data format.

The binaries are a **regenerable cache**, committed for convenience and
validated on every open (payload SHA-256). They — and the generated
`engine/include/nse/data/atomic_weights.hpp` — are produced by the offline
Python pipeline; regenerate with the commands in
[`tools/data_pipeline/README.md`](tools/data_pipeline/README.md) (`fetch` →
`build` → `emit-header` → `validate`). The C++ suite re-runs the Phase 0 XCOM
acceptance gate against these bytes through the full loader/interpolation/mixture
stack, so a stale or mismatched binary fails `ctest`.

## Repository layout

- `engine/` — the `nse::engine` library (public headers under
  `engine/include/nse/`).
- `app/` — the GUI app: platform (GLFW/GL context), UI panels
  (ImGui/ImPlot), and our own 3D scene renderer.
- `cmake/` — one pinned FetchContent module per third-party dependency.
- `tests/` — Catch2 unit tests (offline, headless).
- `tools/data_pipeline/` — offline Python data pipeline (Phase 0).
- `data/photon/` — NIST XCOM reference data (validation reference only).
- `data/electron/` — NIST ESTAR reference data (validation reference only).
- `cpp/`, `main.cpp` — legacy prototype (natural units, c=1; mass
  attenuation in cm²/g). Referenced, never extended.
