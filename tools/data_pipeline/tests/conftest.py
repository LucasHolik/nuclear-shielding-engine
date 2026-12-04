"""Fixtures for the pipeline suite, plus the suite's assertions about ITSELF.

The fixtures are the ordinary half: they hand a test the committed binaries,
the XCOM reference tree or the raw evaluated files, and SKIP WITH THE REASON
when one of those is not on this machine.

The other half is the floor at the foot of this file, and it exists because a
suite that quietly collapses to "everything skipped" reports green having
tested nothing - the Python spelling of `SUCCEED("not supported here")`, which
`tests/CMakeLists.txt` rejects outright on the C++ side. Since Phase 10 P2 this
suite is a CI job (`pipeline`), so that failure mode is now reachable by a
wheel that did not install or a data directory that did not arrive, and the
answer is the one the C++ suite already uses: assert the size of the run.

It lives HERE rather than in the job, for the reason CLAUDE.md gives for the
`[threads]` count being asserted by the suite: it fires on every ordinary
`pytest` run, a developer's included, and it keeps the job body to a single
command - so the three copies of that command (ci.yml and the two Linux
runners) have no rule in them to drift apart.
"""

from pathlib import Path

import pytest

REPO_ROOT = Path(__file__).resolve().parents[3]
TESTS_DIR = Path(__file__).resolve().parent
PROCESSED = REPO_ROOT / "data" / "processed"
XCOM_DIR = REPO_ROOT / "data" / "photon"
RAW_DIR = REPO_ROOT / "data" / "raw"
_EPICS2017_FILES = ("EPDL2017.ALL", "EEDL2017.ALL", "EADL2017.ALL")

# THE DECLARED SKIP REASONS, named once and raised from the fixtures below, so
# the floor's check compares against the strings this file actually uses rather
# than against a second copy of them. A skip whose reason is not one of these
# is a failure (see `suite_floor_complaints`): that is what stops a platform
# guard being added later without anybody noticing, which is the phase-level
# rule (plan.txt D2) this suite is held to.
SKIP_NO_PROCESSED = (
    "committed binaries not present (run `python -m data_pipeline build`)"
)
SKIP_NO_RAW = (
    "raw EPICS2017 files not fetched (run "
    "`python -m data_pipeline fetch`); this test needs them"
)
SKIP_NO_NEUTRON_PROCESSED = (
    "committed neutron binaries not present "
    "(run `python -m data_pipeline build-neutron`)"
)
SKIP_NO_NEUTRON_LIB = (
    "ENDF/B-VIII.0 HDF5 subset not extracted (run "
    "`python -m data_pipeline fetch` then `build-neutron`)"
)
# Since Phase 10 P4a the package's whole dependency set installs with no
# compiler, so the reason names the remedy rather than FW-1 Part A. The
# `pipeline` job installs it, so there this skip does not fire at all.
SKIP_NO_OPENMC = (
    "openmc is not installed; this test needs the package's full dependency "
    'set (run `pip install -e "tools/data_pipeline[test]"`)'
)

DECLARED_SKIP_REASONS = (
    SKIP_NO_PROCESSED,
    SKIP_NO_RAW,
    SKIP_NO_NEUTRON_PROCESSED,
    SKIP_NO_NEUTRON_LIB,
    SKIP_NO_OPENMC,
)

