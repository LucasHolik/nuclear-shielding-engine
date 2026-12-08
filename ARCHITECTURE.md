# ARCHITECTURE.md

The repository map: current module responsibilities, ownership, dependencies
and architectural seams. Contributor policy lives in [AGENTS.md](AGENTS.md).
Build and usage instructions live in [README.md](README.md).

## Scope and maintenance

Update this file when a seam is added, moved or retired: a process family,
tally, geometry interface, top-level module or CMake target. Describe what
exists and why responsibilities are separated. Keep it at seam level rather
than making it a file inventory.

Stage status, implementation history, review records and measurements belong
in [docs/plan.md](docs/plan.md) and [docs/completed_plan.md](docs/completed_plan.md).
Locked project decisions live in [docs/rough_plan.md](docs/rough_plan.md),
design decisions in [docs/decisions.md](docs/decisions.md), known bugs in
[docs/bugs.md](docs/bugs.md), deferred work in
[docs/future_work.md](docs/future_work.md), and accepted behavioural limitations
in [docs/edge_cases.md](docs/edge_cases.md). Link to those records when needed;
do not duplicate their progress narratives here.

## Architectural rules

The project uses modified SOLID: clean interfaces at the seams and
data-oriented code inside the numerical hot path.

- Processes own interactions, navigators answer geometry queries, tallies
  accumulate scores, and data objects provide physics-ready lookups. Adding
  an interaction means implementing and registering a process, without
  editing a transport loop.
- Transport sees the navigator interface, not the CSG builder tree. UI panels
  consume copied application values, not live tallies or compiled CSG arrays.
- The engine is a C++20 library with no GUI dependencies. Raw evaluated data
  formats are read only by the offline Python pipeline.
- Cross-section lookup, flight steps and RNG use flat data and plain
  functions. Dispatch at a collision is acceptable; per-lookup or per-vertex
  polymorphism is not.
- Internal energy and length units are MeV and cm. Particle weight is explicit
  throughout scoring. Tallies retain statistical uncertainty, and Debug runs
  audit energy conservation per history.

## Top-level layout

| Path | Responsibility |
| --- | --- |
| `engine/` | Numerical engine, with public headers under `engine/include/nse/` and implementations under `engine/src/`. |
| `app/core/` | GUI-free application logic: editing, files, run control, copied scenes and snapshots, results and export. |
| `app/src/` | Window/context management, UI panels and OpenGL rendering. |
| `cli/` | Headless scenario validation, canonical printing and simulation commands, plus testable output-failure policy. |
| `examples/` | Canonical scenario inputs. `cask.nse` is shared by the app, CLI and tests. |
| `tools/data_pipeline/` | Offline conversion of evaluated libraries into the engine's binary format and generated atomic weights. |
| `data/processed/` | Regenerable runtime binaries (distributed as a GitHub Release asset and fetched by `scripts/fetch_data.py`) and committed provenance manifests. |
| `data/photon/`, `data/electron/` | XCOM, ESTAR and backscatter validation references, never runtime inputs. |
| `docs/` | Physics and algorithms, file-format contracts, planning, decision, bug and edge-case records. |
| `tests/` | Unit, integration, process and architectural guard tests, committed references and standalone acceptance drivers. |
| `cmake/` | Dependency pinning and build checks, including the GUI-header exclusion check. |
| `scripts/`, `.github/workflows/` | Local and hosted checks (with shared job definitions and enforced parity) plus `scripts/fetch_data.py` for fetching, verifying and packaging runtime binaries. |

## Engine internals

### Foundations and random numbers

`nse/core/` holds shared value types and constants. `Vec3` is a trivially
copyable vector of three doubles; physical constants and unit conversion
factors have one definition.

`nse/random/` owns the counter-based Philox generator and per-history
`Rng` streams. A stream is determined by the run seed and history index,
independently of worker scheduling. Fixed chunk reduction, described below,
makes the accumulated results independent of thread count as well.

### Data layer: `nse/data/`

The data layer turns validated binary data into immutable views, samplers and
material-level tables. File ownership, interpolation, distribution sampling
and material binding are separate responsibilities.

