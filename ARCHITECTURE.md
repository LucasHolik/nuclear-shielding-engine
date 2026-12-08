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

`DataSet` and its libraries must outlive bound materials and samplers that
view their storage. Binding order is photon, neutron with any declared thermal
law, then electron. The expensive combination and reconstruction work happens
at binding time; flight and step queries use flat tables.

Photon binding supplies total and partial cross sections, including subshell
queries. Electron binding supplies total or restricted stopping powers,
range/inverse-range tables, hard interaction channels, optional multiple
scattering, soft-loss variance and in-flight annihilation cross sections.
The mixed elastic model splits the same angular law between a condensed soft
cone and discrete hard elastic events.

Neutron binding expands elements through the library's nuclide directory,
precomputes a material union-grid total and exposes a per-nuclide channel
roster. Declaring a thermal law changes both channel sampling and the total
cross section below its cutoff; a missing or incompatible law is a binding
error. This choice belongs to binding because it changes free paths as well
as collisions.

### Physics processes: `nse/physics/`

Each process implements an interaction contract; its manager owns selection
and registration. The photon, electron and neutron families have different
contracts and remain separate.

- `Process` and `ProcessManager` cover Compton, Rayleigh, photoelectric and
  pair-production interactions, including the absorption/scatter split used
  by implicit capture. Photon coupling controls whether charged secondaries
  are transported; kerma remains a supported mode.
- `ElectronProcess` and `ElectronProcessManager` cover hard ionisation,
  bremsstrahlung, hard elastic scattering and positron in-flight annihilation.
  Selection uses material-bound hard cross sections and particle applicability.
- `NeutronProcess` and `NeutronProcessManager` select a joint nuclide and
  reaction channel from the material roster, then dispatch by channel class.
  The registered set covers elastic, inelastic, absorption, residual absorption
  and thermal scattering. Surviving inelastic channels belong to the scatter
  side of implicit capture.

Process sampling accounts for deposited energy, any surviving primary and
secondaries. Neutron reactions also report released energy; free-gas thermal
exchange uses the same ledger. Registration factories configure process sets
without changing transport mechanics.

`relaxation` samples vacancy cascades from `RelaxationData`, closing the
energy balance by depositing the residual binding energy. `kinematics` and
`neutron_kinematics` own data-free sampling, rotations, boosts and thermal
target-motion mathematics.

`attenuation` provides the analytic Beer-Lambert baseline. Pure attenuation
mathematics and its material adapter are separate, with plain curve values
available to the GUI and validation code.

### Geometry and navigation: `nse/geometry/`

`Navigator` exposes cell, material and boundary queries to transport.
Unclaimed space is vacuum: particles can cross an interior void and re-enter
geometry; escape occurs when no geometry remains ahead. `SlabGeometry`
provides a simple stack along the x axis.

The CSG implementation has three parts:

- The builder validates box, sphere and cylinder primitives and Boolean
  combinations, associates cells with materials and compiles the result.
- The compiled representation holds deduplicated surfaces, per-cell postfix
  sense expressions and axis-aligned bounds. Surface kernels use flat records
  and plain functions for planes, spheres and infinite cylinders.
- `CsgNavigator` queries this representation and owns boundary robustness,
  including pseudo-crossing rejection and directional on-surface resolution.

Cells must not overlap. The runtime does not use an acceleration structure.
The engine builder supports general Boolean geometry; scenario compilation
currently constructs nested finite cylinders about the origin.

### Transport: `nse/transport/`

`Particle` carries state and statistical weight; `ParticleStack` is the
flat secondary bank shared by all species. `Source` implementations supply
point-isotropic and pencil-beam emission. `WattSpectrumSource` decorates an
inner source, replacing its energy while retaining position, direction and
species sampling. Source parameter checks and bounded rejection failures
belong to the source seam.

The internal `detail::FlightLoop<Physics>` template owns shared photon and
neutron flight mechanics: free-path sampling, movement, scoring, boundary
crossings, collision dispatch and variance reduction. Its compile-time
policy supplies species-specific cross sections, termination and sampling.
`TransportLoop` and `NeutronLoop` expose the two concrete implementations;
the template stays outside the public headers.

`WeightControl` handles implicit capture, roulette and importance splitting.
Crossing-ratio limits are shared with scenario preflight, and actual crossings
are checked before split-count conversion. `StepAudit` records variance
reduction energy adjustments and neutron released energy.

