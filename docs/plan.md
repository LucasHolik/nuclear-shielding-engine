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


DATA DISTRIBUTION AND THIRD-PARTY LICENSING (2026-12-03)
========================================================

Maintenance programme recording NIST XCOM/ESTAR written permission, completing
`THIRD_PARTY.md`, and migrating `data/processed/*.bin` off Git LFS to GitHub
Release assets without rewriting git history.

Approved existing-test changes (`AGENTS.md` section 3):
  - `tests/process/check_lfs_pointer_guard.cmake` and `tests/CMakeLists.txt`:
    replaced by `tests/process/check_nuclear_data_guard.cmake` covering both
    missing `.bin` files and leftover Git LFS pointers.
  - `tools/data_pipeline/tests/conftest.py` and
    `tools/data_pipeline/tests/test_suite_floor.py`: updated
    `refuse_lfs_pointers()` remedy text and assertions to recommend
    `scripts/fetch_data.py` instead of `git lfs pull` / `lfs: true`.

Part 1: Licensing, NIST permission, and complete `THIRD_PARTY.md`
------------------------------------------------------------------
- **Goal**: Record NIST written permission for XCOM (SRD 8) and ESTAR (SRD 124)
  and list all remaining transcribed reference tables in `THIRD_PARTY.md`.
- **Changes**: `LICENSE`, `THIRD_PARTY.md`, `README.md` (`## Licence`).
- **Tests**: Documentation review against provenance files and citations.
- **Acceptance criteria**: No unresolved-permission warnings remain; 0BSD
  carve-out preserved; NIST written permission (2026-12-03, Dr Jack L. Glover,
  Radiation Physics Division, NIST, CC `data@nist.gov`, verbatim quote,
  non-commercial offline validation-reference use) and citations (XCOM SRD 8
  DOI 10.18434/T48G6X, ESTAR SRD 124) recorded; all 5 transcribed reference
  tables documented with provenance links; British English, no em dashes.
- **Existing tests affected**: none.
- **Status**: done

Part 2: `scripts/fetch_data.py`, offline unit tests, and missing-data guards
----------------------------------------------------------------------------
- **Goal**: Provide a cross-platform Python 3 stdlib fetcher/verifier/packager
  for `data/processed/*.bin` (`D-003`), replace the CMake configure-time LFS
  pointer guard with a missing-data + leftover-pointer guard, and update the
  pipeline pointer guard.
- **Changes**: `scripts/fetch_data.py`, `scripts/.ruff.toml`,
  `scripts/format.sh`, `CMakeLists.txt`,
  `tests/process/check_nuclear_data_guard.cmake` (replacing
  `check_lfs_pointer_guard.cmake`), `tests/CMakeLists.txt`,
  `tools/data_pipeline/tests/test_fetch_data.py`,
  `tools/data_pipeline/tests/conftest.py`,
  `tools/data_pipeline/tests/test_suite_floor.py`,
  `.github/workflows/ci.yml` (`ruff check` path), `scripts/ci-linux.sh`,
  `scripts/ci-linux-docker.sh`.
- **Tests**: Offline unit tests in `test_fetch_data.py` (deterministic
  packaging, atomic extract/verify/install, corrupt/missing/LFS-pointer
  refusals, path-traversal/symlink rejection, `file://` URL and `NSE_DATA_URL`
  override, auth-stripping redirect handler); CMake guard test
  `check_nuclear_data_guard.cmake` (missing binary, leftover LFS pointer,
  healthy tree, validation reports ignored); `run_suite.py`; `ci-linux-docker.sh lint`.
- **Acceptance criteria**: All tests and linters pass offline; Python 3.9+
  compatible; atomic staging prevents corrupting existing binaries.
- **Existing tests affected**: `check_lfs_pointer_guard.cmake` (replaced),
  `test_suite_floor.py` (approved remedy-string update).
- **Status**: done

Part 3: Untrack `data/processed/*.bin`, drop LFS, and update CI and docs
------------------------------------------------------------------------
- **Goal**: Remove `data/processed/*.bin` from git tracking and LFS config,
  wire release-asset fetching and caching into GitHub Actions, and update all
  local scripts, Docker docs, and repo documentation.
- **Changes**: `git rm --cached data/processed/*.bin`, `.gitignore`,
  `.gitattributes`, `.github/workflows/ci.yml`,
  `.github/workflows/sanitisers.yml`, `scripts/agents/setup-cloud-env.sh`,
  `scripts/agents/README.md`, `scripts/ci-linux.sh`, `scripts/ci-mac.sh`,
  `scripts/ci-linux-docker.sh`, `scripts/ci-windows.bat`, `scripts/README.md`,
  `docker/README.md`, `README.md`, `tools/data_pipeline/README.md`,
  `AGENTS.md`, `ARCHITECTURE.md`, `docs/edge_cases.md`.
- **Tests**: `check_ci_parity.cmake`, YAML validation of workflows, local
  packaging + archive fetch round-trip, `scripts/ci-mac.sh`, and
  `scripts/ci-linux-docker.sh`.
- **Acceptance criteria**: Zero `.bin` files tracked by git; zero `lfs: true`
  in workflows; `permissions: contents: read` on both workflows; `check_ci_parity`
  passes; both `ci-mac.sh` and `ci-linux-docker.sh` pass all default jobs.
- **Existing tests affected**: none.
- **Status**: done


GUI OVERHAUL (2026-12-04)
=========================

Overhaul the interactive GUI (`nse_app` and `nse_app_core`) plus one minimal
engine progress/abort seam in `nse::sim` to resolve two core defects:
1. Simulation runs feel frozen or like something is running invisibly in the
   background (chunk-boundary-only progress with `threads = 1` and
   `chunk = 1024`, frozen `0.0 s` elapsed clock, synchronous `sim::compile()`
   stalling the UI thread, synchronous startup SHA-256 hashing, slow chunk-bound
   cancellation on exit/discard, and the uncapped `glfwSwapInterval(0)` spin
   loop from `FW-10`).
