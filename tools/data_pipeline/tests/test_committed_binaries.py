"""Invariants of the committed binaries — the regression face of Phase 0.

These run against the actual bytes in data/processed/, so a stale or
corrupted commit fails here even if the pipeline code is healthy.
"""

import json

import numpy as np
import pytest
from ulp import assert_log_agrees

from data_pipeline import (
    binfmt,
    canonical,
    extract_electron,
    extract_photon,
    extract_relaxation,
    window,
)

PB_K_EDGE_MEV = 0.088011  # EADL2017 Pb K-shell binding energy


@pytest.fixture(scope="module")
def photon(processed_dir):
    return binfmt.BinFile(processed_dir / "photon.bin")


@pytest.fixture(scope="module")
def electron(processed_dir):
    return binfmt.BinFile(processed_dir / "electron.bin")


@pytest.fixture(scope="module")
def relaxation(processed_dir):
    return binfmt.BinFile(processed_dir / "relaxation.bin")


def test_photon_all_elements_all_v1_tables(photon):
    assert photon.elements() == list(range(1, 101))
    for z in photon.elements():
        tables = photon.tables(z)
        for tid in (
            extract_photon.TABLE_PHOTOELECTRIC,
            extract_photon.TABLE_INCOHERENT,
            extract_photon.TABLE_COHERENT,
            extract_photon.TABLE_PAIR_NUCLEAR,
            extract_photon.TABLE_PAIR_ELECTRON,
            extract_photon.TABLE_INCOHERENT_SF,
            extract_photon.TABLE_COHERENT_FF,
        ):
            assert tid in tables, f"Z={z} missing table {tid}"
        assert any(t > extract_photon.SUBSHELL_BASE for t in tables)


def test_pb_photoelectric_keeps_edge_pairs(photon):
    """The plan's named unit test: edge duplicates preserved verbatim."""
    e = photon.get(82, extract_photon.TABLE_PHOTOELECTRIC, binfmt.COMP_E)
    n_pairs = int(np.sum(np.diff(e) == 0))
    assert n_pairs >= 10  # Pb has K, L1-3, M1-5, N... edges in-window
    # K edge present as a duplicate pair at the EADL binding energy
    dups = e[:-1][np.diff(e) == 0]
    assert np.any(np.abs(dups / PB_K_EDGE_MEV - 1.0) < 1e-9)


def test_pb_k_subshell_starts_at_k_edge(photon):
    e = photon.get(82, extract_photon.SUBSHELL_BASE + 1, binfmt.COMP_E)
    assert e[0] == pytest.approx(PB_K_EDGE_MEV, rel=1e-9)


def test_pair_production_thresholds(photon):
    for z in (1, 13, 82):
        e_nuc = photon.get(z, extract_photon.TABLE_PAIR_NUCLEAR, binfmt.COMP_E)
        e_tri = photon.get(z, extract_photon.TABLE_PAIR_ELECTRON, binfmt.COMP_E)
        assert e_nuc[0] > 1.02  # no stored zeros below 2 m_e c^2
        assert e_tri[0] > 2.04  # triplet threshold 4 m_e c^2
        sig = photon.get(z, extract_photon.TABLE_PAIR_NUCLEAR, binfmt.COMP_VALUE)
        assert np.all(sig > 0)


def test_window_coverage_and_margin(photon):
    for z in (1, 26, 82, 100):
        for tid in (
            extract_photon.TABLE_INCOHERENT,
            extract_photon.TABLE_COHERENT,
            extract_photon.TABLE_PHOTOELECTRIC,
        ):
            e = photon.get(z, tid, binfmt.COMP_E)
            assert e[0] <= window.WINDOW_LO
            assert e[-1] >= window.WINDOW_HI


def test_log_arrays_describe_the_linear_values(photon):
    """The stored logs are DATA, not a derivation to repeat (P1-D1).

    What is claimed is that they describe the same cross section the linear
    values do, to the precision a double can carry — not that they are the
    bytes this host's libm would have produced. Exact equality here was the
    defect that made the suite fail on macOS and Windows against the very
    binaries the engine reads there perfectly happily; see `ulp.py` for the
    rule. The EXACT claims are elsewhere and compare against no host log:
    `tests/test_binfmt.py` about `binfmt.xs_table`, and, since Phase 10 P5,
    `test_*_stored_logs_are_canonical` below about every stored log.
    """
    for z in (13, 82):
        e, sig, ln_e, ln_sig = photon.xs(z, extract_photon.TABLE_INCOHERENT)
        what = f"Z={z} table={extract_photon.TABLE_INCOHERENT}"
        assert_log_agrees(ln_e, np.log(e), f"{what} ln(E)")
        assert_log_agrees(ln_sig, np.log(sig), f"{what} ln(sigma)")


