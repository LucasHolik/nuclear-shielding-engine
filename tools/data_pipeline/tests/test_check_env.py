"""The `pipeline` job's environment checker, driven from both sides.

`check_env.py` is the rule both Linux runners apply before running this suite:
the interpreter range, the numpy pin and the pytest floor, read out of
pyproject.toml rather than restated. It went in with its cases driven BY HAND,
which is the very thing this suite exists to refuse - "a guard that has only
ever been seen not firing is not evidence" is `test_suite_floor.py`'s own
opening, and a rule verified once in a terminal is verified for exactly as long
as nobody edits it. Found in review, and this file is the answer.

Offline and headless like everything here: every case builds its own synthetic
declaration in tmp_path, except the two that read the repository's real
pyproject.toml, which is committed text.
"""

import importlib.util
from pathlib import Path

import pytest

# IMPORTED BY PATH, deliberately. check_env.py sits beside pyproject.toml
# rather than inside the data_pipeline package (it is tooling, not shipped
# code), so `import check_env` depends on how the suite happened to be
# invoked - PYTHONPATH in the runners, an editable install in the hosted job,
# and an editable install maps only DECLARED packages. Loading it from its
# path works under all three and asserts where the file is while it is at it.
CHECK_ENV_PATH = Path(__file__).resolve().parents[1] / "check_env.py"
REAL_PYPROJECT = Path(__file__).resolve().parents[1] / "pyproject.toml"


def _load():
    spec = importlib.util.spec_from_file_location("nse_check_env", CHECK_ENV_PATH)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


check_env = _load()


MINIMAL = """\
[project]
requires-python = ">=3.10, <3.13"
dependencies = [
    "numpy==1.26.4",
    "openmc @ git+https://github.com/openmc-dev/openmc@v0.13.3",
]

[project.optional-dependencies]
test = ["pytest>=7"]
"""


def _write(tmp_path: Path, text: str) -> Path:
    path = tmp_path / "pyproject.toml"
    path.write_text(text, encoding="utf-8")
    return path


# --- the file it actually reads in anger -------------------------------------


def test_the_real_pyproject_parses():
    declared = check_env.read_declaration(REAL_PYPROJECT)
    assert declared["python_floor"] < declared["python_ceiling"]
    assert declared["numpy"]
    assert declared["pytest"]


def test_the_checker_is_where_the_runners_look():
    # Both Linux runners invoke it by this path; a move that forgot them would
    # fail the job rather than this case, so the path is asserted here too.
    assert CHECK_ENV_PATH.is_file()


# --- reading the declaration -------------------------------------------------


def test_reads_each_declaration(tmp_path):
    declared = check_env.read_declaration(_write(tmp_path, MINIMAL))
    assert declared["requires_python"] == ">=3.10, <3.13"
    assert declared["python_floor"] == (3, 10)
    assert declared["python_ceiling"] == (3, 13)
    assert declared["numpy"] == "1.26.4"
    assert declared["pytest"] == "7"


def test_a_commented_out_pin_is_not_the_declaration(tmp_path):
    # THE DEFECT THIS CASE EXISTS FOR, found in review on PR #202. The first
    # draft searched the whole raw file, so this comment WAS the answer: it
    # read 1.25.0 and both runners would have refused a correct environment.
    text = MINIMAL.replace(
        "dependencies = [", '# the pin used to be "numpy==1.25.0"\ndependencies = ['
    )
    assert check_env.read_declaration(_write(tmp_path, text))["numpy"] == "1.26.4"


def test_a_commented_out_pytest_floor_is_not_the_declaration(tmp_path):
    text = MINIMAL.replace(
        "[project.optional-dependencies]",
        '# test = ["pytest>=999"]\n[project.optional-dependencies]',
    )
    assert check_env.read_declaration(_write(tmp_path, text))["pytest"] == "7"


def test_a_pin_outside_the_dependencies_array_is_ignored(tmp_path):
    # Scoping, not just comment-stripping: a live string elsewhere in the file
    # is not this package's dependency either.
    text = MINIMAL + '\n[tool.something]\nnote = "numpy==0.1.2"\n'
    assert check_env.read_declaration(_write(tmp_path, text))["numpy"] == "1.26.4"


def test_hash_inside_a_string_is_not_a_comment():
    stripped = check_env.strip_comments('url = "https://example/x#frag"  # real')
    assert "#frag" in stripped
    assert "real" not in stripped


