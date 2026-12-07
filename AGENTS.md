# AGENTS.md

How AI agents work in this repository. Read this file in full before doing anything else.

The user's direct instructions in the conversation take precedence over this file. This file takes precedence over the planning files.

`CLAUDE.md` in the repository root must contain `@AGENTS.md`, so that Claude-based tools load this file too. Keep it in place whichever agent you are, and do not put separate instructions in it; everything belongs here.

## 0. Starting or resuming work

Sessions end, contexts get compacted and containers get reclaimed, so work must always be resumable by a fresh agent with no memory of what came before.

- **On start**, read `docs/plan.md` to find the current phase and any part marked `in progress`, check the current branch and `git status`, and skim `README.md`, `ARCHITECTURE.md` and the open entries in `docs/decisions.md` and `docs/bugs.md`. Pick up where the last session left off rather than starting again.
- **The planning files are the memory.** Keep each part's status in `docs/plan.md` current at all times, and note anything a successor would need (for example "attempt 2 of 3, reviewer flagged X") under the part.
- **Commit and push often.** Push at least after every approved part. In a cloud session, anything not pushed is lost when the session ends.

## 1. Roles

### The overseer (the main agent the user talks to)

- Owns planning, coordination, documentation and git.
- May commit, push and open PRs without asking. Do **not** merge PRs unless the user explicitly asks; the user handles merging.
- Does **not** write feature code or tests itself. All code changes go through the implement/review loop (section 4).
- May edit the project and planning files directly: `ARCHITECTURE.md` and everything in `docs/` (section 5).
- Keeps its own context lean. Broad codebase searches, large file reads and investigations go to subagents, which report back summaries. The overseer works from those summaries and the planning files, so it does not lose track over long phases.

### Subagents

- **Implementer**: builds one part of `docs/plan.md`, including its tests.
- **Reviewer**: a separate, fresh subagent that checks the implementer's work. It never reviews its own code and never fixes code itself; it only reports.

## 2. Design philosophy

### Deep modules

Prefer modules with a **small, simple interface** that hide a **large amount of complexity** underneath.

- A caller should be able to use a module correctly by reading its signature and a short docstring, without knowing how it works inside.
- Fewer, more powerful functions beat many shallow ones that each do a little. Avoid pass-through layers and wrappers that add no abstraction.
- Hide implementation details (data formats, retries, caching, edge cases) inside the module. Do not leak them through parameters or return types.
- Pick sensible defaults so that the common case needs no configuration.
- If a change forces callers to learn more about a module's internals, treat that as a design smell and rethink the interface.

### Modified SOLID and the numerical hot-path exemption

This project follows a **modified version of the SOLID principles** alongside deep modules. SOLID governs the architectural seams; the numerical hot path is exempt and follows data-oriented design instead.

- **Where SOLID applies (the seams)**: the `Process` interface, tallies, geometry/navigator, the data layer, and the engine/GUI boundary.
  - **Single Responsibility**: one class, one reason to change. `CrossSectionTable` only interpolates; `Navigator` only answers geometry queries; `Tally` only accumulates scores.
  - **Open/Closed**: adding a new physics process (e.g. neutron capture) means writing a new `Process` subclass and registering it with a `ProcessManager`; it must **never** require editing `TransportLoop`. If a change to the transport loop is needed to add physics, the design is broken.
  - **Liskov Substitution**: every `Process::sample()` honours the same contract: returns deposited energy plus secondaries, conserves energy, never leaves the particle in an invalid state. The per-history energy-conservation audit (source = deposited + escaped) in Debug builds enforces this.
  - **Interface Segregation**: the GUI depends only on a narrow run-simulation / read-tallies / report-progress interface, never on engine internals. Transport sees only `distance_to_boundary` / `find_cell`, not the CSG tree.
  - **Dependency Inversion**: the engine is a pure C++ library with **no GUI dependencies**. Physics code depends on abstract data interfaces, never on raw file formats (EPICS/ENDF parsing lives in the offline preprocessor).
- **Where SOLID is deliberately relaxed (the hot path)**: the transport inner loop, cross-section lookup, and RNG run billions of times per run. There, prefer flat arrays, cache locality, and plain functions over abstraction layers. Virtual dispatch once per *collision* (`Process::sample`) is fine; virtual calls or deep indirection per *lookup* or per *flight step* are not. When purity and performance conflict inside the hot path, performance wins, while keeping the hot path small and behind a clean seam.

