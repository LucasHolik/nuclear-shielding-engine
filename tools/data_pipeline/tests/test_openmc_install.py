""" "No compiler" is asserted by the suite, not inferred from a green install.

future_work.txt FW-1 Part A asks that `pip install -e tools/data_pipeline`
work on every platform with NO COMPILER. From openmc 0.15.1 that holds by
construction - openmc's Cython extensions are gone and it builds as pure
Python (plan.txt P4) - but a green install is not evidence of it: a hosted
windows-latest runner HAS MSVC, and pip's `--only-binary=:all:` does not cover
direct references (the git-URL openmc and the editable project are built
whatever the flag says - measured). So an install that quietly started
compiling again - a tag bump back onto a Cython release - would stay green
there. This file makes it red (plan.txt P4-D6):

  * the installed `openmc` distribution's file list holds no extension
    module, judged by `importlib.machinery.EXTENSION_SUFFIXES` so `.so`,
    `.pyd` and the ABI-tagged forms on every OS count without naming any;
  * the installed openmc and endf are the versions pyproject.toml pins, read
    from the file through run_suite.py's reader (one definition), so a stale
    developer environment fails with a sentence rather than a mystery.

It guards the INSTALL, not the whole dependency closure: numpy, h5py and endf
ARE compiled code, shipped as wheels, and that is the point - FW-1 asks for no
compiler on the user's machine, not for no compiled code.

The negative control is openmc 0.13.3, whose file list names
`openmc/data/_endf.<tag>.so` and `reconstruct.<tag>.so` (plan.txt P4, venv A).
"""

import importlib.machinery
import importlib.metadata

import pytest
import run_suite


def extension_modules(paths, suffixes) -> list[str]:
    """The entries of a distribution's file list that are compiled extension
    modules. A pure function over strings, driven both ways below."""
    suffixes = tuple(suffixes)
    return sorted(str(p) for p in paths if str(p).endswith(suffixes))


# --- the predicate, both ways (no openmc needed) --------------------------------

_SUFFIXES_EVERYWHERE = (
    ".cpython-312-x86_64-linux-gnu.so",
    ".cpython-312-darwin.so",
    ".cp312-win_amd64.pyd",
    ".abi3.so",
    ".pyd",
    ".so",
)


@pytest.mark.parametrize(
    "compiled",
    [
        "openmc/data/_endf.so",
        "openmc/data/reconstruct.pyd",
        "openmc/data/reconstruct.cpython-312-x86_64-linux-gnu.so",
        "openmc/data/_endf.cp312-win_amd64.pyd",
    ],
)
def test_a_compiled_module_is_flagged(compiled):
    paths = ["openmc/__init__.py", compiled, "openmc/data/endf.py"]
    assert extension_modules(paths, _SUFFIXES_EVERYWHERE) == [compiled]


def test_a_pure_python_list_is_clean():
    paths = [
        "openmc/__init__.py",
        "openmc/data/endf.py",
        "openmc/data/reconstruct.py",  # a .py of the same stem is not an extension
        "openmc-0.15.3.dist-info/RECORD",
        "openmc/data/mass_1.mas20.txt",
    ]
    assert extension_modules(paths, _SUFFIXES_EVERYWHERE) == []


def test_this_host_has_extension_suffixes():
    # If this were ever empty the real-tree case below would pass vacuously.
    assert importlib.machinery.EXTENSION_SUFFIXES


# --- the installed distribution ---------------------------------------------------


def test_the_installed_openmc_compiled_nothing(openmc_installed):
    files = importlib.metadata.files("openmc")
    assert files, "the openmc distribution records no file list"
    found = extension_modules(files, importlib.machinery.EXTENSION_SUFFIXES)
    assert found == [], (
        "the installed openmc contains compiled extension modules, so installing "
        "it needed a C compiler - the thing future_work.txt FW-1 Part A removed "
        f"(an openmc tag before 0.15.1?): {found}"
    )


def test_the_installed_openmc_and_endf_are_the_pinned_ones(openmc_installed):
    pins = run_suite.declared(run_suite.PYPROJECT.read_text(encoding="utf-8"))
    have = {
        "openmc": importlib.metadata.version("openmc"),
        "endf": importlib.metadata.version("endf"),
    }
    want = {"openmc": pins.openmc, "endf": pins.endf}
    assert have == want, (
        f"installed {have}, but tools/data_pipeline/pyproject.toml pins {want}; "
        'reinstall with `pip install -e "tools/data_pipeline[test]"`'
    )
