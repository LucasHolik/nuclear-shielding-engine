"""Dependency Inversion, grep-enforced: openmc is imported ONLY in readers.py.

This is the project's load-bearing data-layer rule (CLAUDE.md):
openmc.data is the single surface through which any evaluated format is
read. If this test fails, ENDF-awareness leaked out of the reader seam.
"""

import re
from pathlib import Path

PACKAGE = Path(__file__).resolve().parents[1] / "data_pipeline"


def test_openmc_only_in_readers():
    pattern = re.compile(r"^\s*(import openmc|from openmc)", re.MULTILINE)
    offenders = [
        p.name
        for p in sorted(PACKAGE.glob("*.py"))
        if p.name != "readers.py" and pattern.search(p.read_text(encoding="utf-8"))
    ]
    assert offenders == [], f"openmc imported outside readers.py: {offenders}"


def test_readers_does_import_openmc():
    assert re.search(
        r"from openmc", (PACKAGE / "readers.py").read_text(encoding="utf-8")
    )
