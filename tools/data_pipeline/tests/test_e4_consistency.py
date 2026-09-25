"""Phase 7 E4 pipeline gate: the elastic-data findings of the E4 STEP 1
investigation, pinned against the committed electron.bin so a future data
change cannot silently reintroduce them (Phase 7 E4).

Three pins:
  1. MT SEMANTICS: MT=525 (id 2) is the LARGE-ANGLE elastic cross section,
     MT=526 (id 1) the total — sigma_525 <= sigma_526 everywhere, EQUAL below
     the forward-needle crossover (~0.8-8 MeV, rising with Z) and genuinely
     divergent at high energy.
  2. SUPPORT CUT: every id 11 angular row is tabulated on mu in
     [-1, 0.999999] — the large-angle support — which is what makes id 2 the
     magnitude the pdf pairs with.
  3. INTERPOLATION POLICY: across EEDL's 0.256 -> 10 MeV angular-grid hole
     the restricted transport moment <1 - mu>(E) evolves like the analytic
     screened-Rutherford reference (elastic_reference.py). LOG-LOG
     interpolation of the tabulated endpoint moments tracks that truth to
     tens of per cent; LINEAR-in-value interpolation (and the evaluation's
     declared TAB2 INT=2) overshoots by 2-4x at 1 MeV — the E3 low-Z
     backscatter residual. The engine interpolates log-log; this test is the
     data-level proof of that policy.

Skips until electron.bin carries the id 11 tables.
"""

import numpy as np
import pytest

from data_pipeline import binfmt, elastic_reference

TABLE_ELASTIC = 1  # MT=526 total
TABLE_ELASTIC_LARGE = 2  # MT=525 large-angle
TABLE_ELASTIC_ANGULAR = 11
SPREAD = (6, 13, 29, 79)  # C, Al, Cu, Au — the STEP 1 investigation set


@pytest.fixture(scope="module")
def electron(processed_dir):
    return binfmt.BinFile(processed_dir / "electron.bin")


def _skip_if_absent(bf):
    if not any(bf.has(z, TABLE_ELASTIC_ANGULAR, binfmt.COMP_E) for z in bf.elements()):
        pytest.skip(
            "electron.bin carries no id 11 elastic angular tables yet — "
            "regenerate (`python -m data_pipeline build`)"
        )


def _xs_at(bf, z, table_id, energy):
    e = bf.get(z, table_id, binfmt.COMP_E)
    s = bf.get(z, table_id, binfmt.COMP_VALUE)
    return float(np.exp(np.interp(np.log(energy), np.log(e), np.log(s))))


def _one_minus_mu_rows(bf, z):
    e_inc = bf.get(z, TABLE_ELASTIC_ANGULAR, binfmt.COMP_E)
    off = bf.get(z, TABLE_ELASTIC_ANGULAR, binfmt.COMP_OFFSETS).astype(int)
    mu = bf.get(z, TABLE_ELASTIC_ANGULAR, binfmt.COMP_EOUT)
    pdf = bf.get(z, TABLE_ELASTIC_ANGULAR, binfmt.COMP_PDF)
    omc = []
    for i in range(len(e_inc)):
        m = mu[off[i] : off[i + 1]]
        p = pdf[off[i] : off[i + 1]]
        omc.append(float(np.trapezoid((1.0 - m) * p, m) / np.trapezoid(p, m)))
    return np.asarray(e_inc), np.asarray(omc)