2. The workspace is sporadic and cramped (9 unrelated tabs stacked into a
   32% x 62% corner, overloaded `Run` panel, hidden `Files`-panel path
   indirection from the `File` menu, validation errors invisible while editing,
   cluttered `Geometry`/`Results` internals, 17-digit float boxes, and stock
   unstyled 13 px ProggyClean font).

Closed design decisions governing this programme (in `docs/decisions.md`):
- `D-004`: Default GUI `RunParameters::threads = 0` (all cores); `sim::RunOptions{}.threads = 1`
  and `nse_cli` stay unchanged.
- `D-005`: Native OS file/directory dialogs via `nativefiledialog-extended`
  (zlib, FetchContent inside `if(NSE_BUILD_APP)` only, `NFD_PORTAL=ON` on Linux
  using `libdbus-1-dev` + `pkg-config`) with ImGui text-path modal fallback.
- `D-006`: Bundled `Inter` (Regular, SemiBold) + `JetBrains Mono` (Regular)
  (OFL-1.1) under `app/assets/fonts/` with HiDPI scaling and graceful fallback.
- `D-007`: Asynchronous startup nuclear-data loading after window creation
  (with deterministic pre-countdown wait when `--autorun > 0`).
- Also closes `FW-9` (persisted memory ceiling and recent-file path settings)
  and the remaining owed half of `FW-10` (vsync toggle, per-monitor frame-rate
  cap, and non-spinning wait).

Architectural invariants preserved throughout:
- `nse_engine` stays pure C++ with zero GUI dependencies (`NSE_BUILD_APP=OFF`
  never downloads GLFW, ImGui, ImPlot, or NFD).
- `nse_app_core` stays strictly GUI-free, enforced at configure time by
  `cmake/no_gui_includes.cmake` (extended with `nfd` in Part 4).
- `chunk = 1024` compatibility constant, ascending chunk merge order, `V-P9a`
  thread-count bit-identity, `V-P9d` prefix-exact cancellation on normal Stop,
  and CLI/GUI CSV byte-identity are untouched.
- Every numeric input continues to use strict `NumberBox` parsing (no
  `ImGui::InputScalar` wrapping or silent clamping); Windows paths stay UTF-8
  via `path_text` / `path_from_text`; scripted `--frames` passes never read or
  write user config or recent files.
- `scripts/lint/check_thread_safety_all.py`, `tests/process/check_ci_parity.cmake`,
  and `tests/app/viewport_panel_checks.cpp` (`nse_viewport_checks`) stay green.

Approved existing-test changes (`AGENTS.md` section 3, approved by Lucas 2026-12-04):
1. **Part 2 (async `sim::compile()` in `RunController::start()`)**:
   Making `RunController::start()` compile on a background worker thread
   intentionally changes the pre-`poll()` contract from synchronous compile
   to asynchronous `RunState::compiling` (while keeping fast `refuse_parameters()`,
   `validate()`, and `refuse_over_budget()` checks synchronous at `start()`
   entry). The following existing tests assert immediate non-null `setup()` /
   `invariants()` / `run_scene()` or synchronous missing-data compile failure
   directly on `start()` before polling, and will be updated to poll through
   `compiling` (via a shared `wait_compiling(controller)` helper) while
   preserving every physics, safety, and failure assertion:
   - `tests/app/test_run_controller.cpp` (L191-196, L402-413, L627-634,
     L643-645, L666-669, L678-679, L712-714, L1060-1061)
   - `tests/app/test_run_scene.cpp` (L157-160, L180-183, L194-200, L219-220,
     L237-238, L258-267)
   - `tests/app/test_results_view.cpp` (L734-737, L752-755)
   - `tests/app/test_edit_model.cpp` (L476-482, L522-528)
   - `tests/app/test_file_model.cpp` (L493-494)
   - `tests/app/test_results_export.cpp` (L413-417: call `request_stop()` once
     `running`, plus add a new case explicitly covering Stop during `compiling`)
2. **Part 5 (docked panel count reduced from 12 to 9)**:
   Retiring `Files` into the `File` menu and moving `Attenuation` and `Stats`
   to toggleable tool windows reduces the primary docked panel count from 12
   to 9 (`kFocusDwellFrames = 5` -> minimum coverage frames `5 * (9 - 1) + 1 = 41`).
   `scripts/check_app_draws_result.cmake` (`MIN_FRAMES`) and
   `tests/process/check_app_draws_result_rules.cmake` (L279-282, currently
   asserting `-DFRAMES=55` fails with `"below the 56 the"`) will be updated
   from `56` to `41` in lockstep (or `MIN_FRAMES` derived cleanly and tested
   against `40`).

Part 1: Engine live intra-chunk progress and cooperative fast-abort seam
------------------------------------------------------------------------
- **Goal**: Give callers smooth, real-time intra-chunk progress counters
  without altering `chunk = 1024` summation order or `V-P9d` prefix-exact
  cancellation, and add a cooperative fast-abort path for runs whose partial
  results are being discarded (window close, Discard, Apply).
