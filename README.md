# Nuclear Shielding Engine

[![CI](https://github.com/LucasHolik/nuclear-shielding-engine/actions/workflows/ci.yml/badge.svg)](https://github.com/LucasHolik/nuclear-shielding-engine/actions/workflows/ci.yml)

A cross-platform Monte Carlo nuclear shielding simulator (photons,
electrons/positrons, and neutrons) with CSG geometry, tallies with statistical
uncertainties, variance reduction, a headless CLI, and an interactive GUI.

- [`ARCHITECTURE.md`](ARCHITECTURE.md): module responsibilities and architectural seams.
- [`docs/rough_plan.md`](docs/rough_plan.md): locked decisions and the milestone ladder.
- [`docs/plan.md`](docs/plan.md): the active detailed plan and shared phase gates.
- [`docs/completed_plan.md`](docs/completed_plan.md): completed detailed plan parts and review records.
- [`docs/decisions.md`](docs/decisions.md), [`docs/bugs.md`](docs/bugs.md), [`docs/edge_cases.md`](docs/edge_cases.md), [`docs/future_work.md`](docs/future_work.md): design decisions, bug tracker, accepted edge cases, and deferred work.
- [`docs/physics_and_simulation.pdf`](docs/physics_and_simulation.pdf): full physics and algorithms write-up.
- Internal units: **MeV** (energy), **cm** (length).

The project builds three CMake targets: `nse_engine` (`nse::engine`), a pure C++
static library with **no GUI dependencies**; `nse_cli`, a headless command-line
front end linking the engine alone; and `nse_app`, the GLFW/Dear ImGui/ImPlot
GUI. Third-party dependencies are pinned via CMake FetchContent, so no system
installs are required beyond a compiler, CMake, and the Linux X11/Wayland
development packages listed below.

A **run is a value**: a `.nse` scenario file describes one completely (geometry,
materials, source, physics switches, variance reduction, tallies, seed, history
count), and the CLI, the GUI and the unit tests share a single
`Scenario → validate → compile → run` path. The format is specified in
[`docs/scenario_format.md`](docs/scenario_format.md); `examples/cask.nse` is the
reference scenario.

## Prerequisites

All platforms: **CMake ≥ 3.24**, a C++20 compiler, and **Python 3** (≥ 3.9,
standard library only, used once after cloning to fetch the nuclear data).

The preprocessed nuclear-data binaries in `data/processed/` (~171 MB) are
distributed as a pinned GitHub Release asset rather than tracked in git, while
their manifests (`data/processed/*.json`) remain committed. CMake checks for
missing binaries and leftover Git LFS pointers at configure time so a fresh
clone fails cleanly with the remedy rather than failing later inside the data
loader's checksum. Fetch and verify them once after cloning (no third-party
Python packages are required unless you regenerate the data from scratch):

```sh
python3 scripts/fetch_data.py
```

On Windows, run `python scripts\fetch_data.py`. To rebuild the binaries offline
from evaluated nuclear data instead of downloading the release asset, see
[`tools/data_pipeline/README.md`](tools/data_pipeline/README.md).

- **Linux** — GCC ≥ 12 or Clang ≥ 15, plus the GLFW and native-dialog
  (XDG Desktop Portal) build dependencies:
  `sudo apt-get install xorg-dev libwayland-dev libxkbcommon-dev wayland-protocols libdbus-1-dev pkg-config`
  (Debian/Ubuntu package names; equivalents elsewhere).
- **macOS** — Xcode command-line tools (`xcode-select --install`).
- **Windows** — Visual Studio 2022 or newer with the *Desktop development with
  C++* workload (MSVC, the compiler CI uses on this platform), **and `cmake` on
  `PATH`**. Visual Studio installs CMake but exposes it only inside its own
  developer prompts, so use either route:
  - build from the **x64 Native Tools Command Prompt for VS** (or the Developer
    Command Prompt or Developer PowerShell); or
  - install CMake independently, making it visible to any shell:
    `scoop install cmake`, `winget install Kitware.CMake`,
    `choco install cmake`, `pip install cmake`, or the
    [cmake.org](https://cmake.org/download/) installer with *Add to PATH*
    selected.

  The routes are equivalent. Windows on ARM requires an ARM64 toolchain.

The **GUI additionally needs an OpenGL 3.3 core driver** at run time. Nothing
else does: the engine, `nse_cli` and the whole test suite are display-free by
construction, and `NSE_BUILD_APP=OFF` does not even fetch the GUI dependencies.
Where a 3.3 context cannot be created, `nse_app` reports it and exits rather
than degrading:

```
[glfw] error 65542: WGL: The driver does not appear to support OpenGL
fatal: glfwCreateWindow failed (OpenGL 3.3 core)
```

That error (`GLFW_API_UNAVAILABLE`) means no usable OpenGL was found at all,
which is distinct from a driver whose OpenGL is merely older than 3.3 — that
reports `GLFW_VERSION_UNAVAILABLE` instead. It is expected on **Windows on ARM**
and in **virtual machines**, neither of which generally ships an OpenGL driver.
The remedy is Microsoft's
[OpenCL and OpenGL Compatibility Pack](https://apps.microsoft.com/detail/9nqpsl29bfff),
which supplies OpenGL 3.3 by mapping it onto Direct3D 12; installing it is
confirmed to run the GUI on Windows on ARM inside a virtual machine. `nse_app`
names it in the failure message rather than leaving the numeric code to be
decoded.

On **Linux under Wayland**, launching `nse_app` from a terminal inside a
**Snap-packaged** application — the VS Code Snap's integrated terminal is the
usual one — prints:

```
libdecor-gtk-WARNING: Failed to initialize GTK
Failed to load plugin 'libdecor-gtk.so': failed to init
No plugins found, falling back on no decorations
```

The app still runs, but its window has no title bar or borders (Super + drag
still moves it). Nothing is missing: the Snap exports `GTK_PATH`,
`GIO_MODULE_DIR` and similar variables pointing at its own bundled GTK runtime,
and that leaks into anything started from its terminal, so the GTK plugin that
GLFW's libdecor uses to draw window decorations fails to start. **The
preferred fix is to launch from an ordinary, non-Snap terminal** (GNOME
Terminal and the like are unaffected), where the app runs natively on Wayland
and looks as intended.

If you must stay in the Snap terminal, GLFW can be told to use X11 through
XWayland instead, where the compositor draws the title bar itself:

```sh
XDG_SESSION_TYPE=x11 ./build/app/nse_app
```

This restores the title bar but is only a fallback: under XWayland the app's
scaling and rendering are noticeably worse (the UI zoom comes out wrong and it
looks off), so treat it as a stopgap rather than a way to run the GUI day to
day.

## Build, test, run

`scripts/build.sh` (Linux and macOS) and `scripts\build.bat` (Windows) configure
and build in parallel across all cores, while `scripts/build_and_test.sh` and
`scripts\build_and_test.bat` also run `ctest` afterwards:

```sh
./scripts/build.sh             # Release: configure + build engine, app, tests
./scripts/build_and_test.sh    # Release: configure + build + ctest
./scripts/build.sh --run       # ...and launch the GUI afterwards
```

```bat
scripts\build.bat
scripts\build_and_test.bat
scripts\build.bat --run
```

Both accept the same options (`--debug`, `--no-app`, `--clean`, `--werror`,
`--jobs N`, …), documented in [`scripts/README.md`](scripts/README.md). The
equivalent explicit commands:

```sh
cmake -B build -DCMAKE_BUILD_TYPE=Release   # configure (fetches pinned deps)
cmake --build build --config Release        # build engine + app + tests
ctest --test-dir build -C Release           # run the unit tests
./build/app/nse_app                         # open the GUI
```

On Windows, Visual Studio is a *multi-config* generator: the configuration is
selected when building and testing rather than when configuring, and binaries
are nested beneath it. `-DCMAKE_BUILD_TYPE` is therefore inert (CMake reports it
as an unused variable), and one build tree serves both configurations.

```bat
cmake -B build                              :: configure (fetches pinned deps)
cmake --build build --config Release        :: build engine + app + tests
ctest --test-dir build -C Release           :: run the unit tests
build\app\Release\nse_app.exe               :: open the GUI
```

With no arguments, the app opens immediately (loading and verifying nuclear data
in the background) with the committed storage-cask scenario in a three-zone
workstation layout: **Scenario Builder** on the left (`Geometry`, `Source`,
`Physics & VR`, `Tallies`), **Workspace** in the centre (`Viewport`,
`Results`), and **Run & Overlays** on the right (`Run`, `Heatmap`, `Tracks`),
framed by a persistent top simulation toolbar and bottom status bar.

Use the **File** menu (`New`, `Open...`, `Open Recent`, `Save`, `Save As...`,
`Revert to Saved`, `Export Results CSV...`) with native OS file dialogs (or a
text-path modal when no desktop portal is active) to manage scenarios and CSV
exports; unsaved edits are guarded across `New`, `Open`, `Open Recent`,
`Revert to Saved`, and window close. Save and Save As verify that the scenario
survives a canonical round trip before writing it, and Run/Save are blocked
while any numeric input box holds unparsed text. Press the adaptive primary run
button (**Run** / **Re-run** / **Restart with edits**, `F5` / `Ctrl+R` / `Cmd+R`,
or the **Run** menu) to compile and run across all hardware cores by default
(`threads = 0` in the GUI), or **Stop** (`Ctrl+.` / `Cmd+.`) to abort
in-flight chunks at the next history boundary while keeping prefix-exact partial
results (`Esc` cancels active input edits, closes popups, or clears voxel
selection). `Results` presents *Overview*, *Cell Tallies* (with 1-based cell
numbers matching `Geometry`, while CSV exports stay 0-based), and *Spectra*
sub-tabs, live awaiting-chunk status during a run, and a stale-results notice
after physics/geometry scenario edits.

In Viewport, left-drag to orbit; right-drag, middle-drag or Shift-left-drag to
pan; use the wheel or trackpad scroll to zoom; and choose **View** presets
(`Iso`, `XY`, `XZ`, `YZ`) or **Reset view** to frame all selected shells. Opt-in
3D guides show the source position (and pencil-beam arrow), mesh bounding box,
selected voxel outline, and XYZ axes triad. A left click that does not drag or
zoom selects the mesh voxel under the pointer and focuses `Heatmap` (while a
slice is drawn and the axis on screen matches the requested axis), which the
`Heatmap` panel reports exactly. The compact top bar provides quick toggles for
**Preview** (editable working shells, disabling result overlay toggles),
**Tracks**, and **Heatmap**. Progress and pending edits behind a run picture
keep your view; New, Open, Restart, and changing preview bounds reset the
camera.

`Tracks` owns both particle-track recording setup (history/vertex caps and
reserved memory) and the recorded-path view controls and inspection table.
`Heatmap` owns mesh tally setup (`Fit to geometry`, bounds, voxel counts, dose
table, and energy-bin generator) as well as the slice axis/index/coordinate
controls, linear/log scale and range, colour legend, slice visibility/opacity,
and the selected voxel's value, uncertainty, `Clear selection`, and (for an
energy-binned mesh) per-bin spectrum. The displayed slice is capped at 65,536
voxels per plane; a reduced picture says so, every drawn cell is an actual
voxel's value, and CSV export stays full resolution. `Tallies` focuses on
per-cell deposition and photon/neutron/electron flux and dose tallies.

Use **View -> Layout Preset** (`Standard`, `Split Analysis`, `3D Focus`,
persisted across restarts) or **View -> Reset Layout** to arrange panels at any
time; saved layouts older than the current panel set upgrade automatically
once. **Tools -> Attenuation Calculator**, **View -> Performance Stats**, and
**Tools -> Settings...** (`Cmd+,` / `Ctrl+,`) open on demand. Settings are
persisted alongside `recent` in `settings.cfg` (memory budget ceiling,
recent-file path override, VSync toggle defaulting to OFF for smooth interactive
panning on Apple Silicon/OpenGL, maximum frame rate defaulting to the active
monitor's refresh rate, and idle event-wait throttling).

`nse_app --frames 200 --camera-smoke` runs a bounded shell fixture, a synthetic
track payload and a synthetic mesh slice through the viewport camera and
renderer, checking orbit, pan, zoom, reset and resize, the drawn tracks and each
heatmap cell's colour against projected pixel regions. It needs a window server
and an OpenGL driver, but no nuclear data.

The app reads these environment variables (overriding persisted `settings.cfg`
values for the session without rewriting the file on disk):

| Variable | Effect |
| --- | --- |
| `NSE_DATA_DIR` | Directory containing the runtime data, normally the repository's `data/`. `--data-dir` takes precedence. |
| `NSE_SCENARIO` | Scenario to open at startup, normally `examples/cask.nse`. `--scenario` takes precedence. |
| `NSE_MEMORY_BUDGET_MIB` | Positive whole-MiB ceiling for the estimated mesh and track allocation across the run's copies, normally 4096 MiB. Invalid values retain the default and show a message. |
| `NSE_RECENT_FILE` | Override the recent-file list's location. Otherwise it uses `%APPDATA%/nse/recent` on Windows, `~/Library/Application Support/nse/recent` on macOS, or `$XDG_CONFIG_HOME/nse/recent` (falling back to `~/.config/nse/recent`) on Linux. Scripted `--frames` passes do not read or write user settings or recent files. |

`nse_app --frames N` renders exactly N frames and exits: the headless CI smoke
hook, and a quick sanity check. `nse_app --autorun N` waits for startup nuclear
data loading to finish before starting a run of N histories once the window is
up, and at exit the app prints how many frames each panel drew plus the run's
terminal state; `--frames` stays the hard bound and `--autorun` never extends
it, so a run the budget cut short says so rather than hanging. A scripted pass
also **asserts** that every docked primary panel drew at least once in the
docked layout: one line on stderr per panel that did not, and exit 1 (the first
frame, on which ImGui draws every window before the layout has placed it, is not
counted). A fresh layout needs at least 41 frames to reach the ninth primary
panel; a restored layout may reach it sooner. The exit report also prints the
mean, maximum and last-100 mean frame time, including buffer swaps, and the most
vertices the pass ever drew of each overlay (tracks and dose slice), which are
both zero when no result arrived in time. Use 200 frames for the smoke pass.
`nse_app --scenario FILE` selects a scenario; the default is
`examples/cask.nse`.

`nse_app --frames N --require-drawn` adds one assertion to that pass: exit 1,
with a line on stderr, unless the run's tracks **and** its dose slice were
submitted by the renderer. Hidden overlays and refused draws count as
zero even if their buffers still hold vertices. It is the opposite contract
from the plain pass, which exits 0 whether the run finished or not, so it
belongs only to a pass sized for
a result to arrive — a scenario with `[tracks] enabled`, few enough histories
that the run ends early, and frames to spare afterwards.
`scripts/check_app_draws_result.cmake` is that pass: it derives a tracks-enabled
copy of the cask, checks the copy is the cask with exactly one line changed, and
runs it at `--frames 400 --autorun 8`. The CI `app-smoke` job runs it as its
fourth arm.

## Running a scenario from the command line

`nse_cli` requires no GUI and no display, and drives the same run path as the
app, so any figure reported by the GUI is reproducible from a shell. The
examples below use POSIX paths; on Windows the executable is
`build\cli\Release\nse_cli.exe` and the arguments are unchanged.

```sh
./build/cli/nse_cli validate examples/cask.nse   # semantic check, no run
./build/cli/nse_cli print    examples/cask.nse   # canonical re-emit (idempotent)

# Run it. Progress goes to stderr and results to stdout, so `> out.txt` is clean.
./build/cli/nse_cli run examples/cask.nse --histories 500 > out.txt

# Overrides and CSV export (summary, per-cell deposition, per-species spectra,
# one plane of the mesh tally, and the recorded tracks).
./build/cli/nse_cli run examples/cask.nse \
    --histories 2000 --seed 12345 --csv out/ --quiet

# Threaded. `--threads 0` means every core; the default is 1.
./build/cli/nse_cli run examples/cask.nse --histories 2000 --threads 0

# A different plane of the mesh: axis x, y or z and a 0-based voxel index.
./build/cli/nse_cli run examples/cask.nse \
    --histories 2000 --csv out/ --mesh-slice x:3
```

Exit codes: `0` success; `1` the scenario could not be read or parsed, the run
failed, or the output could not be written; `2` usage; `3` scenario invalid,
with every problem printed one per line. A *syntax* error yields `1` and a
*semantic* one `3`: the reader and `validate()` are separate rule sets, and only
the latter accumulates a list of problems.

`--data-dir` overrides the nuclear-data directory, as in the app. An option
requiring a value rejects both an empty value and a following option used as
one, rather than silently configuring nothing; write `./-name` for a path that
genuinely begins with `-`.

`--threads N` and `--chunk C` drive the reduction, and only one of them changes
the answer. Histories are cut into blocks of `--chunk` (default 1024), each
transported into a private set of accumulators and folded into the master **in
ascending chunk index** — so the chunk size selects the summation order, and the
last ulps of every error bar follow it. `--threads` (default 1; `0` means every
core) changes only how many of those blocks are in flight at once: the same
`(seed, histories, chunk)` gives bit-identical results at one thread and at
sixty-four, which CI checks by running the reference scenario at `--threads 1`
and `--threads 4` and comparing the exported CSVs byte for byte. Both values are
recorded in `summary.csv` — `chunk` as given, `threads` as actually run, so
`--threads 0` records the worker count it resolved to — and the report on stdout
prints them beside the seed, so a run can be reproduced from what it printed.

`--mesh-slice AXIS:INDEX` picks which plane of the scenario's mesh tally goes
into `out/mesh_slice.csv`; without it the middle plane along z is written. A 3D
array has no natural CSV, so the export is a slice — one row per in-plane voxel,
with the voxel centre in cm beside the value, so a row can be placed whichever
axis was cut. `mesh_slice.csv` is written **whenever `--csv` is**, with its
header and no rows when the scenario has no mesh, so a consumer never has to
special-case a missing file; what the `value` column means — a flux or a folded
dose — is a function of the scenario alone and is named in `summary.csv`'s
`mesh_quantity` row rather than in a column that changes unit. The flag needs
`--csv` (without it there is no file to select a plane of) and refuses an index
past the mesh before the run rather than after it.

`out/tracks.csv` is the **track export** — the ordered list of positions the
particles actually visited, which is a record rather than a sample: it scores
nothing and has no error bar, and it exists so that a viewer can draw the thing
the numbers are about. A scenario asks for it with `[tracks] enabled = true`
(the committed cask ships with it off), and the three caps in that section are
the whole of what decides what a run records. One row per **vertex**, grouped by
track: the track's own fields — history, species, how it ended, whether it was
truncated, the weight it started with — repeat down its rows, then the vertex
index within the track and the position and energy. Like `mesh_slice.csv` it is
written **whenever `--csv` is**, with its header and no rows when the scenario
asked for no tracks, so the `--csv` file list never depends on the scenario.
Truncation is never silent: `summary.csv` carries `tracks_recorded`,
`tracks_dropped` and `vertices_dropped`, which say how much of the picture is
missing, and the `truncated` column says which tracks it went from. A recording
run reserves its arrays up front and prints what that costs before it starts,
including the multiple the chunked reduction clones — the same line a meshed run
prints for its tally.

Scenarios may be edited by hand — the reader is strict and reports the line
number of anything it rejects — but run `nse_cli print` over the result before
committing, as the committed files are in canonical form and CI compares them
byte for byte.

## Standalone acceptance drivers (outside the test suite)

Two Phase 8 neutron acceptance runs are too expensive for CI, a full-cask Watt
history being heavy-tailed at tens of milliseconds each. Their `ctest`
regressions therefore run a bounded smoke while the *converged* runs live in
separate executables. These build alongside the tests in any
`NSE_BUILD_TESTS=ON` configuration but are **not** registered with `ctest`, and
are run by hand. Both exit non-zero if their acceptance target is missed, so
they also serve as manual gates. The cask driver reuses the V-N5c harness
(`tests/engine/transport/cask_harness.hpp`), which since Phase 9 G1 builds its
cask from `examples/cask.nse` — the file the CLI and the app also read.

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
tests/references/openmc_slab_transmission.py`, which requires OpenMC 0.15.x with
the pinned ENDF/B-VIII.0 HDF5 library on `OPENMC_CROSS_SECTIONS`; see
[`tests/references/neutron_slab_transmission.provenance.md`](tests/references/neutron_slab_transmission.provenance.md).
The committed `V-N5d` and `V-N5c` `ctest` cases pin the CI-scale smoke and the
statistical-compatibility gate; these drivers supply only the converged numbers.

## Headless / engine-only mode

```sh
./scripts/build_and_test.sh --no-app   # or, the explicit commands:

cmake -B build -DNSE_BUILD_APP=OFF
cmake --build build
ctest --test-dir build
```

With `NSE_BUILD_APP=OFF` the GUI dependencies are never downloaded; only Catch2
is fetched, for the tests, and `NSE_BUILD_TESTS=OFF` disables that as well.
`nse_cli` is still built, as it links the engine alone, and CI additionally
*runs* it against `examples/cask.nse` in this job — validation, byte-exact
print idempotence, and a short run — exercising the GUI's run path without a
display. CI runs this configuration as a separate job, which is what
structurally guarantees the engine remains free of GUI dependencies. Where a
sandbox blocks GitHub downloads entirely, point FetchContent at local mirrors
with `-DFETCHCONTENT_SOURCE_DIR_<DEP>=/path/to/checkout`, `<DEP>` being `GLFW`,
`IMGUI`, `IMPLOT`, `NFD` or `CATCH2`.

CMake options: `NSE_BUILD_APP` (default ON), `NSE_BUILD_TESTS` (default ON),
`NSE_WERROR` (warnings as errors; ON in CI, default OFF).

## Data

At runtime the engine memory-maps the preprocessed nuclear-data binaries in
`data/processed/` (`photon.bin`, `electron.bin`, `relaxation.bin`, and since
Phase 8 `neutron.bin` and `neutron_thermal.bin`) and reads their cross-section
grids in place, with no parsing or transformation at load time. The sole
contract for that binary format is [`docs/data_format.md`](docs/data_format.md);
the C++ loader (`nse::data::DataLibrary`, `CrossSectionTable`, `Material`) is
written against that document alone and never sees an evaluated nuclear-data
format.

The binaries are a **regenerable cache**, distributed as a pinned GitHub Release
asset and fetched into `data/processed/` by `scripts/fetch_data.py` (see
Prerequisites), while the manifests (`data/processed/*.json`) remain committed
in git and each binary is validated on every open by payload SHA-256. They, and
the generated `engine/include/nse/data/atomic_weights.hpp`, are produced by the
offline Python pipeline; regenerate them with the commands in
[`tools/data_pipeline/README.md`](tools/data_pipeline/README.md) (`fetch` →
`build` → `emit-header` → `validate`). The C++ suite re-runs the Phase 0 XCOM
acceptance gate against these bytes through the full
loader/interpolation/mixture stack, so a stale or mismatched binary fails
`ctest`.

## Repository layout

- `engine/` — the `nse::engine` library (public headers under
  `engine/include/nse/`).
- `cli/` — the `nse_cli` headless front end (engine-only).
- `app/` — the GUI application: platform layer (GLFW/GL context), UI panels
  (ImGui/ImPlot), and the 3D scene renderer.
- `examples/` — committed `.nse` scenarios; `cask.nse` is the reference one,
  shared by the tests, the CLI and the app.
- `cmake/` — one pinned FetchContent module per third-party dependency.
- `tests/` — Catch2 unit tests (offline, headless).
- `scripts/` - build, nuclear-data fetch (`scripts/fetch_data.py`), and local-CI
  runners, including `scripts/sanitiser/` for the sanitiser leg (the suite under
  ASan+UBSan, and the threaded cases under TSan); see
  [`scripts/README.md`](scripts/README.md) for which apply to which platform.
- `tools/data_pipeline/` — offline Python data pipeline (Phase 0).
- `data/photon/` — NIST XCOM reference data (validation reference only).
- `data/electron/` — NIST ESTAR reference data (validation reference only).

## Licence

[0BSD](LICENSE) - use, copy, modify and distribute for any purpose, with no
obligation to credit the author or carry the notice. It is the most permissive
OSI-approved licence there is; the copyright line in `LICENSE` is informational
rather than a condition.

It covers only the code and documentation written for this project and nothing
else. The vendored glad loader, the bundled OFL-1.1 fonts under
`app/assets/fonts/`, the five libraries the build downloads, the nuclear data
under `data/` (including the derived runtime binaries distributed as a GitHub
Release asset), and the transcribed reference tables under `tests/references/`,
`data/electron/` and `engine/src/tally/` carry their own terms, set out in
[`THIRD_PARTY.md`](THIRD_PARTY.md).

In particular, 0BSD does not cover the NIST XCOM (SRD 8) and ESTAR (SRD 124)
validation-reference tables in `data/photon/` and `data/electron/` (which are
NIST Standard Reference Data and are never read at runtime). On 2026-12-03,
Dr Jack L. Glover (Radiation Physics Division, NIST, CC `data@nist.gov`)
granted written permission for non-commercial offline validation-reference use
of these tables in a public GitHub repository, with appropriate citations; see
[`THIRD_PARTY.md`](THIRD_PARTY.md) for the full record and all third-party
attributions.

Nothing here is qualified against any regulatory standard. The validation ladder
(`docs/physics_and_simulation.pdf`, chapter 13) says what has been checked and
against what; no output should be used as a radiation-safety figure without
independent verification.