# THE FLOOR: the number of cases that must PASS in a whole-suite run.
#
# Passed, not collected: a run in which every case collected and then skipped
# is exactly the outcome this is here to refuse. Measured from the first green
# whole-suite run on Linux/x86-64 with the committed binaries fetched and no
# raw data - which is what the `pipeline` job is (with no openmc until P4a,
# with the package's whole dependency set since) - and it moves with
# what a later change adds, exactly as the C++ floors at the foot of
# tests/CMakeLists.txt do.
#
# It is a FLOOR and not an equality, deliberately: adding a case must not
# require editing this number in the same commit for the suite to stay green.
# Raise it when the honest count has moved up.
#
# 2026-09-22, Linux/x86-64, numpy 1.26.4 + pytest 9.1.1, LFS objects fetched:
# 170 passed, 8 skipped (1 for missing raw EPICS2017 data, 7 for the missing
# ENDF/B-VIII.0 subset). That 170 is P1's 137 plus the nine cases of
# test_committed_neutron.py, which had never run before P2 made the file
# collectable, plus test_suite_floor.py's twenty-four.
#
# 2026-09-23, Phase 10 P5, same configuration (numpy 1.26.4 + pytest 9.1.1,
# Python 3.12, no raw data, no openmc): 257 passed, 10 skipped (3 for missing
# raw EPICS2017 data - the photon, electron and relaxation rebuild cases - and
# the same 7 for the ENDF/B-VIII.0 subset). The 87 new passes are
# test_canonical.py's 54, test_canonical_arithmetic.py's 31 and the two exact
# checks of the stored logs in test_committed_binaries.py.
#
# 2026-09-23, P5 review (PR #206), same configuration: 262 passed, 10 skipped.
# The five new passes are test_canonical.py's exact_sum cases, added when
# math.fsum was replaced (see canonical.exact_sum).
# 2026-09-23, P5 follow-up review, macOS arm64, Python 3.12.13 + numpy 1.26.4:
# 284 passed, 10 skipped with raw-data fixtures pointed at an absent directory.
# The 22 additions cover singleton/node interpolation, a threshold channel,
# qualified numerical imports, forbidden callable references and safe aliases.
# The rebuilt Linux arm64 CI image then measured 290 passed, 10 skipped after
# six fixture cases pinned the raw-files-present / openmc-absent combination.
# 2026-09-23, P5 second review, Linux x86-64 container, Python 3.12 + numpy
# 1.26.4 + pytest 9.1.1, no raw data, no openmc: 308 passed, 10 skipped. The
# 18 additions: 15 arithmetic-guard cases (scipy, statistics, cmath, operator,
# builtin sum as a value, and the numpy reductions/transcendentals the list
# missed) and 3 canonical cases (exp overflowing decimal's own range, and the
# rounding interval of the largest double, both signs).
# 2026-09-23, P5 third review, Linux x86-64 container, Python 3.11 + numpy
# 1.26.4, no raw data, no openmc: 322 passed, 10 skipped. The 14 additions are
# arithmetic-guard cases: 12 flagged (math.dist, np.roots/poly/polymul,
# numpy.polynomial, np.asmatrix, array-method references, np.log.__call__,
# the ** and @ dunder methods) and 2 clean.
# 2026-09-24, Phase 10 P3, Linux x86-64 container, Python 3.12.3 + numpy 1.26.4
# + pytest 9.1.1, no raw data, no openmc: 380 passed, 10 skipped - the same
# under a UTF-8 locale and under a glibc CP1252 one (Windows' code page,
# emulated). The 58 additions are test_text_encoding.py's 40 (the encoding scan
# over the tree, its coverage and exemption cases, and 36 both-ways cases) and
# test_run_suite.py's 18 (the wrapper's refusals, remedies and child env).
# 2026-09-24, P3 review, same configuration: 383 passed, 10 skipped. The 3
# additions are test_text_encoding.py's newline=None cases (a write with it
# flagged in both spellings, a read with it clean).
# 2026-09-24, Phase 10 P4a, Linux x86-64 container, Python 3.12.3 + the
# package's WHOLE declared environment (`pip install --only-binary=:all: -e
# ".[test]"`: numpy 1.26.4, pandas 2.2.3, openmc 0.15.3, endf 0.1.12) and no
# raw data - which is what the `pipeline` job is from P4a on: 421 passed, 10
# skipped (the same 3 + 7 raw-data skips; installing openmc un-skips none of
# the old cases, because each of them needs raw data first). The 38 additions:
# 34 that run with or without openmc - test_run_suite.py's 13 (the openmc and
# endf refusals, 3.11 out of range, the git note, the four-line reader),
# test_openmc_isolation.py's 11 (endf in the rule, both ways),
# test_openmc_install.py's 6 and test_endf_float_parse.py's 4 (their
# predicates, both ways) - and 4 that need the installed package, which is
# what installing it adds: the no-extension-module and pinned-version checks,
# and the corpus's two. Without openmc the same tree gives 417 passed, 14
# skipped.
# 2026-09-24, Phase 10 P4b-B1, same configuration and pins: 427 passed, 10
# skipped. The 6 additions are test_relaxation_reader.py's (a missing tertiary
# subshell is radiative under either pandas), which need the installed package.
# 2026-09-25, the remedies move to one conda recipe, same configuration: 429
# passed, 10 skipped. test_run_suite.py's two per-OS remedy cases became one
# case per OS (three) plus the Windows-only one - two more.
# 2026-09-25, test_canonical.py's np.interp comparison splits in two (it
# assumed an unfused np.interp and went red on macOS arm64 and Windows on ARM):
# 430 passed, 10 skipped.
# 2026-09-25, the ENDF subset leaves its tarball in one forward pass:
# test_neutron_extract.py's 9 cases (in-memory archives, no raw data): 439
# passed, 10 skipped.
# 2026-09-25, the extraction reports its progress: one case more, 440 passed,
# 10 skipped.
# 2026-09-25, every file the build writes is written whole (atomic.py):
# test_atomic.py's 5 cases, 445 passed, 10 skipped.
# 2026-09-25, P4 review: atomic.py syncs each file before any rename, and a
# case pins that order: 446 passed, 10 skipped.
# 2026-12-03, release-asset data fetcher: test_cli.py (+3 from earlier
# convention update) and test_fetch_data.py (+25 offline fetcher/verifier/
# packager cases): 474 passed, 10 skipped without raw data (484 passed when
# raw data is present).
PASSED_FLOOR = 474


