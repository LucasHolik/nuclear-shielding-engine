FUTURE WORK
===========

Known problems and deferred work that are NOT scheduled into a phase, recorded
so they are visible when the relevant phase is planned rather than rediscovered
under time pressure. This is the register for work we have decided to do LATER
and know we still owe.

Distinct from its neighbours, on purpose:
  * docs/rough_plan.md     - the plan: locked decisions and the milestone ladder.
  * docs/plan.md           - shared current-phase decisions, gates and active work.
  * docs/completed_plan.md - completed phase records and review history.
  * docs/edge_cases.md     - behaviours that ARE correct and are staying, with the
                             reason and where they are pinned. Bugs get fixed, not
                             listed there.
  * this file              - things that are genuinely not right yet, with what it
                             would take to make them right.

There was a fourth, up_next.txt, holding the SCHEDULED between-stages queue;
entries moved from here to there when they got a slot. It was retired once its
queue emptied, so this file is now the register for scheduled and unscheduled
debt alike, and an entry says its own status rather than deferring to a
neighbour. Commits before 2026-08-07 refer to its entries by number (U1-U5);
the only one that had not landed is FW-1 Part B below, which was its U4.

Append entries; do not silently delete them, and do not reuse a number. An
entry leaves this file when the work lands (and the commit that lands it says
so), or when we decide not to do it (and the entry says THAT, with the reason).

WHAT HAS LEFT, so a reference to an old number still resolves:
  FW-2  no sanitiser leg in CI      -> DONE 2026-08-06:
                                       .github/workflows/sanitisers.yml plus
                                       scripts/sanitiser/, a SEPARATE leg from
                                       ci.yml on a nightly cadence, held to the
                                       parity rule by the same ctest case
  FW-3  clang-format not pinned     -> DONE, in the G1 final-sweep branch: the
                                       version is pinned in .clang-format,
                                       scripts/format.sh refuses another major,
                                       and the tree was reformatted once
  FW-9  GUI memory ceiling fixed    -> DONE 2026-12-07 (GUI Overhaul Parts 3 & 5):
                                       persisted AppSettings (settings.cfg) +
                                       Tools -> Settings... modal sets
                                       memory_budget_mib and recent_file_override
  FW-10 app syncs / spins uncapped  -> DONE 2026-12-07 (GUI Overhaul Parts 3 & 5):
                                       vsync toggle (default OFF), per-monitor
                                       refresh cap (resolve_frame_pacing), and
                                       non-spinning idle wait_events_timeout