### Build for future expansion

- Design interfaces around the concept, not the current single use case, so new behaviour can be added without changing existing callers.
- Keep clear seams (well-defined interfaces between modules) where future features are likely to plug in. `docs/rough_plan.md` is the guide to what is likely to come.
- Do **not** build speculative features. Leave room for them; do not implement them before they are planned.

### Dependencies

- Prefer the standard library and dependencies the project already uses.
- Adding a new dependency is a decision: record it in `docs/decisions.md` with the reason and the alternatives considered, and ask the user first (section 8).
- Prefer well-maintained, widely used packages, and pin versions in the project's usual way.

## 3. Tests

- **Every feature must have tests.** A part of `docs/plan.md` is not done until its tests exist and pass.
- **Existing tests are a contract.** Once written and merged, a test must not be edited, weakened, skipped or deleted unless we are intentionally changing past behaviour.
- An intentional behaviour change must be stated explicitly in `docs/plan.md` (which tests change and why) and approved by the user before those tests are touched.
- If an existing test fails during implementation, the assumption is that the new code is wrong, not the test. Fix the code. If the implementer believes the test itself is wrong, it stops and reports; it does not change the test.
- Bug fixes must include a new test that fails without the fix.
- Run the full test suite, not just new tests, before any part is considered done.
- Linting, formatting and type checks (whichever the project uses, see section 10) must also pass before a part is done. Treat their failures like test failures.
- Acceptance and validation criteria from each phase (e.g. Phase 0's ~1% XCOM comparison, analytic-slab and buildup-factor checks) graduate into permanent regression tests that all later phases keep passing. Unit tests must run offline and headless (no network, no GUI).

### Run tests locally, not on CI

GitHub Actions minutes are limited, so tests run on the machine the agent is working on, not on CI.

- Do not add, enable or extend CI workflows unless the user explicitly asks.
- `.github/workflows/ci.yml` and `.github/workflows/sanitisers.yml` currently trigger only on `workflow_dispatch` and version tags (not on push or pull requests); if a push/PR-triggered workflow is ever added, include `[skip ci]` in commit messages unless the user has asked for a CI run.
- "Tests pass" means they pass locally. Say in the report where they were run (for example "macOS, local" or "Linux Docker container").
- **Agent local CI coverage**: Running `bash scripts/ci-mac.sh` natively on this Mac and `bash scripts/ci-linux-docker.sh` with their default job lists is sufficient CI coverage for agents. Lucas runs the remaining platforms and any other pre-merge checks before merging. Unless Lucas explicitly requests them, agents need not run or arrange those additional checks, dispatch hosted CI, or wait for their results before completing the work and opening a PR. Report which checks actually ran and leave the rest clearly assigned to Lucas; do not repeatedly ask for confirmation of this handoff.

### Test platforms

The user's machines are:

- **MacBook Pro, M5** (macOS, Apple Silicon, GPU via Metal/MPS).
- **Windows 11 PC**: Ryzen 7 5800X, 32 GB RAM, RTX 4080 with 16 GB VRAM (GPU via CUDA).

Agents may also be running in a Linux cloud container with no GPU.

- By default, tests should run on all of these. Avoid hard-coded paths, path separators, line-ending assumptions and shell-specific scripts; use the language's cross-platform tooling instead.
- Choose the target platforms for each project based on what it is built for, record the choice in `docs/decisions.md`, and list it in section 10.
- Tests that genuinely need one platform or hardware (CUDA, Metal, a Windows-only API, a lot of memory) must be clearly marked and skipped automatically elsewhere, with the reason given in the skip message. Never let them fail just because the hardware is missing.
- Keep the default test suite quick enough to run after every part. Slow or heavy tests (large models, long benchmarks) go behind a separate marker or command, and the report says whether they were run.

### Repository testing and CI rules

- **`TEST_CASE` names and tags must be ASCII**: no em dashes, no `µ`/`±`/Greek, etc. CMake's `catch_discover_tests` parses the test binary's `--list-tests --reporter json` output with `string(JSON)` (jsoncpp), whose UTF-8 byte handling depends on `char` signedness, so a non-ASCII byte in a test name breaks discovery on AArch64 (the arm64 CI Docker container) while parsing fine on x86_64. Use `-` instead. This applies **only** to test names and tags; comments, docs, and the physics write-up use Unicode freely.
- **`TEST_CASE` names and tags must not contain a semicolon (`;`)**: `CatchAddTests.cmake` expands the cut-down test listing unquoted (`string(JSON single_test GET ${test_listing} ${idx})`, Catch2 v3.9.1), so a `;` anywhere in the listing splits that argument into two and the JSON parse fails. Because Catch2 shuffles `--list-tests` output, it can fail on some builds and pass on others. Use `-` or `,`.
- **Never `SUCCEED("not supported here")`**: a test that cannot run somewhere must say so. `SUCCEED` reports a pass and is indistinguishable from a check that ran; a configure-time scan in `tests/CMakeLists.txt` rejects `SUCCEED` outright. Use Catch2's `SKIP()`, or better, remove the host dependency (a synthetic `std::numpunct` facet rather than a named system locale; a `std::streambuf` that fails rather than `/dev/full`). Platform guards in CMake follow the same rule: gate on capability (`if(EXISTS "/dev/full")`), never on an OS proxy (`if(UNIX)`). Suite sizes are asserted at the foot of `tests/CMakeLists.txt` (process-case floor and inventory case) and in `tools/data_pipeline/tests/conftest.py`, so a case silently dropping out is an error.
- **CI is one definition in two places, and they move together.** `.github/workflows/ci.yml` and the local runners (`scripts/ci-linux.sh`, `ci-linux-docker.sh`, `ci-linux-docker.bat`, `ci-mac.sh`, `ci-windows.bat`) describe the same jobs: `build-test`, `engine-headless`, `debug-build` and `pipeline` everywhere, plus `app-smoke` on the Linux and macOS runners (which have a window server), plus `lint` on the Linux ones only (`ci-mac.sh` therefore has five jobs and `ci-windows.bat` four).
  - `lint` reads committed source and returns the same verdict on every OS (`clang-format`, `ruff` over `tools/data_pipeline`, `scripts/lint` and `scripts/fetch_data.py`, and the thread-safety check via `scripts/lint/check_thread_safety_all.py`). Every preprocessor-skipped region in the engine must be declared in `scripts/lint/thread_safety_rules.txt` with its reason, and `docs/edge_cases.md` documents the accepted limits. All callers of the three thread-safety drivers go through `check_thread_safety_all.py` rather than naming drivers individually; `ci.yml` keeps one step per driver so hosted failures identify which driver failed.
  - `pipeline` (the offline data pipeline's pytest suite) runs on every OS and architecture because it tests host libm, numpy SIMD kernels, `canonical.py` binary64 assumptions, the host C runtime's `strtod`, and OS text encodings.
  - The two `ci-linux-docker` runners share one job body inside `.sh`, with `.bat` porting only the Windows host half; both carry a default job list checked by parity.
  - Changing a job means changing it in both `.github/workflows/ci.yml` and the corresponding local runners. Deliberate gaps are declared directly at the job in `ci.yml` (`# ci-parity: local-only macos` or `# ci-parity: ci-only windows`) and enforced by the `ci parity` ctest case (`tests/process/check_ci_parity.cmake`), which refuses rather than guesses on unknown runners, labels or empty job lists.
- **A hosted run can be narrowed; a local one already is.** `ci.yml`'s `workflow_dispatch` provides `jobs` and `platforms` dropdowns that only ever subtract via matrix `exclude:`, while keeping literal platform lists per job for `check_ci_parity.cmake`. Helper jobs `plan` and `verdict` are declared `ci-only linux`. Tag pushes fall back to `all`.
- **Both architectures where the platform is under test.** `build-test`, `engine-headless`, `debug-build` and `pipeline` run on `ubuntu-latest` + `ubuntu-24.04-arm` and `windows-latest` + `windows-11-arm`; `app-smoke` runs on both Linux runners; macOS is arm64 alone; `lint` is one Linux platform. Cache keys include `runner.arch` alongside `runner.os`.
- **Two CI legs (`main` and `sanitiser`)**: `check_ci_parity.cmake` checks both `.github/workflows/ci.yml` (`scripts/ci-*.{sh,bat}`) and `.github/workflows/sanitisers.yml` (`scripts/sanitiser/*.{sh,bat}`). Adding a new workflow under `.github/workflows/` without registering its leg in `check_ci_parity.cmake` is an error.
  - Sanitiser flags live in one place (`CMakeLists.txt`) via `-DNSE_SANITIZE=ON` (`asan-ubsan`) and `-DNSE_SANITIZE_THREAD=ON` (`tsan`); combining them is a configure error.
  - The sanitiser leg builds with **clang** on every host (enforced per configure call by `leg_compiler_sanitiser` in `check_ci_parity.cmake`), because gcc's ASan runtime on AArch64 costs ~189x vs clang's ~3x (`docs/edge_cases.md`).
  - `tsan` has its own build directory and cache key and runs threaded cases (`ctest -L threads --no-tests=error`) plus a short threaded `nse_cli run`.

## 4. The implement/review loop

For every part in `docs/plan.md`:

0. **Check the baseline.** Before starting, run the test suite on the current branch. If anything already fails, record it in `docs/bugs.md` and tell the user, so pre-existing failures are not blamed on the new part, and the implementer is not tempted to "fix" tests to get a green run.
1. **Brief the implementer.** Give it: the part's section of `docs/plan.md`, the relevant excerpt of `ARCHITECTURE.md`, the files it is expected to touch, the relevant entries from `docs/decisions.md`, `docs/bugs.md` and `docs/edge_cases.md`, and the rules in sections 2 and 3 of this file.
2. **Implementer** builds the part and its tests, runs the full test suite, and reports:
   - What it changed.
   - Any decisions it had to make that the plan did not cover. It makes only obvious ones; a non-obvious decision means it stops and reports instead of guessing.
   - Any bugs or edge cases it discovered, whether or not it handled them.
3. **Brief a fresh reviewer.** Give it: the same part of `docs/plan.md`, the diff, the implementer's report, and this file. The reviewer checks:
   - The part's acceptance criteria are met.
   - Tests exist for the new behaviour, are meaningful, and pass, along with linting, formatting and type checks.
   - No existing test was modified unless `docs/plan.md` explicitly sanctions it.
   - Platform- or hardware-specific code and tests follow the rules in section 3.
   - No secrets, credentials or local config files are in the diff.
   - Any new dependency has a closed entry in `docs/decisions.md`.
   - The code follows the design philosophy (deep modules, modified SOLID, hot-path exemption, clean interfaces, room for expansion).
   - Nothing outside the part's scope was changed.
   - Edge cases listed in `docs/edge_cases.md` for this area are handled and tested.
   - Any significant choice in the code is either in `docs/decisions.md` or listed in the implementer's report.
   The reviewer returns either **APPROVED** or **CHANGES REQUIRED** with a concrete list of issues, plus any bugs or edge cases it spotted.
4. **If changes are required**, send the reviewer's findings back to an implementer and repeat steps 2 to 3.
5. **Maximum three implementation attempts in total** (the first attempt plus two retries). If the third attempt is still rejected, stop, do not merge, and report to the user with: what was attempted, the reviewer's outstanding findings, and a suggested way forward. Then wait.
6. **On approval**, the overseer updates `ARCHITECTURE.md`, `docs/decisions.md`, `docs/bugs.md` and `docs/edge_cases.md` from the implementer's and reviewer's reports, ticks the part off in `docs/plan.md`, commits, pushes, and moves to the next part.

Retries on the same part should go to a fresh implementer, briefed with the reviewer's findings and the current diff, rather than relying on the previous one's context.

## 5. Project and planning files

Of the files this document describes, only four live in the repository root: `README.md`, `AGENTS.md`, `CLAUDE.md` and `ARCHITECTURE.md`. The rest go in `docs/`. This is about documentation only; source code, config and build files go wherever the project's tooling expects. Use exactly these names and locations, and never create these files anywhere else. (Existing subsystem documentation files such as `scripts/README.md` and `tools/data_pipeline/README.md` stay in their directories; root `README.md` is the single project README.)

| File | Purpose | Who edits it |
|---|---|---|
| `README.md` | What the project is, as it stands now | Overseer, when the project's purpose or user-facing behaviour changes |
| `docs/rough_plan.md` | The grand plan: the end goal and the phases to get there | Overseer, with user agreement on direction changes |
| `docs/plan.md` | Detailed plan for the **current phase only** | Overseer |
| `docs/completed_plan.md` | Condensed record of every finished phase | Overseer (append only) |
| `ARCHITECTURE.md` | Map of the codebase as it is now | Overseer, after each approved part |
| `docs/decisions.md` | Open and closed design and code decisions | Overseer; non-obvious decisions are closed by the user |
| `docs/bugs.md` | Known bugs, open and fixed | Overseer, whenever a bug is found or fixed |
| `docs/edge_cases.md` | Known edge cases and how they are handled | Overseer, whenever one is found or handled |

Additional durable project documentation in `docs/`:

- `docs/physics_and_simulation.typ` / `.pdf`: full physics and algorithms write-up (section 7.7 defines staged electron transport E1 to E5, chapter 12 variance reduction, chapter 13 the validation ladder). Rebuild with `typst compile docs/physics_and_simulation.typ`.
- `docs/data_format.md` and `docs/scenario_format.md`: binary data and `.nse` scenario format contracts.
- `docs/future_work.md`: pre-existing deferred work register (new bugs go in `docs/bugs.md`; new decisions go in `docs/decisions.md`).

These files are only useful if they are current. Updating them is part of finishing a part, not an optional extra. If code and these files disagree, the code is the truth: fix the file, and tell the user if the disagreement reveals a bug.

### `README.md`

- Describes what the project **is**, not where it is going: what it does, who it is for, and the problem it solves, in a few short paragraphs.
- Covers the current state: the main features that work today, how to install and use it, and any important limitations.
- Written for a human or agent arriving with no context. Stays short and links to `ARCHITECTURE.md` and the other files for detail.
- There is exactly one project README, in the root, for humans and agents alike. Do not create a second project README in `docs/` or elsewhere; agent-specific information belongs in `AGENTS.md` and `ARCHITECTURE.md`.
- The difference from `docs/rough_plan.md`: the README says what exists; the rough plan says what is planned and how to get there.

### `docs/rough_plan.md`

- States the desired end goal in a few sentences.
- Breaks the route to that goal into **phases**, each with a one-paragraph description and a rough definition of done.
- Stays high level. No implementation detail.

### `docs/plan.md`

- Covers one phase from `docs/rough_plan.md` at a time.
- Splits the phase into numbered **parts**. Each part should be small enough that a subagent can build it in one go without mistakes, but large enough that the phase is not drowned in tiny steps. A good rule of thumb: one coherent change, reviewable as a single diff.
- Each part must be detailed enough to implement from directly, and includes:
  - **Goal**: what this part achieves.
  - **Changes**: files and modules to create or modify, and the interfaces (function signatures, types) to add or change.
  - **Tests**: what must be tested, including edge cases.
  - **Acceptance criteria**: how the reviewer decides it is done.
  - **Existing tests affected**: normally "none". Anything else needs user approval (section 3).
  - **Status**: `todo`, `in progress`, `done`.

### `docs/completed_plan.md`

- When every part of the phase in `docs/plan.md` is done and merged, condense the phase into a short summary and append it here: what was built, key decisions and why, and anything deferred.
- Then clear `docs/plan.md` ready for the next phase.
- Never rewrite earlier entries.

### `ARCHITECTURE.md`

- A quick-orientation map for agents and humans: the main modules, what each is responsible for, its public interface, how modules depend on each other, and where data flows.
- Describes the code **as it is**, not as it is planned to be.
- Kept short enough to read in a couple of minutes. Link to files rather than duplicating code.
- Updated as part of every approved part that changes a seam or interface (not per individual file).

### `docs/decisions.md`

- Two sections: **Open** (not yet decided) and **Closed** (decided).
- Each entry has: an ID (`D-001`), the question, the context, the options considered with their trade-offs, and, once closed, the choice, the reason, who decided and the date.
- **If the best option is not obvious, ask the user.** Record it as open, set out the options and a recommendation, and do not build anything that depends on it until the user has decided.
- Obvious decisions may be made by the overseer, but still record any that shape the design (interfaces, data formats, dependencies, structure) so the reasoning is not lost.
- A closed decision is only reopened deliberately: add a new entry that supersedes the old one and links to it, rather than rewriting history.

### `docs/bugs.md`

- Two sections: **Open** and **Fixed**.
- Each entry has: an ID (`B-001`), a description, steps to reproduce, severity (`low`, `medium`, `high`, `critical`), where it lives in the code, and its status.
- When a bug is fixed, move it to **Fixed** with the name of the regression test that covers it (section 3).
- Bugs found outside the current part's scope are recorded here, not fixed on the spot. The overseer decides whether to schedule them into `docs/plan.md`; `high` or `critical` bugs are raised with the user straight away.

### `docs/edge_cases.md`

- Grouped by module or feature.
- When you discover or deliberately introduce an edge-case behaviour, append an entry here in the same change: what happens, why it is acceptable, and where it is pinned in code/tests. Bugs get fixed and tracked in `docs/bugs.md`, not listed here.
- New entries use an ID (`E-001` onwards), the situation, the expected behaviour, and status: `handled` (with the test that covers it), `not handled`, or `needs decision` (with a link to the open entry in `docs/decisions.md`). Existing historical entries remain valid.
- Planning a part in `docs/plan.md` should start by checking this file for the area being changed, and the part's tests should cover the relevant entries.

## 6. Phase lifecycle

1. **Plan the phase**: break the next phase of `docs/rough_plan.md` into parts in `docs/plan.md`.
2. **Build it**: run the implement/review loop (section 4) for each part, in order.
3. **Retire it**: condense the phase into `docs/completed_plan.md`, clear `docs/plan.md`, and update `README.md` if what the project does has changed.
4. **Re-check the grand plan**: before planning the next phase, compare `docs/rough_plan.md` against the actual codebase and `ARCHITECTURE.md`. Update it where it has drifted (completed phases, changed assumptions, new knowledge). Tell the user about any change to direction or scope; minor wording or status updates need no approval. At the same time, review `docs/decisions.md`, `docs/bugs.md` and `docs/edge_cases.md`: close out anything resolved, and decide with the user whether open bugs or decisions belong in the next phase.
5. Go back to step 1.

If any of these files do not exist yet, create them. In a new repository, ask the user for the end goal before writing `docs/rough_plan.md`.

## 7. Git workflow

- Never commit directly to the default branch. Work on a branch per phase (or per part, for larger parts).
- Commit after each approved part, with a message that names the phase and part, e.g. `Phase 2, part 3: add retry logic to fetch client`. Add `[skip ci]` where section 3 says to.
- Open a PR when a phase (or a self-contained group of parts) is complete. The PR description summarises the parts, links to the plan, and says where the tests were run.
- Do **not** merge PRs unless the user explicitly asks; the user handles merging after review. Before opening a PR, ensure the full test suite, linting and checks pass locally and every part has been approved by a reviewer. Do not wait for, or trigger, CI unless the user has asked for it.
- Never force-push to the default branch or rewrite shared history.

### Secrets

- Never commit API keys, tokens, passwords, `.env` files, private keys or other credentials, even temporarily or in tests.
- Use environment variables or the project's config mechanism for secrets, with a committed example file (such as `.env.example`) containing placeholder values only.
- Make sure `.gitignore` covers local secret and config files.
- If a secret is ever committed, stop and tell the user straight away. Removing it in a later commit is not enough, because it stays in the history and must be revoked.

## 8. When to stop and ask the user

- The implement/review loop has failed three times on a part.
- The best option for a decision is not obvious (record it as open in `docs/decisions.md` first).
- A `high` or `critical` bug has been found.
- An existing test would need to change.
- The work would change the direction or scope of `docs/rough_plan.md`.
- A decision involves a new external dependency, a breaking interface change, data loss, or anything hard to reverse.
- Requirements are ambiguous in a way that the plan files and codebase cannot resolve.

## 9. Communication

- Use British English in all code comments, documentation and messages. Do not use em dashes.
- Report outcomes honestly: if tests fail or a step was skipped, say so.
- Numbers, when quoted, must be ones that were actually run in that session. Say "not verified here" rather than rounding a claim up.

### Reporting back to the user

Every report to the user, at the end of a part, a phase or a session, uses this shape:

- **Done**: what was completed, briefly, with links to PRs or commits.
- **Not done, and why**: anything planned that was not finished, skipped or only partly done, with the reason (blocked, failed review three times, waiting on a decision, out of scope, and so on).
- **Needs your input**: open decisions, behaviour changes needing approval, and new `high` or `critical` bugs. Leave this out if there is nothing.

Keep it short. The detail lives in the planning files; the report should point to them rather than repeat them.

## 10. Project specifics

- **What it is**: Cross-platform Monte Carlo nuclear shielding simulator (photons, electrons/positrons and neutrons) with CSG geometry, tallies with statistical uncertainties, variance reduction, a headless CLI and an interactive OpenGL/ImGui GUI.
- **Language and framework**: C++20 with CMake (>= 3.24), Catch2, GLFW, OpenGL 3.3, Dear ImGui and ImPlot (pinned via FetchContent); offline Python 3.12 data pipeline (`tools/data_pipeline/`) using `openmc.data`, `endf`, `numpy`, `pandas`, `pytest` and `ruff`.
- **Target platforms**: macOS (Apple Silicon), Windows (x64 and ARM64) and Linux (x64 and ARM64); see `D-001` in `docs/decisions.md`.
- **Install dependencies**: `python3 scripts/fetch_data.py` (`python scripts\fetch_data.py` on Windows; Python >= 3.9 stdlib only) to fetch and verify `data/processed/*.bin` from GitHub Releases. C++ third-party deps are fetched by CMake FetchContent (on Linux, also install `xorg-dev libwayland-dev libxkbcommon-dev wayland-protocols`). Python pipeline (Python 3.12): `pip install -e "tools/data_pipeline[test]"` (add `[dev]` for pinned `ruff`). Cloud containers: run `scripts/agents/setup-cloud-env.sh` (or `--force` outside Claude Code web sessions) once per container.
- **Run tests**: `./scripts/build_and_test.sh` (macOS/Linux) or `scripts\build_and_test.bat` (Windows) for configure + build + `ctest`; local CI runners: `bash scripts/ci-mac.sh`, `bash scripts/ci-linux.sh`, `bash scripts/ci-linux-docker.sh`, `scripts\ci-windows.bat`; Python data pipeline suite: `python tools/data_pipeline/tests/run_suite.py` (or `pytest` in `tools/data_pipeline/`).
- **Run slow or hardware-specific tests**: Sanitisers (ASan+UBSan and TSan, Linux with clang): `scripts/sanitiser/sanitise-linux.sh` (`--docker` on macOS, `scripts\sanitiser\sanitise-linux-docker.bat` on Windows). GUI smoke (requires window server and OpenGL 3.3): `./build/app/nse_app --frames 200 --camera-smoke` and `scripts/check_app_draws_result.cmake`. Standalone neutron acceptance drivers (not registered in `ctest`): `./build/tests/nse_cask_convergence` and `./build/tests/nse_slab_benchmark`.
- **Lint and format**: `scripts/format.sh --check` (pinned `clang-format` 22 and `ruff` 0.16), `ruff check` over `tools/data_pipeline`, `scripts/lint` and `scripts/fetch_data.py`, and `python3 scripts/lint/check_thread_safety_all.py` (Linux + libclang); run all together via `bash scripts/ci-linux-docker.sh lint`.
- **Type check**: C++ compilation with `-DNSE_WERROR=ON` (enabled in CI jobs); no separate Python static type checker is configured.
- **Build or run**: `./scripts/build.sh --run` (or `scripts\build.bat --run`), `./build/app/nse_app`, `./build/cli/nse_cli run examples/cask.nse`. Headless engine-only: `cmake -B build -DNSE_BUILD_APP=OFF`. Rebuild physics write-up: `typst compile docs/physics_and_simulation.typ` (Typst >= 0.14; use Python `typst` package in cloud sessions).
- **Anything unusual**: Internal units are MeV (energy) and cm (length); every tally carries first and second moments; particle statistical `weight` is first-class; counter-based per-history deterministic RNG yields thread-count-independent results; Debug builds enforce per-history energy conservation; `data/processed/*.bin` (~171 MB) are distributed as a GitHub Release asset (fetched by `scripts/fetch_data.py`) as a regenerable cache generated exclusively by `tools/data_pipeline/` using `openmc.data` (never hand-write ENDF parsing and never run resonance reconstruction/Doppler broadening ourselves; `data/photon/` and `data/electron/` are validation references only); `nse_app` requires an OpenGL 3.3 core driver.
