PHASE 10 - THE DATA PIPELINE'S OWN VERIFICATION
===============================================

Opened 2026-09-21, the day Phase 9 closed. Scope: close FW-1 - the Phase 0
gate that nothing runs - starting with the defect that made it visible.

NAMING, SETTLED BEFORE ANYTHING CITES IT: this is written as "Phase 10" and
its parts as P1-P4, so decisions and gates have stable identifiers from the
first commit. Whether it earns a row on the milestone ladder in
`rough_plan.txt` or sits beside it as a maintenance programme is Lucas's call;
only the heading changes either way. P1-A6 writes the row if the answer is
yes. It is NOT a physics phase and adds no process, sampler or data.

ANSWERED 2026-09-22, at P1: NO LADDER ROW. This is a maintenance programme
sitting beside the ladder, not a milestone on it. `rough_plan.txt` is
unchanged, the P1-P4 and V-P10a identifiers stand as written, and P1-A6 is
closed with that answer rather than left open - a later session should not
reopen the question.

A reference elsewhere in the tree that names `plan.txt` for a Phase 9
identifier - D16 in ci.yml's lint step and in the thread-safety scripts, D15
and G2-D14 in sanitisers.yml, the O9 sweep cited by moment_accumulator.hpp -
resolves in `plan_finished.txt`. The identifiers did not move; the text did.
The same holds for this phase's landed parts: since 2026-09-24 a reference to
a P1-, P2- or P5- identifier, V-P10a, V-P10b or V-P10e (canonical.py's
"plan.txt P5-D2", .ruff.toml's "plan.txt P2-A8"), and since 2026-09-26 one to
a P3- or P4- identifier, V-P10c or V-P10d (test_text_encoding.py's "plan.txt
P3-D3", pyproject.toml's "plan.txt P4-D8"), resolves in `plan_finished.txt`'s
Phase 10 section.


SHARED PHASE CONTEXT AND DECISIONS
==================================

Scope (from future_work.txt FW-1): the offline data pipeline has 17 test
files and nothing runs them, on any platform, ever. Phase 0 is declared a
PROJECT GATE in CLAUDE.md - the only place raw ENDF-6/ACE/HDF5 is read - and
it is verified by whoever remembers to type `pytest`. Every other claim in
this project has something comparing it against the code; this is the one
place the argument is conceded in writing and not acted on.

It stopped being theoretical on 2026-09-21: Lucas ran the suite on macOS and
Windows and it FAILED against the binaries committed in git, passing only
after regenerating them locally - while the engine, the CLI and the app read
the same committed bytes on those machines perfectly happily. P1 is that
defect. It comes first because until it is fixed there is no honest assertion
for a CI leg to make, and because the workaround it invites - regenerate per
platform - is the outcome FW-1 names as worse than the problem it solves.

Non-goals (deferred by decision, not oversight):
  - NO PHYSICS. No process, sampler, cross-section, or transport change. The
    committed binaries' BYTES do not change anywhere in P1-P3. P5 is the one
    part that changes them, deliberately and by plan (added 2026-09-22 as
    P4-O1's answer; it moves the last bits of stored logs and stopping
    values, not physics).
  - No move off the pinned openmc 0.13.3 tag, and no attempt on native
    Windows installability. That is FW-1 Part A, it is P4, and it stays
    unscheduled. [AMENDED 2026-09-24: P4 is now DESIGNED and ready to
    implement (its heading below); this non-goal still binds P1-P3 and P5,
    and scheduling P4 is Lucas's call. P4 moves the openmc tag and the pins;
    it still moves no committed byte (P4-D3).]
  - No new lint families, no clang-tidy (FW-7), no coverage (FW-8). The ruff
    rules that `pyproject.toml` defers ON this work become answerable at P2
    and are P2's tail, not P1's. (This line said "P3's tail" until P2 was
    designed; P2-D10 decides it and says why - the deferral's own stated
    reason expires the moment the suite is green on Linux.)

Staged P1 (the defect) -> P2 (the Linux leg) -> P5 (canonical bytes) -> P3
(the other two platforms) -> P4 (Part A proper: designed 2026-09-24 as two
stages, P4a then P4b; both implemented 2026-09-24, their local hardware arms
run by Lucas by 2026-09-26, the hosted dispatch outstanding - "STILL LIVE"
below). P5 runs before
P3 and is numbered after P4 because identifiers do not move (P5's heading
says why). Each part lands with its gates green and every earlier suite
passing.

THE MODIFIED-SOLID SPLIT, APPLIED TO A PART THAT TOUCHES NO HOT PATH. Nothing
here runs per flight step, so the hot-path exemption does not apply anywhere
in this phase; SOLID governs all of it. The seams this phase is about:

  - THE DATA LAYER'S CONTRACT (`docs/data_format.md`). The committed binary
    is the interface between the offline preprocessor and the engine. A test
    that re-derives part of that file's CONTENT and demands bit-equality has
    quietly made the host's libm part of the contract. P1-D1 says it is not.
  - ONE DEFINITION. The three sites that compare a stored log against a fresh
    one become one helper with one rule in it (P1-D4), for the reason
    `check_thread_safety_all.py` exists.
  - CI IS ONE DEFINITION IN TWO PLACES. A `pipeline` job means a job in
    `ci.yml` AND in the runners, or a gap declared at the job in the parity
    syntax. P2 owns this and `tests/process/check_ci_parity.cmake` enforces
    it.


DESIGN DECISIONS (D1-D3)
------------------------

D1. THE COMMITTED BINARIES ARE NOT REGENERATED BY THIS PHASE. Not in P1, not
    in P2, not in P3. Three reasons, and the third is the one that decides
    it:
      (a) the payload SHA-256 would change, which desynchronises the hash
          embedded in the generated `engine/include/nse/data/atomic_weights.hpp`
          - the C++ committed-binary test asserts those are equal, so the C++
          suite goes red until `emit-header` is re-run;
      (b) ~171 MB of LFS churn for a difference with no physical meaning;
      (c) it would make the bytes A PROPERTY OF THE MACHINE THAT BUILT THEM.
          FW-1's third "done" clause exists precisely to forbid that: "a
          pipeline that runs everywhere but produces different bytes per
          platform is a worse problem than the one we started with."
    P4 may propose a one-off regeneration for a reason of its own (P4-O1);
    it would be its own change, saying so.
    AMENDED 2026-09-22: that regeneration is now P5, scheduled before P3.
    LANDED 2026-09-23 (P5 AS LANDED, below).
    Reason (c) is the one P5 removes - after it, the bytes are a property of
    the arithmetic, not of the machine - and (a) and (b) are the costs it
    pays deliberately (P5-D1, P5-D5).

D2. A SKIP IS NOT A FIX, ON EITHER SIDE OF THE LANGUAGE BOUNDARY. The cheap
    way to make P1 green is `@pytest.mark.skipif(platform != "Linux")`. That
    is the Python spelling of `SUCCEED("not supported here")`, which
    `tests/CMakeLists.txt` rejects outright at configure time, for the reason
    written there: a check that reports a pass and never ran is
    indistinguishable from one that did. Where a test genuinely cannot run
    somewhere it skips WITH THE REASON (the `conftest.py` fixtures already do
    this correctly for missing raw data and missing openmc). Nothing in P1
    acquires a platform guard.

D3. THE PIPELINE'S TESTS ARE OFFLINE AND HEADLESS, like every other test in
    this project. The CI leg installs wheels and reads committed bytes; it
    fetches no evaluated library and reaches no network. The tests that DO
    need raw data or openmc keep skipping with their existing reasons, and
    P2-D2 decides what the job asserts about how many skipped.


PARTS P1 - P5 - ALL LANDED, AND MOVED TO plan_finished.txt
==========================================================

Every part of this phase has landed. P1, P2 and P5 moved to
`plan_finished.txt`'s Phase 10 section on 2026-09-24; P3 and P4 followed on
2026-09-26, once Lucas had run the local runners on the final tree on all four
of his machines (P4 FOLLOW-UPS, "THE RUNS ON THE FINAL TREE"). Each moved
under its own identifiers, with its decisions, gates, open questions, AS
LANDED and review records unedited; only WORK ITEMS and superseded STATUS
paragraphs were condensed, each with a bracket naming the commit that holds
the full text (dc9281a for P1, P2 and P5; cf69298 for P3 and P4). P4's
retired change log is folded into its "P4 FOLLOW-UPS AND REVIEWS" record.

CLOSED: every arm a session or a local runner can answer - V-P10c(a)-(d),
and V-P10d(a)-(e), (g) and (h). (d)'s last question closed 2026-09-27: the
Windows x86-64 run after a full rebuild had 0 skipped, so the rebuild checks
ran and P4-O3 is answered; Windows on ARM did the same the same day
(plan_finished.txt, after "THE RUNS ON THE FINAL TREE").

STILL LIVE. The phase stays open for these alone. Each is recorded against
its original gate in `plan_finished.txt` when it is run, and this section
goes when the list is empty.
  1. THE HOSTED DISPATCH (Lucas's): `jobs=pipeline`, `platforms=all` on the
     current head, five labels. One run answers V-P10d(f) and (i), V-P10a's
     hosted macOS and Windows arms, V-P10b(b)'s hosted Linux half, P2-O4's
     arm64 tolerance and P3-O1's hosted half. Whether it also stands for
     V-P10c(e)'s four-label run on the P3 head, and for V-P10d(f)'s on the
     P4a stack, is Lucas's call, as both records say.
  2. THE P3-D8 NEGATIVE CONTROL (Lucas's; a session may prepare the branch):
     a throwaway branch reverting the four
     `assert_log_agrees(..., np.log(...))` calls, dispatched and deleted. The
     exact recipe and the expected result are in V-P10c(e)'s record; an arm
     that comes back GREEN reopens P1-O1.
  3. TWO CALLS THAT ARE LUCAS'S: P3-O6 (does P5's macOS run count for
     V-P10a's macOS arm?), and FW-1's openmc 0.16.0 residue (P4-O7) - keep
     FW-1 open for it, or give it an entry of its own.
  4. SUGGESTED, NOT SCHEDULED: a mechanical check that every workflow loads
     as YAML, the one that would have caught P4a's unloadable ci.yml (P4b AS
     LANDED, "P4a's ONE DEFECT"). A new check; it needs a decision before it
     is work.


HOW THE TWO-FILE PLAN IS KEPT
-----------------------------

`plan.txt` contains shared decisions and gates plus work that has not yet
landed. `plan_finished.txt` contains completed work packages, as-landed
records and review findings. `rough_plan.txt` remains the milestone ladder.

When a part closes, condense its spent scaffolding under the existing rule,
move the durable completed record to `plan_finished.txt`, and leave only any
still-live dependency, risk or gate here. A decision or measurement has one
authoritative home. Historical cross-references keep their identifiers.

Phase 9's record - its D1-D16, V-P9a..j, O1-O9 and the whole G6 stage record -
is in `plan_finished.txt` under its own heading, closed 2026-09-21. Phase 10's
parts follow it there, under their own heading: P1, P2 and P5 moved
2026-09-24, P3 and P4 on 2026-09-26. The phase's shared context, D1-D3 and
the STILL LIVE list stay here until that list is empty.


GUI UX POLISH & UNIFIED WORKFLOWS (2026-12-07)
==============================================

Follow-up UX and workflow overhaul over `nse_app` and `nse_app_core` (zero
engine changes) to eliminate split-brain features, zombie controls, cross-panel
dead ends, and numeric/file safety traps surfaced in the post-PR #227 UX audit.

Closed design decisions governing this programme (in `docs/decisions.md`):
- `D-009`: Move Track recording configuration into `Tracks` and Mesh tally
  setup into `Heatmap`, leaving `Tallies` focused on per-cell tallies.
- `D-010`: Consolidate all 4 run settings (`Histories`, `Threads`, `Seed`,
  `Chunk`) + `Memory Budget` (`Settings...` link) in `Run`, mirror `Histories`
  and `Threads` in the Top Toolbar, trim duplicate clocks/status across
  Toolbar and Status Bar, and collapse `Run` + `Apply` into one state-aware
  primary button (`Run` / `Re-run` / `Restart with edits`) beside `Stop`.
- `D-011`: Keep `Standard` tabbed (`Viewport` + `Results`), persist the active
  `LayoutPreset` across restarts (`kLayoutVersion == 3` unchanged), use 1-based
  cell numbering (`1..N`) in `Results` UI while keeping CSV `cell` columns
  0-based, and use `Cmd+.` / `Ctrl+.` for Stop while freeing `Esc` for local
  UI cancellation (reverting edits, closing popups, clearing voxel selection).
- `D-012`: Add opt-in lightweight 3D viewport guides (`selected_voxel`,
  `source`, `mesh_bounds`, `axes_triad`) built in GUI-free `nse_app_core` and
  rendered by `SceneView` without altering existing `CameraSmoke` fixtures.

Architectural invariants preserved throughout:
- `nse_engine` (`engine/`) stays untouched (`NSE_BUILD_APP=OFF` unchanged).
- `nse_app_core` stays strictly GUI-free (`cmake/no_gui_includes.cmake`).
- `chunk = 1024`, `V-P9a` thread-count bit-identity, `V-P9d` prefix-exact
  partial results on Stop (`D-008`), and CLI/GUI CSV byte-identity (including
  0-based CSV `cell` indices) remain unchanged.
- `ViewportPanel` keeps window name `"Viewport"` and compact top bar height so
  `nse_viewport_checks` (`focus`, `clipping`, `click`) keeps passing unmodified.
- All `TEST_CASE` names/tags remain pure ASCII without `;`, never use
  `SUCCEED(...)`, and `NSE_CATCH_CASE_FLOOR` / `NSE_THREADS_CASE_FLOOR` are
  updated in `tests/CMakeLists.txt` as new tests are added.

Existing tests affected: none.


Part 1: App-core safety fixes, authoring/validation helpers, layout persistence, and 3D guide builders
----------------------------------------------------------------------------------------------------
- **Goal**: Put every new UX rule, validation filter, geometry/mesh helper,
  layout-preset persistence rule, and 3D guide builder into GUI-free
  `nse_app_core` with full headless unit test coverage before touching ImGui.
- **Changes**:
  - `app/core/edit_model.{hpp,cpp}`:
    - Fix `read_double()` `looks_numeric` classification (`"abc1"`, `"--5"`,
      `"+-1"`, `"1e1e1"` report `"is not a number."` rather than `"is larger
      than a double can hold."` while `"1e999"` still reports overflow).
    - Keep `NumberBoxes` tracking whether any box currently holds invalid
      unparsed text (`bool any_error() const` / `void clear()` via `BoxScope`),
      supporting panel-wide commit/revert on `Esc`.
    - Add sub-panel problem filters on `EditModel` without changing
      `ScenarioSection` or `problem_section()` contracts:
      - `std::vector<std::string> mesh_problems() const`
      - `std::vector<std::string> tracks_problems() const`
      - `std::vector<std::string> cell_tally_problems() const`
      so `Heatmap`, `Tracks`, and `Tallies` show only their own problems while
      `section_problems(ScenarioSection::tallies)` still returns all three.
    - Add shell authoring helpers (free functions over `sim::Scenario` alongside
      `add_shell` / `remove_shell` / `swap_shell_contents`):
      - `double shell_radial_thickness_cm(const sim::Scenario &scenario, std::size_t index)`
      - `double shell_axial_thickness_cm(const sim::Scenario &scenario, std::size_t index)`
      - `void insert_shell_after(sim::Scenario &scenario, std::size_t index)`
        (splits midpoint to next shell or extends outermost; falls back to
        `add_shell` when out of range).
    - Add mesh and tally authoring helpers:
      - `bool fit_mesh_to_geometry(sim::Scenario &scenario)` (sets mesh
        low/high bounds tightly to the geometry's bounding box; false if empty).
      - `std::vector<double> generate_energy_edges(double low_MeV, double high_MeV, std::size_t bins, bool log_spaced)`
        (returns empty vector on invalid bounds/count).
      - `std::optional<std::pair<double, double>> dose_table_energy_range(std::string_view table_name)`
        and `bool dose_table_matches_species(std::string_view table_name, transport::ParticleType species)`.
  - `app/core/layout.{hpp,cpp}`:
    - Keep `kLayoutVersion = 3` untouched.
    - Add `const char *layout_preset_key(LayoutPreset preset) noexcept`
      (`"standard"`, `"split_analysis"`, `"focus_3d"`) and
      `LayoutPreset parse_layout_preset(std::string_view text) noexcept`
      (defaults safely to `LayoutPreset::standard` on unknown input).
  - `app/core/run_snapshot.cpp`:
    - Replace internal `"mode A"` / `"mode B"` jargon in `RunSnapshot`'s
      selected-voxel message (line ~270) with `"Response weighted"` /
      `"Energy binned"` (`D-009`).
  - `app/core/viewport_guides.{hpp,cpp}` (new, added to `app/core/CMakeLists.txt`):
    - GUI-free builder turning `(const sim::Scenario &working, bool working_preview, const RunInvariants *invariants, const RunSnapshot *frame, const RenderMapping &map)` into normalised OpenGL-ready line segments (`struct ViewportGuideLine { std::array<float, 3> a, b; std::array<float, 4> color; }` and `struct ViewportGuides { std::vector<ViewportGuideLine> lines; bool has_selected_voxel; bool has_source; bool has_mesh_bounds; bool has_axes_triad; }`):
      - **Selected voxel**: highlights the selected cell rectangle on the active
        slice plane when `!working_preview` and a valid voxel is selected.
      - **Source marker**: small 3D crosshair at `scenario.source.position` plus
        direction arrow when `kind == pencil_beam`.
      - **Mesh bounding box**: 12 edges of `[low, high]` when `mesh.enabled`.
      - **Axes triad**: compact X (red), Y (green), Z (blue) reference triad
        near the mapped origin / corner.
    - Every helper converts coordinates via `render_position(..., map)` and
      drops invalid/unrepresentable parts cleanly without failing.
- **Tests**:
  - `tests/app/test_edit_model.cpp`: test fixed `read_double()` diagnostics
    (`"abc1"`, `"--5"`, `"+-1"`, `"1e999"`), `BoxScope::any_error()`,
    `mesh_problems()` / `tracks_problems()` / `cell_tally_problems()`,
    `shell_radial_thickness_cm` / `shell_axial_thickness_cm` /
    `insert_shell_after()`, `fit_mesh_to_geometry()`,
    `generate_energy_edges()`, and `dose_table_*` helpers.
  - `tests/app/test_heatmap_buffer.cpp`: test `layout_preset_key` /
    `parse_layout_preset` round-trip and fallback behaviour while asserting
    `kLayoutVersion == 3` stays unchanged.
  - `tests/app/test_viewport_guides.cpp` (new, added to `tests/CMakeLists.txt`):
    test `ViewportGuides` emission/suppression across idle preview, running with
    mesh + selected voxel, point vs pencil-beam source, and unrepresentable bounds.
  - Update `NSE_CATCH_CASE_FLOOR` in `tests/CMakeLists.txt`.
- **Acceptance criteria**:
  - All new core APIs live in `nse_app_core` with zero GUI headers
    (`check_no_gui_includes` passes).
  - `"mode A"` / `"mode B"` no longer appear in user-facing strings.
  - All headless unit tests pass cleanly with zero existing tests edited.
- **Existing tests affected**: none.
- **Status**: done

Part 2: Unified `Tracks`, `Heatmap`, and `Tallies` panels
---------------------------------------------------------
- **Goal**: Eliminate the 3-way split-brain overlay workflow (`D-009`), remove
  disabled zombie controls, fix heatmap range/tick bugs, and upgrade bin-edge
  and slice ergonomics.
- **Changes**:
  - `app/src/ui/tracks_panel.{hpp,cpp}`:
    - Own **Particle tracks** scenario setup inside `Tracks`:
      - Add a clearly separated top section (`Recording (scenario - requires Apply/Re-run)`)
        with `Record particle tracks` checkbox, `Max histories`,
        `Max vertices / track`, `Max total vertices`, inline byte-reserve
        readout (`track_reserved_bytes`), and `model.tracks_problems()` banner.
      - Ensure track cap inputs stay editable (or auto-sanitised >= 1 when
        disabled) so validation cannot deadlock behind disabled inputs.
      - **Fix zombie controls**: when `!model.scenario().tracks.enabled` and
        there are no recorded tracks in `view`, hide `Display`, `Appearance`,
        `Display memory`, and the track table completely, showing a clean empty
        state (with a one-click `Enable track recording` button if disabled).
      - When `controller.working_preview()` is true, display an amber notice
        (`"Hidden while Working Preview is active."` + `Show compiled run`
        button).
      - Validate `Sweep duration (s)` (> 0, clear hint when <= 0), capitalise
        status labels, add species filter / highlight selection hook for clicked
        track rows, and add an inline action button on stale/no-run banners.
  - `app/src/ui/heatmap_panel.{hpp,cpp}`:
    - Own **Mesh tally** scenario setup inside `Heatmap`:
      - Move `Enable mesh tally`, `Species`, `Mode`, `Fit to geometry` button,
        `Low`/`High corner X/Y/Z`, `Voxels nx/ny/nz`, live voxel spacing
        readout (`dx x dy x dz cm`), `Max accumulators`, `Dose table`,
        `Mesh energy edges` (with bin-count & bin generator), inline
        footprint readout, and `model.mesh_problems()` banner into a collapsible
        `Mesh setup (scenario - requires Apply/Re-run)` section inside `Heatmap`.
      - Ensure mesh cap inputs stay deadlock-free.
      - **Fix zombie controls**: when `!view_.available` OR
        `view_.picture == HeatmapPicture::no_mesh`, hide `Slice`, `Quantity`,
        `Plane`, `Colour scale`, `Display memory`, and `Selected voxel`, showing
        only `Mesh setup` + clear empty state (`Enable mesh tally` action).
      - Keep `HeatmapPanel::draw()` deriving `view_` and calling
        `controller.request_display_budget()` BEFORE `ImGui::Begin()` so
        background/hidden tabs keep the 3D slice live!
      - Upgrade **Slice** controls: `Axis` selector, `[-]` button, slider
        `0..planes-1` alongside `Index` box (`of N` inline), `[+]` button, and
        physical slice coordinate (`z = ... cm`). Keep `Show slice` checkbox.
      - **Fix manual log range**: when unchecking `Auto range` under
        `Logarithmic`, seed `manual_lo`/`manual_hi` from the active auto range
        (clamped > 0) and offer a `Match auto` button.
      - **Fix colour-bar ticks**: align min / mid / max labels cleanly at left,
        centre, and right edges of the colour bar.
      - **Selected voxel**: show `"Selected voxel"` directly beneath Slice/Scale
        (or prominently above Display memory), add a **`Clear selection`**
        button calling `controller.clear_mesh_voxel()`, fix lowercase
        `error_label`, and when a response-weighted voxel is clicked show a
        clear `"Response weighted - no per-voxel spectrum"` note with a one-click
        **`Switch mesh to Energy binned`** button (no `"mode A"`/`"mode B"`).
      - Show `"Hidden while Working Preview is active"` + `Show compiled run`
        button when `working_preview()` is true, plus inline `Re-run` action on
        stale banner.
  - `app/src/ui/tallies_panel.{hpp,cpp}`:
    - Focus `Tallies` strictly on **Per-cell tallies** (`Energy deposition`,
      `Photon flux`, `Neutron flux`, `Electron flux`) with
      `model.cell_tally_problems()` banner.
    - Move `edges_editor` into a shared helper (in `edit_widgets.{hpp,cpp}` or
      shared tally helper) reused by `Tallies` and `Heatmap`:
      - Show bin count in `TreeNode` label (`Energy edges (14 bins)`).
      - Add inline compact `Generate bins` controls (`Min MeV`, `Max MeV`,
        `N bins`, `Log`/`Linear`, `Apply`) beside `Add edge`.
      - Guard `Add edge` when `back() <= 0`, show selected `Dose table` valid
        energy coverage (`e.g. 0.01 - 50 MeV`), warn on species-mismatched dose
        tables or inactive species (`Neutron flux` while neutrons off,
        `Electron flux` while in Kerma mode), and stop `Remove` from clearing
        unrelated `NumberBoxes` (`boxes.clear()` across the whole panel).
  - `app/src/ui/edit_widgets.{hpp,cpp}`:
    - Share `edges_editor` helper cleanly if used by both `Tallies` and `Heatmap`.
- **Tests**:
  - Build and run `nse_tests`, `nse_viewport_checks`, and `ci-mac.sh app-smoke` /
    `ci-linux-docker.sh app-smoke` verifying all 9 panels (`panel_coverage` in
    `main.cpp` still visits every panel including `Tallies`, `Heatmap`,
    `Tracks`), pre-Begin heatmap sync, and zero regressions.
- **Acceptance criteria**:
  - `Tallies` contains only per-cell tallies; `Tracks` owns all track
    recording + viewing; `Heatmap` owns all mesh setup + slice/voxel viewing.
  - Zero zombie controls when tracks/mesh are disabled.
  - Manual log range, tick alignment, bin generator, and `Fit to geometry` all
    work cleanly with no clipping at `1280x720`.
- **Existing tests affected**: none.
- **Status**: done

Part 3: Unified Toolbar/Run chrome, `NumberBox` safety, menus/shortcuts, and remaining panel polish
---------------------------------------------------------------------------------------------------
- **Goal**: Implement `D-010` and `D-011`, fix numeric input split-truth and
  keystroke jitter, add missing unsaved-changes file guards and `Run` menu, and
  fix all remaining panel bugs (`Geometry`, `Source`, `Physics & VR`, `Results`,
  `Attenuation`).
- **Changes**:
  - `app/src/ui/edit_widgets.{hpp,cpp}` & `app/src/ui/ui.{hpp,cpp}`:
    - Fix numeric input split-truth and typing jitter:
      - Track live invalid state across `Toolbar` + authoring panels (so an
        unparsed red `NumberBox` like `5000x` blocks `Run`/`Save` and surfaces
        a clear banner/tooltip instead of silently running or saving an old
        hidden value).
      - While a `NumberBox` has focus, avoid inserting layout-jumping wrapped
        error text underneath on intermediate keystrokes (`-`, `1e`, `1e-`, empty),
        highlighting the frame border instead and showing the error below/tooltip
        on blur or `Enter`, with `Esc` reverting the active box cleanly to the
        model's value.
      - Support strings longer than 63 chars in `string_box` via resized/dynamic
        scratch buffer or `ImGui::InputText` callback, trimming whitespace cleanly.
      - Deduplicate toolbar numeric boxes with `edit_widgets` (removing hardcoded
        duplicate helpers in `ui.cpp`), widen `Histories` input comfortably, and
        keep `Threads` + `Auto (N)` readable without overflow.
  - `app/src/ui/ui.{hpp,cpp}`, `app/src/ui/run_panel.cpp`, `app/src/ui/settings_modal.cpp`:
    - **Adaptive primary run button (`D-010`)**: replace side-by-side `Run` +
      `Apply` with one state-aware primary button (`Run`, `Re-run` when
      finished+stale, `Restart with edits` when busy+stale, disabled when already
      `apply_pending` or invalid) plus `Stop` (`Cmd+.` / `Ctrl+.`). Fix
      disabled tooltips (`"Already running"`, etc.). Make scenario metadata
      edits (`scenario.name`) avoid marking physics tallies falsely stale or
      make staleness reflect physics-relevant fields cleanly (while keeping
      `RunController::results_stale()` contract tests green).
    - **Toolbar vs Run vs Status Bar (`D-010`)**:
      - Place all 4 run settings (`Histories`, `Threads`, `Seed`, `Chunk`) +
        `Memory Budget` (with a `Settings...` button) inside `RunPanel` so
        everything fits cleanly at `1280x720`.
      - Mirror `Histories` & `Threads` in the Top Toolbar and trim redundant
        progress/clock chrome between Toolbar and Status Bar; add horizontal
        resilience so narrow widths never clip silently.
      - Add a brief CSV export success confirmation notice in the Status Bar /
        `Results`.
    - **Persisted `LayoutPreset` (`D-011`)**: save and restore `Preset=<key>` in
      `[NseLayout][Data]` inside `imgui.ini`, explicitly activate default tabs
      (`Geometry`, `Viewport`, `Heatmap`) on layout rebuild, and auto-switch
      from `Geometry`'s fixed table widths to responsive widths inside `25%`
      left dock.
    - **Menus & shortcuts (`D-011`)**:
      - Add a **`Run`** menu (`Run / Re-run (F5 / Cmd+R)`, `Stop (Cmd+.)`) and
        bind `Cmd+,` / `Ctrl+,` to `Tools -> Settings...`.
      - Gate the **`Debug`** menu (`ImGui Demo`, `ImPlot Demo`) behind
        `#ifndef NDEBUG`.
      - Align menu & panel titles (`Performance Stats` / `Stats`;
        `Attenuation Calculator` / `Attenuation`).
      - Guard `File -> New`, `Open`, `Open Recent`, and `Revert to Saved` on
        `model.dirty()` (and warn on `Quit` while `busy()`), fix `Enter` /
        single-click Browse+Save in modals, add full path tooltip + `Clear
        Recent` in `Open Recent`.
      - Fix `SettingsModal`: use `Save` / `Cancel` (remove ambiguous double-save
        `Apply`), add red error border on `Memory budget`, add `Browse...` on
        `Recent-file path override`, allow `Esc` to close, and use `ui_scale()`.
      - Fix global shortcut handling so `Cmd+S`, `F5`/`Cmd+R`, `Cmd+O`, `Cmd+Q`
        still work while focus is in a numeric/text box (blurring/committing
        first if needed), and remove bare `Esc` from stopping simulations.
      - Route `N issues` pill to exact editable targets (including `Scenario
        name` / `Histories` in `Run`/Toolbar, cycling broken sections, showing
        unavailable nuclear-data count, and jumping to `Heatmap`/`Tracks`
        when mesh/track errors exist).
  - Remaining panel fixes:
    - `app/src/ui/geometry_panel.cpp`: show computed `dr` / `dh` thickness,
      add `Insert` button between shells via `insert_shell_after()`, clarify
      `Swap` vs `Order` tooltip cleanly, remove duplicated `Preview` toggle if
      redundant (or keep synced with clear `"Compiled vs Working"` context),
      add `Run` button in empty `Compiled CSG Inspector` + stale badge, prevent
      silent zero-shell delete confusion.
    - `app/src/ui/source_panel.cpp`: add inline `Enable neutron transport`
      button on neutron contradiction, add `Watt` formula tooltip + presets
      (`Cf-252`, `U-235`, `Pu-239`) + `E_mean` readout, add pencil-beam quick
      axis buttons (`+X`, `-X`, `+Z`, etc.) + normalised vector display, show
      enclosing shell / outermost bounds summary, surface electron/Kerma note.
    - `app/src/ui/physics_panel.cpp`: auto-clear `exact_boundaries = false` and
      `mu_cut = -1.0` when disabling `Multiple scattering` (eliminating
      deadlock), replace magic `mu_cut = -1` input with a `Mixed elastic split`
      checkbox + `mu_cut` box (disabled/cleared cleanly on `Highland`), show
      `"Inactive in Kerma mode"` badge on electron options when inactive, add
      tooltips on `Energy cutoff`, `Production cutoff`, and all 5 `VR` fields,
      and add inline shell-importance summary + `"Edit in Geometry"` jump.
    - `app/src/ui/results_panel.cpp`: display **1-based** cell indices (`1..N`)
      to match `Geometry` (while CSV export remains 0-based), add units (`cm`,
      `/cm2/history`, `pSv/history`) and `Rel. error` beside flux/dose columns,
      add inline `Run` / `Re-run` buttons on empty/stale banners, mark disabled
      species in `Spectra` combo + `"Enable in Tallies"` / `"Switch to Cell
      Tallies"` buttons, and unify live progress text format.
    - `app/src/ui/attenuation_panel.{hpp,cpp}`: fix `With coherent` mismatch so
      numeric readouts (`mu`, `mu/rho`, `MFP`, `HVL`, `TVL`, `T(max_x)`) and
      `mu vs energy` respect the coherent selection cleanly (showing both when
      both are toggled), clarify title/header as `"Photon Attenuation (Analytic)"`,
      replace raw sliders with `double_box` inputs (preserving >0 clamp) +
      optional sliders, fix `x > 0` floor for `Log X`, standardise `"log x"` /
      `"log y"`, and add `"From active source / shell"` sync buttons.
- **Tests**:
  - `tests/app/test_run_controller.cpp`, `tests/app/test_edit_model.cpp`,
    `tests/app/test_results_view.cpp`, `tests/app/test_settings.cpp`: ensure
    all existing tests remain untouched and green; add unit tests for any new
    pure helpers introduced in `nse_app_core` (e.g., adaptive primary button /
    staleness / split-truth state helpers if extracted to core).
  - Run `nse_tests`, `nse_viewport_checks`, and `ci-mac.sh app-smoke`.
- **Acceptance criteria**:
  - Zero split-truth runs/saves on invalid numeric boxes; zero keystroke form
    jitter.
  - `Run`/`Re-run`/`Restart with edits` single primary button, `Run` menu,
    dirty-work guards on `New`/`Open`/`Recent`/`Revert`, persisted
    `LayoutPreset`, and 1-based UI cell numbering all work seamlessly.
  - All 5 bugs (`Physics` deadlock, `Attenuation` coherent mismatch, `N issues`
    routing, shortcut-while-focused, `Esc` safety) verified fixed.
- **Existing tests affected**: none.
- **Status**: done

Part 4: 3D Viewport guides, visual feedback, and full cross-platform verification
---------------------------------------------------------------------------------
- **Goal**: Connect the 3D Viewport to voxel selection, source setup, mesh
  bounds, and coordinate axes (`D-012`), polish Viewport overlay cues, and run
  complete local + container + sanitiser verification.
- **Changes**:
  - `app/src/render/scene_view.{hpp,cpp}`:
    - Add `void set_guides(const ViewportGuides &guides)` (optional; defaults to
      empty so `CameraSmoke` never uploads or draws guides, keeping all pixel
      regression checks untouched).
    - Render guides using the existing line shader (or a lightweight colour-line
      pass) saving/restoring every GL state token cleanly before ImGui draws, and
      ignoring guide draw counts in `drawn_track_vertices()` /
      `drawn_heatmap_vertices()` so `app-smoke` overlay assertions keep exact
      meaning.
  - `app/src/ui/viewport_panel.{hpp,cpp}`:
    - Keep window name `"Viewport"` and single-row compact top bar (`<= 30 px`
      height so `nse_viewport_checks` click at `{100, 90}` stays identical).
    - Sync `Preview`, `Tracks`, and `Heatmap` checkboxes cleanly:
      - Show true preview state / compact `"Working Preview"` status pill when
        showing working geometry.
      - Disable/dim `Tracks` and `Heatmap` toggles (with explanatory tooltip)
        when `Preview` is active or the active run lacks tracks/mesh, rather
        than letting users click inert checked boxes.
      - Add quick camera view-preset menu/buttons (`Iso`, `XY`, `XZ`, `YZ`)
        inside a compact button or `?` menu without growing top bar height.
  - `app/src/main.cpp`:
    - Build `ViewportGuides` each frame via `app/core/viewport_guides.hpp` and
      pass to `scene.set_guides(...)`.
    - When a heatmap voxel click succeeds (`controller.select_mesh_voxel`),
      focus the `Heatmap` tab automatically so its value/spectrum is immediately
      visible; bind `Esc` (outside popups/text boxes) to clear selected voxel via
      `controller.clear_mesh_voxel()`.
  - `ARCHITECTURE.md`, `docs/edge_cases.md`, `README.md`:
    - Document `viewport_guides`, unified `Tracks`/`Heatmap`/`Tallies` ownership
      (`D-009`), unified run bar (`D-010`), persisted layout + 1-based UI cells
      (`D-011`), and `D-012` in `ARCHITECTURE.md`, `docs/edge_cases.md`, and
      `README.md`.
- **Tests**:
  - Run full macOS local checks: `bash scripts/ci-mac.sh` (`build-test`,
    `engine-headless`, `debug-build`, `app-smoke`).
  - Run full Linux Docker checks: `bash scripts/ci-linux-docker.sh` (all 6
    default jobs: `build-test`, `engine-headless`, `app-smoke`, `debug-build`,
    `lint`, `pipeline`).
  - Run Docker sanitiser checks: `bash scripts/sanitiser/sanitise-linux.sh
    --docker asan-ubsan tsan`.
- **Acceptance criteria**:
  - Clicking a voxel highlights it in 3D and focuses `Heatmap`; `Esc` or
    `Clear selection` clears both; source marker, mesh bounds wireframe, and
    XYZ triad render cleanly in 3D without altering `CameraSmoke` pixels.
  - `nse_viewport_checks` (`focus`, `clipping`, `click`) passes untouched.
  - All local macOS, Linux Docker, lint, CI parity, and sanitiser checks pass.
- **Existing tests affected**: none.
- **Status**: todo