- **Changes**:
  - `engine/include/nse/sim/run_options.hpp`:
    - Add `struct LiveProgress` (plain value snapshot):
      `std::uint64_t histories_simulated = 0`,
      `std::uint64_t histories_merged = 0`,
      `std::uint64_t histories_requested = 0`,
      `std::uint64_t chunks_claimed = 0`,
      `std::uint64_t chunks_merged = 0`,
      `std::uint64_t chunks_total = 0`,
      `unsigned active_workers = 0`.
    - Add `struct LiveCounters` (non-copyable atomic counters owned by caller
      or `AsyncRun`, optional pointer `LiveCounters *live = nullptr` on
      `RunOptions`, default `nullptr` so existing callers pay zero overhead):
      atomic `histories_simulated`, `histories_merged`, `chunks_claimed`,
      `chunks_merged`, `chunks_total`, `active_workers`, `histories_requested`,
      plus `LiveProgress snapshot() const noexcept` (relaxed loads).
    - Add optional `const std::atomic<bool> *abort = nullptr` on `RunOptions`
      (distinct from `cancel`): when raised, workers stop at the next history
      boundary inside `transport_chunk` and discard the incomplete chunk
      rather than parking it for merge. Normal `cancel` remains strictly
      chunk-boundary only (`V-P9d`).
  - `engine/src/sim/simulation.cpp`:
    - Initialise `opts.live` counters at start of `Simulation::run()`
      (`histories_requested = n_histories`, `chunks_total = chunks`,
      `active_workers = workers`).
    - Increment `opts.live->chunks_claimed` on chunk claim; increment
      `opts.live->histories_simulated` once per completed history (or flush
      every N=16 histories plus chunk end to avoid cache-line contention on
      fast photon histories while updating every single history on slow cask
      histories; flush unconditionally on exit); update `histories_merged`
      and `chunks_merged` inside `drain()`; decrement `active_workers` as
      each worker exits.
    - Poll `opts.abort` at the top of each history iteration in
      `transport_chunk`; if raised, exit the chunk loop immediately, mark
      `shared.stop = true`, skip parking the incomplete partial, and return
      `RunResult` with `cancelled = true` (documented as discarded/aborted,
      not prefix-reproducible).
    - Verify `scripts/lint/check_thread_safety_all.py` passes (no static or
      global mutable state; all atomics live on `LiveCounters` / `Shared`).
  - `engine/include/nse/sim/async_run.hpp` and `engine/src/sim/async_run.cpp`:
    - Own `LiveCounters live_` and `std::atomic<bool> abort_{false}` inside
      `AsyncRun`; wire `opts.live = &live_` and `opts.abort = &abort_` in
      `start()` (refuse non-null caller `opts.abort` / `opts.live` with
      `std::invalid_argument`, matching `opts.cancel`).
    - Add `LiveProgress live_progress() const noexcept` (safe to call from
      UI thread at any time while running or idle).
    - Add `void request_abort() noexcept` (sets both `abort_` and `cancel_`).
    - Update `~AsyncRun()` to call `request_abort()` before `thread_.join()`
      so destroying an in-flight `AsyncRun` exits within one history instead
      of blocking for a whole chunk.
- **Tests**:
  - `tests/engine/sim/test_reduction.cpp`:
    - `LiveCounters`: monotonic `histories_simulated >= histories_merged`,
      `chunks_claimed >= chunks_merged`, final `histories_simulated == n`,
      `active_workers == 0` after return, zero change to tallies (`V-P9a`
      bit-identical with and without `opts.live`).
    - `opts.abort`: aborts inside a large chunk (`chunk = 10000`) far sooner
      than full chunk completion without corrupting master tallies or throwing.
    - Existing `V-P9d` normal `cancel` remains strictly chunk-aligned and
      bit-identical to an uncancelled prefix run.
  - `tests/engine/sim/test_async_run.cpp` (`[threads]` TSan-covered):
    - Poll `live_progress()` concurrently from a second thread during an
      in-flight multi-threaded run (verify TSan clean and monotonic counts).
    - `request_abort()` stops a large-chunk run quickly; `~AsyncRun()`
      aborts promptly without hanging; idle `request_abort()` does not carry
      over to the next `start()`.
    - Refuses non-null `opts.live` and `opts.abort`.
- **Acceptance criteria**:
  - `histories_simulated` advances continuously mid-chunk while
    `histories_done` in `RunProgress` still counts merged chunks only.
  - Normal `request_cancel()` preserves `V-P9d` prefix bit-identity;
    `request_abort()` exits within a single history.
  - Full C++ suite (Release + Debug), `ctest -L threads` (TSan-ready), and
    `check_thread_safety_all.py` pass with zero regressions.
- **Existing tests affected**: none.
- **Status**: done

Part 2: Non-blocking `RunController`, `AsyncDataLoader`, default `threads = 0`, and clean numeric display
----------------------------------------------------------------------------------------------------------
- **Goal**: Eliminate UI-thread stalls during startup data verification and
  scenario compilation, provide a smooth live wall clock and dual
  simulated/merged progress readout, default GUI runs to all cores (`D-004`),
  track stale results vs edited scenarios, and display human-readable
  shortest round-trip floats in numeric edit boxes.
