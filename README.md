# Nuclear Shielding Engine

[![CI](https://github.com/LucasHolik/nuclear-shielding-engine/actions/workflows/ci.yml/badge.svg)](https://github.com/LucasHolik/nuclear-shielding-engine/actions/workflows/ci.yml)

A Monte Carlo nuclear shielding simulator with an interactive GUI: a
universal multi-particle transport harness (photons first, then
electrons/positrons, then neutrons) with CSG geometry, tallies with
statistical uncertainties, and variance reduction.

- `rough_plan.txt` — locked decisions and the milestone ladder.
- `docs/physics_and_simulation.pdf` — full physics and algorithms write-up.
- Internal units: **MeV** (energy), **cm** (length).

The project is three separate CMake targets: `nse_engine` (`nse::engine`), a
pure C++ static library with **no GUI dependencies**; `nse_cli`, a headless
command-line front end linking the engine alone; and `nse_app`, the GLFW/Dear
ImGui/ImPlot GUI. The GUI dependencies are pinned via CMake FetchContent — no
system installs are needed beyond a compiler, CMake, and (on Linux) the
X11/Wayland dev packages below.

A **run is a value**: a `.nse` scenario file describes one completely (geometry,
materials, source, physics switches, variance reduction, tallies, seed, history
count), and the CLI, the GUI and the unit tests all go through the same
`Scenario → validate → compile → run` path. The format is specified in
[`docs/scenario_format.md`](docs/scenario_format.md); `examples/cask.nse` is the
reference scenario.

## Prerequisites

All platforms: **CMake ≥ 3.24** and a C++20 compiler.

- **Linux**: GCC ≥ 12 or Clang ≥ 15, plus the GLFW build deps:
  `sudo apt-get install xorg-dev libwayland-dev libxkbcommon-dev wayland-protocols`
  (package names for Debian/Ubuntu; equivalents elsewhere).
- **macOS**: Xcode command-line tools (`xcode-select --install`).
- **Windows**: Visual Studio 2022 **or newer** with the *Desktop development
  with C++* workload (that is MSVC — the compiler this project is built and
  CI-tested with on Windows), **and `cmake` reachable on `PATH`**. The second
  half is the one that catches people out: Visual Studio *does* ship a CMake,
  but only puts it on `PATH` inside its own developer prompt. So either
  - open **"x64 Native Tools Command Prompt for VS"** (or *Developer Command
    Prompt*, or *Developer PowerShell*) and build from there, **or**
  - install CMake separately so any shell can see it —
    `scoop install cmake`, `winget install Kitware.CMake`,
    `choco install cmake`, `pip install cmake`, or the installer from
    [cmake.org](https://cmake.org/download/) with "add to PATH" ticked.

  Either route is fine and they are interchangeable; from a plain PowerShell
  with neither, `cmake` is simply not a command and nothing builds. On
  Windows on ARM the same applies, with an ARM64 toolchain.

## Build, test, run

The quickest path is the helper script, which runs the whole
configure → build → test flow in parallel across all cores. There is one per
platform family — `build.sh` is bash (Linux and macOS), `build.bat` is its
Windows counterpart:

```sh
./scripts/build.sh          # Release: build engine + app + tests, then ctest
./scripts/build.sh --run    # ...and launch the GUI afterwards
```

```bat
scripts\build.bat           :: the same, on Windows (MSVC)
scripts\build.bat --run
```

See [`scripts/README.md`](scripts/README.md) for all options (`--debug`,
`--no-app`, `--clean`, `--werror`, `--jobs N`, …); both scripts take the same
ones. The equivalent raw commands:

```sh
cmake -B build -DCMAKE_BUILD_TYPE=Release   # configure (fetches pinned deps)
cmake --build build --config Release        # build engine + app + tests
ctest --test-dir build -C Release           # run the unit tests
./build/app/nse_app                         # open the GUI
```

On **Windows** the same four steps, with two differences — Visual Studio is a
*multi-config* generator, so the configuration is chosen when you build and
test rather than when you configure, and the binaries nest under it:

```bat
cmake -B build                              :: configure (fetches pinned deps)
cmake --build build --config Release        :: build engine + app + tests
ctest --test-dir build -C Release           :: run the unit tests
build\app\Release\nse_app.exe               :: open the GUI
```

Passing `-DCMAKE_BUILD_TYPE=Release` there does no harm, but it also does
nothing except print *"Manually-specified variables were not used by the
project"* — `--config` is what selects the configuration. Swap `Release` for
`Debug` to build both from the one tree, which is why there is no separate
`build-debug\` on Windows.

`nse_app --frames N` renders exactly N frames and exits (the headless CI
smoke hook; also handy for quick sanity checks). `nse_app --scenario FILE` opens
a different scenario; the default is `examples/cask.nse`.

## Running a scenario from the command line

`nse_cli` needs no GUI and no display, and it is the same run path the app
drives — so a number you see in the GUI is reproducible from a shell.

The commands below are written for a POSIX shell. On Windows the binary is at
`build\cli\Release\nse_cli.exe` (and the acceptance drivers in the next section
at `build\tests\Release\*.exe`); everything after the executable name is
identical.

```sh
./build/cli/nse_cli validate examples/cask.nse   # semantic check, no run
./build/cli/nse_cli print    examples/cask.nse   # canonical re-emit (idempotent)

# Run it. Progress goes to stderr and results to stdout, so `> out.txt` is clean.
./build/cli/nse_cli run examples/cask.nse --histories 500 > out.txt

# Overrides and CSV export (summary, per-cell deposition, per-species spectra).
./build/cli/nse_cli run examples/cask.nse \
    --histories 2000 --seed 12345 --csv out/ --quiet
```

Exit codes: `0` ok; `1` the scenario file could not be read or parsed, the run
failed, or the output could not be written; `2` usage; `3` scenario invalid
(every problem printed, one per line). A *syntax* error is a `1` and a
*semantic* one a `3` — the reader and `validate()` are one rule set each, and
only the second has a list of problems to print. `--data-dir` overrides the
nuclear-data directory, as in the app. `--threads` is accepted but rejected
until stage G2 lands threaded runs. A flag that needs a value refuses an empty
one and refuses the next flag as its value, rather than quietly configuring
nothing (write `./-name` for a path that really starts with `-`).

Editing a scenario by hand is fine — the reader is strict and reports the line
number of anything it cannot accept — but run `nse_cli print` over the result
before committing, because the committed files are in canonical form and CI
compares them byte for byte.

## Standalone acceptance drivers (out of the test suite)

Two Phase 8 neutron acceptance runs are too expensive for CI (a full-cask
Watt history is heavy-tailed, tens of ms each), so their `ctest` regressions
run a bounded smoke while the *converged* runs live in separate executables.
They build alongside the tests (any `NSE_BUILD_TESTS=ON` build) but are **not**
registered with `ctest`; run them by hand. Both exit non-zero if their
acceptance target is missed, so they double as manual gates. The cask driver
reuses the V-N5c harness (`tests/engine/transport/cask_harness.hpp`), which since
Phase 9 G1 builds its cask from `examples/cask.nse` — the same file the CLI and
the app read.

```sh
# Storage-cask acceptance: drives the detector-shell neutron flux to R < 10%
# and prints the folded doses, resin residual fraction, and neutron FOM A/B.
#   args: [kerma_histories=20000] [coupled_histories=400] [seed]
./build/tests/nse_cask_convergence            # ~15-20 min single-core; R ~ 0.06
./build/tests/nse_cask_convergence 4000 100   # a quicker, looser run

# Layered-slab (water 5 cm + iron 3 cm, 2 MeV) transmission at high statistics,
# for the OpenMC code-to-code comparison behind V-N5d.
#   args: [histories=2000000] [seed]
./build/tests/nse_slab_benchmark              # ~90 s; T ~ 0.5541 +/- 0.0004
```

The external reference for V-N5d is regenerated by `python
tests/references/openmc_slab_transmission.py` (needs OpenMC 0.15.x with the
pinned ENDF/B-VIII.0 HDF5 library on `OPENMC_CROSS_SECTIONS`); see
[`tests/references/neutron_slab_transmission.provenance.md`](tests/references/neutron_slab_transmission.provenance.md).
The committed `V-N5d` / `V-N5c` `ctest` cases pin the CI-scale smoke and the
statistical-compatibility gate; these drivers are only for the converged
numbers.

## Headless / engine-only mode

```sh
./scripts/build.sh --no-app   # or, the raw commands:

cmake -B build -DNSE_BUILD_APP=OFF
cmake --build build
ctest --test-dir build
```

With `NSE_BUILD_APP=OFF` the GUI dependencies are never even downloaded;
only Catch2 is fetched, for the tests (`NSE_BUILD_TESTS=OFF` disables that
too). `nse_cli` is built here too — it links the engine alone — and CI
additionally *runs* it against `examples/cask.nse` in this job (validate,
byte-exact print-idempotence, a short run), so the exact run path the GUI drives
is exercised without a display. CI runs this configuration as its own job, which
is what structurally guarantees the engine stays free of GUI dependencies. If a
sandbox blocks GitHub downloads entirely, point FetchContent at local mirrors with
`-DFETCHCONTENT_SOURCE_DIR_<DEP>=/path/to/checkout` (DEP one of `GLFW`,
`IMGUI`, `IMPLOT`, `CATCH2`).

Useful CMake options: `NSE_BUILD_APP` (default ON), `NSE_BUILD_TESTS`
(default ON), `NSE_WERROR` (warnings-as-errors, ON in CI, default OFF).

## Data

At runtime the engine memory-maps the preprocessed nuclear-data binaries in
`data/processed/` (`photon.bin`, `electron.bin`, `relaxation.bin`, and since
Phase 8 `neutron.bin` + `neutron_thermal.bin`) and reads their cross-section
grids in place — no parsing or transformation at load time. The one and only
contract for that binary format is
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
- `cli/` — the `nse_cli` headless front end (engine-only).
- `app/` — the GUI app: platform (GLFW/GL context), UI panels
  (ImGui/ImPlot), and our own 3D scene renderer.
- `examples/` — committed `.nse` scenarios; `cask.nse` is the reference one,
  shared by the tests, the CLI and the app.
- `cmake/` — one pinned FetchContent module per third-party dependency.
- `tests/` — Catch2 unit tests (offline, headless).
- `tools/data_pipeline/` — offline Python data pipeline (Phase 0).
- `data/photon/` — NIST XCOM reference data (validation reference only).
- `data/electron/` — NIST ESTAR reference data (validation reference only).
