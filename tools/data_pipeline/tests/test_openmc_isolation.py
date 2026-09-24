"""Dependency Inversion, grep-enforced: openmc is imported ONLY in readers.py.

This is the project's load-bearing data-layer rule (CLAUDE.md):
openmc.data is the single surface through which any evaluated format is
read. If this test fails, ENDF-awareness leaked out of the reader seam.

SINCE PHASE 10 P4a THE RULE COVERS `endf` TOO (plan.txt P4-D7). openmc 0.15.1
onwards reads ENDF-6 records through the `endf` package, which is an
evaluated-format reader in its own right - so a package module importing
`endf` and reading ENDF without openmc would satisfy "only readers.py knows
openmc exists" while breaking the rule's whole point. `readers.py` itself does
not import endf either: openmc is its interface. TESTS may import endf (the
float-parse corpus must, since the parser is the thing under test), as they
already reach openmc through the fixtures; this scan reads the PACKAGE only.
"""

import re
from pathlib import Path

import pytest

PACKAGE = Path(__file__).resolve().parents[1] / "data_pipeline"

_READER_IMPORT = re.compile(r"^\s*(?:import|from)\s+(openmc|endf)\b", re.MULTILINE)


def evaluated_format_imports(sources: dict[str, str]) -> list[str]:
    """Every module outside readers.py that imports openmc or endf, as
    `name (package)`. A pure function over {module name: source}, driven both
    ways below, so the real-tree case needs no second rule."""
    return [
        f"{name} ({m.group(1)})"
        for name, text in sorted(sources.items())
        if name != "readers.py"
        for m in _READER_IMPORT.finditer(text)
    ]


def _package_sources() -> dict[str, str]:
    return {p.name: p.read_text(encoding="utf-8") for p in PACKAGE.glob("*.py")}


def test_openmc_only_in_readers():
    offenders = evaluated_format_imports(_package_sources())
    assert offenders == [], (
        f"an evaluated-format reader imported outside readers.py: {offenders}"
    )


def test_readers_does_import_openmc():
    assert re.search(
        r"from openmc", (PACKAGE / "readers.py").read_text(encoding="utf-8")
    )


def test_readers_does_not_import_endf_directly():
    # openmc is readers.py's interface; endf is openmc's business (P4-D7).
    text = (PACKAGE / "readers.py").read_text(encoding="utf-8")
    assert [m.group(1) for m in _READER_IMPORT.finditer(text)].count("endf") == 0


# --- the rule, both ways ----------------------------------------------------------


@pytest.mark.parametrize(
    "line",
    [
        "import endf",
        "from endf.records import float_endf",
        "    import endf.material",
        "import openmc.data",
        "from openmc.data import endf",
    ],
)
def test_a_package_module_importing_a_reader_is_flagged(line):
    found = evaluated_format_imports({"extract_photon.py": f"x = 1\n{line}\n"})
    assert len(found) == 1 and found[0].startswith("extract_photon.py ("), found


@pytest.mark.parametrize(
    "line",
    [
        "import endfish",  # a different package that merely starts the same
        "from openmc_plotter import x",
        "# import endf",
        "print('import endf')",
    ],
)
def test_lookalikes_are_not_flagged(line):
    assert evaluated_format_imports({"cli.py": f"{line}\n"}) == []


def test_readers_itself_is_exempt():
    assert evaluated_format_imports({"readers.py": "from openmc import data\n"}) == []
