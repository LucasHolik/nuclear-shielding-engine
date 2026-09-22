"""Invariants of the committed neutron binaries (N1.5, Phase 0 pattern).

Runs against the actual bytes in data/processed/ with no openmc
dependency, so it graduates into CI: the 2200 m/s Atlas spot checks, the
B10 1/v shape, distribution sanity over every stored pdf, the z=0
directory, and the subset-covers-the-preset-materials assertion (D2).

NOT TRUE OF THE IMPORT YET, found at Phase 10 P1 and left to P2: none of
the CASES needs openmc, but `extract_neutron` imports `.readers` at module
scope and `readers` imports `openmc.data` at module scope, so on a machine
without openmc this file fails at COLLECTION rather than skipping — and a
collection error aborts the whole run, taking the other sixteen files with
it. `conftest.py`'s `importorskip` never gets the chance. P2's wheels-only
`pipeline` job meets this immediately; the fix is to defer that import, and
it is P2's because it changes pipeline source rather than tests (P1-D7).
"""

import json

import numpy as np
import pytest

from data_pipeline import binfmt, extract_neutron, validate_neutron

REPO_REFERENCE = "tests/references/neutron_thermal_reference.json"


@pytest.fixture(scope="module")
def neutron(neutron_processed):
    return binfmt.BinFile(neutron_processed / "neutron.bin")


@pytest.fixture(scope="module")
def thermal(neutron_processed):
    return binfmt.BinFile(neutron_processed / "neutron_thermal.bin")


@pytest.fixture(scope="module")
def manifest(neutron_processed):
    return json.loads((neutron_processed / "neutron.json").read_text())


