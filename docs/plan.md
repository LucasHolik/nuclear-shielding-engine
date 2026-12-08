# Current Phase Plan: Phase 10 - Data Pipeline Verification

Phase 10 is a maintenance programme sitting beside the milestone ladder in
[rough_plan.md](rough_plan.md). All implementation parts (`P1`-`P5`), design
decisions (`D1`-`D3`), and local hardware verification arms (`V-P10c(a)-(d)` and
`V-P10d(a)-(e), (g), (h)`) have landed and are recorded in
[completed_plan.md](completed_plan.md).

This file remains open solely for the four items below. Once each is resolved
and recorded against its original gate in [completed_plan.md](completed_plan.md),
this phase closes per [AGENTS.md](../AGENTS.md).

## Still Live

- [ ] **1. Hosted CI dispatch (Lucas)**: run `workflow_dispatch` with
  `jobs=pipeline`, `platforms=all` on the current head across all five runner
  labels. One run closes `V-P10d(f)` and `(i)`, `V-P10a`'s hosted macOS and
  Windows arms, `V-P10b(b)`'s hosted Linux half, `P2-O4`'s arm64 tolerance, and
  `P3-O1`'s hosted half (and, at Lucas's call, stands for `V-P10c(e)` and
  `V-P10d(f)`).
- [ ] **2. `P3-D8` negative control (Lucas; branch may be prepared by a
  session)**: run and delete a throwaway branch reverting the four
  `assert_log_agrees(..., np.log(...))` calls per the recipe in `V-P10c(e)`
  ([completed_plan.md](completed_plan.md)); any green arm reopens `P1-O1`.
- [ ] **3. Open maintainer calls (Lucas)**: decide `P3-O6` (whether `P5`'s
  macOS run counts for `V-P10a`'s macOS arm) and `P4-O7` (whether `FW-1`'s
  `openmc 0.16.0` residue keeps `FW-1` open in
  [future_work.md](future_work.md) or moves to its own entry; also noted in
  [decisions.md](decisions.md)).
- [ ] **4. Suggested, not scheduled**: add a mechanical YAML-load check across
  `.github/workflows/*.yml` (which would have caught `P4a`'s unloadable
  `ci.yml`; see `P4b AS LANDED` in [completed_plan.md](completed_plan.md)). Needs
  a decision before it becomes scheduled work.