@pytest.fixture(scope="session")
def repo_root() -> Path:
    return REPO_ROOT


@pytest.fixture(scope="session")
def processed_dir() -> Path:
    if not (PROCESSED / "photon.bin").exists():
        pytest.skip(SKIP_NO_PROCESSED)
    refuse_lfs_pointers(PROCESSED)
    return PROCESSED


@pytest.fixture(scope="session")
def xcom_dir() -> Path:
    return XCOM_DIR


@pytest.fixture(scope="session")
def raw_dir() -> Path:
    # All three EPICS2017 sublibraries, not only EPDL: since Phase 10 P5 the
    # determinism cases rebuild electron.bin (EEDL + EADL) and relaxation.bin
    # (EADL) too, and `fetch` brings the three together.
    if not all((RAW_DIR / name).exists() for name in _EPICS2017_FILES):
        pytest.skip(SKIP_NO_RAW)
    _require_openmc()
    return RAW_DIR


@pytest.fixture(scope="session")
def neutron_processed() -> Path:
    if not (PROCESSED / "neutron.bin").exists():
        pytest.skip(SKIP_NO_NEUTRON_PROCESSED)
    refuse_lfs_pointers(PROCESSED)
    return PROCESSED


@pytest.fixture(scope="session")
def neutron_lib_dir() -> Path:
    """The extracted ENDF/B-VIII.0 HDF5 subset + a working openmc."""
    lib = RAW_DIR / "endfb-viii.0-hdf5"
    if not (lib / "neutron" / "H1.h5").exists():
        pytest.skip(SKIP_NO_NEUTRON_LIB)
    _require_openmc()
    return lib


@pytest.fixture(scope="session")
def openmc_installed() -> None:
    """openmc and the package's other dependencies, with no raw data needed.

    For the cases about the INSTALL itself (test_openmc_install.py) and about
    the ENDF float parse openmc reads through (test_endf_float_parse.py): they
    run wherever the package's dependency set is installed - every run of the
    `pipeline` job since P4a - and skip with the declared reason elsewhere.
    """
    _require_openmc()


def _require_openmc() -> None:
    """Both raw-data families need the optional reader, even in a mounted cache."""
    # Not pytest.importorskip: its reason text is pytest's own phrasing and
    # changes between releases, and the floor below compares skip reasons
    # against the strings THIS file raises. A declared reason has to be one we
    # spell ourselves.
    try:
        import openmc.data  # noqa: F401
    except ImportError:
        pytest.skip(SKIP_NO_OPENMC)