`ElectronLoop` owns condensed-history stepping over material range tables,
with hard-event free paths, optional multiple scattering, boundary-aware
sub-moves and soft-loss straggling. Discrete events use
`ElectronProcessManager`; multiple scattering remains a stepping operation.
Stopped positrons emit their annihilation photons onto the shared stack.
Incompatible mixed-elastic configurations are refused rather than losing
their hard-scattering contribution.

`TrackRecorder` is an instrument, separate from statistical tallies.
Reserved flat arrays store vertices and track ranges, with explicit caps and
truncation metadata. Recording follows scored moves without per-vertex virtual
dispatch or reallocations. Ordered merging retains a deterministic prefix of
history order. `Instrumentation` carries optional instruments beside the
`Tallies` wiring into loops, reduction and observer callbacks.

### Tallies: `nse/tally/`

`MomentAccumulator` owns means, uncertainty and diagnostics, using Welford
updates and Chan merging. `BinnedHistoryAccumulator` owns per-history
buffering and commit. Buffered tallies track open histories explicitly and
refuse invalid merges or clears.

`SurfaceTally`, `TrackLengthTally` and `EnergyDepositionTally` score
through particle weight and commit once per history, preserving correlations
between contributions from that history. Shape and merge operations belong to
each tally so the reduction need not know its bins, regions or normalisation.

The spatial estimator separates three responsibilities:

- `MeshGrid` owns Cartesian indexing, segment clipping and voxel traversal.
- `SparseHistoryAccumulator` commits touched bins and settles omitted zero
  samples in bulk. Reads require settled state.
- `MeshTally` combines geometry and accumulation, with response-weighted or
  energy-binned modes fixed at construction and a cap on accumulator storage.

`MeshResponse` and flux-to-dose folding share bin-midpoint arithmetic so
their response definitions agree. `dose` is pure post-processing;
`dose_tables` owns named runtime coefficients. Independent reference data
under `tests/references/` validate those coefficients.

`transport::Tallies` is a non-owning wiring record with optional aggregate
and species-specific flux and mesh slots. Each loop scores its resolved species
slot beside the aggregate slot. Mesh scoring receives the actual straight
segment; electron hinge sub-moves are scored separately. Tallying draws no RNG.

### Simulation and run assembly: `nse/sim/`

`Scenario` is a serialisable value, with no engine object ownership.
`scenario_io` owns strict syntax and canonical, locale-independent writing;
`validate()` owns semantic preflight and returns field-specific problems.
Source assembly belongs to `scenario_compile`, tally construction and
species-slot selection to `TallySet`, and interaction selection to process
factories.

`compile(Scenario, DataSet)` assembles one `RunSetup`: deduplicated bound
materials, geometry and navigator, source, process managers, configuration,
cell volumes, tallies and optional recorder. It also checks energy limits
that only exist after data binding. `RunSetup` is non-copyable and
non-movable; its internal views and references require stable lifetimes.
The caller keeps the `DataSet` alive. `TallySet` owns tallies; `RunSetup`
owns the recorder separately.

`Simulation` drives the supplied geometry, processes and source, routing
particles to the three concrete loops and draining secondaries through the
shared stack. It commits histories and produces `RunResult`. Debug runs check
`source + vr_delta + q_released = deposited + escaped` per history,
including the positron annihilation budget.

Histories run in fixed-size chunks. Workers claim chunks independently and
score into private `ChunkPartial` instances from a reusable bounded pool.
Partials merge in ascending chunk index under one mutex. The chunk size
determines summation order; thread count does not. Cancellation (`cancel`) is checked between chunk claims, so a cancelled result
represents a completed prefix; cooperative fast-abort (`abort`) stops workers
within a history and discards incomplete and unmerged partials when partial
results are not kept.

`ChunkPartial` clones and merges the supplied tally and instrument wiring,
rather than requiring a `TallySet` owner. It checks wiring compatibility,
aliasing, open histories and recorder state before folding, preventing partial
updates on refusal. Compile-time wiring guards require additions to the slot
records to be accounted for in reduction.

Shared chunk, worker, pool and footprint functions provide the arithmetic
used by simulation, scenario preflight, CLI reporting and the app's memory
budget. Consumers do not maintain their own allocation estimates.