-------------------------------------------------------------------------------
FW-1  THE OFFLINE DATA PIPELINE DOES NOT RUN EVERYWHERE, AND CI NEVER RUNS IT
-------------------------------------------------------------------------------
Status:   open ONLY for the `openmc 0.16.0` reader move (`P4-O7` in
          `docs/plan.md`: whether that residue keeps `FW-1` open or moves to
          an entry of its own is Lucas's call). Parts A and B were closed by
          Phase 10 `P1`-`P5` (2026-09-22 to 2026-09-26; see `docs/completed_plan.md`),
          with hosted CI dispatch and `P3-D8` tracked in `docs/plan.md`.
Owner:    unassigned
Raised:   2026-07-26 (Phase 9 G1 review)
See also: tools/data_pipeline/README.md "Platform support", docs/rough_plan.md

WHAT PHASE 10 CLOSED (summary; full record in `docs/completed_plan.md`):

  * Part A (cross-platform install): Originally blocked on `openmc 0.13.3`
    compiling Cython `reconstruct.c` under MSVC (C99 `_Complex` vs `_Dcomplex`)
    and missing `win_arm64` wheels for `numpy 1.26.4` / `pandas 2.2.3`.
    Phase 10 `P4a` moved `openmc` to `v0.15.3` (pure Python, no Cython
    extensions; `endf==0.1.12` handles ENDF parsing with wheels on all
    targets), and `P4b` moved `numpy` to `2.5.3` and `pandas` to `3.0.6`
    (`cp312` `win_arm64` wheels). Compiler-free installs are pinned by
    `tests/test_openmc_install.py` and `--only-binary=:all:` in CI.
  * Part B (CI verification): `P1` replaced host `np.log` bit-equality against
    stored binary logs with canonical IEEE-754 checks (`canonical.py`) /
    tolerance bounds (`docs/edge_cases.md`), `P2` added the `pipeline` CI job
    on Linux (`ubuntu-latest`, `ubuntu-24.04-arm`, and local/Docker runners),
    `P3` added macOS and Windows x86-64 via `tools/data_pipeline/tests/run_suite.py`
    (also fixing cp1252 text-encoding defects), and `P4b` added `windows-11-arm`.
  * Cross-platform byte reproducibility: `P5` (2026-09-23) regenerated
    `photon.bin` and `electron.bin` using standard IEEE-754 arithmetic
    (`canonical.py`). Full `python -m data_pipeline all` rebuilds subsequently
    reproduced all five binary payloads bit-for-bit across Linux x86-64,
    macOS arm64, Windows x86-64, and Windows ARM64 (also verifying host `strtod`
    via `tests/test_endf_float_parse.py`). Runtime binaries have since moved off
    Git LFS to GitHub Release `data-v1` fetched by `scripts/fetch_data.py` (`D-003`).

THE REMAINING UPSTREAM DISTANCE (recorded at P4a, unscheduled):
  `openmc 0.16.0` (2026-08-05) is the next tag, and it is NOT a drop-in: its
  `openmc.data.endf.get_evaluations` is an alias of `endf.get_materials` and
  returns `endf.material.Material`, which has no `.target` and no `.section` -
  both of which `readers.py` uses (`_evaluations_by_z`, `read_electroatomic`).
  Measured at `P4a`: a build under `0.16.0` fails in `_evaluations_by_z`. Every
  other reader import still resolves, and `0.16.0` requires Python >= 3.12.
  Moving to `0.16.0` requires rewriting those two ENDF readers onto the
  `Material` API as its own change, gated by the same byte-for-byte rebuild
  (`P4-D1` in `docs/completed_plan.md`).


-------------------------------------------------------------------------------
FW-4  THREE TESTS IN THE THREAD-SAFETY CHECKER PROVE LESS THAN THEIR NEIGHBOURS
-------------------------------------------------------------------------------
Status:   open, not blocking - none is a wrong answer
Owner:    unassigned
Raised:   2026-08-19 (Phase 9 G2b-C0e review)
See also: docs/completed_plan.md "G2b-C0e", scripts/lint/thread_safety/report.py,
          scripts/lint/check_thread_safety_selftest.py

C0e closed the gaps it went looking for and fixed the three defects behind
them. Its review found one more defect in the new mutation harness (fixed
there, and recorded in the C0e entry) and these three SOFT SPOTS, which are a
different kind of thing: each is a check that passes for a slightly weaker
reason than a reader would assume. None of them can report a clean tree that
is not clean, which is why none was fixed under a review that was meant to
close, not to widen.

  (a) A REFUSAL'S `message` IN JSON IS A PYTHON REPR. `render_entry` has a
      branch per scan-error and per declaration code, and NONE for the twenty
      REFUSAL_CODES - so every one of them (a missing rules file, a libclang
      too old, C0e's new `rules-unreadable`) falls to the trailing
      `f"{entry.code}: {entry}"` and renders the whole dataclass, with the
      sentence repeated inside it. Older than C0e; C0e's new code is simply
      the twentieth to land there. The CODE beside it is correct and the code
      is the interface, so nothing downstream is wrong - but the line carries
      `# pragma: no cover` while every `--format json` refusal reaches it,
      which is a comment asserting the opposite of what happens.
      WHAT IT WOULD TAKE: one branch rendering `entry.detail` when a code has
      no prose of its own (the refusals already carry their whole sentence
      there), the stale pragma deleted, and a self-test row asserting a
      refusal's message is not a repr.

  (b) `scenario_libclang_missing` PINS "SOME EXIT-2 REFUSAL", NOT THAT ONE.
      The scenario shadows clang.cindex on a subprocess's PYTHONPATH and
      asserts exit 2 with prose on stderr and nothing on stdout - which is
      also what a missing rules file or an unreadable libclang version
      produces. So the row would still pass if the shadowing quietly stopped
      working, and the roster would still count the code as driven (it is
      recorded by hand, for the reason the scenario gives: nothing emits the
      string).
      WHAT IT WOULD TAKE: assert the CONSTANT the message must name - the
      `pip install libclang==` line - on the precedent C0e's E3 already set
      for the failure report's trailer, where the standard and the scan roots
      are asserted as facts about the parse rather than as wording.

  (c) THE `--jobs` INVARIANCE ASSERTION CATCHES ITS OWN MUTATION ONLY WITH
      HIGH PROBABILITY. Removing `scan.errors.sort()` is caught because
      forty-five entries will not come back in the same order twice - but the
      property is statistical, and E6 says so in as many words. A smaller
      error tree would make it flaky rather than failing.
      WHAT IT WOULD TAKE: an in-process assertion that `scan_tree` returns
      `scan.errors` already sorted, BESIDE the six-run property rather than
      instead of it - the property is what proves the whole verdict is
      arrival-order independent, and the cheap assertion is what makes the
      one known regression exact.


-------------------------------------------------------------------------------
FW-5  THE LOCAL-CI IMAGE NAME IS WRITTEN OUT IN FIVE PLACES
-------------------------------------------------------------------------------
Status:   open, not blocking - a wrong copy fails loudly, by building a second
          image rather than by reporting anything false
Owner:    unassigned
Raised:   2026-08-19 (Phase 9 G2b-C0f follow-up)
See also: scripts/ci-linux-docker.sh, scripts/ci-linux-docker.bat,
          scripts/sanitiser/sanitise-linux.sh, scripts/thread-safety-docker.sh,
          scripts/thread-safety-docker.bat, docker/Dockerfile

`nse-ci-linux-docker` is a literal in five front ends, three of which say in a
comment that nothing enforces the agreement. That comment was honest when the
sanitiser front end was the second copy; with the fifth it is a pattern, and it
is the same SHAPE as the drift G2b-C0f closed - several files naming one thing,
with no check that they name the same one. It is a WEAKER version of it: the
three thread-safety commands could diverge silently and green, where a
mismatched image name simply builds a second image from the same Dockerfile, so
the failure is a slow rebuild and a wasted gigabyte rather than a wrong answer.
That is why it is debt and not this stage's work.

WHAT IT WOULD TAKE: one definition the five read - the simplest being a file
beside the Dockerfile (`docker/image-name.txt`) with a one-line read in each
front end, which costs a `cat`/`for /f` per script and nothing else. Worth
doing WITH the next front end rather than for its own sake; a sixth copy is the
point at which it stops being cheaper to leave alone. A parity-style check that
compared the five is the other option and is not recommended: it would be a
test written to guard a constant that a shared file removes outright.


-------------------------------------------------------------------------------
FW-6  THE THREAD-SAFETY WRAPPER IS PINNED BY NO TEST
-------------------------------------------------------------------------------
Status:   open, not blocking - every driver it runs is tested; what is untested
          is the ordering and the exit codes AROUND them
Owner:    unassigned
Raised:   2026-08-19 (Phase 9 G2b-C0f review)
See also: scripts/lint/check_thread_safety_all.py,
          scripts/lint/check_thread_safety_selftest.py,
          scripts/thread-safety-docker.sh / .bat

check_thread_safety_all.py is the definition of what the `lint` job's
thread-safety half runs, and it is in every CI route - yet nothing in the suite
runs it. Its three promises are exactly the kind this project pins elsewhere:
the exit code is the failing driver's UNFLATTENED (1 the tree has findings, 2
the checker could not run), the run STOPS at the first failure, and a selector
runs one driver. All three were driven by hand in the C0f review passes, against
stub drivers; a change that collapsed 2 into 1, or that let the run carry on
past a failure, would be caught by nobody. That is the same shape as the drift
the file was written to close - a claim with nothing comparing it against the
code.

WHAT IT WOULD TAKE: a small driver of its own (say
check_thread_safety_wrapper_selftest.py) running the wrapper against stub
drivers in a temporary directory - the wrapper resolves them relative to its own
__file__, so a copy of it beside three stubs is the whole fixture, and the
assertions are exit codes and which stubs ran. NOT the existing self-test: that
file is about the CHECKER's reach and exit codes, and orchestration is a
different reason to change. The cost is that a fourth driver is a fourth step in
ci.yml (the wrapper would run it as part of the trio, which is either right or
circular depending on taste) - so the alternative worth weighing first is a
ctest case that shells out to it, which keeps it out of the trio entirely at the
price of putting Python in the engine's build for one case.


-------------------------------------------------------------------------------
FW-7  NO STATIC ANALYSER: THE LINT JOB CHECKS STYLE, NOT SEMANTICS
-------------------------------------------------------------------------------
Status:   open, not blocking - no known defect is attributed to its absence
Owner:    unassigned
Raised:   2026-08-22 (project standards review)
See also: .clang-format, scripts/format.sh, .github/workflows/ci.yml (lint),
          scripts/lint/check_thread_safety.py

The `lint` job runs two formatters and one bespoke semantic check. clang-format
and ruff format decide how the source LOOKS; the thread-safety checker asks one
specific semantic question (does the engine declare shared mutable state) and
answers it well. Nothing asks the general one. ~20k lines of engine and ~22k of
tests are read by a compiler at -Wall -Wextra and by nothing else.

WHY IT IS WORTH HAVING HERE SPECIFICALLY, since the suite is thorough and the
honest expectation is that a first run finds no live bug. The value is the class
of defect tests are STRUCTURALLY unable to see, and this codebase has more of it
than most: it is numerical, so an implicit double->float narrowing in an
interpolation is wrong by an amount no assertion is looking for; it is
index-heavy, so a signed/unsigned comparison in a table walk is correct until a
grid grows; and it is a hot path deliberately written flat, which is exactly
where a silent conversion hides. Those are not test failures. They are the
things that pass every gate and are wrong anyway, and the ~1% XCOM comparison is
not tight enough to notice a last-ulp conversion defect.

It also has a second use this project would actually feel: clang-tidy enforces
NAMING and interface conventions mechanically, which is currently done by
reading. That is the same argument .clang-format already won.

WHAT IT WOULD TAKE: a `.clang-tidy` at the root and a step in the `lint` job.
Two design points, both worth settling before the first run rather than after:

  1. START WITH A NAMED RULE SET, NOT THE DEFAULTS. This is the argument
     pyproject.toml already makes for ruff at more length, and it applies with
     more force here: clang-tidy's check list is enormous, several families
     (fuchsia-*, altera-*) are for other people's house styles, and
     `modernize-*` will rewrite the hot path in ways this project has explicit
     opinions about. Name the families: bugprone-*, performance-*, portability-*
     and a chosen slice of readability-* is a defensible start; cert-* and
     cppcoreguidelines-* are the argument to have second.
  2. IT NEEDS A COMPILATION DATABASE, which means -DCMAKE_EXPORT_COMPILE_COMMANDS
     and a configure before the lint. That is a real change to what `lint`
     costs: it is currently the one job that compiles nothing, runs on one
     platform for that reason, and finishes in seconds. A clang-tidy step makes
     it a job that must configure the tree - and then the SECOND question is
     whether it stays one platform, since a compilation database is per-toolchain
     and MSVC's would not be Linux's. Recommend it stay Linux-only and be
     described as such in ci.yml, on the same footing as the thread-safety
     check: it reads OUR source, and our source is the same bytes everywhere.

EXPECT THE FIRST RUN TO BE LARGE. A codebase this size meeting a static analyser
for the first time produces hundreds of findings, most of them taste. The
failure mode is adopting everything at once, drowning, and turning the job off;
the fix is the one FW-3 used for clang-format - land the config with a narrow
set, fix the tree in a commit that does NOTHING else, then widen a family at a
time.


-------------------------------------------------------------------------------
FW-8  NOTHING MEASURES WHICH CODE THE 508 TESTS ACTUALLY RUN
-------------------------------------------------------------------------------
Status:   open, not blocking - this is an unknown, not a known gap
Owner:    unassigned
Raised:   2026-08-22 (project standards review)
See also: tests/CMakeLists.txt (the process-case floor and the inventory case),
          .github/workflows/ci.yml (build-test, debug-build)

The suite asserts its own SIZE - the process-case floor and the inventory case
exist so a case that stops registering is an error rather than a smaller green
run. Nothing asserts its REACH. 508 tests pass; which lines and which branches
they execute is not measured anywhere, so "well covered" is a belief this
project holds without evidence, which is the one kind of claim its own standards
reject everywhere else.

The expectation is that the main paths are covered thoroughly and that this
would tell us little about them. That is not where the value is. Coverage is
specifically good at the branch nobody exercises, and the ones to look at first
are named because they are the ones that fail in the field:

  * the throw paths - a cross-section table queried outside its coverage window,
    a threshold below the evaluation's edge, a malformed .nse rejected by the
    reader vs by validate(). docs/edge_cases.md is a long list of behaviours we
    believe are pinned; coverage is how you find the ones that are only
    DESCRIBED.
  * the geometry edge cases - a ray exactly on a surface, a degenerate CSG node,
    a void run. These have tests; whether the tests reach the branch they are
    named for is the question.
  * the platform-conditional code, where an #if branch can be dead on the host
    that measures it. Note the same caveat the thread-safety check carries and
    scripts/lint/thread_safety_rules.txt already declares: a coverage report
    describes the build it ran, so a Linux-only figure says nothing about the
    MSVC branches.

WHAT IT WOULD TAKE: gcov/llvm-cov are already present with the compilers we use,
so the mechanism is a build flag (--coverage, or -fprofile-instr-generate
-fcoverage-mapping under clang), a ctest run, and a report. As a LOCAL tool that
is nearly free - a scripts/coverage.sh beside the CI runners, run when someone
wants the answer.

DO NOT MAKE IT A GATE, at least not first. A coverage PERCENTAGE as a required
threshold is a metric that gets gamed the moment it is enforced, and this
project's tests are written to pin behaviour rather than to touch lines - a
number that pushed them the other way would make the suite worse. The useful
artefact is the REPORT, read once per phase, with anything surprising in it
turned into a test or a docs/edge_cases.md entry. If it ever becomes a CI job it
belongs on the sanitiser leg's cadence, not the fast gate: an instrumented build
plus a full run is minutes, and the fast gate stays fast by not acquiring jobs
like this one.


-------------------------------------------------------------------------------
FW-11 THE TWO STANDALONE BENCHMARK DRIVERS COULD BE nse_cli RUNS, AND ONE OF
      THEM STILL CANNOT BE
-------------------------------------------------------------------------------

Recorded here at the Phase 9 close-out (G6g, S17, under G-D9 - in
docs/completed_plan.md since the phase closed and docs/plan.md moved to Phase
10) rather
than left as an open question inside a phase that is finishing - an open
question with no owner and no phase is the shape that rots. It was Phase 9's O5
and G2-O8, asked again at G6-R10, and the disposition each time was KEEP BOTH.
Nothing about that is wrong; what is missing is the work that would make the
question answerable differently.

WHAT THEY ARE. tests/standalone/cask_convergence.cpp and
tests/standalone/slab_benchmark.cpp are programs, not ctest cases: they run
long, they print acceptance verdicts, and they are built but not registered.
They existed before the scenario seam did, and the seam is what made "could
these just be `nse_cli run`?" a fair question.

WHY BOTH STAY, TODAY:
  * cask_convergence NOW RIDES THE SEAM - since G1 it builds its cask from
    examples/cask.nse through sim::compile, exactly as the unit suite does, so
    the duplicate-assembly argument for keeping it is gone. What is not gone is
    what it OWNS: acceptance semantics (an exit code that means "R is under the
    target"), and the with-map / without-map FOM comparison, which is two runs
    and a ratio. `nse_cli run` reports; it does not judge, and it does not
    compare two arms.
  * slab_benchmark CANNOT retire at all: it builds a SLAB, and the scenario
    grammar describes nested cylindrical shells. Until a geometry-kind enum
    lands (Phase 9's G1 deviation 2), there is no .nse file that says what this
    driver runs.

WHAT WOULD CLOSE IT:
  * The geometry-kind enum, which is a scenario-format change with its own
    versioning question (the format's additive policy, O8) and its own
    validation rules. That is the blocking half.
  * Then, for cask_convergence, a decision rather than code: either the CLI
    grows a way to express "run these two arms and compare", which is a second
    product surface on a tool whose whole virtue is that it does one thing, or
    the driver stays and the duplication is accepted as the price of an
    acceptance program. Keeping it is the current answer and a perfectly good
    one; it is written down here so the next reader knows it was chosen.

COST OF LEAVING IT: two programs that no CI job runs, whose numbers reach the
plan only when someone runs them by hand. That is already true and already
recorded (docs/rough_plan.md's Phase 8 N5 record in docs/completed_plan.md), so
this entry is about tidiness and reachability rather than a defect.

-------------------------------------------------------------------------------
FW-12 NO NAVIGABLE MAP OF HOW THE CODEBASE FITS TOGETHER: ARCHITECTURE.md IS
      THE RIGHT CONTENT IN A SHAPE YOU CANNOT EXPLORE
-------------------------------------------------------------------------------
Status:   open, not blocking - nothing is wrong or missing, this is reach
Owner:    unassigned
Raised:   2026-09-21 (asked directly, after the Phase 9 close-out)
See also: ARCHITECTURE.md, cmake/no_gui_includes.cmake, AGENTS.md "Repository
          layout" (the seam-level rule ARCHITECTURE.md is held to)

WHAT IS WANTED. An interactive document - HTML or otherwise - that shows how
the whole codebase talks together: simple when zoomed out, with every specific
available by clicking into it. Deferred deliberately until the project is
nearer finished, because a map of a moving target is a maintenance cost
without a reader.

WHY THIS IS NOT JUST "RUN A TOOL". The obvious answer is Doxygen with
graphviz, and it was looked at on 2026-09-21 against the tree as it then
stood. It is the wrong instrument here, for four reasons worth recording so
the question is not re-opened from scratch:

  1. NOTHING IS MARKED UP. Zero of the 305 source files (183 .cpp, 122 .hpp,
     82,535 lines) carry Doxygen markup - no ///, no @brief. Doxygen does not
     extract plain // comments, so every seam description this project
     actually wrote (Navigator's Interface-Segregation note, Process's Liskov
     contract, MeshTally's three-failure-modes rationale) would be invisible
     to it. The output would be a signature list with the reasoning stripped
     out: the least valuable half of what is already in the headers.

  2. ITS GRAPHS ANSWER A SYNTACTIC QUESTION. 372 internal include edges
     across 122 headers laid out faithfully is a hairball whose finding is
     "many things include material.hpp". That is not how the code talks
     together; it is which files parse which.

  3. OUR OWN DESIGN RULES MAKE IT BLIND TO THE IMPORTANT PART. Open/Closed
     means TransportLoop calls Process::sample() - one virtual dispatch - and
     processes register themselves. A static call graph stops dead there and
     cannot show that Compton, photoelectric and pair production are what
     runs. The single most important relationship in the engine is precisely
     the one the tool cannot draw, and the better we keep the seam rule the
     less it has to say. The same holds at the data-layer samplers and the
     engine/GUI boundary.

  4. IT WOULD COST TWICE. Generated output either gets committed (a large
     regenerable blob that goes stale silently) or built in CI - and under the
     parity rule that means a job in ci.yml AND in the runners, plus a
     doxygen/graphviz dependency, for output nobody reads.

  None of that rules Doxygen out for the job it IS good at: an API reference
  over engine/include/nse/, which is a genuine public surface. That is a
  lookup tool, not this entry, and it still wants item 1 solved first.

WHAT IS DELIBERATELY NOT CHOSEN YET: the method and the output format. Not an
oversight - picking either now would be picking before we know what the
finished seam set looks like.

THE REAL DESIGN PROBLEM, which is worth thinking about before any tool is:
ARCHITECTURE.md already holds the right content at the right altitude. A
second seam-level description is a second thing to keep true, and this project
has a written rule against exactly that shape of duplication. So the question
whoever picks this up has to answer first is whether the document is GENERATED
from ARCHITECTURE.md (which then has to become parseable, changing what it is)
or AUTHORED beside it (which needs a check to stop it drifting, in the spirit
of the no_gui_includes guard). Neither is obviously right.

WHAT "DONE" WOULD LOOK LIKE, without prescribing how:
  * Zoomed out: the module set - core, random, data, geometry, physics,
    transport, tally, sim, plus app and cli outside the engine boundary - and
    the CONTRACTS between them, not their includes. Few enough nodes to hold
    in your head.
  * Clickable into the specifics: a module's components, their
    responsibilities, and the real file:line behind each.
  * At least one traced path - source, flight, collision, score, escape -
    since that is what a newcomer needs most and no generated graph draws it.
  * Some defence against drifting from the code it describes.

WORTH HAVING ALONGSIDE, and cheap enough to do independently: a DIRECTORY-level
include graph, those 372 edges collapsed to the arcs between eight modules.
That one is mechanically true, needs no Doxygen, and would catch layering
violations - app/ currently reaches only public nse/ headers, which was checked
on 2026-09-21 and is correct. It is a natural guard test in the style of
cmake/no_gui_includes.cmake, and it does not need this entry's format question
settled first.

-------------------------------------------------------------------------------
FW-13 (next entry goes here)
-------------------------------------------------------------------------------
