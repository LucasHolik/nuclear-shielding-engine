"""XCOM parsing and edge-aware log-log interpolation."""

import numpy as np
import pytest

from data_pipeline import binfmt, validate_xcom


def test_parse_xcom_pb(xcom_dir):
    rows = validate_xcom.parse_xcom_file(xcom_dir / "element_082_Pb.txt")
    assert rows.shape[1] == 8
    # first row: 1 keV, photoelectric 5.197e3 cm^2/g
    assert rows[0, 0] == pytest.approx(1e-3)
    assert rows[0, 3] == pytest.approx(5.197e3)
    # duplicate edge rows preserved (Pb has L and K edge pairs)
    energies = rows[:, 0]
    assert np.sum(np.diff(energies) == 0) >= 5


def test_xcom_files_discovers_all_elements(xcom_dir):
    files = validate_xcom.xcom_files(xcom_dir)
    assert sorted(files) == list(range(1, 101))


def test_interp_edge_sides(tmp_path):
    # synthetic table with a duplicate edge pair at E = 2
    e = np.array([1.0, 2.0, 2.0, 4.0])
    s = np.array([10.0, 10.0, 20.0, 40.0])
    path = tmp_path / "t.bin"
    binfmt.write(path, binfmt.xs_table(1, 1, e, s))
    interp = validate_xcom._XsInterp(binfmt.BinFile(path), 1, 1)

    assert interp.at(2.0, "below") == pytest.approx(10.0)
    assert interp.at(2.0, "above") == pytest.approx(20.0)
    # off-edge queries are side-independent (log-log interpolation on the
    # above-edge segment 20 -> 40 over [2, 4])
    expected = np.exp(np.log(20) + (np.log(3) - np.log(2))
                      / (np.log(4) - np.log(2)) * (np.log(40) - np.log(20)))
    assert interp.at(3.0, "below") == pytest.approx(expected)
    assert interp.at(3.0, "above") == pytest.approx(expected)
    # grid ends evaluate exactly; outside coverage is None, never extrapolated
    assert interp.at(1.0, "below") == pytest.approx(10.0)
    assert interp.at(4.0, "above") == pytest.approx(40.0)
    assert interp.at(0.5, "below") is None
    assert interp.at(4.5, "above") is None