`RunOptions`, `LiveCounters`/`LiveProgress`, `RunObserver` and `AsyncRun` form the
live control seam. Observer callbacks run inside the merge critical section;
tally and instrument views are valid only during the callback, while
`LiveCounters::snapshot()` reads atomic intra-chunk progress lock-free.
`AsyncRun` owns thread lifetime, cooperative cancellation/abort and collection,
and aborts and joins on destruction.

`report` owns text and CSV schemas, the export file roster and writer
dispatch. CLI and GUI exports use this same definition. Writers take caller
streams; callers own filesystem actions and failure reporting.

## Application boundaries

`nse_app_core` derives presentation values and controls runs without window
or graphics dependencies.

| Component | Responsibility |
| --- | --- |
| `EditModel` and edit helpers | Own the working scenario, dirty state, replacement generation, late data attachment, section- and sub-panel-routed validation (`mesh_problems`, `tracks_problems`, `cell_tally_problems`), shell/mesh/energy-edge authoring helpers, and generation-scoped numeric/string box buffers (`NumberBoxes`, `StringBox`) with shortest round-trip input rules. |
| `FileModel` | Loads scenarios, verifies canonical round trips before saving, and manages recent paths (including clearing and live recent-file path switching). |
| `preset_materials` and `AsyncDataLoader` | Adapt the shared data set and preset catalogue for startup and analytic plots, loading `DataSet` asynchronously off the UI thread. |
| `budget` | Applies the app's memory policy to shared engine footprint calculations. |
| `RunController` | Owns one compiled run (compiled asynchronously on a background worker), asynchronous lifetime, start/stop/apply/discard transitions, live intra-chunk progress, physics-relevant staleness checks (ignoring `scenario.name`), adaptive primary Run/Re-run/Restart control classification (`resolve_primary_run_control`), the standing display request, the collected-run view refresh and the UI exception boundary. |
| `run_snapshot` and `SnapshotPublisher` | Copy run invariants and observer-visible results into buffers whose ownership is exchanged between worker and UI, bounded by a display budget and carrying one exactly copied mesh voxel; the UI's request crosses as one guarded value. |
| `run_scene` | Copies spatial metadata and compiled-cell descriptions, validates preview graphics values, builds the per-run framing union and selects the active geometry. |
| `camera` | Owns camera pose, view presets (`CameraPreset`: Iso, XY, XZ, YZ), finite framing and clipping, the shared render-coordinate mapping, projection and rays. |
| `viewport_guides` | Builds opt-in normalised 3D line-segment guides (selected voxel highlight, source crosshair and pencil-beam arrow, mesh bounds wireframe, and XYZ axes triad) in GUI-free core coordinates, dropping unrepresentable parts cleanly. |
| `viewport_input` | Resolves scene identity, reset, view-preset persistence and gesture ownership, checks logical-to-physical target sizes and keys geometry uploads by values plus mapping. |
| `track_view` | Builds the flat track segment buffer under the active mapping, owns the species colour table and the intensity rule shared by legend and shader, decides which payload a frame may draw, carries `TrackDisplay::visible` as a draw-only toggle, keys track uploads by retained payload identity, and derives the Tracks panel's state and display cost. |
| `mesh_plane` | Owns every statement about where a mesh voxel is: the plane-to-grid mapping and its in-plane extents, which world axis a row, a column and the slice normal run along, the plane's world rectangle and voxel spans, the cell grid a sampled picture is drawn as, and the ray that names an original voxel. |
| `heatmap_view` | Owns the shared colour table and its scale rule, turning a voxel value into a normalised position or an explicit no-value or under-range marker; derives the Heatmap panel's state, legend ticks, sampled counts and exactly copied selected voxel with its named error diagnostic; and builds the drawn slice's two flat vertex streams with their separate upload keys, its display cost, the draw-time visibility fence, the picture a click was aimed at and the rule saying whether a click on it may be recorded as a selection at all. |
| `layout` | Holds the dock layout's version (`kLayoutVersion = 3`), layout presets (`Standard`, `Split Analysis`, `3D Focus`) and ini keys (`layout_preset_key`, `parse_layout_preset`), the rule deciding whether the default layout is rebuilt and the version an ini is written back with, so panel changes are reachable by users with a saved layout and a later build's layout survives an older one being run. |
| `results_view` and `results_export` | Provide measured results, live in-flight zero-merged status and stale-scenario flags as plain values, and export the engine's CSV set after safe collection. |
| `live_run_view` | Defines `RunRates` and `LiveRunView` shared between `RunController` and `results_view` without coupling render/view headers to controller lifetime. |
| `attenuation_cache` | Defines `AttenuationCacheKey` (`material_index`, `energy_MeV`, `max_thickness_cm`, `show_coherent`, `data_ready`) so analytic attenuation curves recompute only when inputs or data readiness change. |
| `settings` | Persists key/value application settings (`memory_budget_mib`, `recent_file_override`, `vsync`, `max_fps`, `idle_throttling`), applies environment-variable overrides and resolves frame-pacing decisions (`vsync`, event wait, or monitor-rate sleep). |
| `run_state` | Holds the run-state enum and its name, so view models need no controller header. |
| `frame_stats` | Accumulates frame-duration measurements supplied by the main loop. |

