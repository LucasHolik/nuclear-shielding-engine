"""The suite's assertions about itself, driven from both sides.

`conftest.py` asserts two things about a whole-suite run: that enough cases
actually PASSED, and that every skip carried a reason this suite declares. A
guard that has only ever been seen not firing is not evidence, so both are
driven here from the failing side as well as the passing one - on
`test_ulp.py`'s model, and on the LFS-guard precedent the C++ half set.

WHY SYNTHETIC COUNTS RATHER THAN A REAL SHORT RUN: the obvious way to drive a
floor from the failing side is to deselect a case, and the stand-down in
`conftest.py` makes that impossible by design - a narrowed run does not check
the floor at all. That is exactly why the rule is a function taking counts
rather than a block inside the hook.
"""

import pytest
from conftest import (
    DECLARED_SKIP_REASONS,
    PASSED_FLOOR,
    SKIP_NO_OPENMC,
    SKIP_NO_RAW,
    is_lfs_pointer,
    refuse_lfs_pointers,
    stood_down_reason,
    suite_floor_complaints,
)


def _suite_files():
    from conftest import TESTS_DIR

    return {p.name for p in TESTS_DIR.glob("test_*.py")}


# --- the floor, both ways ----------------------------------------------------


def test_the_exact_count_passes():
    assert suite_floor_complaints(PASSED_FLOOR, [], floor=PASSED_FLOOR) == []


def test_one_case_short_fails():
    complaints = suite_floor_complaints(PASSED_FLOOR - 1, [], floor=PASSED_FLOOR)
    assert len(complaints) == 1
    assert "floor" in complaints[0]


def test_above_the_floor_passes():
    # A FLOOR, not an equality: adding cases must not need this number edited
    # in the same commit for the suite to stay green.
    assert suite_floor_complaints(PASSED_FLOOR + 10, [], floor=PASSED_FLOOR) == []


def test_zero_passed_fails_hardest():
    # The failure this whole mechanism exists for: everything skipped, nothing
    # run, and a green tick on top of it.
    assert suite_floor_complaints(0, [], floor=PASSED_FLOOR) != []


# --- the skip reasons, both ways ---------------------------------------------


def test_every_declared_reason_is_accepted():
    assert suite_floor_complaints(PASSED_FLOOR, DECLARED_SKIP_REASONS) == []


def test_an_undeclared_skip_reason_fails():
    complaints = suite_floor_complaints(
        PASSED_FLOOR, [SKIP_NO_RAW, "not supported on this platform"]
    )
    assert len(complaints) == 1
    assert "not supported on this platform" in complaints[0]


def test_a_platform_guard_is_what_this_refuses():
    # The exact shape plan.txt D2 rules out, in both languages.
    complaints = suite_floor_complaints(PASSED_FLOOR, ["Windows"])
    assert complaints and "platform guard" in complaints[0]


def test_one_undeclared_reason_is_reported_once():
    complaints = suite_floor_complaints(PASSED_FLOOR, ["why"] * 5)
    assert len(complaints) == 1


def test_both_complaints_can_fire_together():
    assert len(suite_floor_complaints(0, ["why"], floor=PASSED_FLOOR)) == 2


def test_the_openmc_reason_is_declared():
    # It is a reason conftest.py raises itself rather than pytest's own
    # importorskip phrasing, which changes between releases.
    assert SKIP_NO_OPENMC in DECLARED_SKIP_REASONS


# --- the stand-down ----------------------------------------------------------


def test_a_whole_suite_run_is_checked():
    assert stood_down_reason(_suite_files(), 0) is None


def test_a_single_file_run_stands_down():
    reason = stood_down_reason({"test_binfmt.py"}, 0)
    assert reason is not None and "part of the suite" in reason


def test_a_deselecting_run_stands_down():
    reason = stood_down_reason(_suite_files(), 3)
    assert reason is not None and "deselected" in reason


