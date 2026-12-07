# Design and code decisions

Open and closed design and code decisions (`D-001` onwards).

Pre-migration locked project decisions and phase-specific decisions remain in [docs/rough_plan.md](rough_plan.md), [docs/plan.md](plan.md) and [docs/completed_plan.md](completed_plan.md) under their original identifiers.

## Open

No new open decisions are recorded here yet. Phase 10's remaining open calls (`P3-O6`, `P4-O7` / `FW-1` openmc 0.16.0 residue, and the suggested workflow YAML-load check) continue to be tracked in [docs/plan.md](plan.md) until Phase 10 retires.

## Closed

### D-001: Target platforms

- **Question**: Which target platforms must the engine, GUI, CLI, data pipeline and tests support?
- **Context**: The user develops on macOS (Apple Silicon M5) and Windows 11 (x64, plus Windows on ARM verification), and agents and CI also run on Linux (x64 and ARM64).
- **Options considered**:
  - Support a single desktop operating system to avoid cross-platform toolchain and runtime variance.
  - Support macOS (Apple Silicon), Windows (x64 and ARM64) and Linux (x64 and ARM64) across the full stack.
- **Choice**: Support macOS (Apple Silicon), Windows (x64 and ARM64) and Linux (x64 and ARM64), with the C++ engine, CLI and test suite headless everywhere, the GUI requiring OpenGL 3.3 core, and the Python data pipeline tested on all five CI runner labels.
- **Reason**: Cross-platform portability is a core project goal. Testing on both x86-64 and AArch64 catches real architecture-dependent defects (for example `catch_discover_tests` JSON parsing differences and libm/numpy ULP differences across C runtimes).
- **Decided by**: Lucas (established in Phase 0 and Phase 10; recorded here on 2026-12-03).

### D-002: NIST XCOM / ESTAR validation tables licensing record

- **Question**: How should the NIST Standard Reference Data (XCOM SRD 8, ESTAR SRD 124) validation tables under `data/photon/` and `data/electron/` be licensed and attributed?
- **Context**: Both datasets are NIST Standard Reference Data protected under the Standard Reference Data Act (PL 90-396, 15 U.S.C. 290(e)), so keeping them in the repository without an unresolved-terms notice required either formal NIST permission or removing them in favour of on-demand fetching or independent tabulations.
- **Options considered**:
  - Obtain written permission from NIST for non-commercial offline validation-reference use in a public GitHub repository.
  - Remove the NIST reference files from git and fetch them on demand.
  - Replace the NIST reference files with independent tabulations.
- **Choice**: Keep the validation reference files committed in git with explicit citations and a 0BSD carve-out stating that 0BSD covers only this project's own code and documentation.
- **Reason**: On 2026-12-03, Dr Jack L. Glover (PhD, Radiation Physics Division, NIST, CC `data@nist.gov`) replied by email granting written permission: "The use cases you mentioned are fine, in my opinion. Just reference XCOM as appropriate."
- **Decided by**: Lucas (with NIST written confirmation from Dr Jack L. Glover, 2026-12-03).

### D-003: Nuclear-data binary distribution via GitHub Release assets and Python stdlib fetcher

- **Question**: How should `data/processed/*.bin` (~171 MB) be distributed and fetched once removed from Git LFS?
- **Context**: Clones and CI runs should consume zero Git LFS bandwidth without rewriting git history. The committed `data/processed/*.json` manifests remain in git and carry each binary's expected NSDB `payload_sha256` digest.
- **Options considered**:
  - CMake `-P` script: requires no Python, but cannot cleanly inspect NSDB binary headers, stream-hash a payload slice, or strip `Authorization` headers across GitHub Release cross-host redirects.
  - Python 3 stdlib script (`scripts/fetch_data.py`): zero external dependencies, runs on Python >= 3.9 (including stock macOS `/usr/bin/python3`, Linux `python3`, and Windows `python`), validates NSDB headers and payload SHA-256 against `data/processed/*.json`, supports local archive/URL overrides and `GITHUB_TOKEN`/`GH_TOKEN` authentication for private mirrors or higher API rate limits, and provides a deterministic `package` subcommand.
