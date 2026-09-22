# AGENTS.md

Guidance for Codex (and human contributors) working in this repository.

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
- `plan.txt` - shared current-phase decisions, gates and unfinished work.
- `plan_finished.txt` - completed current-phase work packages, outcomes and
  review records.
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
- `plan.txt` / `plan_finished.txt` - active work and its completed record,
  respectively. Move a part when it closes; do not keep a second copy.
- `docs/` — the physics write-up (Typst source + compiled PDF), plus
  `edge_cases.txt`: the running list of known edge-case behaviours (raw
  material for the final write-up). When you discover or deliberately
  introduce an edge-case behaviour, append an entry there in the same
  change — what happens, why it is acceptable, where it is pinned. Bugs
  get fixed, not listed.
- `data/photon/` — NIST XCOM photon data. **Kept as a validation/regression
  reference only**, not the runtime data source (runtime uses preprocessed
  EPICS2017/ENDF data).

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
- **Codex's CI responsibility stops at the local Mac and Linux Docker runners.**
  Running `bash scripts/ci-mac.sh` natively on this Mac and
  `bash scripts/ci-linux-docker.sh` with their default job lists is sufficient
  CI coverage for Codex. Lucas will run the remaining platforms and any other
  pre-merge checks before merging. Unless Lucas explicitly requests them,
  Codex need not run or arrange those additional checks, dispatch hosted CI,
  or wait for their results before completing the work and opening a requested
  PR. Report which checks actually ran and leave the rest clearly assigned to
  Lucas; do not repeatedly ask for confirmation of this handoff. This defines
  responsibility, not a change to the CI matrix, runner parity or the tests
  performed by either local runner.
