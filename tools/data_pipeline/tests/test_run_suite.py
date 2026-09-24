"""The `pipeline` job's wrapper, driven from both sides (Phase 10 P3-D5).

`run_suite.py` refuses an interpreter the package does not declare, a numpy
other than the pinned one, and a missing pytest. A refusal only ever seen not
firing is not evidence, so the rule is a function taking versions and it is
driven here with synthetic ones, on `test_suite_floor.py`'s model. The
for-real drive - a real 3.9, a 3.13 and a numpy-2 venv, each refused through
a runner - is recorded in plan.txt rather than repeated here: it needs
interpreters a CI host does not have.
"""

import ast
import os

import pytest
import run_suite
from run_suite import (
    child_env,
    declared,
    environment_complaints,
    python_in_range,
    remedy,
)

REQUIRES, PIN = declared(run_suite.PYPROJECT.read_text(encoding="utf-8"))


def _complaints(python=(3, 12, 3), numpy=None, pytest_version="9.1.1", system="Linux"):
    return environment_complaints(
        python, PIN if numpy is None else numpy, pytest_version, REQUIRES, PIN, system
    )


# --- what it reads from pyproject.toml ----------------------------------------


def test_reads_the_declared_range_and_pin():
    # The real file, so a reworded pyproject.toml that the regexes no longer
    # match fails here rather than at the first runner.
    assert python_in_range((3, 10, 0), REQUIRES)
    assert python_in_range((3, 12, 13), REQUIRES)
    assert not python_in_range((3, 9, 23), REQUIRES)
    assert not python_in_range((3, 13, 0), REQUIRES)
    assert PIN.startswith("1.")


def test_a_pyproject_without_the_lines_is_an_error():
    with pytest.raises(ValueError, match="requires-python"):
        declared('[project]\ndependencies = ["numpy==1.26.4"]\n')


def test_an_unreadable_clause_is_an_error_not_a_guess():
    with pytest.raises(ValueError, match="cannot read"):
        python_in_range((3, 12, 0), ">=3.10, ~=3.12")


# --- the refusal, both ways ---------------------------------------------------


def test_the_declared_environment_passes():
    assert _complaints() == []


def test_the_range_ends_pass():
    assert _complaints(python=(3, 10, 0)) == []
    assert _complaints(python=(3, 12, 99)) == []


@pytest.mark.parametrize("version", [(3, 9, 23), (3, 13, 0), (3, 13, 12)])
def test_an_interpreter_out_of_range_is_refused(version):
    complaints = _complaints(python=version)
    shown = ".".join(str(v) for v in version)
    assert any(f"Python {shown}" in c for c in complaints), complaints
    assert "pip install" in complaints[-1]  # the remedy comes last


def test_numpy_2_is_refused():
    complaints = _complaints(numpy="2.3.0")
    assert any("numpy 2.3.0" in c and PIN in c for c in complaints), complaints


def test_a_missing_numpy_is_refused():
    complaints = environment_complaints(
        (3, 12, 3), None, "9.1.1", REQUIRES, PIN, "Linux"
    )
    assert any("numpy is not installed" in c for c in complaints), complaints


def test_a_missing_pytest_is_refused():
    complaints = _complaints(pytest_version=None)
    assert any("pytest is not installed" in c for c in complaints), complaints


def test_every_complaint_is_reported_at_once():
    complaints = environment_complaints(
        (3, 9, 6), "2.0.0", None, REQUIRES, PIN, "Linux"
    )
    assert len(complaints) == 4  # python, numpy, pytest, and one remedy


# --- the remedy names the route for the host's OS (P3-D6) ---------------------


def test_the_macos_remedy_names_a_venv_and_an_existing_env():
    text = remedy("Darwin", PIN)
    assert "python3.12 -m venv .venv" in text
    assert "PYTHON=.venv/bin/python" in text
    assert "conda" in text
    assert "PEP 668" in text


def test_the_windows_remedy_names_the_launcher_and_the_arm_case():
    text = remedy("Windows", PIN)
    assert "py -3.12 -m venv .venv" in text
    assert "set PYTHON=.venv\\Scripts\\python.exe" in text
    assert "x64" in text


def test_the_linux_remedy_names_the_wheels_and_not_openmc():
    text = remedy("Linux", PIN)
    assert f"pip install numpy=={PIN} pytest" in text
    assert "FW-1 Part A" in text


# --- the child's environment ----------------------------------------------------


def test_child_env_prepends_the_tree_and_sets_the_log_encoding():
    env = child_env({"PYTHONPATH": "elsewhere", "KEEP": "1", "PYTHONUTF8": "1"})
    first, rest = env["PYTHONPATH"].split(os.pathsep, 1)
    assert first == str(run_suite.PIPELINE_DIR)
    assert os.path.isabs(first)
    assert rest == "elsewhere"
    assert env["PYTHONIOENCODING"] == "utf-8"
    assert env["KEEP"] == "1"
    # Inherited, not only never set: either way it would mask what
    # test_text_encoding catches.
    assert "PYTHONUTF8" not in env


def test_child_env_without_a_pythonpath():
    assert child_env({})["PYTHONPATH"] == str(run_suite.PIPELINE_DIR)


# --- it must reach its refusal on the Python it refuses -------------------------


def test_the_wrapper_parses_as_python_3_9():
    """A NET, NOT THE PROOF. `feature_version` is best-effort by the Python
    documentation: measured on 3.11 and 3.12 it rejects `match` but ACCEPTS a
    parenthesised context manager, and no parse can see a runtime-only 3.10
    construct such as `x = int | None` outside an annotation, which compiles on
    3.9 and raises TypeError when run. The proof is a real 3.9 refused with the
    remedy, which is how P3 was verified (plan.txt P3-A2)."""
    source = run_suite.PYPROJECT.parent.joinpath("tests", "run_suite.py")
    ast.parse(source.read_text(encoding="utf-8"), feature_version=(3, 9))