| Component | Responsibility |
| --- | --- |
| `MappedFile` | Owns a read-only mapping or byte buffer, without interpreting its format. |
| `DataLibrary` and `nsdb` | Validate NSDB layout and payload integrity and expose typed component spans. Format constants mirror `docs/data_format.md`. |
| `DataSet` | Opens the five runtime libraries independently, records per-file failures and applies requested material bindings. Missing data need not prevent the app opening. |
| `presets` | Owns the shared name-to-composition catalogue and constructs unbound materials. |
| `CrossSectionTable`, `LinearXsTable`, `FactorTable` | Interpolate photon log-log cross sections, neutron linear cross sections and momentum-transfer factors respectively. Different interpolation contracts remain separate. |
| Photon, electron, relaxation and neutron table definitions | Name binary table identifiers and typed views, keeping physics taxonomy out of the generic loader. |
| `RelaxationData`, `NeutronData`, `NeutronThermalData` | Expose bound element, nuclide and thermal-law views; collision and cascade physics live elsewhere. |
| `SpectrumSampler`, `NeutronAngularTable`, `NeutronSpectrumSampler` | Sample bound secondary-energy or angular distributions and provide the moments and probabilities needed by binding. |
| `PairTable`, `KalbachSampler`, `TabulatedAESampler`, `NeutronPhotonProduction` | Evaluate neutron yields and distribution parameters, sample correlated energy-angle laws, and expose photon-production data. |
| `MultipleScatteringSampler`, `sample_soft_loss` | Supply condensed-step deflection and soft-loss sampling. They are stepping mechanics rather than discrete processes. |
| `Material` | Combines composition and microscopic data into bound macroscopic tables and collision-channel views. |

`DataSet` and its libraries must outlive bound materials and samplers. Binding
runs in order: photon, neutron (with any declared thermal law), then electron,
doing table combination and reconstruction once so flight and step queries use
flat tables. Photon binding provides total, partial and subshell cross sections;
electron binding provides total/restricted stopping powers, range/inverse-range
tables, hard channels, optional multiple scattering, soft-loss variance and
in-flight annihilation, splitting one angular law between a condensed soft cone
and discrete hard elastic events. Neutron binding expands elements via the
nuclide directory, builds a material union-grid total and exposes per-nuclide
channels; a thermal law alters both channel sampling and sub-cutoff total cross
sections, so missing or incompatible laws fail at binding.

### Physics processes: `nse/physics/`

Each process implements an interaction contract and its manager owns selection
and registration; the photon, electron and neutron families stay separate:

- `Process` / `ProcessManager`: Compton, Rayleigh, photoelectric and pair
  production, including the implicit-capture absorption/scatter split and
  photon coupling vs kerma mode.
- `ElectronProcess` / `ElectronProcessManager`: hard ionisation, bremsstrahlung,
  hard elastic scattering and positron in-flight annihilation, selected from
  material-bound hard cross sections and particle applicability.
- `NeutronProcess` / `NeutronProcessManager`: joint nuclide and channel
  selection across elastic, inelastic (scatter side of implicit capture),
  absorption, residual absorption and thermal scattering.

Sampling accounts for deposited energy, surviving primary and secondaries (plus
released energy and free-gas thermal exchange for neutrons); registration
factories configure process sets without touching transport. `relaxation`
samples vacancy cascades from `RelaxationData` and deposits residual binding
energy; `kinematics` and `neutron_kinematics` own data-free sampling, rotations,
boosts and thermal target motion. `attenuation` separates pure Beer-Lambert
mathematics from its material adapter so the GUI and validation can read plain
curve values.

### Geometry and navigation: `nse/geometry/`

`Navigator` exposes cell, material and boundary queries. Unclaimed space is
vacuum (particles cross interior voids and escape when no geometry remains
ahead); `SlabGeometry` provides a simple x-axis stack. The CSG subsystem splits
builder validation and material association, compiled storage (deduplicated
surfaces, postfix sense expressions, axis-aligned bounds and flat surface
kernels for planes, spheres and infinite cylinders), and `CsgNavigator`
(boundary robustness, pseudo-crossing rejection and directional on-surface
resolution). Cells must not overlap and there is no acceleration structure;
while the builder supports general Booleans, scenario compilation currently
constructs nested finite cylinders about the origin.

### Transport: `nse/transport/`