- **CI is one definition in two places, and they move together.**
  `.github/workflows/ci.yml` and the local runners (`scripts/ci-linux.sh`,
  `ci-linux-docker.sh`, `ci-linux-docker.bat`, `ci-mac.sh`, `ci-windows.bat`)
  describe the same jobs
  — `build-test`, `engine-headless`, `debug-build` everywhere, plus
  `app-smoke` on the Linux and macOS runners, which have a window server, plus
  `lint` and `pipeline` on the Linux ones only (`ci-windows.bat` therefore has
  three). Those last two are Linux-only for OPPOSITE reasons, and the
  difference is the rule rather than a detail: `lint` reads committed text, so
  a second platform would return the same verdict and buy nothing.
  `pipeline` — the offline data pipeline's own pytest suite, Phase 10 P2 —
  is Linux-only only because that is as far as it has got: the suite compares
  the committed binaries' precomputed logs against a fresh `np.log`, so the
  host's libm IS the thing under test, which is why it runs on BOTH Linux
  architectures where `lint` runs on one, and why macOS is P3's business
  rather than a permanent gap. Neither needs a parity declaration: macOS and
  Windows have them in neither half, and parity is compared per OS.
  The two runners' half of `pipeline` is ONE DEFINITION too, for the reason
  `check_thread_safety_all.py` is: `tools/data_pipeline/check_env.py` holds the
  rule about which environment may run it, and both Linux runners call that
  file rather than carrying a copy of the rule. It reads the interpreter
  range, the numpy pin and the pytest floor out of
  `tools/data_pipeline/pyproject.toml` rather than restating them, so a
  runner is never a place a version can go stale - and it REFUSES a
  declaration it cannot find rather than passing by having compared nothing.
  The versions and not merely the imports, because for this job the
  arithmetic IS the subject: `format.sh`'s rule that a formatter's version is
  part of the style applies to numpy here for the same reason.
  The two `ci-linux-docker` runners are one runner with two front ends: the
  `.bat` ports only the HOST half (image build, `docker run`) and re-enters the
  `.sh` inside the container, so the job bodies exist once. They still both
  carry a default job list, and the parity check reads both — that is the
  intended redundancy, since a drifting default is exactly what it is for. `lint`
  is the static-check job — formatting for **both** languages under the pinned
  formatters, ruff's rule set over `tools/data_pipeline` and `scripts/lint`, and
  the **thread-safety check** (three drivers — the classifier's unit table,
  `scripts/lint/check_thread_safety.py`, and the self-test that drives it — run
  through `scripts/lint/check_thread_safety_all.py`) — and it is
  Linux-only for a different reason from `app-smoke`'s: these tools read
  committed source and return the same verdict on every OS, so the other
  platforms would buy nothing, where the C++ jobs exist _because_ the platform
  is the thing under test. The thread-safety check is the one that qualifies
  that sentence, and the qualification is written down rather than glossed: it
  reads clang's **AST**, so it sees what the compiler compiled on THIS host, and
  an inactive `#if` branch is invisible to it. Every preprocessor-skipped region
  in the engine is therefore declared in `scripts/lint/thread_safety_rules.txt`
  with the reason it is not scanned, an undeclared one is an error, and
  `docs/edge_cases.txt` carries both halves. It needs libclang and a clang
  installation, which is why it is a lint step and not a ctest case — that
  dependency has no business in the engine's build. **Its three drivers are one
  definition too**, and for the same reason the sanitiser flags are:
  `check_thread_safety_all.py` says which three and in what order, and every
  caller — ci.yml and both Linux runners — goes through that file rather than
  naming a driver by path. `ci parity` reads job names and platforms and never a
  job's BODY, so three re-inlined copies of the list could drift apart while
  every check stayed green; that is what the wrapper exists to stop, and this
  sentence is the rule against undoing it. One copy of the ORDER remains and is
  deliberate: ci.yml names a step per driver so a red hosted run says which of
  the three went red, so a fourth driver needs a step there as well as a row in
  the wrapper. A runner's job must reproduce the
  ci.yml job of the **same name on the same OS**, including which platforms it
  runs on. Changing a job means changing it in both. This is not tidiness:
  the local runners are the only CI most changes ever see, so a job that
  exists in one place and not the other is a check nobody runs. It has
  already gone wrong once: the runners ran `debug-build` and
  `engine-headless` on macOS and Windows while ci.yml had
  them on ubuntu alone, so a macOS-only failure could sit green in CI
  indefinitely. Where a job genuinely cannot exist on a platform
  (`app-smoke` needs a window server and a GL 3.3 driver: hosted Linux gets
  both from xvfb + llvmpipe and ci.yml runs it there, hosted macOS and Windows
  give neither, so the declared gap is macOS alone — the reason is written out
  at the job),
  say so **in ci.yml at that job**, so the gap is a recorded decision rather
  than a silent difference. This is **enforced**, by the `ci parity` ctest
  case (`tests/process/check_ci_parity.cmake`): it reads the job/OS matrix out
  of ci.yml and the default job list out of each runner and requires them to
  agree, in both directions. A deliberate gap is declared at the job in
  ci.yml, next to the prose reason:

  ```yaml
  # ci-parity: local-only macos   # the runner has it, ci.yml does not
  # ci-parity: ci-only windows    # ci.yml has it, the runner does not
  ```

  The check refuses rather than guesses: an unrecognised runner script, an
  unknown `runs-on` label, or a runner whose default job list it cannot find
  is an error, because a parser that quietly read an empty job set would
  report parity by having nothing to compare.

- **A hosted run can be narrowed; a local one already is.** "Run the CI" and
  "run the lint" should not cost the same three OSes, so ci.yml's
  `workflow_dispatch` takes two dropdowns: **`jobs`** (one of the six names, or
  `all`) and **`platforms`** (one platform or family, or `all`). `jobs` is
  simply what the runners have taken as arguments since they were written
  (`scripts/ci-linux.sh lint`), offered to the hosted half. `platforms` is the
  axis the runners **cannot** have — a local runner runs on the machine it was
  started on, so choosing an OS _and an architecture_ is only meaningful
  hosted. The selection **only ever subtracts**: every job still spells out, as
  a literal list, every platform it runs on, and the dropdowns feed the matrix
  `exclude:` and nothing else. That is what keeps the parity check reading the
  same job/OS matrix out of ci.yml it always did, and what stops a narrowed run
  widening coverage past what the file says. Two jobs serve only this, and both
  are declared `ci-only linux` at the job because neither is a check and
  neither has anything a runner could reproduce: **`plan`** resolves the
  dropdowns and **refuses** a selector matching no runner label rather than
  excluding everything, and **`verdict`** fails when every job was skipped —
  a job/platform pair that does not exist (`app-smoke` on `windows-x64`, `lint`
  on `linux-arm64`) would otherwise report SUCCESS for a run that tested
  nothing, which is the same sin as `SUCCEED("not supported here")` one level
  up. A tag push sends no inputs at all, so a release still gets the full sweep.
