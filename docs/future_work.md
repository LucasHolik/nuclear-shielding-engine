FUTURE WORK
===========

Known problems and deferred work that are NOT scheduled into a phase, recorded
so they are visible when the relevant phase is planned rather than rediscovered
under time pressure. This is the register for work we have decided to do LATER
and know we still owe.

Distinct from its neighbours, on purpose:
  * rough_plan.txt      - the plan: locked decisions and the milestone ladder.
  * plan.txt            - shared current-phase decisions, gates and active work.
  * plan_finished.txt   - completed current-phase work and its review record.
  * docs/edge_cases.txt - behaviours that ARE correct and are staying, with the
                          reason and where they are pinned. Bugs get fixed, not
                          listed there.
  * this file           - things that are genuinely not right yet, with what it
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
Status:   open ONLY for the openmc 0.16.0 reader move (below, "THE REMAINING
          UPSTREAM DISTANCE") - whether that residue keeps this entry open or
          moves to an FW entry of its own is Lucas's call. Part A CLOSED BY
          CHANGE 2026-09-24 by Phase 10 P4: stage P4a moved openmc to v0.15.3
          (pure Python - no compiler on Linux, macOS or Windows x86-64), stage
          P4b moved numpy to 2.5.3 and pandas to 3.0.6, which have win_arm64
          wheels. The first "done" clause is therefore met by construction on
          every named platform - but EVIDENCED so far only on Linux x86-64 (a
          session's install, suite and byte-for-byte rebuild) and by wheel
          availability measured for all five platforms; the real installs on
          Windows x86-64, macOS and Windows on ARM, and the hosted five-label
          dispatch, are Lucas's (plan.txt V-P10d(d)-(f), (h), (i)). Part B
          CLOSED 2026-09-24 - on Linux by Phase 10 P2 (2026-09-22), on macOS
          and Windows x86-64 by Phase 10 P3, whose first runs on those two
          OSes are Lucas's to record (plan.txt V-P10c(d), (e)); the hosted
          Windows-arm64 arm CLOSED BY CHANGE at P4b (`windows-11-arm` is in the
          job's matrix; its first run is V-P10d(i)). The third "done" clause (a rebuild anywhere
          reproduces the committed bytes) is met BY CONSTRUCTION for photon,
          electron and relaxation since 2026-09-23 (Phase 10 P5); reproduced on
          Linux x86-64 and macOS arm64 (P5 follow-up review, plan.txt).
Owner:    unassigned
Raised:   2026-07-26 (Phase 9 G1 review)
See also: tools/data_pipeline/README.md "Platform support", rough_plan.txt
          "PORTABILITY GOAL (backlog)"

THE GOAL
--------
The whole stack should build and run natively on every platform we care about -
Linux, macOS (incl. Apple Silicon), and Windows including ARM Windows - and that
means the data pipeline too, not just the C++.

The C++ half already clears this bar: engine, GUI, CLI and tests build and pass
on Linux, macOS and Windows, and CI covers all three. The gap is entirely in
tools/data_pipeline.


THE PROBLEM, IN TWO PARTS
-------------------------
Part A - IT DOES NOT INSTALL ON WINDOWS.

  tools/data_pipeline installs cleanly on Linux and macOS (including osx-arm64).
  It does NOT install on native Windows. ARM Windows is the worst case - e.g. a
  Windows VM on an Apple-Silicon Mac, which is a realistic developer setup for
  this project, not a hypothetical.

  [P4a, 2026-09-24: THE PARAGRAPHS BELOW ARE THE ENTRY AS RAISED, and two of
  them were wrong by the time anyone acted on them - corrected in "WHAT P4a
  CHANGED" at the end of this part. The pins listed are the pre-P4a ones.]

  Mechanism: the pinned scientific stack has few or no prebuilt win-arm64 wheels
  on PyPI, so pip falls back to building from source, which wants an MSVC
  toolchain and HDF5 development libraries, and generally fails. The pins
  (tools/data_pipeline/pyproject.toml) are:

      numpy==1.26.4      pinned: numpy >= 2 changed the ABI
      scipy==1.11.4      pinned: scipy >= 1.12 removed `simps`
      pandas==2.2.3
      openmc @ git+https://github.com/openmc-dev/openmc@v0.13.3
      (h5py and lxml arrive transitively via openmc)
      requires-python >= 3.10, < 3.13

  Note what those pin comments say: every pin exists to stay compatible with
  openmc 0.13.3. openmc is the root of the constraint, not numpy or scipy.

  x86-64 Windows is NO LONGER UNVERIFIED, as of 2026-08-05. It was tried, and
  it FAILS - so the "cheapest first step" this paragraph used to ask for has
  been taken, and the answer is no.

  The run: Windows x86-64, Python 3.12 in a conda env, MSVC 14.51 (Visual
  Studio 18). `pip install` gets as far as building openmc from source and dies
  compiling openmc/data/reconstruct.c - the Cython-generated resonance
  reconstruction module - with 12 instances of

      error C2440: cannot convert from '__pyx_t_double_complex' to '_Dcomplex'

  on calls to cexp/cabs/creal/cimag. That is the well-known Cython-plus-MSVC
  complex-number incompatibility: MSVC does not implement C99 `_Complex` and
  offers the opaque `_Dcomplex` struct instead, which Cython's generated
  complex arithmetic does not speak. The sibling extension openmc/data/_endf.c
  compiled fine (one benign C4244), so this is one module, not the whole
  package.

  TWO THINGS THIS CHANGES, both worth more than the bare fact:

  1. THE README'S GUESS WAS WRONG ABOUT WHICH DEPENDENCY HURTS. It says openmc
     + h5py are "fragile"; h5py never appears in this failure at all. The
     blocker is openmc's OWN Cython extension, and it is unconditional: the pin
     is a git tag, so pip has no wheel to fall back on and MUST compile it on
     every platform. Linux and macOS survive that because their compilers do
     C99 complex; MSVC is the odd one out, on x86-64 as much as on ARM. So this
     is not really an ARM-wheel problem after all - the win-arm64 wheel story
     is a SECOND problem stacked on top of a first one that hits plain x86-64.
  2. PATH (c) BELOW IS DEMOTED. Dropping h5py was listed as removing "most of
     the pain by itself". On this evidence it removes none of it on Windows -
     reconstruct.c would still fail. The paths that survive the finding are (b)
     move off the pinned openmc tag to a version that ships Windows wheels, and
     (d) containerise. (a) is unaffected and still first.

  Ironic detail worth keeping: resonance reconstruction is a thing CLAUDE.md
  forbids us from doing ourselves (we consume pre-processed libraries). We are
  blocked on compiling a module we have no intention of calling.

  WHAT P4a CHANGED (Phase 10, 2026-09-24; plan.txt P4 has the measurements):
    * CORRECTION C1 - "pip MUST compile it on every platform" STOPPED BEING
      TRUE UPSTREAM. openmc's Cython extensions (`_endf.pyx`, `reconstruct.pyx`)
      are absent from every tag from v0.15.1; openmc builds with plain
      setuptools as pure Python, and its ENDF float parse moved to the `endf`
      package, which ships wheels for every platform here (win_arm64
      included). reconstruct.c, the file the 2026-08-05 run failed on, does not
      exist at those tags. openmc is still not on PyPI, so pip still BUILDS it
      from the git tag - with git and no compiler.
    * CORRECTION C3 - h5py WAS NEVER THE PROBLEM ON ANY PLATFORM. h5py 3.16.0
      has cp312 wheels for win_amd64 AND win_arm64 (the first win_arm64 wheel
      was 3.15.0). Path (c) below is moot, not merely demoted.
    * THE PINS' REASONS EXPIRED WITH 0.13.3: numpy's "ABI" mattered only while
      openmc compiled against it, and openmc 0.15.3 falls back from `simps` to
      `simpson` itself, so scipy is no longer pinned at all. Every remaining pin
      now carries a reason that is still true, written at the pin
      (pyproject.toml; plan.txt P4-D2): openmc v0.15.3 and endf==0.1.12 (can
      change a stored number), numpy==1.26.4 and pandas==2.2.3 (what the
      suite's claims were measured under - P4b moves them), and one Python,
      3.12.
    * NO BYTE MOVED: a rebuild under the new stack reproduced all five payloads
      and every manifest key (the neutron manifests already recorded openmc
      0.15.3 - the committed neutron build came from it - so the old 0.13.3 pin
      could NOT reproduce them; the new one does).
    * "NO COMPILER" IS ASSERTED, not inferred: tests/test_openmc_install.py
      fails if the installed openmc contains an extension module (a hosted
      windows-latest runner has MSVC, so a green install alone would prove
      nothing), and the `pipeline` CI job now installs the whole package with
      `--only-binary=:all:` on every label.
    * A SECOND HOST ASSUMPTION WAS NAMED: the ENDF float parse is the host C
      runtime's strtod (it always was - 0.13.3's endf.c ended in atof too).
      tests/test_endf_float_parse.py checks it against Python's correctly
      rounded float() bit for bit, and a Windows rebuild is its real test
      (docs/edge_cases.txt).
    WHAT IS LEFT OF PART A: ARM Windows (numpy 1.26.4 and pandas 2.2.3 have no
    win_arm64 wheel), which is stage P4b - designed, with the measurements:
    one reader edit for pandas 3 and a rename of 11 `np.trapz` calls.
    [DONE, P4b, 2026-09-24: exactly those two edits; numpy 2.5.3 and pandas
    3.0.6 (re-measured that day as the newest with a cp312 wheel on all five
    platforms); a rebuild under them reproduced every byte and manifest key.]

Part B - CI NEVER RUNS THE PIPELINE, ON ANY PLATFORM.
         [CLOSED ON LINUX 2026-09-22 by Phase 10 P2, which added the `pipeline`
         job to .github/workflows/ci.yml and to both Linux runners. CLOSED ON
         macOS AND WINDOWS x86-64 2026-09-24 by Phase 10 P3, which added it to
         ci.yml's macos-latest and windows-latest and to scripts/ci-mac.sh and
         scripts\ci-windows.bat - the job DEFINITION is closed; its first runs
         on real Mac and Windows hardware are Lucas's (plan.txt V-P10c). Part A
         stays unscheduled. It was carried as U4 in the retired up_next.txt
         queue.]

  Found during the G1 review and worth as much attention as Part A.
  tools/data_pipeline/tests/ holds 19 test files (18 before P2) - the
  binary-format round trips, the committed-binary checks, the XCOM/ESTAR
  validation gates, the openmc-isolation test, determinism. As raised, NOTHING
  ran them:

    * .github/workflows/ci.yml had no Python step at all (four jobs, all C++);
    * none of scripts/ci-linux.sh, ci-linux-docker.sh, ci-mac.sh, ci-windows.bat
      invoked pytest or python.

  So the portability gap was not "the pipeline runs on 2 of 3 platforms" - it
  was "the pipeline runs on 2 of 3 platforms and is verified on 0 of 3". A
  change to the pipeline was checked by whoever remembered to run pytest by
  hand.

  WHAT CLOSED THE LINUX HALF (Phase 10 P2, 2026-09-22):
    * a `pipeline` job in ci.yml on `ubuntu-latest` AND `ubuntu-24.04-arm`, and
      in scripts/ci-linux.sh and scripts/ci-linux-docker.sh (with the .bat front
      end and the image carrying numpy + pytest), held to the parity rule by the
      `ci parity` ctest case like every other job;
    * WHEELS ONLY AND NO openmc, which is what keeps Part A out of Part B's way:
      the job installs numpy==1.26.4 and pytest, nothing else. scipy and pandas
      are imported nowhere in the package (measured at P2); both pins exist for
      openmc's sake;
    * the blocker P1 found and left here: readers.py imported openmc at module
      scope, so three test files failed at COLLECTION without it and a
      collection error aborted the whole run. The imports are function-local now
      and all nineteen files collect;
    * the suite asserts its own size (tools/data_pipeline/tests/conftest.py): a
      floor on PASSED cases and a whitelist of skip reasons, so a job that
      collapsed to "everything skipped" fails rather than reporting green.

  WHAT CLOSED THE macOS AND WINDOWS HALVES (Phase 10 P3, 2026-09-24):
    * a CORRECTION first. This entry used to say "Windows (P3, and only if Part
      A ever allows a native install)". That was wrong: Part A is about `pip
      install`, and neither the runners (PYTHONPATH) nor the hosted job
      (`--no-deps`) installs openmc. Windows x86-64 was always in reach;
    * the `pipeline` job on macos-latest and windows-latest, and in ci-mac.sh
      and ci-windows.bat, through ONE wrapper every caller shares
      (tools/data_pipeline/tests/run_suite.py: interpreter range and numpy pin
      read from pyproject.toml, refused with a remedy per OS);
    * the one Windows defect found before any Windows run: text I/O that named
      no encoding, which under cp1252 made the suite call the committed header
      STALE. Fixed at both ends of the data-format contract and guarded by a
      static scan (docs/edge_cases.txt, Phase 10 P3).

  WHAT IS STILL OPEN IN PART B:
    * [CLOSED BY CHANGE at P4b, 2026-09-24: numpy 2.5.3 and pandas 3.0.6 have
      win_arm64 wheels, `windows-11-arm` is in the job's matrix and the
      declaration at the job is deleted, as this item asked. Its first hosted
      run is Lucas's. The item as it stood:]
      THE HOSTED WINDOWS-ON-ARM ARM. numpy==1.26.4 has no win_arm64 wheel - the
      first numpy with one is 2.3.0, measured 2026-09-22 and 2026-09-24, past
      the numpy-2 ABI boundary the pin exists for. An emulated x64 Python, a
      from-source numpy and a relaxed pin were each ruled out (at the job in
      ci.yml), so this arm arrives with path (b) below and not before: whoever
      takes (b) adds `windows-11-arm` to the job's matrix and deletes that
      declaration in the same change. Locally, a Windows-on-ARM box runs the
      job under an emulated x64 Python, which tests the x64 C runtime;
    * the TWO rebuild files - test_determinism.py and test_neutron_roundtrip.py
      - which skip in CI on every platform. Since P4a the job has openmc, so
      the reason is now only the raw evaluated data, which CI never fetches
      (plan.txt D3); they run on a machine that has it.
  FW-1's second "done" clause - the suite runs in CI on at least Linux and
  macOS, ideally all three - is CLOSED apart from that one hosted arm.


WHY IT BLOCKS NOTHING TODAY
---------------------------
The pipeline is offline, regeneration-only tooling. The engine, the CLI, the
GUI and the C++ tests read only the committed data/processed/*.bin files, which
are validated by SHA-256 on open. No Python is needed to build, test, run or
ship the project, on any platform. A contributor who never touches nuclear data
will never notice this.

That is exactly why it has survived nine phases, and exactly why it should be
written down rather than left as folklore.


WHY IT WILL EVENTUALLY BITE
---------------------------
1. "Regenerable cache" is only true for someone with a Linux or macOS box. The
   moment the data must actually be regenerated - a new evaluated library, a
   data_format.md version bump, a bug found in the preprocessor - a Windows-only
   contributor is blocked completely, not merely inconvenienced.

2. Phase 0 is a PROJECT GATE (CLAUDE.md): the pipeline is the only place raw
   ENDF-6/ACE/HDF5 is ever read. An unrunnable, untested gate is a gate in name
   only. Someone editing the preprocessor on Windows cannot run its tests to
   find out whether they broke the format contract.

3. It quietly forces the ~170 MB of committed binaries (neutron 70 MB, photon
   50 MB, neutron_thermal 40 MB, electron 15 MB, relaxation 3 MB) to stay
   committed, because for some developers that is the ONLY way to get them.
   Coupled concern, not a separate one: fixing the pipeline is what would make
   "regenerate instead of commit" a real option.

4. It is the kind of debt that is cheap now and expensive later. The whole
   dependency set is anchored to one pinned openmc tag, and the distance
   between that tag and upstream only grows - so the cost of moving off it
   rises with every month we do not.


LIKELY PATHS (not yet chosen - deliberately)
--------------------------------------------
In rough order of increasing effort and increasing payoff:

  (a) TEST WHAT WE HAVE. Add a CI leg that runs the pipeline's pytest suite on
      Linux, then extend to macOS, then attempt Windows. This is Part B, it is
      independent of Part A, and it is worth doing FIRST whatever we choose for
      the rest: it turns "we think it works on macOS" into a fact and gives any
      later port a regression net to land against. Cheapest item in this entry.

  (b) RELAX THE PINS to whatever ships win-arm64 wheels. Bounded but not free:
      the pins exist for openmc 0.13.3, so this means moving openmc first and
      re-checking `simps` and the numpy 2 ABI. Would need the committed binaries
      regenerated and byte-compared, which (a) makes safe to attempt.
      [TAKEN, 2026-09-24, Phase 10 P4. Stage P4a moved openmc (to v0.15.3) and
      closed Windows x86-64; stage P4b moved numpy (2.5.3) and pandas (3.0.6)
      and closed ARM Windows.
      No regeneration was needed: a rebuild under the new stack reproduced
      every byte, which is what (b) was to be judged by.]

  (c) DROP THE h5py / HDF5 DEPENDENCY, reading the OpenMC HDF5 through a
      pure-Python or wheel-only reader. h5py is the single worst offender for
      source builds on Windows, so this removes most of the pain by itself.
      [MOOT, P4a correction C3: h5py has wheels for every platform here,
      win_arm64 included.]

  (d) SHIP THE PIPELINE AS A CONTAINER OR SELF-CONTAINED CLI so no host Python
      environment is needed anywhere. Sidesteps the wheel problem entirely
      rather than solving it, and is the most honest fit for "offline tooling
      you run twice a year" - but it makes the pipeline harder to hack on, which
      is a real cost for the one component whose correctness gates all the data.

Current mitigation, and it is a workaround rather than a fix: run the pipeline
under WSL2, in a Linux container, or on the macOS side. [Not needed on any
named platform since P4b.]

THE REMAINING UPSTREAM DISTANCE (recorded at P4a, not scheduled). openmc 0.16.0
(2026-08-05) is the next tag, and it is NOT a drop-in: its
`openmc.data.endf.get_evaluations` is an alias of the `endf` package's
`get_materials` and returns `endf.material.Material`, which has no `.target` and
no `.section` - both of which readers.py uses (`_evaluations_by_z`,
`read_electroatomic`); measured, a build under 0.16.0 fails in
`_evaluations_by_z`. Every other reader import still resolves, and 0.16.0 needs
Python >= 3.12. Moving to it is its own change - readers.py's two ENDF readers
rewritten onto the `Material` API, gated by the same byte-for-byte rebuild -
and it is kept out of P4 so a red rebuild could never be ambiguous between a
dependency move and a reader rewrite (plan.txt P4-D1). This is "why it will
eventually bite" item 4, one tag later.


WHAT WOULD "DONE" LOOK LIKE
---------------------------
  * `pip install -e tools/data_pipeline` succeeds on Linux, macOS and Windows,
    including ARM Windows, with no compiler and no HDF5 dev libraries; AND
  * the pipeline's pytest suite runs in CI on at least Linux and macOS, ideally
    all three; AND
  * regenerating data/processed/*.bin on any platform reproduces the committed
    binaries, verified by their SHA-256 sidecars - because a pipeline that runs
    everywhere but produces different bytes per platform is a worse problem than
    the one we started with.

That last clause is the one to design for from the start, not to discover at the
end. It is the same class of problem as the pow() portability bug fixed in the
G1 review (docs/edge_cases.txt): the moment a committed artefact is compared
against a freshly computed one, "which platform computed it" becomes a question
the design has to have an answer to.

  THE THIRD CLAUSE, ANSWERED FOR THE EPICS LIBRARIES (Phase 10 P5,
  2026-09-23). The answer is "no platform": every number the writers store is
  defined by a standard - correctly rounded logs and exps, separate IEEE
  operations, a correctly rounded sum - through
  tools/data_pipeline/data_pipeline/canonical.py, and photon.bin and
  electron.bin were regenerated that way (relaxation.bin stores no computed
  value and came out byte-identical). REPRODUCED ON TWO PLATFORMS: the
  original Linux x86-64 session and the macOS arm64 follow-up review on
  2026-09-23. On the Mac, all three EPICS rebuild hashes match after the R1-R3
  repairs, in a 300-pass full pipeline run in conda nse (plan.txt, P5 FOLLOW-UP REVIEW). This
  supplies plan.txt V-P10e(d)'s second-platform check. Windows could not
  rebuild until Part A moved, so there the claim
  rests on construction plus the exact offline check of the stored logs, which
  needs no openmc and runs wherever the suite does. [Since P4a a Windows
  x86-64 rebuild is possible; the first one is Lucas's, plan.txt V-P10d(d),
  and it is also the real test of the strtod assumption above.] The neutron libraries were
  already reproducible - no neutron array is computed from a transcendental
  (Phase 10 P1's sweep) - and P5 did not rebuild them. A full
  `python -m data_pipeline all` on Lucas's macOS arm64 machine on 2026-09-24
  then reproduced all five binaries, neutron.bin and neutron_thermal.bin
  included - the first neutron rebuild on a second platform (plan.txt, P5
  MACOS FULL REBUILD).


-------------------------------------------------------------------------------
FW-4  THREE TESTS IN THE THREAD-SAFETY CHECKER PROVE LESS THAN THEIR NEIGHBOURS
-------------------------------------------------------------------------------
Status:   open, not blocking - none is a wrong answer
Owner:    unassigned
Raised:   2026-08-19 (Phase 9 G2b-C0e review)
See also: plan_finished.txt "G2b-C0e", scripts/lint/thread_safety/report.py,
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
    reader vs by validate(). docs/edge_cases.txt is a long list of behaviours we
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
turned into a test or an edge_cases.txt entry. If it ever becomes a CI job it
belongs on the sanitiser leg's cadence, not the fast gate: an instrumented build
plus a full run is minutes, and the fast gate stays fast by not acquiring jobs
like this one.


-------------------------------------------------------------------------------
FW-9  THE GUI'S MEMORY CEILING IS A FIXED FIGURE WITH NO WAY TO SET IT FROM
      THE APP
-------------------------------------------------------------------------------
Status:   closed 2026-12-07 by GUI Overhaul Parts 3 & 5 (app/core/settings.{hpp,cpp}
          and app/src/ui/settings_modal.{hpp,cpp}). Kept below as historical record.
Owner:    unassigned
Raised:   2026-09-08 (Phase 9 G5d readiness pass; Lucas answered G5-Q2 with
          this as the intended next step)
See also: plan_finished.txt G5-Q2 and G5d-D6,
          app/core/budget.{hpp,cpp} (from G5d A10)

G5d's A10 refuses to START a run whose whole-run memory footprint exceeds a
ceiling, because nothing else in the project bounds the pool multiplication (a
default-capped 2M-accumulator mesh is 313 MiB across 4 copies at one thread and
10 GiB across 131 at a hundred and twenty-eight, and every one of those passes
validate()) or the track caps (which R31's own comment declines to bound on
purpose, on the grounds that the CLI reports the failure - an answer a GUI does
not have, because in a GUI the box IS the machine).

The ceiling ships as a FIXED 4 GiB, overridable by an environment variable on
the data directory's idiom. That figure is defensible - above a legitimate
default-capped mesh on an ordinary desktop, below what would swap a 16 GiB
laptop - and it is still a number chosen for somebody else's machine. A user on
a 128 GiB workstation has to set an environment variable before starting the
app to run something their machine would take comfortably, and a user on an
8 GiB laptop is allowed to ask for something it will not.

WHAT IT WOULD TAKE: a settings surface in the app with a box that sets the
ceiling, persisted the way G5e's recent-file list is persisted. G5-Q3 settled
where that lives and G5e LANDED it, so this entry now inherits a fact rather
than an answer: `$XDG_CONFIG_HOME/nse/recent` (falling back to `$HOME/.config`),
`%APPDATA%\nse\recent`, `~/Library/Application Support/nse/recent`, resolved in
`main()` and handed to the model as a VALUE - which is the shape a ceiling would
take too. What a settings file needs that the recent list does not is a
key/value grammar; one path per line will not carry a second setting.
The ceiling is a VALUE on the budget policy object precisely so that this is
additive: no other file changes, and the refusal, its message and its cases are
untouched.

AND IT WOULD CARRY A SECOND CONTROL WHEN IT ARRIVES: the recent-file path
itself, which G5e deliberately left as an environment variable
(`NSE_RECENT_FILE`) on this entry's own precedent - the path is a value on the
file model, so anything that sets it reaches no other file. One surface, two
boxes; neither is worth a settings file on its own. FW-10 asks the same surface
for two more, on the same grounds and for the same reason.

AND THE SECOND STEP, IF IT IS EVER WANTED: default the ceiling to a fraction of
physical memory rather than to a figure. That was G5-Q2's second candidate and
it was rejected for the right reasons at the time - three platform paths plus a
fallback, in a library (`nse_app_core`) that depends on the engine and the
standard library and nothing else, and a query that has to become a fakeable
seam before a case can reach the refusal through it. It gets cheaper once there
is a settings surface to override it from, because the query stops being the
only thing standing between a user and a wrong answer. Do the box first.


-------------------------------------------------------------------------------
FW-10 THE APP SYNCS TO THE DISPLAY WITH NO WAY TO TURN THAT OFF, AND ON macOS
      IT COSTS THE INTERACTION ITS SMOOTHNESS
-------------------------------------------------------------------------------
Status:   closed 2026-12-07 by GUI Overhaul Parts 3 & 5 (app/core/settings.{hpp,cpp},
          app/src/platform/window.{hpp,cpp}, app/src/main.cpp, and
          app/src/ui/settings_modal.{hpp,cpp}). Kept below as historical record.
Owner:    unassigned
Raised:   2026-09-17 (Lucas, panning the viewport on an M5 MacBook Pro;
          investigated in the same session)
See also: FW-9 (the settings surface these boxes live on),
          app/src/platform/window.cpp (the swap-interval call and its reason),
          app/core/frame_stats.{hpp,cpp} and G5f-D2 (the frame-time report),
          docs/edge_cases.txt at the G5f-D2 entry (what a native mean means
          now that nothing asks the swap to wait)

WHAT HAPPENED. The window asked for vsync when the context was created and
nothing could change it afterwards - one line, no flag, no setting. On an M5
MacBook Pro, panning the viewport hitched badly enough to be the first thing a
user notices; the same build on Windows with an RTX 4080 did not. A build with
the swap interval set to 0 fixed it outright (Lucas, 2026-09-17), and that is
what now ships: the default is the one this entry argues for, arriving before
the box that would make it settable, because a default nobody can change is
still better when it is the right one.

WHAT THAT LEAVES, AND IT IS A REAL COST, NOT A ROUNDING ONE: the loop is
UNCAPPED. An idle window redraws a wireframe that did not move as fast as the
machine allows, which on a laptop is battery and fans, and during a run it is
GUI frames competing with the transport workers for the same cores. Accepted
deliberately for now - the hitching was the defect a user met, an uncapped
redraw is one they have to look for - and it is the first thing the cap below
answers. Anyone reading a power figure off this app before the cap lands is
measuring that decision.

IT IS NOT THE APP'S WORK, AND THAT WAS MEASURED RATHER THAN ASSUMED. A temporary
per-stage instrument over the frame loop (Linux, llvmpipe, 400-frame passes, not
committed): the whole CPU side of a frame - eleven panels, the per-frame
scenario re-validation, the controller poll - cost 0.60 ms idle and 0.75 ms with
the camera DRIVEN EVERY FRAME by `--camera-smoke`, which also reads the entire
framebuffer back each frame; the scene draw went 0.09 ms to 0.15 ms. The
geometry and track upload keys are keyed to the scene and to a mapping that
depends only on the model bounds (G6d-D4), so a camera gesture uploads nothing
and re-draws the same two GL_LINES calls it drew while the picture was still. A
pan cannot be adding work; the frame is spent in presentation.

WHY macOS AND NOT WINDOWS IS NOT DIAGNOSED, and is named rather than guessed at.
What is known: Apple deprecated OpenGL, and on Apple Silicon a 3.3 core context
runs on a compatibility layer over Metal. With vsync on, a frame that misses the
display's deadline waits a whole interval, so the rate falls in steps rather
than degrading - 120 to 60 to 40 on a ProMotion panel - and a dropped frame is
only VISIBLE while the picture is moving, which is why panning is where it shows
up. Lucas's own macOS app-smoke logs sit right at that boundary: last-100 means
of 12.00, 8.75 and 9.17 ms against a 120 Hz interval of 8.3 ms. Consistent with
the explanation; not a demonstration of it.

WHAT IT WOULD TAKE (the first three bullets are Lucas's, decided 2026-09-17):
  * TWO BOXES on FW-9's surface: vsync on/off, and a maximum frame rate.
  * VSYNC DEFAULTS TO OFF - LANDED 2026-09-17, ahead of the box, as the whole
    of what this entry has shipped. What the box still owes is the OTHER
    direction: a user who wants the sync back (a tearing-sensitive display, a
    machine where it costs nothing) cannot ask for it today, and the reason
    for the default needs writing where they will read it rather than only in
    a comment in the platform layer.
  * THE CAP DEFAULTS TO THE DISPLAY'S REFRESH RATE where the platform reports
    one (`glfwGetVideoMode(glfwGetPrimaryMonitor())->refreshRate`), and to a
    fixed figure where it does not. Uncapped is a laptop running its fans to
    redraw a wireframe that did not move.
  * THE POLICY IS A VALUE ON THE PLATFORM SEAM, the shape FW-9's ceiling already
    has: the window is TOLD what to do rather than deciding it, `main()`
    resolves it, and a headless case pins the resolution - the cap is the
    reported rate, the cap is the fallback when nothing is reported, vsync is
    off unless set - with no window anywhere. The swap-interval call and the
    wait stay on the far side of that seam, where the headless suite does not
    reach, exactly as they are now.

THREE THINGS TO GET RIGHT, named here so they are not met late:
  * A REFRESH RATE IS PER MONITOR AND A WINDOW MOVES BETWEEN THEM. A figure read
    once at startup is wrong the moment the window is dragged to the other
    screen, so the cap is a value the loop can re-read, not a constant.
  * A VARIABLE-REFRESH DISPLAY ANSWERS WITH ONE NUMBER THAT IS NOT THE WHOLE
    TRUTH: ProMotion is 48-120 Hz and the query returns the mode's rate.
  * A CAP MUST WAIT, NOT SPIN. A busy-wait that hits a frame rate exactly costs
    the battery what the vsync was costing the smoothness.

AND IT MOVES WHAT THE SMOKE'S FRAME-TIME LINE MEANS (G5f-D2). With vsync on,
`frame time: mean ...` is mostly the display's interval; with it off it is what
a frame actually costs. The measurement G5f-D2 defines - the DIFFERENCE between
two passes on one machine - survives that, but the figures themselves move, and
a reader comparing a new log with an old one should know why rather than read it
as a regression.


-------------------------------------------------------------------------------
FW-11 THE TWO STANDALONE BENCHMARK DRIVERS COULD BE nse_cli RUNS, AND ONE OF
      THEM STILL CANNOT BE
-------------------------------------------------------------------------------

Recorded here at the Phase 9 close-out (G6g, S17, under G-D9 - in
plan_finished.txt since the phase closed and plan.txt was retired) rather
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
recorded (rough_plan.txt's Phase 8 N5 row quotes cask_convergence figures), so
this entry is about tidiness and reachability rather than a defect.

-------------------------------------------------------------------------------
FW-12 NO NAVIGABLE MAP OF HOW THE CODEBASE FITS TOGETHER: ARCHITECTURE.md IS
      THE RIGHT CONTENT IN A SHAPE YOU CANNOT EXPLORE
-------------------------------------------------------------------------------
Status:   open, not blocking - nothing is wrong or missing, this is reach
Owner:    unassigned
Raised:   2026-09-21 (asked directly, after the Phase 9 close-out)
See also: ARCHITECTURE.md, cmake/no_gui_includes.cmake, CLAUDE.md "Repository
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