The controller takes a copy of the working scenario at start and compiles it
off the UI thread. Edits cannot mutate a compiled run. Stop, Apply, and Discard
during transport all request cooperative fast abort (keeping already-merged
chunks on Stop as a prefix-exact result, and discarding partial runs on Apply
and Discard), or cancel an in-flight compilation cleanly.
New and successful Open hide the discarded run while collection completes.
Failed Open preserves the existing model and run. Export is
refused while a run is in flight or has no successful collected result.

`RunInvariants` owns the copied `RunScene`, including cells, bound material
names, volumes, bounds, mesh dimensions and expanded postfix descriptions.

The heatmap seam is split in two deliberately. `mesh_plane` answers where a
voxel is and `heatmap_view` answers what colour it is; the first fails by
misplacing a voxel and the second by misreading a value, and they share no
state. Both read the copied invariants and a published frame, never a tally.
The colour table, the scale rule and the legend's ticks are one definition
serving the legend and the shader alike: the shader looks a position up and
derives nothing, so a scale change rebuilds only the scalar stream and a camera
gesture rebuilds nothing. A picked voxel is resolved through the grid's own
arithmetic rather than through the drawn picture, so a sampled display cannot
turn a selection into its nearest shown neighbour. The derived view names the
plane its numbers are of, which is the published frame's and not the standing
request's, and carries the plane still on its way beside it.

The drawn slice is vertex data, not a texture: a display budget can legitimately
return one row of tens of thousands of columns, which no guaranteed texture
dimension covers, while a vertex array is bounded only by the size conversions
the renderer already states. Its two streams are separate because they move for
different reasons — cell corners with the plane, the cell grid and the render
mapping, scalars with the values and the scale — so a live run re-uploads values
alone and a camera gesture, an opacity change or a progress-only callback
re-upload neither. Visibility and opacity are uniforms and a draw decision, and
a suppressed picture builds an empty buffer rather than none, which is what
clears a finished run's slice when the scenario is replaced.
The controller assigns a local generation shared with result snapshots.
Compiled geometry is selected by default, and `SceneView::set_track_visible`
toggles recorded tracks as a draw-only decision without rebuilding GPU buffers. An explicit working preview uses
independent shell values, needs no nuclear data and suppresses result overlays.
Invalid graphics values clear the wireframe and carry a display message.

The publisher fills snapshot data inside observer callbacks, outside its
short buffer-exchange lock. The UI owns its current buffer; it never walks
live engine tallies or recorder arrays. Track copies are retained once the
recorded set freezes, with refreshes for changed display requests or
cancellation.

The UI's display request crosses as one value under its own short lock, never
the buffer-exchange one, so no callback can read a plane, a budget and a voxel
that were never asked for together. A mesh plane is copied at most to the
requested voxel budget, by indices chosen before any value is read, and carries
the original in-plane indices and the full extents beside what it shows; one
named voxel is copied exactly, with its centre and, in energy-binned mode, its
per-bin spectrum. Once a run is collected the controller re-fills the same frame
from the master tallies for a changed request, under the precondition the CSV
export already uses, and re-uses the retained progress so the run's own numbers
do not move. Full-resolution CSV export stays on the engine's writers and never
sees the display budget.

Recorded tracks reach the picture as a flat line-pair buffer built from one
immutable payload: a segment is two consecutive vertices of a single track, both
of its ends carry the segment's own end-vertex energy and species colour, and no
segment spans two tracks. An unrepresentable vertex clears the whole buffer with
a message rather than drawing a representable subset. The camera's framing bounds
are a per-run constant built with the run's other spatial invariants, so an
arriving, growing or re-copied payload never refits the view. Track uploads are
keyed by the retained payload handle, the run identity and the render mapping;
fade and intensity are shader uniforms over attributes already in the buffer, so
neither they nor a camera gesture rebuilds it.

