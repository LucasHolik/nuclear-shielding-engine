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


PUBLIC RELEASE PREPARATION (2026-12-03)
=======================================

Maintenance programme preparing the repository to be made public on GitHub:
closing the NIST XCOM/ESTAR licensing blocker, completing `THIRD_PARTY.md`, and
migrating `data/processed/*.bin` off Git LFS to GitHub Release assets without
rewriting git history.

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
- **Goal**: Close the NIST XCOM (SRD 8) and ESTAR (SRD 124) public-release
  blocker and list all remaining transcribed reference tables in `THIRD_PARTY.md`.
- **Changes**: `LICENSE`, `THIRD_PARTY.md`, `README.md` (`## Licence`).
- **Tests**: Documentation review against provenance files and citations.
- **Acceptance criteria**: No "unresolved / do not make public yet" warnings
  remain; 0BSD carve-out preserved; NIST written permission (2026-12-03, Dr Jack
  L. Glover, Radiation Physics Division, NIST, CC `data@nist.gov`, verbatim
  quote, non-commercial offline validation-reference use) and citations (XCOM
  SRD 8 DOI 10.18434/T48G6X, ESTAR SRD 124) recorded; all 5 transcribed
  reference tables documented with provenance links; British English, no em
  dashes.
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
- **Status**: in progress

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
- **Status**: todo