# --- a Git LFS pointer is a broken checkout, not absent data -----------------
#
# `data/processed/*.bin` are LFS objects. A clone made without git-lfs - or an
# actions/checkout without `lfs: true` - writes the ~130-byte POINTER file in
# their place, and the fixtures above would sail straight past it: the file
# EXISTS, so nothing skips, and the first test to open it reports a corrupt
# container. That sends the reader hunting a data bug that does not exist.
#
# So: absent is a legitimate skip, a pointer is an ERROR with the remedy. This
# is the same rule the root CMakeLists.txt applies at configure time for the
# C++ half, down to the magic string - checked by the pointer's own first bytes
# rather than by size alone, so a genuinely truncated binary is not mistaken
# for it.

_LFS_MAGIC = b"version https://git-lfs"


def is_lfs_pointer(path: Path) -> bool:
    """True if `path` is a Git LFS pointer rather than the object it names."""
    try:
        if path.stat().st_size >= 4096:
            return False
        with path.open("rb") as f:
            return f.read(len(_LFS_MAGIC)) == _LFS_MAGIC
    except OSError:
        return False


def refuse_lfs_pointers(directory: Path) -> None:
    """Fail loudly, with the remedy, if any *.bin here is an LFS pointer."""
    pointers = sorted(p.name for p in directory.glob("*.bin") if is_lfs_pointer(p))
    if not pointers:
        return
    pytest.fail(
        "Nuclear data missing. These are leftover Git LFS pointer files rather "
        f"than the data itself: {', '.join(pointers)}\n"
        "  Fetch and verify:  python3 scripts/fetch_data.py --force\n"
        "  (Windows:          python scripts\\fetch_data.py --force)\n"
        "  Offline rebuild:   python -m data_pipeline all "
        "(see tools/data_pipeline/README.md)",
        pytrace=False,
    )


# --- the floor ---------------------------------------------------------------
#
# THE RULE IS A NAMED FUNCTION AND NOT A BLOCK INSIDE THE HOOK, for one
# specific reason: the obvious way to drive a floor from the failing side is to
# deselect a case, and the stand-down below makes that impossible by design. So
# the comparison takes counts and returns complaints, `tests/test_suite_floor.py`
# drives it both ways with synthetic ones, and the hook itself is three lines.


def suite_floor_complaints(
    passed: int,
    skip_reasons,
    floor: int = PASSED_FLOOR,
    declared=DECLARED_SKIP_REASONS,
) -> list[str]:
    """What is wrong with a whole-suite run, as a list of sentences.

    Empty means the run is acceptable. Two claims, and they are the two ways a
    green run can mean nothing: too few cases actually PASSED, or a case
    skipped for a reason this suite never declared.
    """
    complaints = []
    if passed < floor:
        complaints.append(
            f"only {passed} cases passed, and this suite's floor is {floor}. "
            "Either something stopped the suite short of what it should run "
            "(a missing wheel, an import error, a data directory that did not "
            "arrive), or cases were legitimately removed and the floor in "
            "tools/data_pipeline/tests/conftest.py should come down with them "
            "- deliberately, in a commit that says so."
        )
    undeclared = sorted({r for r in skip_reasons if r not in declared})
    for reason in undeclared:
        complaints.append(
            f"a case skipped for an undeclared reason: {reason!r}. The only "
            "legitimate skips here are the environment ones conftest.py "
            "raises (missing raw data, missing committed binaries, missing "
            "openmc). A skip is not a fix (plan.txt D2): if a case genuinely "
            "cannot run somewhere, declare the reason in conftest.py beside "
            "the others; a platform guard is not one of them."
        )
    return complaints