- **Changes**:
  - `app/core/data_loader.{hpp,cpp}` (new, added to `app/core/CMakeLists.txt`):
    - `enum class DataLoadState { loading, ready }`.
    - `class AsyncDataLoader`: launches a single `std::thread` constructing
      `PresetMaterials(data_dir)` (non-fatal on missing/corrupt data, matching
      existing contract); destructor joins cleanly; exposes `loading() const`,
      `poll()` (non-blocking check that takes ownership of finished
      `PresetMaterials` once), and `wait()` (blocking join used only for
      `--autorun > 0` determinism per `D-007`).
  - `app/core/edit_model.{hpp,cpp}`:
    - Add `void set_data(std::shared_ptr<const data::DataSet> data)` (recomputes
      `data_complete_` and runs `refresh()`).
    - Update `number_text(double)` to format using shortest round-trip
      representation (`std::to_chars` with shortest precision and `-0.0` sign
      preservation, locale-independent) so `0.05` renders as `"0.05"` instead
      of `"0.050000000000000003"` while keeping bit-exact `read_double()`
      round-trips.
    - Add a `section_problems(ScenarioSection)` / field-to-section routing
      helper so UI panels can display validation errors inline inside
      `Geometry`, `Source`, `Physics & VR`, and `Tallies`.
  - `app/core/run_controller.{hpp,cpp}` and `app/core/run_state.{hpp,cpp}`:
    - Change `RunParameters::threads` default from `sim::RunOptions{}.threads`
      (`1`) to `0` (`D-004`), keeping `chunk = sim::RunOptions{}.chunk` (`1024`).
    - Add `void set_data(std::shared_ptr<const data::DataSet> data)` (allowed
      when `!busy()`; ignored or refused while busy).
    - Move `sim::compile(scenario, *data_)` onto a background worker thread
      owned by `RunController` (joined in destructor and before any new start):
      - `start(sim::Scenario scenario)` synchronously checks `!busy()`,
        `data_ != nullptr`, `refuse_parameters()`, `sim::validate()`, and
        `refuse_over_budget()`, then releases the previous spent setup, enters
        `RunState::compiling`, records `run_started_at_ = steady_clock::now()`,
        and spawns the compile worker.
      - `poll()` checks whether compilation finished: on failure, sets
        `state_ = RunState::failed` with the error message; on cancellation
        during compile, resets cleanly (or starts pending `Apply` / completes
        `discard_run()`); on success, installs `setup_`, `invariants_`,
        `run_scene_`, `publisher_`, resolves default mesh plane, calls
        `async_.start(...)`, and transitions to `RunState::running`.
      - `request_stop()` works cleanly in `compiling` as well as `running`.
      - `discard_run()` and `request_apply()` use `async_.request_abort()`
        when discarding an in-flight run so exit/Open/New/Apply do not wait
        out a full chunk, while `request_stop()` uses `async_.request_cancel()`
        to keep prefix-exact partial results.
    - Add `struct LiveRunView` returned by `controller.live_view() const`:
      `RunState state`, `bool apply_pending`, `double live_elapsed_seconds`
      (ticking from `steady_clock` while `busy()`, pinned to `progress.seconds`
      once finished), `sim::LiveProgress counts`, `RunRates simulated_rates`,
      `RunRates merged_rates`, `bool stale` (helper
      `bool results_stale(const sim::Scenario &working) const` comparing
      against the compiled/active scenario).
    - Add `RunRates run_rates(const sim::LiveProgress &live, double elapsed_seconds, bool cancelled)`
      overload in `app/core/run_controller.{hpp,cpp}` so rate & ETA compute
      smoothly from `histories_simulated` and live wall clock as soon as any
      history finishes, without waiting for chunk 0 to merge.
- **Tests**:
  - `tests/app/test_data_loader.cpp` (`[threads]`): valid data load reaches
    `ready` with bound presets; missing data dir reaches `ready` non-fatally
    with error message; destroying mid-load joins cleanly without leak/race.
  - `tests/app/test_edit_model.cpp`: shortest round-trip tests (`0.05 -> "0.05"`,
    `0.3 -> "0.3"`, extreme doubles still bit-exact round-trip); `set_data()`
    refreshes validation; section routing maps every problem field cleanly.
  - `tests/app/test_run_controller.cpp` (`[threads]`):
    - `RunParameters{}.threads == 0` and `chunk == 1024`.
    - Async compile transitions `compiling -> running -> finished`, reports
      missing-data / bind failures via `poll()`, and handles `request_stop()`,
      `request_apply()`, and `discard_run()` during `compiling`.
    - `live_view()` elapsed clock advances before chunk 0 merges, and
      `simulated_rates` reports rate/ETA mid-chunk.
    - `discard_run()` aborts a large-chunk run promptly; `request_stop()`
      retains prefix-exact `RunResult`.
    - `results_stale()` returns `false` on matching scenario and `true` after
      any edit.
  - Update `NSE_CATCH_CASE_FLOOR` and `NSE_THREADS_CASE_FLOOR` in
    `tests/CMakeLists.txt` as new cases are added.
- **Acceptance criteria**:
  - `start()` returns immediately without blocking the caller on `sim::compile()`.
  - `live_view()` provides ticking elapsed time and intra-chunk simulated
    counts/rate/ETA before chunk 0 merges.
  - `discard_run()` and `~RunController()` exit within a single history.
  - `number_text(0.05) == "0.05"` and all round-trip tests pass.
  - All headless tests (`nse_tests`), TSan `[threads]` cases, and
    `check_no_gui_includes` pass.
- **Existing tests affected** (approved 2026-12-04, listed at top of section):
  - `tests/app/test_run_controller.cpp`, `tests/app/test_run_scene.cpp`,
    `tests/app/test_results_view.cpp`, `tests/app/test_edit_model.cpp`,
    `tests/app/test_file_model.cpp`, `tests/app/test_results_export.cpp`
    (assertions expecting synchronous post-`start()` compilation updated to
    poll through `compiling`).
- **Status**: done

Part 3: Persisted Settings and Adaptive Frame Pacing (`FW-9` + `FW-10`)
-----------------------------------------------------------------------
- **Goal**: Eliminate idle 100% CPU/GPU spin and worker-thread contention by
  implementing adaptive, non-spinning frame pacing (`FW-10`), and provide a
  clean, persisted `AppSettings` model (`FW-9`) wired into `main.cpp` and
  `AsyncDataLoader` (`D-007`).
