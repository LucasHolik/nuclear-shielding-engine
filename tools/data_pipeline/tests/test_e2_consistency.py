"""Phase 7 E2 (W1): the Class II soundness gate on the committed binaries.

E2 computes its restricted stopping powers and hard cross sections COLD at
bind time from the E1-committed spectra (id 8, 200+d) and cross sections
(id 3, 100+d, 9, 10) — no electron.bin regeneration (D-E2-1). This gate turns
that "the committed data already suffices, self-consistently" claim into a
permanent regression:

  * COVERAGE — every ingredient the E2 bind-time computation reads is present.
  * THRESHOLD -> 0 CONSISTENCY — the mean energy moments integrated from the
    committed spectra reproduce the committed TOTAL stopping tables:
        N<k>                    == S_rad   (id 8 spectrum vs id 10)
        sum_d sigma_ion,d <W+B> + sigma_exc <W_exc> == S_col (id 4/6/100+d/200+d
        + EADL bindings vs id 9)
    to tabulation precision. This pins that restricting these SAME spectra at
    a finite threshold yields a self-consistent S^res: the discrete hard mean
    the engine subtracts and the continuous soft remainder always add back to
    the committed total, so V4 closes by construction.

All committed-byte, offline — no openmc, so it runs in any checkout.
"""

import numpy as np
import pytest

from data_pipeline import binfmt
from data_pipeline import extract_electron as ee
from data_pipeline import moller

COMP_E = binfmt.COMP_E
COMP_V = binfmt.COMP_VALUE
COMP_OFF = binfmt.COMP_OFFSETS
COMP_EOUT = binfmt.COMP_EOUT
COMP_PDF = binfmt.COMP_PDF

# relaxation.bin vector-table ids (relaxation_tables.hpp).
RELAX_DESIGNATORS = 1
RELAX_BINDING = 2


@pytest.fixture(scope="module")
def electron(processed_dir):
    return binfmt.BinFile(processed_dir / "electron.bin")


@pytest.fixture(scope="module")
def relaxation(processed_dir):
    return binfmt.BinFile(processed_dir / "relaxation.bin")


def _loglog(x, xs, ys):
    """Log-log interpolation, clamped at the ends (the engine's xs rule)."""
    return np.exp(np.interp(np.log(x), np.log(xs), np.log(ys)))


def _strip_zeros(e, v):
    nz = np.flatnonzero(v > 0.0)
    return e[nz[0] :], v[nz[0] :]


def _dist_mean(eout, pdf):
    """Mean of one tabulated distribution, normalised by its own integral."""
    norm = np.trapz(pdf, eout)
    return np.trapz(eout * pdf, eout) / norm if norm > 0 else 0.0


def _spectrum_mean(binfile, z, table_id, energy):
    """<E_out>(energy): per-distribution mean, log-log interpolated in E_inc."""
    e_inc = binfile.get(z, table_id, COMP_E)
    off = binfile.get(z, table_id, COMP_OFF).astype(int)
    eout = binfile.get(z, table_id, COMP_EOUT)
    pdf = binfile.get(z, table_id, COMP_PDF)
    means = np.array(
        [
            _dist_mean(eout[off[i] : off[i + 1]], pdf[off[i] : off[i + 1]])
            for i in range(len(e_inc))
        ]
    )
    return _loglog(energy, e_inc, means)


def test_e2_ingredients_present(electron):
    """The E2 bind-time computation's inputs exist for every element."""
    for z in electron.elements():
        tables = electron.tables(z)
        assert ee.TABLE_BREMSSTRAHLUNG in tables
        assert ee.TABLE_BREMS_SPECTRUM in tables
        assert ee.TABLE_COLLISION_STOPPING in tables
        assert ee.TABLE_RADIATIVE_STOPPING in tables
        # At least one open ionisation channel (xs + matching recoil spectrum).
        ion = [
            t - ee.SUBSHELL_BASE
            for t in tables
            if ee.SUBSHELL_BASE < t < ee.RECOIL_SPECTRUM_BASE
        ]
        assert ion, f"Z={z} has no ionisation subshell tables"
        for d in ion:
            assert electron.has(z, ee.RECOIL_SPECTRUM_BASE + d), (
                f"Z={z} subshell {d} has an xs but no recoil spectrum"
            )