`Particle` carries state and statistical weight; `ParticleStack` is the shared
flat secondary bank. `Source` supplies point-isotropic and pencil-beam emission,
and `WattSpectrumSource` decorates an inner source to override energy sampling;
sources own parameter validation and bounded rejection failures.

The internal `detail::FlightLoop<Physics>` template (kept out of public headers)
owns shared photon and neutron flight mechanics: free-path sampling, movement,
scoring, boundary crossings, collision dispatch and variance reduction, with
compile-time species policies exposed via `TransportLoop` and `NeutronLoop`.
`WeightControl` handles implicit capture, roulette and importance splitting
(sharing crossing-ratio limits with preflight and checking crossings before
split conversion), while `StepAudit` tracks variance-reduction weight deltas
and neutron released energy.

`ElectronLoop` owns condensed-history stepping over material range tables with
hard-event free paths, optional multiple scattering (a stepping operation),
boundary-aware sub-moves and soft-loss straggling; stopped positrons push
annihilation photons onto the shared stack, and incompatible mixed-elastic
configurations are refused rather than silently dropping hard scattering.

`TrackRecorder` is an instrument separate from statistical tallies: flat
reserved arrays store vertices and track ranges with explicit caps and
truncation metadata, recording scored moves without per-vertex virtual dispatch
or reallocation and merging deterministically in history order.
`Instrumentation` carries optional instruments alongside `Tallies`.

### Tallies: `nse/tally/`

`MomentAccumulator` owns means, uncertainty and diagnostics (Welford updates and
Chan merging); `BinnedHistoryAccumulator` owns per-history buffering and commit,
tracking open histories explicitly and refusing invalid merges or clears.
`SurfaceTally`, `TrackLengthTally` and `EnergyDepositionTally` score by weight,
commit once per history to preserve intra-history correlations, and own their
shape and merge logic so reduction stays agnostic to bins and normalisation.

Spatial mesh tallying separates `MeshGrid` (Cartesian indexing, segment clipping
and voxel traversal), `SparseHistoryAccumulator` (bulk zero-settlement requiring
settled state before reads), and `MeshTally` (combining geometry and fixed
response-weighted or energy-binned accumulation under an accumulator cap).
`MeshResponse` and flux-to-dose folding share bin-midpoint arithmetic; `dose` is
pure post-processing over named coefficients in `dose_tables` (validated against
`tests/references/`). `transport::Tallies` wires optional aggregate and
species-specific flux/mesh slots scored per straight segment (electron hinge
sub-moves separately), without drawing RNG.

### Simulation and run assembly: `nse/sim/`

`Scenario` is a serialisable value with no engine ownership. `scenario_io` owns
strict syntax and canonical, locale-independent writing; `validate()` owns
semantic preflight with field-specific errors. Source assembly lives in
`scenario_compile`, tally construction and species-slot selection in `TallySet`,
and interaction selection in process factories.

`compile(Scenario, DataSet)` assembles a non-copyable, non-movable `RunSetup`
(deduplicated bound materials, navigator, source, process managers, cell volumes,
tallies and optional recorder) and checks post-binding energy limits. Callers
must keep `DataSet` alive; `TallySet` owns tallies and `RunSetup` owns the
recorder. `Simulation` routes particles to the three loops, drains the shared
stack and checks `source + vr_delta + q_released = deposited + escaped` per
history in Debug builds (including positron annihilation).

Histories run in fixed-size chunks pulled from a bounded `ChunkPartial` pool and
merged in ascending chunk index under one mutex, so summation order depends on
chunk size rather than thread count. `cancel` stops between chunk claims
(completed prefix), whereas cooperative fast-abort (`abort`) stops within a
history and discards incomplete partials. `ChunkPartial` clones and merges
supplied tallies/instruments only after checking compatibility, aliasing, open
histories and recorder state; compile-time wiring guards ensure new slot
fields are handled in reduction. Shared chunk, worker, pool and footprint
functions serve simulation, preflight, CLI reporting and the app's memory
budget.

`RunOptions`, `LiveCounters`/`LiveProgress`, `RunObserver` and `AsyncRun` form
the live control seam: observer callbacks run inside the merge critical section
(where tally/instrument views are valid), `LiveCounters::snapshot()` reads
intra-chunk atomics lock-free, and `AsyncRun` owns thread lifetime with abort
and join on destruction. `report` owns text/CSV schemas, the export file roster
and stream writers shared by CLI and GUI; callers own filesystem I/O.