def test_the_stand_down_names_what_was_missing():
    files = _suite_files()
    reason = stood_down_reason(files - {"test_binfmt.py"}, 0)
    assert "test_binfmt.py" in reason


def test_a_module_level_skip_does_not_stand_the_floor_down():
    # THE GUARD MUST NOT BE DISABLED BY THE THING IT GUARDS AGAINST. A file
    # that skips at MODULE level contributes no items, so on the collected set
    # alone it is indistinguishable from a file nobody asked for - and standing
    # down for it would turn the whole check off in the GREEN direction, which
    # is exactly the platform guard plan.txt D2 refuses.
    files = _suite_files()
    reason = stood_down_reason(
        files - {"test_window.py"}, 0, skipped_files={"test_window.py"}
    )
    assert reason is None


def test_a_narrowed_run_still_stands_down_when_a_file_also_skipped():
    # The other side of the same rule: a file skipping at module level does not
    # make a genuinely narrowed run look whole.
    files = _suite_files()
    reason = stood_down_reason(
        files - {"test_window.py", "test_binfmt.py"},
        0,
        skipped_files={"test_window.py"},
    )
    assert reason is not None and "test_binfmt.py" in reason


def test_a_collect_only_run_stands_down():
    # `pytest --collect-only` collects the whole directory and then reports no
    # outcomes at all. Read as "0 passed" that is the hardest failure there is;
    # it is in fact a run that never ran anything.
    reason = stood_down_reason(_suite_files(), 0, executed=0)
    assert reason is not None and "executed" in reason


def test_a_run_that_executed_is_checked():
    # Any non-zero outcome count; the rule is "something ran", not how much.
    assert stood_down_reason(_suite_files(), 0, executed=1) is None


# --- the pointer guard, both ways --------------------------------------------

POINTER = (
    b"version https://git-lfs.github.com/spec/v1\n"
    b"oid sha256:0000000000000000000000000000000000000000000000000000000000000000\n"
    b"size 50457872\n"
)


def test_a_planted_pointer_is_recognised(tmp_path):
    p = tmp_path / "photon.bin"
    p.write_bytes(POINTER)
    assert is_lfs_pointer(p)


def test_a_planted_pointer_fails_with_the_remedy(tmp_path):
    (tmp_path / "photon.bin").write_bytes(POINTER)
    # pytest.fail raises a BaseException, not an Exception, so the class has to
    # be named rather than caught with a bare `Exception`.
    with pytest.raises(pytest.fail.Exception) as excinfo:
        refuse_lfs_pointers(tmp_path)
    message = str(excinfo.value)
    assert "photon.bin" in message
    assert "scripts/fetch_data.py" in message
    assert "data_pipeline" in message


def test_a_healthy_tree_is_silent(tmp_path):
    # Not a pointer, and not 4096 bytes either: SIZE ALONE IS NOT THE TEST. A
    # genuinely truncated binary must not be reported as a missing LFS fetch,
    # which is the distinction the C++ guard makes too.
    (tmp_path / "photon.bin").write_bytes(b"NSDB" + b"\x00" * 100)
    assert not is_lfs_pointer(tmp_path / "photon.bin")
    refuse_lfs_pointers(tmp_path)


def test_a_large_file_starting_with_the_magic_is_not_a_pointer(tmp_path):
    # A real pointer is ~130 bytes. Both halves of the rule are required, so
    # the size half is driven too.
    (tmp_path / "photon.bin").write_bytes(POINTER + b"\x00" * 4096)
    assert not is_lfs_pointer(tmp_path / "photon.bin")


def test_an_empty_directory_is_silent(tmp_path):
    refuse_lfs_pointers(tmp_path)


def test_the_real_committed_binaries_are_not_pointers(processed_dir):
    # The guard against the guard: on a healthy checkout it stays silent, and
    # this is the case that would go red if it ever stopped being able to tell.
    assert (
        sorted(p.name for p in processed_dir.glob("*.bin") if is_lfs_pointer(p)) == []
    )