def stood_down_reason(
    collected_files,
    deselected: int,
    *,
    skipped_files=(),
    executed: int | None = None,
) -> str | None:
    """Why the floor does not apply to this run, or None if it does.

    THE FLOOR ONLY APPLIES TO A WHOLE-SUITE RUN: `pytest tests/test_binfmt.py`
    must not fail for being short of a suite-wide count. Asked in terms of what
    was COLLECTED rather than of which options were typed, because the option
    spellings that narrow a run (node ids, `-k`, `-m`, `--deselect`, `--lf`)
    are a list that grows with pytest and the collected set is not.

    `executed` IS THE COUNT OF CASES THAT PRODUCED AN OUTCOME, and a run with
    none is one that never ran anything - `pytest --collect-only` collects the
    whole directory and then reports nothing, which the floor would otherwise
    read as "0 passed" and fail. Asked as an outcome count rather than by
    reading `--collect-only` off the command line, for the reason above.

    `skipped_files` IS WHAT STOPS THE GUARD DISABLING ITSELF. A file that skips
    at MODULE level (`pytest.skip(..., allow_module_level=True)`, a module-scope
    `importorskip`) contributes no items, so it looks exactly like a file the
    user did not ask for - and standing down for it would mean a platform guard
    written that way turned the whole check off, silently, in the green
    direction. That is the one shape plan.txt D2 exists to refuse, so a file
    that skipped counts as present and its reason goes through the declared
    list like any other.
    """
    if executed == 0:
        return "nothing was executed (a collect-only run reports no outcomes)"
    expected = {p.name for p in TESTS_DIR.glob("test_*.py")}
    missing = sorted(expected - set(collected_files) - set(skipped_files))
    if missing:
        shown = ", ".join(missing[:3])
        if len(missing) > 3:
            shown += f" and {len(missing) - 3} more"
        return f"only part of the suite was collected (missing: {shown})"
    if deselected:
        return f"{deselected} case(s) were deselected"
    return None


def pytest_sessionfinish(session, exitstatus):
    reporter = session.config.pluginmanager.get_plugin("terminalreporter")
    if reporter is None:  # -p no:terminal
        return
    stats = reporter.stats
    passed = len(stats.get("passed", []))
    collected_files = {Path(str(item.path)).name for item in session.items}
    deselected = len(stats.get("deselected", []))
    skipped = stats.get("skipped", [])
    failed = stats.get("failed", [])
    errored = stats.get("error", [])
    # A module-level skip reports against the FILE (`<path>` with no `::`),
    # which is how a file that contributed no items is told apart from one the
    # user never asked for. A file with items is already in `collected_files`,
    # so adding its name again is harmless.
    skipped_files = {Path(r.nodeid.split("::")[0]).name for r in skipped}
    # Every outcome category, so the "nothing ran" stand-down cannot be reached
    # by a run that DID run something - an xfail marker added later included.
    executed = sum(
        len(stats.get(k, []))
        for k in ("passed", "skipped", "failed", "error", "xfailed", "xpassed")
    )

    stood_down = stood_down_reason(
        collected_files, deselected, skipped_files=skipped_files, executed=executed
    )
    if stood_down is not None:
        # SAID OUT LOUD, so a run that did not check is distinguishable from
        # one that did. A silent stand-down is the same shape as the pass that
        # never ran.
        reporter.write_line(f"suite floor: NOT CHECKED - {stood_down}", yellow=True)
        return

    # A run that is already red says what is wrong; a floor complaint on top of
    # it would be arithmetic about the failures rather than a finding.
    if failed or errored:
        reporter.write_line(
            "suite floor: NOT CHECKED - the run is already red", yellow=True
        )
        return

    # `longrepr` on a skip report is (path, lineno, "Skipped: <reason>").
    reasons = [
        str(r.longrepr[2]).removeprefix("Skipped: ")
        for r in skipped
        if isinstance(r.longrepr, tuple) and len(r.longrepr) == 3
    ]
    complaints = suite_floor_complaints(passed, reasons)
    if complaints:
        for complaint in complaints:
            reporter.write_line(f"suite floor: {complaint}", red=True)
        session.exitstatus = 1
    else:
        reporter.write_line(
            f"suite floor: ok ({passed} passed, floor {PASSED_FLOOR})", green=True
        )
