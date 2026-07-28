# CLAUDE.md

Guidance for Claude Code (and human contributors) working in this repository.

## Design philosophy: modified SOLID

This project follows a **modified version of the SOLID principles**. SOLID
governs the architectural seams; the numerical hot path is exempt and follows
data-oriented design instead. Concretely:

**Where SOLID applies — the seams:** the `Process` interface, tallies,
geometry/navigator, the data layer, and the engine/GUI boundary.

- **Single Responsibility**: one class, one reason to change.
  `CrossSectionTable` only interpolates; `Navigator` only answers geometry
  queries; `Tally` only accumulates scores.
- **Open/Closed**: adding a new physics process (e.g. neutron capture) means
  writing a new `Process` subclass and registering it with a
  `ProcessManager` — it must **never** require editing `TransportLoop`. If a
  change to the transport loop is needed to add physics, the design is broken.
- **Liskov Substitution**: every `Process::sample()` honours the same
  contract — returns deposited energy plus secondaries, conserves energy,
  never leaves the particle in an invalid state. The per-history
  energy-conservation audit (source = deposited + escaped) enforces this.
- **Interface Segregation**: the GUI depends only on a narrow
  run-simulation / read-tallies / report-progress interface, never on engine
  internals. Transport sees only `distance_to_boundary` / `find_cell`, not
  the CSG tree.
- **Dependency Inversion**: the engine is a pure C++ library with **no GUI
  dependencies**. Physics code depends on abstract data interfaces, never on
  raw file formats (EPICS/ENDF parsing lives in the offline preprocessor).

**Where SOLID is deliberately relaxed — the hot path:** the transport inner
loop, cross-section lookup, and RNG run billions of times per run. There,
prefer flat arrays, cache locality, and plain functions over abstraction
layers. Virtual dispatch once per _collision_ (`Process::sample`) is fine;
virtual calls or deep indirection per _lookup_ or per _flight step_ are not.
When purity and performance conflict inside the hot path, performance wins —
but keep the hot path small and behind a clean seam.

## Project overview

A Monte Carlo nuclear shielding simulator with an interactive GUI: a
universal multi-particle transport harness (photons first, then
electrons/positrons, then neutrons) with CSG geometry, tallies with
statistical uncertainties, and variance reduction.

Authoritative references (read these before large changes):

- `rough_plan.txt` — locked decisions, interaction tables, milestone ladder.
- `docs/physics_and_simulation.typ` / `.pdf` — full physics and algorithms
  write-up; section 7.7 defines the staged electron-transport plan (E1–E5),
  chapter 12 the variance-reduction workstream, chapter 13 the validation
  ladder.

## Repository layout

The authoritative repo **map** — module responsibilities and how they map onto
the SOLID seams above — lives in **`ARCHITECTURE.md`**. Keep it current: when
you add, move, or retire a _seam_ (a new `Process`, a tally, geometry/navigator,
a new top-level directory or CMake target), update `ARCHITECTURE.md` in the same
change. It is a seam-level map, not a file inventory — do not update it per file,
and do not let it drift from the code.

- `ARCHITECTURE.md` — the repo map / module responsibilities (see above).
- `rough_plan.txt` — the plan (see above).
- `docs/` — the physics write-up (Typst source + compiled PDF), plus
  `edge_cases.txt`: the running list of known edge-case behaviours (raw
  material for the final write-up). When you discover or deliberately
  introduce an edge-case behaviour, append an entry there in the same
  change — what happens, why it is acceptable, where it is pinned. Bugs
  get fixed, not listed.
- `data/photon/` — NIST XCOM photon data. **Kept as a validation/regression
  reference only**, not the runtime data source (runtime uses preprocessed
  EPICS2017/ENDF data).

## Git workflow

- **Work on a branch, then merge.** Develop each piece of work on its own
  branch and merge it into `main` when it is done and green — do not commit
  directly to `main` (standing instruction from the repo owner, 2026-07-28,
  superseding the earlier commit-straight-to-`main` rule).

## Standing conventions

- Internal units: **MeV** (energy), **cm** (length) — nuclear-code convention.
- Tests accompany every phase, and past phases must stay green: each
  phase ships automated tests alongside its code, and its acceptance /
  validation criteria (e.g. Phase 0's ~1% XCOM comparison, Phase 4's
  analytic-slab and buildup-factor checks) graduate into permanent
  regression tests that all later phases keep passing. Never mark a phase
  done without them; run the full suite before committing. Unit tests must
  run offline and headless (no network, no GUI).
- **`TEST_CASE` names and tags must be ASCII** — no em-dashes (`—`), no
  `µ`/`±`/Greek, etc. CMake's `catch_discover_tests` parses the test
  binary's `--list-tests --reporter json` output with `string(JSON)`
  (jsoncpp), whose UTF-8 byte handling depends on `char` signedness, so a
  non-ASCII byte in a test name breaks discovery on AArch64 (the arm64 CI
  Docker container) while parsing fine on x86_64. Use `-` not `—`. This
  applies **only** to test names/tags — comments, docs, and the physics
  write-up use Unicode freely.
- **`TEST_CASE` names and tags must not contain a semicolon** — same seam,
  different failure. `CatchAddTests.cmake` expands the cut-down test listing
  **unquoted** (`string(JSON single_test GET ${test_listing} ${idx})`, Catch2
  v3.9.1), so a `;` anywhere in the listing splits that argument into two and
  the JSON parse fails. Catch2 shuffles `--list-tests` output, so whether it
  breaks depends on where the offending name lands — it fails on some builds
  and passes on others, which is worse than failing always. Use `-` or `,`.
- Build: CMake; deps via FetchContent (GLFW, Dear ImGui, ImPlot — MIT/zlib).
  Engine library and GUI app are separate targets; the engine must build and
  test headless.
- Every tally carries first and second moments — results always ship with
  error bars.
- Particle statistical `weight` is first-class from day one; every tally
  scores through it.
- RNG: per-history deterministic substreams (counter-based generator), so
  results are identical regardless of thread count.
- Debug builds run the per-history energy-conservation assertion.
- Data pipeline (Phase 0, project gate): offline Python in
  `tools/data_pipeline/` using `openmc.data` is the _only_ place raw
  evaluated formats (ENDF-6/ACE/HDF5) are read — never hand-write ENDF
  parsing, and never run resonance reconstruction/Doppler broadening
  ourselves (consume pre-processed neutron libraries). The engine reads
  only our own binary format; committed binaries are a regenerable cache.
- Docs: rebuild with `typst compile docs/physics_and_simulation.typ`
  (Typst ≥ 0.14; in Claude Code remote sessions use the Python `typst`
  package — the network policy blocks the GitHub release binary).
