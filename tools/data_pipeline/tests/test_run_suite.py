"""The `pipeline` job's wrapper, driven from both sides (Phase 10 P3-D5).

`run_suite.py` refuses an interpreter the package does not declare, a numpy,
openmc or endf other than the pinned one (Phase 10 P4a), and a missing pytest. A refusal only ever seen not
firing is not evidence, so the rule is a function taking versions and it is
driven here with synthetic ones, on `test_suite_floor.py`'s model. The
for-real drive - a real 3.9, a 3.13 and a numpy-2 venv at P3; a venv with no
openmc and one with openmc 0.13.3 at P4a, each refused through a runner - is
recorded in plan.txt rather than repeated here: it needs interpreters a CI
host does not have.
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

PINS = declared(run_suite.PYPROJECT.read_text(encoding="utf-8"))
REQUIRES, PIN = PINS.requires, PINS.numpy


def _installed(**overrides):
    """The declared environment, with some packages changed (None = missing)."""
    have = {
        "numpy": PINS.numpy,
        "pytest": "9.1.1",
        "openmc": PINS.openmc,
        "endf": PINS.endf,
    }
    have.update(overrides)
    return have


def _complaints(python=(3, 12, 3), system="Linux", **overrides):
    return environment_complaints(python, _installed(**overrides), PINS, system)


# --- what it reads from pyproject.toml ----------------------------------------


def test_reads_the_declared_range_and_pins():
    # The real file, so a reworded pyproject.toml that the regexes no longer
    # match fails here rather than at the first runner. ONE Python since P4a
    # (P4-D1): 3.12, and 3.11 - in range before - is out.
    assert python_in_range((3, 12, 0), REQUIRES)
    assert python_in_range((3, 12, 13), REQUIRES)
    assert not python_in_range((3, 11, 15), REQUIRES)
    assert not python_in_range((3, 9, 23), REQUIRES)
    assert not python_in_range((3, 13, 0), REQUIRES)
    assert PIN.startswith("2.")  # numpy 2 since P4b (P4-D9)
    # openmc's version comes from the git TAG, without its `v`.
    assert PINS.openmc == "0.15.3"
    assert PINS.endf == "0.1.12"


def test_the_openmc_tag_is_read_from_the_git_reference():
    text = (
        'requires-python = ">=3.12, <3.13"\n'
        'dependencies = ["numpy==1.26.4",\n'
        '  "openmc @ git+https://github.com/openmc-dev/openmc@v0.15.3",\n'
        '  "endf==0.1.12"]\n'
    )
    assert declared(text) == (">=3.12, <3.13", "1.26.4", "0.15.3", "0.1.12")


@pytest.mark.parametrize(
    "missing",
    ["requires-python", "numpy==", "openmc @", "endf=="],
)
def test_a_pyproject_without_one_of_the_lines_is_an_error(missing):
    lines = [
        'requires-python = ">=3.12, <3.13"',
        '"numpy==1.26.4",',
        '"openmc @ git+https://github.com/openmc-dev/openmc@v0.15.3",',
        '"endf==0.1.12",',
    ]
    text = "\n".join(line for line in lines if missing not in line)
    with pytest.raises(ValueError, match="requires-python"):
        declared(text)


def test_an_unreadable_clause_is_an_error_not_a_guess():
    with pytest.raises(ValueError, match="cannot read"):
        python_in_range((3, 12, 0), ">=3.10, ~=3.12")


# --- the refusal, both ways ---------------------------------------------------


def test_the_declared_environment_passes():
    assert _complaints() == []


def test_the_range_ends_pass():
    assert _complaints(python=(3, 12, 0)) == []
    assert _complaints(python=(3, 12, 99)) == []


@pytest.mark.parametrize(
    "version", [(3, 9, 23), (3, 10, 0), (3, 11, 15), (3, 13, 0), (3, 13, 12)]
)
def test_an_interpreter_out_of_range_is_refused(version):
    complaints = _complaints(python=version)
    shown = ".".join(str(v) for v in version)
    assert any(f"Python {shown}" in c for c in complaints), complaints
    assert "pip install" in complaints[-1]  # the remedy comes last


def test_another_numpy_is_refused():
    # 1.26.4 is the pin before P4b, so this is what a stale env looks like.
    complaints = _complaints(numpy="1.26.4")
    assert any("numpy 1.26.4" in c and PIN in c for c in complaints), complaints
    # The ABI sentence went with openmc 0.13.3's compiled code (P4-D2).
    assert not any("ABI" in c for c in complaints), complaints


def test_a_missing_numpy_is_refused():
    complaints = _complaints(numpy=None)
    assert any("numpy is not installed" in c for c in complaints), complaints


# openmc and endf, since P4a: the job runs in the whole declared environment.


def test_a_missing_openmc_is_refused():
    complaints = _complaints(openmc=None)
    assert any(
        c.startswith("openmc is not installed") and "v0.15.3" in c for c in complaints
    ), complaints
    assert "pip install -e" in complaints[-1]


def test_openmc_0_13_3_is_refused():
    complaints = _complaints(openmc="0.13.3")
    assert any("openmc 0.13.3" in c and "v0.15.3" in c for c in complaints), complaints


def test_a_missing_endf_is_refused():
    complaints = _complaints(endf=None)
    assert any("endf is not installed" in c for c in complaints), complaints


def test_endf_at_another_version_is_refused():
    complaints = _complaints(endf="0.1.11")
    assert any("endf 0.1.11" in c and f"endf=={PINS.endf}" in c for c in complaints), (
        complaints
    )


def test_a_missing_pytest_is_refused():
    complaints = _complaints(pytest=None)
    assert any("pytest is not installed" in c for c in complaints), complaints


def test_every_complaint_is_reported_at_once():
    complaints = _complaints(
        python=(3, 9, 6), numpy="2.0.0", openmc="0.13.3", endf=None, pytest=None
    )
    # python, numpy, openmc, endf, pytest, and one remedy
    assert len(complaints) == 6


# --- the remedy names the route for the host's OS (P3-D6) ---------------------


FULL_INSTALL = 'pip install -e "tools/data_pipeline[test]"'


CONDA = ("conda create -n nse python=3.12", "conda activate nse")


@pytest.mark.parametrize(
    "system, runner",
    [
        ("Darwin", "scripts/ci-mac.sh pipeline"),
        ("Windows", "scripts\\ci-windows.bat pipeline"),
        ("Linux", "scripts/ci-linux.sh pipeline"),
    ],
)
def test_every_remedy_is_the_one_conda_recipe(system, runner):
    text = remedy(system)
    assert all(step in text for step in CONDA), text
    assert FULL_INSTALL in text and runner in text
    assert "venv" not in text


def test_the_windows_remedy_names_the_prompt_and_the_arm_case():
    text = remedy("Windows")
    assert "Anaconda Prompt" in text
    # Since P4b an arm64 Python installs the whole package natively; the x64
    # emulation route P3-D6 prescribed is gone (P4-B4).
    assert "native arm64" in text
    assert "x64" not in text and "emulated" not in text


def test_the_linux_remedy_names_the_full_install():
    # Rewritten at P4a: it used to name the wheels and say openmc was FW-1
    # Part A's problem. The whole package installs with no compiler now.
    text = remedy("Linux")
    assert FULL_INSTALL in text
    assert "numpy==" not in text  # the pins live in pyproject.toml alone
    assert "FW-1" not in text


@pytest.mark.parametrize("system", ["Linux", "Darwin", "Windows"])
def test_every_remedy_says_once_that_pip_needs_git(system):
    text = remedy(system)
    assert text.count("`git` must be on PATH") == 1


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