`app/src/main.cpp` coordinates these seams. `platform/` owns the window,
GL context, swap interval, monitor refresh query, event-wait timeout and
native OS file/folder dialogs (`FileDialog` via `nativefiledialog-extended`,
degrading to `unavailable` when no desktop portal is active),
`ui/` owns theme styling, HiDPI font loading (bundled `Inter` and
`JetBrains Mono` under `app/assets/fonts/`), formatting and input routing, and
`render/` owns GL resources and draws supplied flat data. In interactive runs, `Window`
opens immediately while `AsyncDataLoader` binds nuclear data on a worker
thread; `--autorun` waits deterministically before starting its frame
countdown, and scripted `--frames` passes disable user config I/O and
frame-pacing sleeps. `SceneView` renders the selected
cylinder buffer, the track segment buffer, optional 3D `ViewportGuides` (uploaded
via opt-in `set_guides` and omitted from `drawn_track_vertices()` /
`drawn_heatmap_vertices()` and `--camera-smoke`), and the heatmap slice into one
framebuffer using a completed `CameraFrame`; it normalises tessellation in
double before checked float uploads. The slice is the one transparent surface
and is drawn last with depth writes off, which makes the pass order-independent
because its cells are coplanar; a second transparent surface would need sorting
and this rule rewriting rather than extending. Every piece of state the passes
touch — framebuffer, viewport, program, vertex array, the three enables, the
depth write mask, the blend function and the active texture unit's binding — is
saved and restored before ImGui draws. Camera gestures change uniforms only. The
three buffers carry separate messages, so a refused overlay never blanks the
shields and a refused shield is never reported as an overlay failure. The only
texture the slice pass uses is the app core's colour table, uploaded once and
sampled by the same nearest-entry rule the legend reads it with.
`ViewportPanel` translates one ImGui image item's input into plain requests,
including the pointer's absolute position. `ViewportState` reports a completed
click — a left press that ended on the image without moving the camera or
zooming — which main answers against the previous frame's resolved viewport,
because UI construction precedes camera resolution and that is the pose the
click was aimed at. Main keeps the last frame's drawn heatmap beside that pose
and for the same reason, since a callback swapped in at the start of a frame can
replace the plane before the click made against the previous frame's picture is
answered. The picked voxel reaches the controller through its named selection
call, and only when the app core says the click can be recorded where it was
aimed: the pick is answered against the plane that was on screen and recorded
against the plane the request names, so those two must index the same grid axes,
and there must have been a drawn picture to aim at.
UI construction precedes scene selection and FBO rendering,
so file commands and edits affect the picture in the same frame. The texture
name remains stable while its storage resizes. Compiled inspection and editable
shell controls remain separate. Under `D-009`, `Tallies` focuses on per-cell
tallies, `Tracks` owns both track-recording configuration and track viewing, and
`Heatmap` owns both mesh tally setup and the slice, sampled counts and selected
voxel it draws. File and close guards run independently of docked panel visibility, using native
`FileDialog` pickers with a compact fallback text-path modal when no desktop
portal is active. The persistent Top Simulation Toolbar and Bottom Status Bar
reserve viewport side-bars outside the three-zone DockSpace (Scenario Builder,
Workspace, Run & Overlays across 9 primary docked panels), while `SettingsModal`,
`Attenuation Calculator` and `Performance Stats` open on demand; the default dock layout
is rebuilt when the app core's layout rule says a saved layout predates this
build's panel set or the user asked for a reset or preset change, persisting
`Preset=` beside `Version=3` in `[NseLayout][Data]`. Under `D-010`/`D-011`,
`Run` + `Apply` collapse into one adaptive primary button beside `Stop`
(`Cmd+.` / `Ctrl+.`), `Esc` reverts active input boxes, closes popups, or clears
voxel selection, `Run`/`Save` block whenever any input box holds unparsed text,
and `Results` displays 1-based cell indices (`1..N`) while CSV exports stay
0-based. Selecting a heatmap voxel in the 3D viewport focuses the `Heatmap` tab.
`HeatmapPanel` derives `heatmap_view` and requests the display budget before
checking `Begin()`, so the 3D dose slice stays live even when the tab or panel
is hidden.