- **Choice**: Untrack `data/processed/*.bin`, distribute them as GitHub Release tag `data-v1` asset `nse-nuclear-data-v1.tar.gz` (tag `data-v1` avoids triggering `.github/workflows/ci.yml`'s `v*` push trigger, and gzip extracts quickly across all CI runners without extra dependencies), and ship `scripts/fetch_data.py` with `fetch` (default), `check`, and `package` modes.
- **Reason**: Zero LFS bandwidth, zero third-party dependencies, cross-platform across Linux/macOS/Windows, offline-testable, and verifies exact NSDB payload integrity before atomic installation.
- **Decided by**: Lucas (2026-12-03).

### D-004: Default GUI thread count

- **Question**: Should the GUI default `RunParameters::threads` to `1` (matching `sim::RunOptions{}`) or to `0` (all available hardware cores)?
- **Context**: `examples/cask.nse` defaults to 2,000 histories at tens of milliseconds per history. With `threads = 1` and `chunk = 1024`, chunk 0 takes 25-50 seconds on a single core. By `V-P9a`, thread count never alters any result bit because reduction folds chunk partials in ascending chunk index regardless of worker count.
- **Options considered**:
  - Keep `RunParameters::threads = 1` to match `nse_cli` and `sim::RunOptions` defaults literally.
  - Default `RunParameters::threads = max(1, hardware_concurrency() - 1)` to leave one core free for the GUI.
  - Default `RunParameters::threads = 0` (all cores) in the GUI while keeping `sim::RunOptions{}.threads = 1` and `nse_cli` unchanged.
- **Choice**: Default `RunParameters::threads = 0` (all cores) in the GUI; leave `sim::RunOptions{}.threads = 1` and `nse_cli` unchanged.
- **Reason**: Gives immediate multi-core speedups on desktop machines without changing physics, summation order, or CLI/GUI bit-identity, and pairs with adaptive GUI frame pacing (`FW-10`) so the render loop does not contend with workers.
- **Decided by**: Lucas (2026-12-04).

### D-005: Native OS file and directory dialogs via `nativefiledialog-extended`

- **Question**: Should the GUI's Open, Save As, and Export CSV flows use native OS file/directory dialogs or zero-dependency ImGui text-path modals?
- **Context**: Previously, `File -> Open` and `File -> Save As` silently acted on a manually typed `char[512]` path field inside the docked `Files` panel (`G5-D7`). Replacing the `Files` panel with standard `File` menu actions requires a proper desktop file-picking experience on macOS, Windows, and Linux.
- **Options considered**:
  - Keep zero new dependencies and show an ImGui text-path modal for Open, Save As, and Export CSV.
  - Add `nativefiledialog-extended` (zlib licence, pinned by commit hash via CMake FetchContent inside `if(NSE_BUILD_APP)` only) for native OS file/directory pickers, keeping an ImGui text-path modal as a fallback when no desktop portal or windowing dialog service is available (for example headless Linux / Xvfb) and keeping `nse_app_core` completely free of dialog headers.
- **Choice**: Add `nativefiledialog-extended` (zlib licence) pinned via `cmake/nfd.cmake` inside `if(NSE_BUILD_APP)` only, using `NFD_PORTAL=ON` (XDG Desktop Portal via `libdbus-1-dev` + `pkg-config`) on Linux, Cocoa on macOS, and COM `IFileDialog` on Windows, with an ImGui text-path modal fallback and UTF-8 path conversion through `path_from_text`.
- **Reason**: Provides a native desktop workflow on all three OSes; `NFD_PORTAL=ON` on Linux avoids GTK3 package bloat and avoids the Snap `GTK_PATH` collision documented in `README.md`; keeping it inside `if(NSE_BUILD_APP)` and guarded by `cmake/no_gui_includes.cmake` preserves headless engine/core isolation.
- **Decided by**: Lucas (2026-12-04).

### D-006: Bundled OFL typography and HiDPI scaling

- **Question**: Should the GUI bundle a clean sans-serif and monospace font pair with proper HiDPI scaling, or stay on Dear ImGui's stock 13 px ASCII-only ProggyClean bitmap font?
- **Context**: Stock ProggyClean looks cramped and blurry on Retina/HiDPI displays (such as Apple Silicon macOS and scaled Windows 11 monitors) and restricts all UI strings to ASCII.
- **Options considered**:
  - Keep ImGui's default bitmap font and apply colour/spacing styling only.
  - Bundle `Inter` (Regular, SemiBold) and `JetBrains Mono` (Regular) under the SIL Open Font License 1.1 under `app/assets/fonts/` (with full OFL-1.1 notices in `app/assets/fonts/` and `THIRD_PARTY.md`), enable HiDPI font scaling while preserving logical vs framebuffer coordinate separation for 3D viewport rendering and picking, and fall back gracefully to ImGui's default font if asset files are absent.
- **Choice**: Bundle `Inter` and `JetBrains Mono` (OFL-1.1) under `app/assets/fonts/` with proper HiDPI scaling and graceful fallback.
- **Reason**: Dramatically improves legibility, numeric alignment in tables/inputs, and Retina/HiDPI crispness without adding build-time font tooling dependencies or breaking headless panel checks.
- **Decided by**: Lucas (2026-12-04).

### D-007: Asynchronous startup nuclear-data loading

- **Question**: Should `nse_app` continue loading and SHA-256-verifying `data/processed/*.bin` (~171 MB) synchronously before creating the window, or open the window immediately and load data on a background thread?
- **Context**: Synchronous SHA-256 verification and preset binding in `main.cpp` delays window appearance at startup with no visual feedback. Meanwhile, the working geometry preview in the 3D viewport needs no nuclear data at all.
- **Options considered**:
  - Keep synchronous startup loading before window creation.
  - Open the window immediately, load `PresetMaterials` on a background thread via a GUI-free RAII `AsyncDataLoader` in `app/core/`, show a slim loading bar in the status bar while disabling Run until loading finishes, and wait deterministically for load completion before starting the `--frames` countdown only when `--autorun` is passed.
- **Choice**: Load nuclear data asynchronously in the background after window creation (with deterministic pre-countdown wait when `--autorun` is active).
- **Reason**: Eliminates startup hang interactively so the window and 3D preview appear immediately, while keeping scripted `--autorun --require-drawn` CI smoke runs 100% deterministic.
- **Decided by**: Lucas (2026-12-04).

### D-008: Immediate GUI Stop via cooperative mid-chunk abort

- **Question**: When the user presses Stop in the GUI, should `RunController::request_stop()` wait for every in-flight chunk via `AsyncRun::request_cancel()`, or abort in-flight chunks at the next history boundary via `AsyncRun::request_abort()` while keeping already-merged chunks?
- **Context**: Under `D-004` (`threads = 0`, all cores) and `chunk = 1024`, short or moderate scenarios such as `examples/cask.nse` (2,000 histories = 2 chunks) claim all chunks at `t = 0`. With `request_cancel()` polled only between chunk claims (`G2-D8`), Stop had no effect because zero unclaimed chunks remained, so the run continued to 2,000 / 2,000 histories while displaying `"Stopping after current chunk..."`.
- **Options considered**:
  - Two-stage Stop: first click waits for in-flight chunks (with updated status text), and a second click / `Force Stop` triggers `request_abort()`.
  - Smart Stop: immediate `request_abort()` only when all chunks are already claimed; otherwise `request_cancel()` first and `Force Stop` second.
  - Immediate Stop: route `RunController::request_stop()` through `AsyncRun::request_abort()` unconditionally, stopping workers at the next history boundary and discarding incomplete chunks while keeping every already-merged chunk `0..m-1` as a bit-exact prefix (`V-P9d`), and showing Stopped/Stopped short badges when finished early.
- **Choice**: Immediate Stop (`RunController::request_stop()` calls `AsyncRun::request_abort()`). Keep `AsyncRun::request_cancel()` and `nse_engine`'s `V-P9d` contract unchanged.
- **Reason**: Pressing Stop responds within one history on runs of any chunk count or thread count instead of running to completion when all chunks are already claimed, while still preserving every completed prefix chunk identically (`V-P9d`).
- **Decided by**: Lucas (2026-12-07).

### D-009: Unified overlay ownership (`Tracks` owns track recording; `Heatmap` owns mesh setup)

- **Question**: Should track recording configuration and mesh tally setup remain inside `Tallies`, or move into the `Tracks` and `Heatmap` panels?
- **Context**: Splitting `Record particle tracks` / `Enable mesh tally` (Left `Tallies` panel) from `Show tracks` / `Heatmap` slice inspection (Right-bottom `Tracks` and `Heatmap` panels) caused users to hunt across three surfaces (`Tallies`, `Tracks`/`Heatmap`, `Viewport`) and left disabled panels showing dead zeroed controls. Meanwhile, tracks are a diagnostic instrument rather than a tally (`scenario_validate.cpp`).
- **Options considered**:
  - Keep track recording and mesh setup in `Tallies` and add empty-state enable/jump links in `Tracks` and `Heatmap`.
  - Move track recording into `Tracks` only and leave mesh setup in `Tallies`.
  - Move **both** track recording (`enabled`, recorder caps, memory readout) into `Tracks` and mesh tally setup (`enabled`, species, mode, bounding box, voxels, max accumulators, dose table, edges, `Fit to geometry`, memory readout) into `Heatmap`, leaving `Tallies` focused purely on per-cell tallies (energy deposition and photon/neutron/electron flux and dose). Keep `ScenarioSection` / `problem_section()` compatible and add finer per-panel problem filters on `EditModel`.
- **Choice**: Move both Track recording into `Tracks` and Mesh setup into `Heatmap` (each clearly separating scenario controls that require re-running from live display/slice controls).
- **Reason**: Everything about a 3D overlay - enabling it, configuring it, viewing its output, and controlling how it renders - now lives in one place with zero cross-panel hunting.
- **Decided by**: Lucas (2026-12-07).

### D-010: Run parameter placement and unified adaptive `Run` / `Re-run` / `Restart with edits` button

- **Question**: How should run settings (`Histories`, `Threads`, `Seed`, `Chunk`, `Memory Budget`) be organised between the Top Toolbar and the `Run` panel, and should `Run` and `Apply` remain two separate toolbar buttons?
- **Context**: Previously `Histories` and `Threads` appeared only in the Top Toolbar while `Seed` and `Chunk` lived only in `Run`, and `Memory Budget` lived only in `Run` (read-only) and `Tools -> Settings...`. Meanwhile, after a run finished and the user edited the scenario, both `Run` and `Apply` became active side by side calling identical `start()` logic, and three always-visible chrome surfaces (Toolbar, Status Bar, `Run` panel) ticked duplicate live clocks.
- **Options considered**:
  - Keep `Run` and `Apply` separate and leave `Histories`/`Threads` in the Toolbar only.
  - Put all 4 run settings in `Run` only and remove numeric inputs from the Top Toolbar.
  - Keep all 4 run settings (`Histories`, `Threads`, `Seed`, `Chunk`) plus `Memory Budget` (with a `Settings...` link) together in `Run`, mirror `Histories` & `Threads` in the Top Toolbar, trim duplicated status/clocks across Toolbar and Status Bar, and collapse `Run` + `Apply` into one state-aware primary button (`Run` -> `Re-run` when finished and stale -> `Restart with edits` with confirmation while busy and stale).
- **Choice**: Consolidate all 4 run settings + `Memory Budget` link in `Run`, mirror `Histories` & `Threads` in the Top Toolbar, trim chrome duplication, and unify `Run` + `Apply` into one state-aware primary button next to `Stop`.
- **Reason**: Eliminates split run configuration and redundant identical `Run`/`Apply` buttons while keeping `Histories` and `Threads` one click away in the toolbar.
- **Decided by**: Lucas (2026-12-07).

### D-011: Persisted layout preset, 1-based UI cell numbering, and safe Stop shortcut

- **Question**: (a) Should `Standard` keep `Viewport` + `Results` tabbed and persist the active `LayoutPreset` across restarts? (b) Should `Results` switch from 0-based to 1-based cell numbering? (c) Should bare `Esc` remain bound to Stop?
- **Context**: `View -> Layout Preset` lost the user's `Split Analysis` / `3D Focus` selection on restart (`NseLayout` only saved `Version=3`), `Results` numbered cells `0..N-1` while `Geometry` and `validate()` numbered cells `1..N` (`Cell 1` in Results was shell 2 in Geometry), and pressing `Esc` to cancel an edit or clear selection could accidentally abort a running simulation.
- **Options considered**:
  - Switch `Standard` to vertically split `Viewport` + `Results`; switch `Geometry` to 0-based; keep `Esc` stopping runs.
  - Keep `Standard` tabbed (`Viewport` + `Results`) while persisting `Preset=` in `[NseLayout][Data]` alongside `Version=3` (`kLayoutVersion == 3` unchanged); switch `Results` UI display indices to 1-based (`1..N`) while leaving CSV `cell` columns 0-based (`sim::report` / CLI byte-identity untouched); keep `Cmd+.` / `Ctrl+.` for Stop and free `Esc` for reverting text input, closing popups, and clearing voxel selection.
- **Choice**: Keep `Standard` tabbed and persist `LayoutPreset` in `imgui.ini`, display 1-based cell numbers in `Results` (with CSV columns untouched), and use `Cmd+.` / `Ctrl+.` for Stop while freeing `Esc` for local UI cancellation.
- **Reason**: Preserves a large default 3D viewport while remembering user layout preferences, eliminates off-by-one confusion between `Geometry` and `Results` without altering any CSV byte output, and prevents accidental simulation aborts on `Esc`.
- **Decided by**: Lucas (2026-12-07).

### D-012: Lightweight 3D viewport guides via opt-in `SceneView` data

- **Question**: How much 3D spatial feedback (selected-voxel highlight, source marker, mesh bounds preview, XYZ axes triad) should be added to the viewport and where should guide geometry live?
- **Context**: Clicking a voxel in the heatmap left no highlight in the 3D viewport and no Clear button (even though `RunController::clear_mesh_voxel()` already existed), and editing source coordinates or mesh bounding boxes gave no live 3D visual check prior to running.
- **Options considered**:
  - Add only a selected-voxel outline.
  - Compute lightweight line-primitive guide data (`ViewportGuides`: selected-voxel highlight box, source marker + beam arrow, mesh bounding box, XYZ axes triad) inside GUI-free `nse_app_core` mapped through `RenderMapping`, rendered in `SceneView` via an opt-in setter so existing `CameraSmoke` pixel tests (which never upload guides) remain unaffected.
- **Choice**: Include all four lightweight 3D guides (`selected_voxel`, `source`, `mesh_bounds`, `axes_triad`) via `app/core/viewport_guides.{hpp,cpp}` and opt-in `SceneView` rendering.
- **Reason**: Gives immediate 3D visual confirmation while authoring sources/meshes and inspecting voxels, while keeping coordinate mapping inside `nse_app_core` and leaving existing `CameraSmoke` pixel assertions untouched.
- **Decided by**: Lucas (2026-12-07).