- **Both architectures, where the platform is the thing under test.**
  `build-test`, `engine-headless` and `debug-build` run on `ubuntu-latest` +
  `ubuntu-24.04-arm` and `windows-latest` + `windows-11-arm`; `app-smoke` runs
  on both Linux runners (llvmpipe is a software rasteriser either way); macOS is
  arm64 alone, because every modern Mac is, and `lint` is one platform for the
  reason it is one OS — clang-format, ruff and the thread-safety check read
  committed source and return the same verdict on every machine of a given
  platform. `pipeline` is the counter-example that proves the rule, and it sits
  on both Linux runners for the same reason the C++ jobs do: what it checks is
  arithmetic the host's libm and numpy's per-CPU SIMD kernels produce, so
  `ubuntu-24.04-arm` is the first mechanical test of Phase 10 P1's 4-ulp
  tolerance anywhere off x86-64. AArch64 is not decoration here: it is the
  architecture that broke `catch_discover_tests` on a non-ASCII test name (the
  ASCII rule above), which parses fine on x86-64 — a class of defect a
  single-architecture matrix is structurally blind to. Parity stays per **OS**,
  not per architecture, and deliberately: a local runner cannot choose its
  architecture, so a per-architecture rule would be one no runner could ever
  satisfy. Cache keys carry `runner.arch` for the same reason they carry
  `runner.os` — without it the two runners of one OS hand each other the wrong
  architecture's `_deps` tree.
- **There is more than one such pair, and the check knows about all of them.**
  `check_ci_parity.cmake` holds a declared list of **legs**, each a workflow
  plus the runners that reproduce it:

  | Leg         | Workflow                           | Runners                        | Cadence                |
  | ----------- | ---------------------------------- | ------------------------------ | ---------------------- |
  | `main`      | `.github/workflows/ci.yml`         | `scripts/ci-*.{sh,bat}`        | before a push; on tags |
  | `sanitiser` | `.github/workflows/sanitisers.yml` | `scripts/sanitiser/*.{sh,bat}` | on demand              |

  Everything above applies **within** a leg — same jobs, same OSes, gaps
  declared at the job. What separates them is **cadence, and it is deliberate**:
  the sanitiser leg is ~17 minutes on current hardware and ~50 on a 4-core box,
  against the main leg's ~2, and a job of tens of minutes
  dropped into the gate people run before pushing does not get run, it gets
  skipped by hand until "the runners reproduce CI" quietly stops being true.
  Keeping the fast gate fast is what keeps it honest. Adding a leg means adding
  a **declaration**, never editing the parser — and a workflow under
  `.github/workflows/` that belongs to no leg is an **error**, because the quiet
  way to lose this check entirely is to add a third workflow and tell nothing
  about it.