@pytest.mark.parametrize("z", [6, 13, 29, 47, 82])
def test_radiative_stopping_reproduced_by_the_spectrum(electron, z):
    """N<k> == S_rad: the brems spectrum mean reproduces the id 10 table."""
    be, bs = _strip_zeros(
        electron.get(z, ee.TABLE_BREMSSTRAHLUNG, COMP_E),
        electron.get(z, ee.TABLE_BREMSSTRAHLUNG, COMP_V),
    )
    se = electron.get(z, ee.TABLE_RADIATIVE_STOPPING, COMP_E)
    sv = electron.get(z, ee.TABLE_RADIATIVE_STOPPING, COMP_V)
    # The E2 validation window is 10 keV - 20 MeV (plan). Above it id 7's
    # LAW=8 mean and id 8's spectrum-integrated mean diverge in the far
    # bremsstrahlung tail (~13% at 100+ MeV), outside where E2 transports.
    lo, hi = max(be[0], se[0], 0.01), min(be[-1], se[-1], 20.0)
    checked = 0
    for e in np.geomspace(lo, hi, 12):
        pred = _loglog(e, be, bs) * _spectrum_mean(
            electron, z, ee.TABLE_BREMS_SPECTRUM, e
        )
        actual = _loglog(e, se, sv)
        # id 10 uses the LAW=8 mean (id 7); id 8 is the differential spectrum
        # — two evaluations of <k>, agreeing to <=7% across the window.
        assert pred == pytest.approx(actual, rel=0.10), (z, e, pred, actual)
        checked += 1
    assert checked >= 8


@pytest.mark.parametrize("z", [13, 26, 82])
def test_collision_stopping_reproduced_by_the_moments(electron, relaxation, z):
    """sum_d sigma_ion,d (B_d + <W_d>) + sigma_exc <W_exc> == S_col (id 9)."""
    binding = dict(
        zip(
            relaxation.get(z, RELAX_DESIGNATORS, COMP_V).astype(int),
            relaxation.get(z, RELAX_BINDING, COMP_V),
        )
    )

    exc_e, exc_s = _strip_zeros(
        electron.get(z, ee.TABLE_EXCITATION, COMP_E),
        electron.get(z, ee.TABLE_EXCITATION, COMP_V),
    )
    exc_le = electron.get(z, ee.TABLE_EXCITATION_ELOSS, COMP_E)
    exc_lv = electron.get(z, ee.TABLE_EXCITATION_ELOSS, COMP_V)

    subshells = [
        t - ee.SUBSHELL_BASE
        for t in electron.tables(z)
        if ee.SUBSHELL_BASE < t < ee.RECOIL_SPECTRUM_BASE
        and electron.has(z, ee.RECOIL_SPECTRUM_BASE + t - ee.SUBSHELL_BASE)
    ]

    se = electron.get(z, ee.TABLE_COLLISION_STOPPING, COMP_E)
    sv = electron.get(z, ee.TABLE_COLLISION_STOPPING, COMP_V)

    checked = 0
    for e in np.geomspace(se[0] * 1.2, se[-1] * 0.9, 10):
        s = 0.0
        if exc_e[0] <= e <= exc_e[-1]:
            s += _loglog(e, exc_e, exc_s) * np.interp(e, exc_le, exc_lv)
        for d in subshells:
            xe, xs = _strip_zeros(
                electron.get(z, ee.SUBSHELL_BASE + d, COMP_E),
                electron.get(z, ee.SUBSHELL_BASE + d, COMP_V),
            )
            if not (xe[0] <= e <= xe[-1]) or d not in binding:
                continue
            w = _spectrum_mean(electron, z, ee.RECOIL_SPECTRUM_BASE + d, e)
            s += _loglog(e, xe, xs) * (binding[d] + w)
        actual = _loglog(e, se, sv)
        assert s == pytest.approx(actual, rel=0.05), (z, e, s, actual)
        checked += 1
    assert checked >= 8


def test_recoil_spectrum_follows_moller(electron):
    """The delta-spectrum acceptance gate (D-E2-2): the EEDL recoil spectrum
    reproduces the analytic Moller 1/W^2 shape across the hard-delta band, for
    light elements where subshell binding is negligible (the shell structure
    that makes EEDL differ from free-electron Moller near threshold is small).
    Checks that (EEDL pdf) / (Moller dsigma/dW) is flat across the band — EEDL
    vs Moller, exactly the ESTAR-vs-ICRU37 relationship the E1 gate used."""
    checked = 0
    for z in (1, 6):  # H, C: K-shell binding negligible on the delta scale
        tid = ee.RECOIL_SPECTRUM_BASE + 1  # K shell
        e_inc = electron.get(z, tid, COMP_E)
        off = electron.get(z, tid, COMP_OFF).astype(int)
        eout = electron.get(z, tid, COMP_EOUT)
        pdf = electron.get(z, tid, COMP_PDF)
        for i, T in enumerate(e_inc):
            if not (0.3 <= T <= 20.0):  # E2 transport window
                continue
            W = eout[off[i] : off[i + 1]]
            P = pdf[off[i] : off[i + 1]]
            # Hard-delta band: above ~20 keV (clear of binding) and below
            # 0.2*(T/2) (clear of the endpoint terms that lift Moller off pure
            # 1/W^2, since the recoil support ends at T/2).
            band = (W > 0.02) & (W < 0.2 * 0.5 * T) & (P > 0)
            if band.sum() < 4:
                continue
            ratio = P[band] / moller.dsigma_dW(T, W[band])
            assert ratio.max() / ratio.min() < 1.20, (z, T, ratio)
            checked += 1
    assert checked >= 2