- **Changes**:
  - `app/core/settings.{hpp,cpp}` (new, added to `app/core/CMakeLists.txt`):
    - `struct AppSettings`:
      - `std::uint64_t memory_budget_mib = 4096` (positive whole MiB; mirrors
        `budget.hpp` default)
      - `std::string recent_file_override` (optional; empty = platform default)
      - `bool vsync = false` (default OFF per `FW-10`)
      - `unsigned max_fps = 0` (`0` = follow current monitor's refresh rate,
        falling back to `60` when unreported)
      - `bool idle_throttling = true` (drop to event-driven wait when idle)
    - Key/value parser and canonical writer (`load_settings(path)` /
      `save_settings(path, settings)`): strict key/value validation, ignores
      unknown keys safely or reports warnings, empty path = in-memory only
      (no reads/writes in `--frames` scripted passes, mirroring `FileModel`).
    - Env-var precedence helpers: `NSE_MEMORY_BUDGET_MIB` and
      `NSE_RECENT_FILE` override persisted values for the session and surface
      an informational note ("overridden by environment variable").
    - `struct FramePacingDecision` and pure policy function
      `resolve_frame_pacing(const AppSettings &settings, int monitor_refresh_hz, bool active, bool scripted)`:
      - When `scripted` (`--frames >= 0`): disables idle wait and cap sleeps
        so CI smoke passes stay bounded and fast.
      - When `vsync`: swap interval `1`, no extra software sleep.
      - When `!vsync && active`: swap interval `0`, target interval
        `1.0 / resolved_fps` (`max_fps > 0 ? max_fps : (monitor_refresh_hz > 0 ? monitor_refresh_hz : 60)`).
      - When `!vsync && !active && idle_throttling`: event-driven wait timeout
        (`0.05 s`, ~20 Hz wakeup ceiling) so input wakes immediately while idle
        CPU/GPU load drops near zero.
  - `app/src/platform/window.{hpp,cpp}`:
    - Add `void set_vsync(bool enabled)` (tracks current state, calls
      `glfwSwapInterval(enabled ? 1 : 0)` only on change).
    - Add `int current_monitor_refresh_hz() const` (finds the GLFW monitor
      overlapping the window's centre, handling multi-monitor window drags
      per `FW-10`, and returns `glfwGetVideoMode(mon)->refreshRate`, or `0`
      if unavailable).
    - Add `void wait_events_timeout(double seconds)` (`glfwWaitEventsTimeout`).
    - Add non-spinning frame-cap sleep (`std::this_thread::sleep_until`) in
      `main.cpp` using `std::chrono::steady_clock` (never busy-spins).
  - `app/src/main.cpp`:
    - Resolve platform settings file (`$XDG_CONFIG_HOME/nse/settings.cfg`,
      `%APPDATA%\nse\settings.cfg`, `~/Library/Application Support/nse/settings.cfg`;
      empty when `frames >= 0`).
    - Load `AppSettings`, apply `MemoryBudget` and `FileModel` recent path.
    - Replace synchronous `PresetMaterials` construction before `Window` with
      `AsyncDataLoader` started after `Window` creation (`D-007`). When
      `autorun > 0`, wait for `AsyncDataLoader::wait()` before entering the
      `--frames` countdown so scripted `--autorun --require-drawn` passes
      stay deterministic; interactively, poll `AsyncDataLoader` every frame
      and hand data to `EditModel::set_data` / `RunController::set_data` once
      ready.
    - Classify `active` per frame (mouse/key input, viewport drag, live run
      busy, data loading, or active track fade animation) and apply
      `resolve_frame_pacing(...)` cleanly each frame.
- **Tests**:
  - `tests/app/test_settings.cpp`:
    - Default values (`vsync == false`, `max_fps == 0`, `memory_budget_mib == 4096`).
    - Round-trip save/load, corrupt/out-of-range value handling, empty-path
      no-write contract (headless smoke guarantee), env-var override
      precedence.
    - `resolve_frame_pacing`: monitor refresh reported (`120 Hz`, `60 Hz`),
      unreported (`0` / negative -> `60 Hz` fallback), explicit `max_fps`,
      `vsync == true`, idle wait timeout vs active cap, `scripted == true`
      bypasses sleeps.
- **Acceptance criteria**:
  - Idle window uses negligible CPU/GPU (event-driven wait, zero busy spin).
  - Active interaction caps cleanly to the current monitor's refresh rate
    (updating when dragged between monitors) with vsync defaulting to OFF.
  - Startup opens the window immediately in interactive mode while loading
    nuclear data in the background; `--frames` + `--autorun` smoke arms stay
    100% deterministic and never read/write user settings.
  - All headless tests and `app-smoke` pass.
- **Existing tests affected**: none.
- **Status**: in progress

Part 4: Native OS file dialogs (`D-005`), bundled fonts, theme, and HiDPI (`D-006`)
------------------------------------------------------------------------------------
- **Goal**: Add cross-platform native OS file/directory pickers with headless
  fallback, bundle crisp OFL-1.1 sans + mono fonts with HiDPI scaling, and
  establish a cohesive scientific workstation theme.