- **The sanitiser flags are one definition in one place**, for the reason one
  line up: the leg is defined in two files, so if each spelled
  `-fsanitize=...` out then the two could agree on the job name while
  sanitising different things. Both pass `-DNSE_SANITIZE=ON` (or, for the
  second job, `-DNSE_SANITIZE_THREAD=ON`) instead, and the root
  `CMakeLists.txt` says what each means.
  **That leg is also the one thing in the project built with a compiler its
  platform would not otherwise use: clang, on every host.** Everywhere else the
  compiler is kept because the compiler IS the thing under test (MSVC's
  `/W4 /WX`, Apple clang's libc++); a sanitiser leg tests our SOURCE for memory
  errors and UB, which are the same defects under either. The reason is
  measured: gcc's ASan runtime on **aarch64** costs ~189x on allocation-heavy
  code against clang's ~3x, which makes the leg unusable from an Apple-Silicon
  host: on one M5, gcc was still 150 tests short after four hours where clang
  takes ~17 minutes. On x86-64 gcc is a normal 4.1x, so
  it is one runtime on one architecture. `docs/edge_cases.txt` carries the
  measurement; the root `CMakeLists.txt` warns on the bad combination. The
  clang version is **not** pinned — a compiler's version does not define the
  right answer the way a formatter's does, and no other compiler here is
  pinned either. The two halves naming the same compiler is **enforced**, not
  merely written down: a leg may declare `leg_compiler_<leg>` in
  `check_ci_parity.cmake`, and then **every configure** in that leg must name
  it — every one, not one per file. That distinction is not pedantry: while
  each half of a leg configured once the two readings were the same sentence,
  and the check was written as one boolean per file. The sanitiser leg's second
  job broke that, and the G2c review found the tsan job could drop
  `-DCMAKE_CXX_COMPILER` in **both** halves with the case still green. The
  `main` leg declares none, deliberately. It is Linux-only and refuses
  under MSVC rather than building something weaker (MSVC has ASan but no
  UBSan); a non-Linux host runs the leg in the container, through
  `scripts/sanitiser/sanitise-linux.sh --docker` on a Mac or
  `scripts\sanitiser\sanitise-linux-docker.bat` on Windows — two front ends
  over the job bodies, the same shape as the `ci-linux-docker` pair.
  **The leg has TWO jobs since stage G2c** — `asan-ubsan` and `tsan` — and they
  are two BUILDS, not two flag sets: TSan cannot combine with ASan (they claim
  the same shadow memory), so the root `CMakeLists.txt` makes
  `NSE_SANITIZE` + `NSE_SANITIZE_THREAD` a configure error, a ctest case pins
  that refusal, and each job has its own build directory and its own deps cache
  key. `tsan` arrived with the code it is for, as this file used to say it
  would: it runs the **threaded** cases (`ctest -L threads`, with
  `--no-tests=error`, because a `-L` selector matching nothing exits 0) plus one
  short threaded `nse_cli run` — a sequential test has no interleavings, so the
  rest of the suite would cost the leg's budget twice over to instrument runs
  that cannot race. How many cases carry that tag is asserted by the suite
  itself, so a case losing it is caught on every ordinary run rather than only
  when someone dispatches this leg.
- A test that cannot run somewhere must SAY so. Never `SUCCEED("not supported
here")` — it reports a pass and is indistinguishable from a check that ran;
  a configure-time scan in `tests/CMakeLists.txt` rejects `SUCCEED` outright.
  Use Catch2's `SKIP()`, or better, remove the host dependency (a synthetic
  `std::numpunct` facet rather than a named system locale; a `std::streambuf`
  that fails rather than `/dev/full`). Platform guards in CMake follow the
  same rule: gate on the CAPABILITY (`if(EXISTS "/dev/full")`), never on a
  proxy for it (`if(UNIX)`). The suite's size is itself asserted — see the
  process-case floor and the inventory case at the foot of
  `tests/CMakeLists.txt` — so a case that silently stops registering is an
  error, not a smaller green run.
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
  (Typst ≥ 0.14; in Codex remote sessions use the Python `typst`
  package — the network policy blocks the GitHub release binary).

## Reporting back in chat

The detail belongs in the artefacts — the findings log, the change log, the
commit message, the code comments. The chat reply is the high-level summary a
human reads first, so keep it **short, plain and non-technical where it can
be**. Jargon and file:line belong in the files; the reply says what happened
and what it means.

After making changes, the reply covers four things and stops:

1. **What was asked** — one line, restated so it is clear what was understood.
2. **What was done** — the outcome in plain language, not a tour of the diff.
   Name a defect by what goes wrong for someone, not by its class or its
   symbol: "reordering two shells silently measured the wrong material" beats
   "a D-J index defect in run_cask".
3. **What was NOT done, and why** — anything deliberately left out, deferred
   to a later phase, or blocked. This is the part most worth keeping: a
   summary that only lists wins is the failure mode this project already
   documented once (a stage log that overstates). If a phase or task is
   partly done, SAY which part.
4. **Whether a PR / merge is recommended**, in as many words, with the reason.
   "Yes — suite green in Debug and Release, one self-contained fix" or "not
   yet, the Debug leg is still running" or "hold, this needs the physics
   write-up updated first". If a branch was pushed, say so and say whether a
   pull request should be opened for it. Never open one unasked.

Numbers, when quoted, must be ones that were actually run in that session —
the standing rule for the findings log applies to the chat too. Say "not
verified here" rather than rounding a claim up.