## Application boundaries

`nse_app_core` derives presentation values and controls runs without window or
graphics dependencies.

| Component | Responsibility |
| --- | --- |
| `EditModel` and edit helpers | Own the working scenario, dirty state, replacement generation, late data attachment, section/panel-routed validation, authoring helpers and generation-scoped input buffers. |
| `FileModel` | Loads scenarios, verifies canonical round trips before saving and manages recent paths. |
| `preset_materials`, `AsyncDataLoader` | Adapt the shared data set and preset catalogue for startup and analytic plots, binding `DataSet` off the UI thread. |
| `budget` | Applies the app's memory policy to shared engine footprint calculations. |
| `RunController` | Owns off-thread compilation and run lifetime, start/stop/apply/discard transitions, live progress, physics staleness checks, primary run-control classification, standing display request, collected-run refreshes and the UI exception boundary. |
| `run_snapshot`, `SnapshotPublisher` | Exchange bounded observer-visible result buffers and one exactly copied selected voxel between worker and UI under separate buffer and request locks. |
| `run_scene` | Copies spatial invariants (`RunInvariants` / `RunScene`), validates preview graphics, builds framing bounds and selects active geometry. |
| `camera` | Owns camera pose, view presets, finite framing/clipping, render-coordinate mapping, projection and pick rays. |
| `viewport_guides` | Builds opt-in normalised 3D line-segment guides (selected voxel, source, mesh bounds, axes triad) in core coordinates. |
| `viewport_input` | Resolves scene identity, view resets, preset persistence, gesture ownership and target-size/upload keys. |
| `track_view` | Builds flat track segment buffers, owns the species colour table and intensity rule, keys uploads by retained payload identity and derives Tracks panel state. |
| `mesh_plane` | Owns plane-to-grid mapping, in-plane extents, world slice rectangles, sampled cell grids and voxel pick rays. |
| `heatmap_view` | Owns the colour table, scale rule, legend ticks, sampled counts, selected-voxel diagnostics, the two separate slice vertex streams (geometry and scalars) with independent upload keys, and selection-recording eligibility. |
| `layout` | Owns dock-layout versioning, layout presets, ini keys and default-layout rebuild rules. |
| `results_view`, `results_export`, `live_run_view` | Expose measured results, live run rates/status and staleness flags as plain values, and dispatch engine CSV exports after collection. |
| `attenuation_cache` | Keys analytic attenuation curves so they recompute only on input or data-readiness changes. |
| `settings` | Persists user preferences, applies environment overrides and resolves frame pacing (`vsync`, event wait, or monitor-rate sleep). |
| `run_state`, `frame_stats` | Hold the run-state enum/name and main-loop frame-duration diagnostics. |

`RunController` snapshots and compiles the working scenario off the UI thread,
so edits never mutate a running simulation. `Stop`, `Apply` and `Discard`
trigger cooperative mid-history abort (`AsyncRun::request_abort()`): `Stop`
retains already-merged chunks as a bit-exact prefix (`D-008`), whereas `Apply`
and `Discard` drop partial results; export requires a safe collected result.

`SnapshotPublisher` fills display buffers inside observer callbacks outside its
buffer-exchange lock so the UI never walks live tallies or recorder arrays. A
mesh plane is copied up to a display voxel budget (alongside one exact selected
voxel and its spectrum), while post-collection display changes re-query master
tallies without altering retained progress or full-resolution CSV export.
`track_view` builds immutable line-pair segments keyed by retained payload
identity (refusing unrepresentable vertices cleanly), with fade, intensity and
visibility handled as uniforms and draw toggles. `mesh_plane` (voxel location)
and `heatmap_view` (colour/scale mapping) share no state: the slice is drawn as
two separate vertex streams (cell geometry vs scalar values) sharing one colour
table with the legend, so live runs re-upload scalars alone and camera gestures
re-upload neither.