def test_directory_consistent(neutron, manifest):
    za = neutron.get(0, extract_neutron.DIR_ZA, binfmt.COMP_VALUE)
    awr = neutron.get(0, extract_neutron.DIR_AWR, binfmt.COMP_VALUE)
    ab = neutron.get(0, extract_neutron.DIR_ABUNDANCE, binfmt.COMP_VALUE)
    assert za.size == awr.size == ab.size == len(manifest["neutron"]["nuclides"])
    assert np.all(np.diff(za.astype(np.int64)) > 0)  # ascending, unique
    assert np.all(awr > 0.9)
    # Natural elements are expanded completely: per-element abundances sum
    # to 1 (the D2 expansion is whole, never partial).
    for z in sorted({int(x) // 1000 for x in za}):
        mask = (za.astype(np.int64) // 1000) == z
        assert ab[mask].sum() == pytest.approx(1.0, abs=1e-3), z


def test_subset_covers_preset_materials(manifest):
    symbols = {
        "H": 1,
        "B": 5,
        "C": 6,
        "N": 7,
        "O": 8,
        "Na": 11,
        "Mg": 12,
        "Al": 13,
        "Si": 14,
        "Ar": 18,
        "K": 19,
        "Ca": 20,
        "Fe": 26,
        "Pb": 82,
    }
    elements = set(manifest["elements"])
    for material, needed in extract_neutron.PRESET_MATERIAL_ELEMENTS.items():
        for symbol in needed:
            assert symbols[symbol] in elements, (material, symbol)


def test_every_nuclide_has_core_tables(neutron):
    za = neutron.get(0, extract_neutron.DIR_ZA, binfmt.COMP_VALUE)
    for index in range(1, za.size + 1):
        tables = neutron.tables(index)
        assert extract_neutron.TABLE_GRID in tables, index
        assert extract_neutron.TABLE_TOTAL in tables, index
        assert extract_neutron.XS_BASE + 2 in tables, index  # elastic
        assert extract_neutron.ANGULAR_BASE[0] + 2 in tables, index
        grid = neutron.get(index, extract_neutron.TABLE_GRID, binfmt.COMP_E)
        assert np.all(np.diff(grid) > 0) and grid[0] > 0
        total = neutron.get(index, extract_neutron.TABLE_TOTAL, binfmt.COMP_VALUE)
        assert total.size == grid.size and np.all(total > 0)


def test_total_is_the_sum_of_stored_channels(neutron):
    """The derived transport total (table 1001) is an exact identity over
    the stored channel tables — the flight-step/collision consistency the
    engine relies on."""
    za = neutron.get(0, extract_neutron.DIR_ZA, binfmt.COMP_VALUE)
    for index in (1, 3, 33):  # H1, B10, Fe56
        assert index <= za.size
        grid_len = neutron.get(index, extract_neutron.TABLE_GRID, binfmt.COMP_E).size
        acc = np.zeros(grid_len)
        for tid in neutron.tables(index):
            is_reaction = (
                extract_neutron.XS_BASE < tid < extract_neutron.XS_BASE + 1000
                and tid != extract_neutron.TABLE_TOTAL
            )
            if not (is_reaction or tid == extract_neutron.TABLE_RESIDUAL):
                continue
            sigma = neutron.get(index, tid, binfmt.COMP_VALUE)
            thr = int(neutron.get(index, tid, binfmt.COMP_THRESHOLD)[0])
            acc[thr:] += sigma
        total = neutron.get(index, extract_neutron.TABLE_TOTAL, binfmt.COMP_VALUE)
        np.testing.assert_allclose(acc, total, rtol=1e-12)


def test_known_q_values(neutron):
    """Evaluated Q anchors through the committed bytes: H1 capture
    (2.224648 MeV, the deuteron binding energy) and the B10 (n,alpha1)
    channel feeding the 478 keV Li-7* line."""
    q_h1 = neutron.get(1, extract_neutron.XS_BASE + 102, binfmt.COMP_SCALAR)
    assert q_h1[0] == pytest.approx(2.224648, rel=1e-6)
    q_b10 = neutron.get(3, extract_neutron.XS_BASE + 801, binfmt.COMP_SCALAR)
    assert q_b10[0] == pytest.approx(2.311472, rel=1e-6)


def test_h1_capture_line(neutron):
    """The 2.2246 MeV H(n,gamma) photon is present as a stored discrete
    line in the capture photon spectrum (the N3 headline data)."""
    tid = extract_neutron.PHOTON_SPECTRUM_BASE + 102
    eout = neutron.get(1, tid, binfmt.COMP_EOUT)
    n_disc = neutron.get(1, tid, binfmt.COMP_N_DISCRETE)
    assert np.all(n_disc == 1)
    assert eout[0] == pytest.approx(2.2233, rel=1e-3)


def test_validation_gate_passes(neutron_processed, repo_root):
    report = validate_neutron.validate(
        neutron_processed / "neutron.bin",
        neutron_processed / "neutron_thermal.bin",
        repo_root / REPO_REFERENCE,
    )
    assert report["counts"]["failed"] == 0
    assert not report["failures"]
    assert report["pass"], report["failures"][:5]


def test_thermal_laws(thermal, neutron_processed):
    laws = thermal.get(0, extract_neutron.DIR_THERMAL_LAWS, binfmt.COMP_VALUE)
    assert set(laws.tolist()) == {1, 2}
    man = json.loads((neutron_processed / "neutron_thermal.json").read_text())
    for entry in man["thermal"]:
        index = entry["index"]
        grid = thermal.get(index, extract_neutron.TABLE_GRID, binfmt.COMP_E)
        assert grid[-1] == pytest.approx(entry["cutoff_mev"], rel=1e-9)
        xs = thermal.get(index, extract_neutron.TABLE_TOTAL, binfmt.COMP_VALUE)
        assert xs.size == grid.size and np.all(xs > 0)
        has_params = thermal.has(
            index, extract_neutron.THERMAL_ELASTIC_PARAMS, binfmt.COMP_VALUE
        )
        assert has_params == entry["has_elastic"]
        if has_params:
            sigma_b, w = thermal.get(
                index, extract_neutron.THERMAL_ELASTIC_PARAMS, binfmt.COMP_VALUE
            )
            assert sigma_b > 0 and w > 0


def test_manifests_match_binaries(neutron_processed):
    for name in ("neutron", "neutron_thermal"):
        bf = binfmt.BinFile(neutron_processed / f"{name}.bin")
        man = json.loads((neutron_processed / f"{name}.json").read_text())
        assert man["payload_sha256"] == bf.payload_sha256
        assert man["sources"][0]["name"] == "endfb80_hdf5"
        assert man["temperature"] == "293.6 K"