- **Changes**:
  - Native file dialogs (`D-005`):
    - `cmake/nfd.cmake` (new): FetchContent `btzy/nativefiledialog-extended`
      pinned by 40-char commit hash, supporting `-DFETCHCONTENT_SOURCE_DIR_NFD`,
      setting `NFD_PORTAL=ON` on Linux, `NFD_BUILD_TESTS=OFF`, never attaching
      `nse_warnings`, exposing `SYSTEM` include headers via `nse::nfd` wrapper.
    - Root `CMakeLists.txt`: include `cmake/nfd.cmake` **only** inside
      `if(NSE_BUILD_APP)` (so `NSE_BUILD_APP=OFF` never fetches it).
    - `cmake/no_gui_includes.cmake`: add `nfd` pattern and sample entry so
      `app/core/` cannot include `nfd.h` or `nfd.hpp` (verified automatically
      by `tests/process/check_no_gui_includes.cmake`).
    - `app/CMakeLists.txt`: link `nse::nfd` into `nse_app`; enable `OBJC` on
      `APPLE` if required by NFD's Cocoa backend without breaking `NSE_WERROR`.
    - `app/src/platform/file_dialog.{hpp,cpp}` (new): RAII `FileDialog`
      wrapper calling `NFD_Init` / `NFD_Quit` once; methods
      `open_scenario(default_dir)`, `save_scenario(default_dir, default_name)`,
      and `pick_export_folder(default_dir)` returning a structured result
      `{ chosen, cancelled, unavailable, path, error }` with UTF-8 conversion
      through `path_from_text`. When `NFD_Init` fails or returns `NFD_ERROR`
      (e.g. headless Linux without a portal daemon), returns `unavailable` so
      the UI seamlessly opens the fallback text-path modal.
    - Update Linux apt dependencies (`libdbus-1-dev pkg-config`) in:
      `.github/workflows/ci.yml` (`build-test`, `app-smoke`, `debug-build`),
      `docker/Dockerfile`, `scripts/agents/setup-cloud-env.sh`,
      `scripts/ci-linux.sh`, and `README.md` (Linux prerequisites + offline
      FetchContent mirror list).
  - Bundled fonts, theme, and HiDPI (`D-006`):
    - Add `app/assets/fonts/Inter-Regular.ttf`,
      `app/assets/fonts/Inter-SemiBold.ttf`,
      `app/assets/fonts/JetBrainsMono-Regular.ttf`, and full OFL-1.1 licence
      files (`OFL-Inter.txt`, `OFL-JetBrainsMono.txt`).
    - `.gitattributes`: add `*.ttf binary`.
    - `THIRD_PARTY.md` and `README.md`: record `nativefiledialog-extended`
      (zlib) under downloaded dependencies and `Inter` / `JetBrains Mono`
      (OFL-1.1) under vendored assets, preserving the `NSE_BUILD_APP=OFF`
      zero-third-party claim.
    - `app/CMakeLists.txt`: define `NSE_ASSETS_DIR="${CMAKE_SOURCE_DIR}/app/assets"`
      and copy `app/assets/fonts` beside the built executable (post-build
      `copy_directory`) so `nse_app` finds fonts from any working directory.
    - `app/src/ui/theme.{hpp,cpp}` (new):
      - `apply_theme(ImGuiStyle &style)` + named semantic palette struct
        `ThemeColors` (accent, run green, stop amber/red, warning amber, error
        red, stale info blue, muted secondary text, subtle panel/frame rounding,
        consistent padding/spacing).
      - `load_fonts(ImGuiIO &io, float content_scale, const std::filesystem::path &exe_dir)`:
        loads `Inter-Regular` (default UI), `Inter-SemiBold` (headings/buttons),
        and `JetBrainsMono-Regular` (numeric fields, tables, logs) rasterised
        cleanly for HiDPI content scale while preserving logical ImGui
        coordinates (so `ViewportPanel` FBO sizing and click picking remain
        exact); falls back gracefully to ImGui's built-in font if files are
        missing.
      - Update `docs/edge_cases.md` font/glyph entry to document the loaded
        glyph ranges and fallback behaviour.
- **Tests**:
  - `tests/process/check_no_gui_includes.cmake` (verifies new `nfd` guard
    automatically).
  - `tests/process/check_ci_parity.cmake` (verifies CI parity remains green).
  - Unit/smoke verification: `NSE_BUILD_APP=OFF` configure + build proves NFD
    is never fetched; `NSE_BUILD_APP=ON` + `app-smoke` (all 4 arms including
    `--camera-smoke`) proves fonts, theme, HiDPI logical coordinates, and
    headless dialog fallback work with zero GL errors; `nse_viewport_checks`
    passes unchanged.
- **Acceptance criteria**:
  - Native OS Open / Save As / Pick Folder dialogs work on macOS, Windows, and
    Linux (portal), and degrade cleanly to text-path modal under Xvfb/headless.
  - Fonts render crisply on Retina/HiDPI without breaking viewport logical
    aspect or click picking.
  - `THIRD_PARTY.md`, `.gitattributes`, `README.md`, `docker/Dockerfile`, and
    `ci.yml` are all in sync; `NSE_WERROR=ON` builds cleanly.
- **Existing tests affected**: none.
- **Status**: todo

Part 5: Three-zone workstation layout, persistent chrome, menus, and Settings modal
------------------------------------------------------------------------------------
- **Goal**: Replace the sporadic 2-column + 9-tab layout with an organised
  3-zone scientific workstation, persistent top Simulation Toolbar, persistent
  bottom Status Bar, direct `File`/`View`/`Tools` menus with keyboard shortcuts,
  and the `Settings` modal (`FW-9` + `FW-10`).
