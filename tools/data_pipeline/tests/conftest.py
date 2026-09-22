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
SKIP_NO_OPENMC = (
    "openmc is not installed; this test rebuilds from the evaluated library "
    "(see future_work.txt FW-1 Part A)"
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
# whole-suite run on Linux/x86-64 with the committed binaries fetched, no raw
# data and no openmc - which is what the `pipeline` job is - and it moves with
# what a later change adds, exactly as the C++ floors at the foot of
# tests/CMakeLists.txt do.
#
# It is a FLOOR and not an equality, deliberately: adding a case must not
# require editing this number in the same commit for the suite to stay green.
# Raise it when the honest count has moved up.
#
# 2026-09-22, Linux/x86-64, numpy 1.26.4 + pytest, LFS objects fetched: 193
# passed, 8 skipped (1 for missing raw EPICS2017 data, 7 for the missing
# ENDF/B-VIII.0 subset).
#
# It moved once already, and the history is the point rather than clutter: P2
# landed it at 166 - P1's 137, plus the nine cases of
# test_committed_neutron.py, which had never run before P2 made the file
# collectable, plus P2's own twenty. The review of P2's follow-up then asked
# for the `pipeline` job's environment checker to be driven by the suite
# rather than by hand, and test_check_env.py's 27 cases are the difference.
# Raising this number is part of adding cases, not a separate chore.
PASSED_FLOOR = 193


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
    if not (RAW_DIR / "EPDL2017.ALL").exists():
        pytest.skip(SKIP_NO_RAW)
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
    # Not pytest.importorskip: its reason text is pytest's own phrasing and
    # changes between releases, and the floor below compares skip reasons
    # against the strings THIS file raises. A declared reason has to be one we
    # spell ourselves.
    try:
        import openmc.data  # noqa: F401
    except ImportError:
        pytest.skip(SKIP_NO_OPENMC)
    return lib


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
        "Nuclear data missing. These are Git LFS POINTER files rather than "
        f"the data itself: {', '.join(pointers)}\n"
        "This checkout fetched the pointers but not the objects, which means "
        "git-lfs was not installed when it was made.\n"
        "  Fix it in place:  git lfs install && git lfs pull\n"
        "  (Debian/Ubuntu: apt-get install git-lfs; macOS: brew install "
        "git-lfs; Windows: included with Git for Windows.)\n"
        "In GitHub Actions this instead means the job's actions/checkout is "
        "missing `with: lfs: true` - see .github/workflows/ci.yml.",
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


def stood_down_reason(collected_files, deselected: int) -> str | None:
    """Why the floor does not apply to this run, or None if it does.

    THE FLOOR ONLY APPLIES TO A WHOLE-SUITE RUN: `pytest tests/test_binfmt.py`
    must not fail for being short of a suite-wide count. Asked in terms of what
    was COLLECTED rather than of which options were typed, because the option
    spellings that narrow a run (node ids, `-k`, `-m`, `--deselect`, `--lf`)
    are a list that grows with pytest and the collected set is not.
    """
    expected = {p.name for p in TESTS_DIR.glob("test_*.py")}
    missing = sorted(expected - set(collected_files))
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

    stood_down = stood_down_reason(collected_files, deselected)
    if stood_down is not None:
        # SAID OUT LOUD, so a run that did not check is distinguishable from
        # one that did. A silent stand-down is the same shape as the pass that
        # never ran.
        reporter.write_line(f"suite floor: NOT CHECKED - {stood_down}", yellow=True)
        return

    # A run that is already red says what is wrong; a floor complaint on top of
    # it would be arithmetic about the failures rather than a finding.
    if stats.get("failed") or stats.get("error"):
        reporter.write_line(
            "suite floor: NOT CHECKED - the run is already red", yellow=True
        )
        return

    # `longrepr` on a skip report is (path, lineno, "Skipped: <reason>").
    reasons = [
        str(r.longrepr[2]).removeprefix("Skipped: ")
        for r in stats.get("skipped", [])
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