def test_mt525_is_large_angle_mt526_is_total(electron):
    _skip_if_absent(electron)
    for z in SPREAD:
        e_tot = electron.get(z, TABLE_ELASTIC, binfmt.COMP_E)
        below = e_tot[(e_tot >= 1e-3) & (e_tot <= 0.2)]
        for energy in below[:: max(1, len(below) // 8)]:
            tot = _xs_at(electron, z, TABLE_ELASTIC, energy)
            large = _xs_at(electron, z, TABLE_ELASTIC_LARGE, energy)
            # identical below the crossover
            assert large == pytest.approx(tot, rel=1e-6), (z, energy)
        # large-angle never exceeds the total anywhere in the window
        for energy in (0.5, 1.0, 5.0, 20.0, 80.0):
            tot = _xs_at(electron, z, TABLE_ELASTIC, energy)
            large = _xs_at(electron, z, TABLE_ELASTIC_LARGE, energy)
            assert large <= tot * (1.0 + 1e-6), (z, energy)
        # and genuinely diverges at high energy (the forward needle)
        assert _xs_at(electron, z, TABLE_ELASTIC, 20.0) > 1.5 * _xs_at(
            electron, z, TABLE_ELASTIC_LARGE, 20.0
        ), z


def test_angular_support_is_large_angle_cut(electron):
    _skip_if_absent(electron)
    for z in SPREAD:
        e_inc = electron.get(z, TABLE_ELASTIC_ANGULAR, binfmt.COMP_E)
        off = electron.get(z, TABLE_ELASTIC_ANGULAR, binfmt.COMP_OFFSETS).astype(int)
        mu = electron.get(z, TABLE_ELASTIC_ANGULAR, binfmt.COMP_EOUT)
        for i in range(len(e_inc)):
            seg = mu[off[i] : off[i + 1]]
            assert seg[0] >= -1.0 - 1e-12, (z, i)
            assert seg[-1] == pytest.approx(elastic_reference.EEDL_MU_MAX, abs=1e-9), (
                z,
                i,
            )


def test_on_grid_moments_track_screened_rutherford(electron):
    """Factor-level agreement of the tabulated <1 - mu> with the analytic
    restricted screened-Rutherford law (Mott / partial-wave physics in EEDL
    makes the wide-angle magnitude differ by up to ~10x at low E, high Z —
    the observed on-grid ratio band is [0.10, 1.15]; the bounds below carry
    margin). This anchors pin 3's shape argument to the same reference."""
    _skip_if_absent(electron)
    for z in SPREAD:
        e_inc, omc = _one_minus_mu_rows(electron, z)
        for e, m in zip(e_inc, omc):
            if e < 1e-3:
                continue  # the 1e-5 MeV row is a 2-point isotropic stub
            ref = elastic_reference.one_minus_mu(z, e)
            assert 0.05 * ref < m < 1.6 * ref, (z, e, m, ref)


def test_gap_interpolation_policy_is_log_log(electron):
    """The discriminator: reconstruct <1 - mu> at 1 MeV (mid-hole) from the
    0.256 / 10 MeV endpoint rows under both policies and compare against the
    analytic evolution anchored to the SAME endpoints (the analytic curve
    times the log-interpolated EEDL/analytic endpoint ratio). Log-log lands
    within ~40%; linear-in-value overshoots by ~2-2.6x. This is the pinned
    justification for the engine's log-log moment interpolation (D-E4-1)."""
    _skip_if_absent(electron)
    e_q = 1.0
    for z in SPREAD:
        e_inc, omc = _one_minus_mu_rows(electron, z)
        # locate the hole edges: the rows nearest 0.256 and 10 MeV
        i0 = int(np.argmin(np.abs(e_inc - 0.256)))
        i1 = int(np.argmin(np.abs(e_inc - 10.0)))
        assert e_inc[i1] / e_inc[i0] > 30, (z, "expected the EEDL grid hole")
        e0, e1 = e_inc[i0], e_inc[i1]
        y0, y1 = omc[i0], omc[i1]
        f = np.log(e_q / e0) / np.log(e1 / e0)

        loglog = float(np.exp((1 - f) * np.log(y0) + f * np.log(y1)))
        linear = float(y0 + f * (y1 - y0))

        an = elastic_reference.one_minus_mu
        r0 = y0 / an(z, e0)
        r1 = y1 / an(z, e1)
        anchored = an(z, e_q) * float(np.exp((1 - f) * np.log(r0) + f * np.log(r1)))

        assert 0.55 < loglog / anchored < 1.55, (z, loglog, anchored)
        assert linear / anchored > 1.7, (z, linear, anchored)
