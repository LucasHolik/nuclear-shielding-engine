"""The stage E1 acceptance gate as a permanent regression test.

Runs the full ESTAR comparison against the committed binaries and committed
reference tables. Stage E1's C++ suite re-runs the range comparison for
Water/Al/Pb through the engine stack.
"""

import json

import numpy as np
import pytest

from data_pipeline import validate_estar

ESTAR_DIR_FIXTURE = "estar_dir"


@pytest.fixture(scope="module")
def estar_dir(repo_root):
    d = repo_root / "data" / "electron"
    if not d.exists():
        pytest.skip("committed ESTAR reference tables not present")
    return d


@pytest.fixture(scope="module")
def report(processed_dir, estar_dir):
    man = json.loads((processed_dir / "photon.json").read_text(encoding="utf-8"))
    weights = {int(z): a for z, a in man["atomic_weight_amu"].items()}
    return validate_estar.validate(processed_dir / "electron.bin", estar_dir, weights)


def test_gate_passes(report):
    assert report["counts"]["compared"] > 1500  # real coverage, not vacuous
    assert report["n_failures_total"] == 0, report["worst_per_quantity"]
    assert report["pass"] is True


def test_all_reference_materials_compared(report):
    # The committed spread: 10 elements + water (Bragg additivity).
    assert len(report["materials"]) == 11
    assert validate_estar.WATER_MATNO in report["materials"]
    failing = [m for m, r in report["materials"].items() if not r["pass"]]
    assert failing == []


def test_solids_agree_tightly_above_low_energy_region(processed_dir, estar_dir):
    """Al and Pb (two of the W5 engine materials, both condensed-phase
    references) stay within 2.5% for S_col in 0.1-20 MeV — much tighter
    than the gate envelope; drifting toward the envelope would be real
    damage even while the gate still passes."""
    from data_pipeline import binfmt

    man = json.loads((processed_dir / "photon.json").read_text(encoding="utf-8"))
    weights = {int(z): a for z, a in man["atomic_weight_amu"].items()}
    binfile = binfmt.BinFile(processed_dir / "electron.bin")
    for matno in ("013", "082"):
        rows = validate_estar.parse_estar_file(
            estar_dir / f"estar_{matno}_{'Al' if matno == '013' else 'Pb'}.txt"
        )
        mat = validate_estar.MaterialStopping(
            binfile, validate_estar.composition(matno, weights), weights
        )
        sel = (rows[:, 0] >= 0.1) & (rows[:, 0] <= 20.0)
        ours = mat.s_col(rows[sel, 0])
        rel = ours / rows[sel, 1] - 1.0
        assert np.max(np.abs(rel)) <= 0.025, (matno, np.max(np.abs(rel)))


def test_radiative_never_exceeds_five_percent(report):
    assert abs(report["worst_per_quantity"]["s_rad"]["rel_diff"]) <= 0.05


def test_segment_range_integral_closed_forms():
    """Constant S: R = dE/S exactly; S ~ E: logarithmic case."""
    r = validate_estar._segment_range_integral(
        np.array([1.0]), np.array([3.0]), np.array([2.0]), np.array([2.0])
    )
    assert r[0] == pytest.approx(1.0, rel=1e-14)  # (3-1)/2
    r = validate_estar._segment_range_integral(
        np.array([1.0]), np.array([np.e]), np.array([1.0]), np.array([np.e])
    )
    assert r[0] == pytest.approx(1.0, rel=1e-9)  # ln(e)/1 with S=E


def test_water_composition_is_bragg_by_weight():
    weights = {1: 1.008, 8: 15.999}
    comp = dict(validate_estar.composition("276", weights))
    assert comp[1] == pytest.approx(2 * 1.008 / (2 * 1.008 + 15.999))
    assert comp[1] + comp[8] == pytest.approx(1.0)