def _assert_stored_logs_are_canonical(bf, name: str, expected_count: int) -> None:
    """Every stored log in `bf` IS `canonical.log` of the value beside it, bit
    for bit (Phase 10 P5-D6a).

    EXACT, ACROSS HOSTS, and that is not a contradiction of P1-D2's rule: the
    rule makes a comparison tolerant when one side is a platform's libm, and
    neither side here is - both are the correctly rounded log, which a standard
    defines. So this is the claim the P1 sites cannot make: the committed bytes
    are the ones a rebuild on ANY platform produces, provable with no raw data
    and no openmc.

    Every log component in the file, gathered once and computed in one
    vectorised call (the whole check is a few seconds; P5-O1). The count is
    asserted so that a file that somehow carried no logs could not pass.
    """
    log_comps = (binfmt.COMP_LOG_E, binfmt.COMP_LOG_VALUE)
    keys = [k for k in sorted(bf.arrays) if k[2] in log_comps]
    stored = np.concatenate([bf.arrays[k] for k in keys])
    # 3 -> 1 (E), 4 -> 2 (value): each log sits beside its linear component.
    linear = np.concatenate([bf.get(z, tid, comp - 2) for z, tid, comp in keys])
    assert stored.size == expected_count, (
        f"{name}: {stored.size} stored logs, expected {expected_count}"
    )
    # Energy grids repeat across a Z's tables, so each distinct value once.
    unique, inverse = np.unique(linear, return_inverse=True)
    fresh = canonical.log(unique)[inverse]
    bad = np.flatnonzero(stored.view(np.uint64) != fresh.view(np.uint64))
    if bad.size:
        i = int(bad[0])
        ends = np.cumsum([bf.arrays[k].size for k in keys])
        z, tid, comp = keys[int(np.searchsorted(ends, i, side="right"))]
        ulps = abs(int(stored.view(np.int64)[i]) - int(fresh.view(np.int64)[i]))
        pytest.fail(
            f"{name}: {bad.size} of {stored.size} stored logs are not the "
            f"correctly rounded log of their linear value. First: Z={z} "
            f"table={tid} component={comp}, linear {linear[i]!r}, stored "
            f"{stored[i]!r} ({stored[i].hex()}), canonical {fresh[i]!r} "
            f"({fresh[i].hex()}), {ulps} ulp apart. These bytes were built by a "
            "writer that bypassed data_pipeline/canonical.py; see plan.txt P5.",
            pytrace=False,
        )


# Counted from the committed binaries, 2026-09-23 (Phase 10 P5). A change to
# the tables changes these, deliberately and in the commit that regenerates.
PHOTON_LOG_COUNT = 2_982_944
ELECTRON_LOG_COUNT = 256_726


def test_photon_stored_logs_are_canonical(photon):
    _assert_stored_logs_are_canonical(photon, "photon.bin", PHOTON_LOG_COUNT)


def test_electron_stored_logs_are_canonical(electron):
    _assert_stored_logs_are_canonical(electron, "electron.bin", ELECTRON_LOG_COUNT)


def test_all_photon_xs_grids_valid(photon):
    """Every committed xs grid: finite, positive, monotone with at most
    duplicate pairs — the loader-facing invariants of the spec."""
    for (z, tid, comp), arr in photon.arrays.items():
        if comp != binfmt.COMP_E or tid in (
            extract_photon.TABLE_INCOHERENT_SF,
            extract_photon.TABLE_COHERENT_FF,
        ):
            continue
        diff = np.diff(arr)
        assert np.all(diff >= 0), (z, tid)
        dup = np.flatnonzero(diff == 0)
        assert not (dup.size and np.any(np.diff(dup) == 1)), (z, tid)
        sig = photon.get(z, tid, binfmt.COMP_VALUE)
        assert np.all(np.isfinite(sig)) and np.all(sig > 0), (z, tid)