- **Changes**:
  - `app/core/layout.{hpp,cpp}`:
    - Bump `kLayoutVersion` from `2` to `3` so existing saved `imgui.ini`
      layouts upgrade once automatically.
    - Add `enum class LayoutPreset { standard, split_analysis, focus_3d }` and
      helper `layout_preset_name(LayoutPreset)`.
  - `app/src/ui/settings_modal.{hpp,cpp}` (new):
    - Modal/window opened via `Tools -> Settings...` editing `AppSettings`
      (`FW-9` memory budget MiB with `NumberBox` strict parsing + env-override
      notice, recent-file path override; `FW-10` vsync checkbox with explicit
      note explaining why default is OFF on Apple Silicon/OpenGL, max FPS
      `NumberBox` where `0` = monitor refresh rate, idle throttling toggle,
      and current detected monitor refresh readout). Saves immediately on
      Apply via `save_settings()`.
  - `app/src/ui/ui.{hpp,cpp}`:
    - Replace the 2-column + 9-tab DockBuilder setup with the **3-zone
      workstation**:
      - **Left (~25%)**: Scenario Builder (`Geometry`, `Source`,
        `Physics & VR`, `Tallies`).
      - **Centre (~50%)**: Workspace (`Viewport`, `Results`: tabbed in
        `Standard`, split horizontally/vertically in `Split Analysis`, expanded
        in `3D Focus`).
      - **Right (~25%)**: Top = `Run` (35%), Bottom = 3D Overlays (`Heatmap`,
        `Tracks`, 65%).
    - Add **Persistent Top Simulation Toolbar** (fixed non-docked bar between
      main menu bar and DockSpace):
      - Current scenario filename + `*` dirty badge (and editable/popover
        scenario display name).
      - Colour-coded primary controls: **Run** (accent green), **Stop**
        (amber/red), **Apply** (accent blue, enabled only when scenario differs
        from active run).
      - Compact quick controls: `Histories` (`NumberBox`), `Threads`
        (`Auto (N)` / explicit count).
      - Inline live progress strip (stage badge `Compiling` / `Running` /
        `Stopping`, animated spinner, slim progress bar with live simulated
        fraction, live ticking elapsed time).
    - Add **Persistent Bottom Status Bar** (fixed slim bar at window bottom):
      - Data loading progress bar (while `AsyncDataLoader` is running) or
        clickable warning pill if any library failed to load.
      - Live run state badge (`Idle`, `Compiling...`, `Running (N threads)`,
        `Stopping...`, `Done`, `Failed`) + `simulated / requested` histories +
        ticking `Elapsed` + `ETA`.
      - Memory footprint pill (`48 MiB / 4 GiB`, amber/red when near or over
        budget).
      - Clickable validation-issues pill (`0 issues` / `N issues`, focusing
        the first authoring tab with a problem).
      - Stale-results pill (`Results out of date` whenever working scenario
        differs from displayed run).
    - Upgrade **Main Menu Bar**:
      - `File`: `New` (`Ctrl/Cmd+N`), `Open...` (`Ctrl/Cmd+O` via `FileDialog`,
        fallback text modal), `Open Recent ->` submenu, `Save` (`Ctrl/Cmd+S`),
        `Save As...` (`Shift+Ctrl/Cmd+S`), `Revert to Saved` (wired to
        `EditModel::revert()`), `Export Results CSV...`, `Quit`.
      - `View`: per-panel visibility toggles (`p_open` booleans for all 9
        primary panels), `Layout Preset ->` (`Standard`, `Split Analysis`,
        `3D Focus`), `Reset Layout`, `Performance Stats` (toggleable tool
        window, hidden by default).
      - `Tools`: `Attenuation Calculator` (toggleable tool window, hidden by
        default), `Settings...`.
      - `Debug`: `ImGui Demo`, `ImPlot Demo`.
    - Retire `FilesPanel` (`app/src/ui/files_panel.{hpp,cpp}` removed or
      replaced by a compact fallback text-path modal inside `Ui` used when
      native dialogs are unavailable).
    - Update `Ui::Panel` / `Ui::kPanelCount` from `12` to `9` (`kViewport`,
      `kResults`, `kRun`, `kGeometry`, `kSource`, `kPhysics`, `kTallies`,
      `kHeatmap`, `kTracks`), update `cycle_focus()`, and ensure every docked
      panel is reached well before `--camera-smoke` frame 70
      (`5 * 9 = 45 <= 70`).
    - Wire global keyboard shortcuts cleanly (suppressed when an ImGui text
      input is active: `Ctrl/Cmd+N/O/S`, `Shift+Ctrl/Cmd+S`, `F5` /
      `Ctrl/Cmd+R` for Run, `Esc` / `Ctrl/Cmd+.` for Stop).
    - Update `scripts/check_app_draws_result.cmake` (`MIN_FRAMES` from `56`
      to `41`) and `tests/process/check_app_draws_result_rules.cmake`.
- **Tests**:
  - `tests/app/test_heatmap_buffer.cpp` (`[layout]`): verify `kLayoutVersion == 3`
    rebuilds v2 layouts once and preserves v3+; add `LayoutPreset` name/enum
    tests.
  - `tests/process/check_app_draws_result_rules.cmake` (updated for new
    `MIN_FRAMES`).
  - `nse_viewport_checks` (`focus`, `clipping`, `click`) unchanged and green.
  - `app-smoke` (all 4 arms): verifies all 9 docked panels draw, fresh +
    existing `imgui.ini` upgrade works, `--camera-smoke` passes, and
    `--require-drawn` passes with zero GL errors.
- **Acceptance criteria**:
  - Default layout opens cleanly into the 3-zone workstation with top toolbar
    and bottom status bar, never cramming 9 tabs into one corner.
  - `File -> Open / Save As / Export CSV` launch native dialogs (or fallback
    modal headlessly), `Open Recent` and `Revert to Saved` work, and
    `Attenuation`, `Performance Stats`, and `Settings` open cleanly on demand.
  - All panels have working `View` toggles and layout presets work.
- **Existing tests affected** (approved 2026-12-04, listed at top of section):
  - `tests/process/check_app_draws_result_rules.cmake` (`MIN_FRAMES` floor
    updated from `56` to `41` to match 9 docked panels).
- **Status**: todo

Part 6: Individual panel overhaul, live in-flight states, inline validation, and polish
---------------------------------------------------------------------------------------
- **Goal**: Declutter every panel's internal layout, surface live progress and
  stale-results context across `Run`, `Results`, `Heatmap`, and `Tracks`, show
  validation problems inline where the user edits, cache `Attenuation` curves,
  and remove developer-facing prose from UI copy.