@pytest.mark.parametrize(
    "removed",
    ["requires-python", "dependencies", "test"],
)
def test_a_missing_declaration_is_an_error_not_a_pass(tmp_path, removed):
    # REFUSES RATHER THAN GUESSES. A checker that passed because it read
    # nothing would report a good environment by having compared nothing.
    text = "\n".join(
        line for line in MINIMAL.splitlines() if not line.startswith(removed)
    )
    with pytest.raises(check_env.DeclarationError):
        check_env.read_declaration(_write(tmp_path, text))


def test_a_missing_numpy_pin_is_an_error(tmp_path):
    text = MINIMAL.replace('    "numpy==1.26.4",\n', "")
    with pytest.raises(check_env.DeclarationError):
        check_env.read_declaration(_write(tmp_path, text))


def test_an_unclosed_array_is_an_error(tmp_path):
    text = MINIMAL.replace('test = ["pytest>=7"]', 'test = ["pytest>=7"')
    with pytest.raises(check_env.DeclarationError):
        check_env.read_declaration(_write(tmp_path, text))


# --- the complaints, against this interpreter --------------------------------
#
# `complaints()` asks about the RUNNING environment, so the synthetic half is
# the declaration rather than the installed versions. That is the same shape
# the manual driving used, now in the suite.


def _declared(**overrides):
    import numpy
    import pytest as pytest_mod

    base = {
        "requires_python": ">=3.10, <3.13",
        "python_floor": (3, 10),
        "python_ceiling": (3, 99),
        "numpy": numpy.__version__,
        "pytest": pytest_mod.__version__,
    }
    base.update(overrides)
    return base


def test_a_matching_environment_has_no_complaints():
    assert check_env.complaints(_declared()) == []


def test_a_wrong_numpy_is_refused():
    found = check_env.complaints(_declared(numpy="9.9.9"))
    assert len(found) == 1
    assert "9.9.9" in found[0]


def test_an_interpreter_below_the_floor_is_refused():
    found = check_env.complaints(_declared(python_floor=(9, 9)))
    assert len(found) == 1
    assert "outside the range" in found[0]


def test_an_interpreter_at_or_above_the_ceiling_is_refused():
    found = check_env.complaints(_declared(python_ceiling=(3, 0)))
    assert len(found) == 1
    assert "outside the range" in found[0]


def test_too_old_a_pytest_is_refused():
    found = check_env.complaints(_declared(pytest="999"))
    assert len(found) == 1
    assert "999" in found[0]


def test_a_newer_pytest_than_the_floor_is_fine():
    # The pytest constraint is a FLOOR, unlike numpy's pin.
    assert check_env.complaints(_declared(pytest="1")) == []


def test_several_complaints_can_fire_together():
    assert len(check_env.complaints(_declared(numpy="9.9.9", pytest="999"))) == 2


def test_the_numpy_complaint_says_why_the_version_matters():
    # The message is the remedy AND the argument: a reader meeting this on
    # their own machine should learn why a different numpy is not acceptable
    # for this suite rather than only that it was rejected.
    (found,) = check_env.complaints(_declared(numpy="9.9.9"))
    assert "4-ulp" in found or "ulp" in found
    assert "pip install numpy==9.9.9" in found


# --- version comparison ------------------------------------------------------


@pytest.mark.parametrize(
    ("lower", "higher"),
    [("7", "8"), ("7.0", "7.1"), ("7.4.4", "8.0.0"), ("9", "10")],
)
def test_versions_order_numerically_not_lexically(lower, higher):
    # "10" < "9" as strings, which is how a floor check quietly stops working.
    assert check_env._version_tuple(lower) < check_env._version_tuple(higher)


# --- the exit codes the runners branch on ------------------------------------


def test_main_returns_zero_on_the_real_environment():
    assert check_env.main(["--pyproject", str(REAL_PYPROJECT)]) == 0


def test_main_returns_one_on_a_wrong_environment(tmp_path):
    text = MINIMAL.replace('"numpy==1.26.4"', '"numpy==9.9.9"')
    assert check_env.main(["--pyproject", str(_write(tmp_path, text))]) == 1


def test_main_returns_two_on_an_unreadable_declaration(tmp_path):
    assert check_env.main(["--pyproject", str(tmp_path / "nope.toml")]) == 2