def test_relaxation_pb(relaxation):
    d = relaxation.get(82, extract_relaxation.TABLE_DESIGNATORS, binfmt.COMP_VALUE)
    assert d.size == 24 and d[0] == 1  # 24 subshells, K first
    binding = relaxation.get(
        82, extract_relaxation.TABLE_BINDING_ENERGY, binfmt.COMP_VALUE
    )
    assert binding[0] == pytest.approx(PB_K_EDGE_MEV, rel=1e-9)
    occ = relaxation.get(82, extract_relaxation.TABLE_NUM_ELECTRONS, binfmt.COMP_VALUE)
    assert occ[0] == 2.0 and occ.sum() == pytest.approx(82.0, abs=0.5)
    # K vacancy transitions: probabilities positive, sum to ~1 per vacancy
    tid = extract_relaxation.TRANSITIONS_BASE + 1
    prob = relaxation.get(82, tid, 4)
    energy = relaxation.get(82, tid, 3)
    assert prob.size == energy.size > 100
    assert np.all(prob > 0) and prob.sum() == pytest.approx(1.0, abs=0.05)
    # fluorescence K-L3 line at ~74.97 keV must be present
    assert np.any(np.abs(energy - 0.074970) < 1e-6)


def test_electron_pb_tables(electron):
    tables = electron.tables(82)
    for tid in (
        extract_electron.TABLE_ELASTIC,
        extract_electron.TABLE_BREMSSTRAHLUNG,
        extract_electron.TABLE_EXCITATION,
        extract_electron.TABLE_IONISATION,
        extract_electron.TABLE_EXCITATION_ELOSS,
        extract_electron.TABLE_BREMS_ELOSS,
        extract_electron.TABLE_BREMS_SPECTRUM,
        extract_electron.TABLE_COLLISION_STOPPING,
        extract_electron.TABLE_RADIATIVE_STOPPING,
    ):
        assert tid in tables, f"missing electron table {tid}"
    assert any(
        extract_electron.SUBSHELL_BASE < t < extract_electron.RECOIL_SPECTRUM_BASE
        for t in tables
    )
    assert any(t > extract_electron.RECOIL_SPECTRUM_BASE for t in tables)


def test_electron_stopping_tables_all_elements(electron):
    """Stage E1: derived stopping tables present and window-covering for
    every element, positive everywhere, log companions that describe the same
    values (P1-D1/D3 — this is the larger of the two committed-log sites,
    85,076 values, where a last-place disagreement with another platform's
    libm is a certainty rather than a risk)."""
    for z in electron.elements():
        for tid in (
            extract_electron.TABLE_COLLISION_STOPPING,
            extract_electron.TABLE_RADIATIVE_STOPPING,
        ):
            e, s, ln_e, ln_s = electron.xs(z, tid)
            assert e[0] <= window.WINDOW_LO and e[-1] >= window.WINDOW_HI, (z, tid)
            assert np.all(np.diff(e) > 0), (z, tid)
            assert np.all(np.isfinite(s)) and np.all(s > 0), (z, tid)
            assert_log_agrees(ln_e, np.log(e), f"Z={z} table={tid} ln(E)")
            assert_log_agrees(ln_s, np.log(s), f"Z={z} table={tid} ln(S)")


def test_electron_recoil_spectra_match_subshell_tables(electron):
    """Every per-subshell ionisation xs table has its recoil spectrum
    (and vice versa), for a spread of elements."""
    for z in (1, 13, 29, 82, 100):
        tables = electron.tables(z)
        xs_d = {
            t - extract_electron.SUBSHELL_BASE
            for t in tables
            if extract_electron.SUBSHELL_BASE
            < t
            < extract_electron.RECOIL_SPECTRUM_BASE
        }
        sp_d = {
            t - extract_electron.RECOIL_SPECTRUM_BASE
            for t in tables
            if t > extract_electron.RECOIL_SPECTRUM_BASE
        }
        assert xs_d == sp_d, z