## Build and target topology

| Target | Built when | Dependencies |
| --- | --- | --- |
| `nse_engine` / `nse::engine` | Always | Standard library and `Threads::Threads`. |
| `nse_cli` | Always | `nse::engine` and `nse_cli_io`. |
| `nse_cli_io` | Always | Standard-library stream I/O; exposes output-failure policy for tests. |
| `nse_app_core` | App or tests enabled | `nse::engine`, with no GUI dependencies. |
| `nse_app` | `NSE_BUILD_APP=ON` | Engine, app core, glad, GLFW, Dear ImGui, ImPlot and `nse::nfd`. |
| `nse_tests` | `NSE_BUILD_TESTS=ON` | Engine, app core, CLI I/O support, Catch2 and threading support. |
| `nse_viewport_checks` | App and tests enabled | App core and the existing ImGui target; headless panel adapter checks, with no window or GL initialisation. |

GUI dependencies are declared only inside the app build branch. An app-off
build with tests still exercises the app core; a build with both app and tests
disabled compiles only the engine and CLI components. `nse_glad` is the
app's vendored GL-loader support target; `nse_warnings` supplies build policy.

The configure-time scan in `cmake/no_gui_includes.cmake` checks the app core
for GUI headers even when a developer has the GUI dependencies available.
Dependency versions are pinned through the modules under `cmake/`.

## Validation and tooling boundaries

Unit tests run offline and headlessly. `tests/engine/`, `tests/app/` and
`tests/cli/` cover their respective library seams. `tests/process/`
checks executable behaviour and repository guards through CTest.
The separate viewport adapter executable drives the production ImGui panel
with queued input and inspects draw commands. Its three CTest process cases
cover persistent focus, deferred clipping and telling a click from the end of a
drag, without adding GUI dependencies to the app-OFF build or the unconditional
core test binary.
`tests/references/` holds independent validation inputs;
`tests/standalone/` contains explicit, longer acceptance runs.

The suite checks its registration inventory and threaded-test population.
The shared cross-thread CSV check compares deterministic result files while
excluding elapsed-time metadata. Windowed app-smoke checks cover the GUI
process, panel execution and GL errors. The bounded camera fixture additionally
drives the production viewport request, camera and render path, checks projected
pixel regions and measured picture movement, and verifies upload reuse. It also
carries a synthetic track payload of known geometry through the same production
path, checking the drawn polyline's projected pixel regions by the track's own
colour and that the buffer is uploaded when the payload arrives and when it is
dropped, but not for a camera gesture in between. It then does the same for the
heatmap on all three slice axes, comparing each drawn cell's pixels with the
colour the app core computed for that cell, so a transposed plane, a mirrored
image and a shader that derives colour differently from the legend are one
assertion; the two stream upload counts are checked across a camera gesture and
a dropped picture in the same way.

A further shared app-smoke arm covers the other subject: a real run's own
result reaching the renderer. It derives a track-recording scenario from the
committed one, asserts that derivation is the committed scenario with a single
switch changed, and runs a short scripted pass that requires both overlays to
have been drawn. The requirement is declared by the caller and asserted by the
application binary, which reports the vertices submitted by each render pass.
The renderer owns those counts, including zero for hidden or refused draws;
the camera instrument checks those cases and recovery. The fixture helper
walks physical lines without interpreting labels as CMake lists, and its own
rules are driven to failure by a suite case.

Local runners and hosted workflows define matching jobs within two declared
CI groups: the main checks and the on-demand sanitisers. CI parity checks job
and operating-system coverage, declared gaps and required compiler selection.
Sanitiser flags have one definition in the root CMake file; ASan/UBSan and
TSan use separate builds.

`scripts/lint/` owns static checks outside the engine build.
The thread-safety checker separates toolchain discovery, rule parsing,
declaration classification, source traversal and reporting. It examines the
host's clang AST against declared rules, including explanations for skipped
preprocessor regions. `check_thread_safety_all.py` is the shared entry point
for classifier tests, the engine scan and checker self-tests. The mutation
driver is a separate tool for checking the checker's guards.

`scripts/agents/` holds scripts for coding agents in cloud containers, not
people's machines or CI: `setup-cloud-env.sh`, run by hand once per container,
installs the Linux runner's prerequisites. It is outside the CI parity check
and must never be the only place a check runs.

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