- **Changes**:
  - `app/src/ui/run_panel.{hpp,cpp}`:
    - Focus strictly on run diagnostics and execution controls not duplicated
      in the toolbar: phase stepper (`Compile -> Transport -> Finalise`),
      dual-layer progress bar (live simulated progress bar + merged chunk
      overlay/readout: e.g. `840 / 2000 simulated · 0 / 2 chunks merged · 8 workers`),
      live ticking `Elapsed`, smooth `Rate` and `ETA`, clear `Stopping after
      current chunk (N / 1024)...` feedback during cancellation, `Seed` and
      `Chunk` (with `?` tooltip explaining compatibility/summation order),
      memory budget progress bar (`48 MiB / 4 GiB`), and concise error banner
      on failure. Remove the duplicated post-run summary and long validation
      list (now in `Results` and inline in authoring tabs).
  - `app/src/ui/viewport_panel.{hpp,cpp}`:
    - Keep ImGui window name `"Viewport"` and single-row compact top bar
      (`<= 30 px` height so `nse_viewport_checks` click at `{100, 90}` stays
      unchanged): `Reset view`, `Preview` toggle, quick `Tracks` on/off toggle,
      quick `Heatmap` on/off toggle, and a `?` hover tooltip for orbit/pan/zoom/pick
      controls instead of permanent verbose text.
  - `app/src/ui/results_panel.{hpp,cpp}` and `app/core/results_view.{hpp,cpp}`:
    - When a run is in flight with `histories_done == 0`, render a clear
      in-flight panel (*"Simulation running - awaiting first completed chunk..."*
      with live simulated count, active workers, and ticking elapsed time)
      instead of *"No results yet - press Run in the Run panel."*
    - Show a prominent, dismissible-by-running **stale-results banner** when
      `controller.results_stale(model.scenario())` is true.
    - Organise results into clean sub-tabs:
      1. *Overview* (run metadata, histories, elapsed time, energy conservation
         audit, headline total doses).
      2. *Cell Tallies* (per-cell deposition and per-cell flux/dose tables
         rendered with `JetBrains Mono` for aligned numbers).
      3. *Spectra* (species selector + `log x` / `log y` cleanly paired directly
         above the ImPlot staircase plot).
    - Move `Export CSV...` to a dedicated button in the Results header bar
      (triggering `FileDialog::pick_export_folder` or fallback modal), removing
      the awkward mid-panel path box.
  - `app/src/ui/geometry_panel.{hpp,cpp}`:
    - Place the editable `Shells` table directly at the top with full column
      width, clear units (`cm`), `Add shell` button, and working-preview toggle.
    - Move `scenario name` to the Scenario header / toolbar.
    - Collapse the verbose read-only compiled CSG summary and per-cell postfix
      trees into a collapsed `CollapsingHeader("Compiled CSG Inspector")` at
      the bottom.
    - Render inline geometry validation problems at the top of the panel.
  - `app/src/ui/source_panel.{hpp,cpp}`, `app/src/ui/physics_panel.{hpp,cpp}`,
    `app/src/ui/tallies_panel.{hpp,cpp}`:
    - Clean aligned form layouts (`ImGuiTable` / consistent label widths),
      monospace numeric fields, `?` hover tooltips replacing internal plan/code
      jargon, and inline validation banners for problems belonging to each
      section.
  - `app/src/ui/heatmap_panel.{hpp,cpp}` and `app/src/ui/tracks_panel.{hpp,cpp}`:
    - Keep `HeatmapPanel`'s pre-`Begin` `view_` derivation and
      `request_display_budget` invariant intact!
    - Add `log x` and `log y` checkboxes and a sensible minimum height
      (`>= 220 px`) to Heatmap's Mode-B selected-voxel spectrum plot.
    - Show clear in-flight / awaiting-chunk status and stale-results notice in
      both panels; strip internal jargon.
  - `app/src/ui/attenuation_panel.{hpp,cpp}`:
    - Cache the computed `T(x)` and `mu(E)` curves keyed on `(material_index,
      energy, max_thickness, show_coherent, data_ready)` so opening the tool
      window does not recompute 3 x 256 physics points every frame.
    - Wrap the 4 display checkboxes onto 2 clean rows so they never clip.
    - Handle `AsyncDataLoader` loading state gracefully (*"Loading nuclear
      data..."*).
  - `ARCHITECTURE.md`, `README.md`, `docs/future_work.md`, `docs/edge_cases.md`:
    - Mark `FW-9` and `FW-10` resolved in `docs/future_work.md`; update
      `ARCHITECTURE.md` seams (`AsyncDataLoader`, `AppSettings`, `FileDialog`,
      `LiveCounters`/`LiveProgress`, 3-zone UI) and `README.md` GUI usage notes.
- **Tests**:
  - `tests/app/test_results_view.cpp`: verify in-flight zero-merged state and
    stale-results view flags.
  - `tests/app/test_attenuation_cache.cpp` (or in `tests/app/`): verify curve
    cache key invalidation logic if extracted to `app/core`, or test key
    equality directly.
  - `nse_viewport_checks` (`focus`, `clipping`, `click`): confirm all 3 cases
    pass with the updated Viewport bar.
  - Full verification: `bash scripts/ci-linux-docker.sh` (all default jobs
    including `lint`, `engine-headless`, `debug-build`, `build-test`,
    `app-smoke`, `pipeline`) and `scripts/sanitiser/sanitise-linux.sh` (ASan +
    TSan) where available, plus Lucas's native macOS (`ci-mac.sh`) and Windows
    (`ci-windows.bat`) hands-on verification.
- **Acceptance criteria**:
  - Every panel renders cleanly without horizontal clipping at 1280x720 and
    scales crisply on HiDPI displays.
  - No internal plan/code jargon remains in user-facing UI strings.
  - `Attenuation` recomputes curves only when inputs change.
  - Full test suite, linters, thread-safety check, CI parity, and all 4
    `app-smoke` arms pass.
- **Existing tests affected**: none.
- **Status**: todo