def test_recoil_spectra_tabulate_the_slower_electron(electron, relaxation):
    """The EEDL convention the stopping-power derivation rests on (plan W1):
    each recoil distribution's support ends at (E_inc - E_bind)/2 — the
    slower of the two indistinguishable outgoing electrons. Verified
    against the EADL binding energies in relaxation.bin."""
    for z in (1, 13, 29, 82):
        designators = relaxation.get(
            z, extract_relaxation.TABLE_DESIGNATORS, binfmt.COMP_VALUE
        )
        binding = relaxation.get(
            z, extract_relaxation.TABLE_BINDING_ENERGY, binfmt.COMP_VALUE
        )
        b_by_d = dict(zip(designators.tolist(), binding.tolist()))
        for tid in electron.tables(z):
            d = tid - extract_electron.RECOIL_SPECTRUM_BASE
            if d <= 0:
                continue
            e_inc = electron.get(z, tid, binfmt.COMP_E)
            offsets = electron.get(z, tid, binfmt.COMP_OFFSETS)
            eout = electron.get(z, tid, binfmt.COMP_EOUT)
            for i in range(e_inc.size):
                if e_inc[i] < max(2.0 * b_by_d[d], 1e-3):
                    continue  # near threshold (or far below the engine's
                    # 1 keV transport floor) the evaluated support blurs
                top = float(eout[int(offsets[i + 1]) - 1])
                half_above_binding = 0.5 * (e_inc[i] - b_by_d[d])
                assert top == pytest.approx(half_above_binding, rel=2e-2), (
                    z,
                    d,
                    float(e_inc[i]),
                )


def test_electron_stopping_spot_values(electron):
    """Order-of-magnitude anchors through the committed bytes (exact
    agreement is the ESTAR gate's job): Al collision stopping at 1 MeV
    ~ 1.47 MeV cm2/g, radiative ~ 1.4% of it."""
    _e, _s, ln_e, ln_s = electron.xs(13, extract_electron.TABLE_COLLISION_STOPPING)
    a_al = 26.981538408
    to_mass = 6.02214076e23 * 1e-24 / a_al
    s_col = np.exp(np.interp(np.log(1.0), ln_e, ln_s)) * to_mass
    assert s_col == pytest.approx(1.465, rel=0.03)  # ESTAR: 1.465
    _e, _s, ln_e, ln_s = electron.xs(13, extract_electron.TABLE_RADIATIVE_STOPPING)
    s_rad = np.exp(np.interp(np.log(1.0), ln_e, ln_s)) * to_mass
    assert s_rad == pytest.approx(2.119e-2, rel=0.05)  # ESTAR: 2.119e-2


def test_electron_brems_spectrum_consistent(electron):
    tid = extract_electron.TABLE_BREMS_SPECTRUM
    e_inc = electron.get(82, tid, binfmt.COMP_E)
    offsets = electron.get(82, tid, binfmt.COMP_OFFSETS)
    eout = electron.get(82, tid, binfmt.COMP_EOUT)
    pdf = electron.get(82, tid, binfmt.COMP_PDF)
    assert offsets.size == e_inc.size + 1
    assert offsets[0] == 0 and offsets[-1] == eout.size == pdf.size
    # each distribution's outgoing grid is increasing and bounded by E_inc
    for i in range(e_inc.size):
        seg = eout[int(offsets[i]) : int(offsets[i + 1])]
        assert np.all(np.diff(seg) > 0)
        assert seg[-1] <= e_inc[i] * 1.0 + 1e-9


def test_manifests_match_binaries(processed_dir):
    for name in ("photon", "electron", "relaxation"):
        bf = binfmt.BinFile(processed_dir / f"{name}.bin")
        man = json.loads((processed_dir / f"{name}.json").read_text(encoding="utf-8"))
        assert man["payload_sha256"] == bf.payload_sha256
        assert man["elements"] == list(range(1, 101))
        assert man["transport_window_mev"] == [window.WINDOW_LO, window.WINDOW_HI]
        assert man["sources"][0]["library"] == "EPICS2017"


def test_photon_manifest_has_atomic_weights(processed_dir):
    man = json.loads((processed_dir / "photon.json").read_text(encoding="utf-8"))
    weights = man["atomic_weight_amu"]
    assert len(weights) == 100
    assert weights["82"] == pytest.approx(207.2, abs=0.1)
    assert weights["94"] == pytest.approx(239.05, abs=0.01)  # XCOM convention