`app/src/main.cpp` coordinates `app/src/platform/` (window, OpenGL 3.3 context,
swap pacing and native `FileDialog` via `nativefiledialog-extended` with an
ImGui text-path modal fallback, `D-005`), `app/src/ui/` (docking workspace,
bundled OFL typography and HiDPI scaling per `D-006`, input routing and panels)
and `app/src/render/` (`SceneView`, shaders). Interactively, `Window` opens
immediately while `AsyncDataLoader` binds data off-thread (`--autorun` waits
deterministically before starting its frame countdown, `D-007`). `SceneView`
renders geometry, tracks, opt-in `ViewportGuides` (`D-012`) and the transparent
heatmap slice last (depth writes off), saving and restoring modified GL state
before ImGui draws. UI construction precedes scene selection and rendering, while
viewport clicks resolve against the previous frame's camera pose and drawn
slice and record only when the active plane matches. Panel ownership (`Tallies`,
`Tracks`, `Heatmap`), adaptive primary run control, layout persistence, 1-based
UI cell numbering and shortcut bindings follow [docs/decisions.md](docs/decisions.md)
(`D-009` to `D-011`) and [docs/edge_cases.md](docs/edge_cases.md).

## Build and target topology

| Target | Built when | Dependencies |
| --- | --- | --- |
| `nse_engine` / `nse::engine` | Always | Standard library and `Threads::Threads`. |
| `nse_cli` | Always | `nse::engine` and `nse_cli_io`. |
| `nse_cli_io` | Always | Standard-library stream I/O; exposes output-failure policy for tests. |
| `nse_app_core` | App or tests enabled | `nse::engine`, with no GUI dependencies. |
| `nse_app` | `NSE_BUILD_APP=ON` | Engine, app core, `nse_glad`, GLFW, Dear ImGui, ImPlot and `nse::nfd`. |
| `nse_tests` | `NSE_BUILD_TESTS=ON` | Engine, app core, CLI I/O support, Catch2 and threading support. |
| `nse_viewport_checks` | App and tests enabled | App core and ImGui; headless panel adapter checks with no window or GL init. |

GUI dependencies live solely inside the `NSE_BUILD_APP=ON` branch; `nse_warnings`
applies common compiler flags and `cmake/no_gui_includes.cmake` verifies at
configure time that `nse_app_core` includes no GUI headers. External dependencies
are pinned in `cmake/`.

## Validation and tooling boundaries

Unit and integration suites (`tests/engine/`, `tests/app/`, `tests/cli/`) run
offline and headlessly. `tests/process/` runs executable, inventory and guard
checks via CTest, including `nse_viewport_checks` for headless ImGui panel input
behaviour. Independent reference tables live in `tests/references/`, and longer
acceptance drivers live in `tests/standalone/`.

Windowed app-smoke tests and `CameraSmoke` (`app/src/render/camera_smoke.cpp`)
exercise the production viewport, camera, projection, upload reuse and
`--autorun --require-drawn` overlay submission checks; cross-thread CSV
determinism and smoke-fixture rules are documented in
[docs/edge_cases.md](docs/edge_cases.md).

Local scripts and hosted workflows share job definitions across `main` and
`sanitisers` legs, enforced by `tests/process/check_ci_parity.cmake` (with
sanitiser flags centralised in root `CMakeLists.txt`). `scripts/lint/` owns
static checks outside the build, with `check_thread_safety_all.py` and
`thread_safety_rules.txt` guarding engine thread safety. `scripts/agents/setup-cloud-env.sh`
provisions cloud agent containers manually and never substitutes for CI checks.

## Data and execution flow

```text
Evaluated EPICS2017 / ENDF libraries
  -> tools/data_pipeline/ via openmc.data (and the endf package openmc reads ENDF-6 through)
  -> data/processed/*.bin and provenance
  -> DataSet / DataLibrary
  -> bound Material tables and samplers
  -> processes and transport

Scenario file or editable scenario value
  -> parse and validate
  -> compile with DataSet
  -> RunSetup
  -> Simulation / AsyncRun
  -> ordered tally and recorder reduction
  -> RunResult and sim::report
  -> text / CSV

Compiled RunSetup -> copied RunScene and RunInvariants
Live observer    -> SnapshotPublisher -> UI-owned RunSnapshot
Editable model   -> independent preview
Copied values   -> UI panels and selected renderer input
```

Raw evaluated formats stop at the Python pipeline. Runtime binary details are
specified in [docs/data_format.md](docs/data_format.md); scenario grammar is
specified in [docs/scenario_format.md](docs/scenario_format.md).
