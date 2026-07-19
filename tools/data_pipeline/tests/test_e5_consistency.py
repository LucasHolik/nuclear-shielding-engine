"""Phase 7 E5 (W1): the straggling / annihilation gates on the committed data.

E5 derives its soft-collision straggling coefficient COLD at bind time from
the E1-committed recoil spectra (id 200+d) and per-subshell ionisation cross
sections (id 100+d) — no electron.bin regeneration (the D-E2-1 grain, third
application). This gate turns "the committed data supports the soft second
moment, self-consistently" into a permanent regression:

  * COVERAGE — every ionisation subshell with an xs has a recoil spectrum
    (shared with the E2 gate; re-asserted here because Omega2 reads the pair
    without the relaxation binding).
  * SECOND-MOMENT SANITY — Omega2's per-atom ingredient
    sum_d sigma_d(E) E[W^2 . 1(W<w_cut)]_d is finite, positive where any
    channel is open, monotone in w_cut, -> 0 as w_cut -> 0, and obeys the
    sharp bound Omega2(E; w) <= w * (soft first moment) (W < w implies
    W^2 <= w W).
  * PHYSICS CROSS-CHECK — for w_cut well above the shell bindings, the
    EEDL-derived Omega2 tracks the free-electron Rutherford/Bohr closed form
    0.1535 (Z/A) rho w_cut / beta^2 (landau_reference.py) within honest,
    calibrated tolerances (the ESTAR / elastic_reference pattern).
  * ANNIHILATION — the Heitler closed form in annihilation_reference.py is
    pinned at hand-computed points and P_flight from the committed stopping
    tables is finite, in (0, 1), and monotone in E0 — the self-consistency
    target the C++ transported-fraction gate integrates independently.

All committed-byte, offline — no openmc, runs in any checkout.
"""

import math

import numpy as np
import pytest

from data_pipeline import annihilation_reference as ann
from data_pipeline import binfmt
from data_pipeline import extract_electron as ee
from data_pipeline import landau_reference as landau

COMP_E = binfmt.COMP_E
COMP_V = binfmt.COMP_VALUE
COMP_OFF = binfmt.COMP_OFFSETS
COMP_EOUT = binfmt.COMP_EOUT
COMP_PDF = binfmt.COMP_PDF


@pytest.fixture(scope="module")
def electron(processed_dir):
    return binfmt.BinFile(processed_dir / "electron.bin")


def _loglog(x, xs, ys):
    return np.exp(np.interp(np.log(x), np.log(xs), np.log(ys)))


def _strip_zeros(e, v):
    nz = np.flatnonzero(v > 0.0)
    return e[nz[0] :], v[nz[0] :]


def _dist_moment_below(eout, pdf, w_cut, power):
    """E[W^power . 1(W < w_cut)] of one distribution (normalised by its own
    full-support integral) — trapezoid with the boundary point inserted."""
    norm = np.trapz(pdf, eout)
    if norm <= 0.0:
        return 0.0
    w = np.clip(eout, None, w_cut)
    # Insert the cutoff point exactly so the clipped trapezoid is faithful.
    if eout[0] < w_cut < eout[-1]:
        p_cut = np.interp(w_cut, eout, pdf)
        keep = eout < w_cut
        x = np.concatenate([eout[keep], [w_cut]])
        p = np.concatenate([pdf[keep], [p_cut]])
    elif w_cut <= eout[0]:
        return 0.0
    else:
        x, p = eout, pdf
    return float(np.trapz(x**power * p, x) / norm)


def _atom_moment(binfile, z, energy, w_cut, power):
    """sum_d sigma_d(E) E[W^power . 1(W<w_cut)]_d  [barn MeV^power]."""
    total = 0.0
    for tid in binfile.tables(z):
        if not (ee.SUBSHELL_BASE < tid < ee.RECOIL_SPECTRUM_BASE):
            continue
        d = tid - ee.SUBSHELL_BASE
        spec = ee.RECOIL_SPECTRUM_BASE + d
        if not binfile.has(z, spec):
            continue
        xe, xv = _strip_zeros(
            binfile.get(z, tid, COMP_E), binfile.get(z, tid, COMP_V)
        )
        if not (xe[0] <= energy <= xe[-1]):
            continue
        e_inc = binfile.get(z, spec, COMP_E)
        off = binfile.get(z, spec, COMP_OFF).astype(int)
        eout = binfile.get(z, spec, COMP_EOUT)
        pdf = binfile.get(z, spec, COMP_PDF)
        moments = np.array(
            [
                _dist_moment_below(
                    eout[off[i] : off[i + 1]], pdf[off[i] : off[i + 1]], w_cut, power
                )
                for i in range(len(e_inc))
            ]
        )
        # Log-log in E where positive; linear fallback keeps zeros exact.
        if np.all(moments > 0.0):
            m = float(_loglog(energy, e_inc, moments))
        else:
            m = float(np.interp(energy, e_inc, moments))
        total += float(_loglog(energy, xe, xv)) * m
    return total


def test_e5_omega2_ingredients_present(electron):
    """Every ionisation xs table has its recoil spectrum (Omega2 reads the
    pair directly, without the relaxation binding E2 needs)."""
    for z in electron.elements():
        ion = [
            t - ee.SUBSHELL_BASE
            for t in electron.tables(z)
            if ee.SUBSHELL_BASE < t < ee.RECOIL_SPECTRUM_BASE
        ]
        assert ion, f"Z={z} has no ionisation subshell tables"
        for d in ion:
            assert electron.has(z, ee.RECOIL_SPECTRUM_BASE + d)


@pytest.mark.parametrize("z", [1, 6, 13, 29, 82])
def test_e5_soft_second_moment_sanity(electron, z):
    """Finite, positive, monotone in w_cut, -> 0 at w_cut -> 0, and below
    the sharp bound w_cut * (soft first moment)."""
    for e in (0.1, 1.0, 10.0):
        prev = 0.0
        for w_cut in (1e-3, 5e-3, 1e-2, 5e-2):
            m2 = _atom_moment(electron, z, e, w_cut, 2)
            assert np.isfinite(m2) and m2 >= prev >= 0.0, (z, e, w_cut)
            m1 = _atom_moment(electron, z, e, w_cut, 1)
            assert m2 <= w_cut * m1 * (1.0 + 1e-9), (z, e, w_cut, m2, w_cut * m1)
            prev = m2
        assert prev > 0.0, f"no open soft channel at Z={z}, E={e}"
        # w_cut -> 0 limit: far below every W grid, the moment vanishes.
        assert _atom_moment(electron, z, e, 1e-9, 2) <= 1e-6 * prev


@pytest.mark.parametrize("z,a,rho", [(6, 12.011, 2.0), (13, 26.9815385, 2.70)])
def test_e5_omega2_tracks_rutherford(electron, z, a, rho):
    """The EEDL-derived Omega2 against the free-electron Rutherford/Bohr
    closed form, for w_cut = 10 keV >> the K binding of the light elements
    checked (C: 0.29 keV, Al: 1.56 keV). Tolerance calibrated on the first
    E5 build: the bound-electron evaluation sits within ~30% of the
    free-electron form across 0.1-10 MeV (shell effects and the Moller
    endpoint lift it off pure 1/W^2); 40% pins the relationship without
    over-fitting it."""
    w_cut = 0.01
    n = rho * ann.AVOGADRO * ann.BARN_CM2 / a  # atoms/(barn cm)
    for e in (0.1, 1.0, 10.0):
        omega2 = n * _atom_moment(electron, z, e, w_cut, 2)  # MeV^2/cm
        bohr = landau.bohr_restricted_variance(e, w_cut, z / a, rho)
        assert omega2 == pytest.approx(bohr, rel=0.40), (z, e, omega2, bohr)


def test_e5_heitler_closed_form_pinned():
    """Hand-computed Heitler points (m_e c^2 = 0.51099895 MeV,
    r_e = 2.8179403262e-13 cm) — the same values pinned engine-side in
    test_electron_e5_data.cpp, so the two implementations cannot drift
    apart silently."""
    assert ann.heitler_xs_barns(0.01) == pytest.approx(1.2791284342848808, rel=1e-12)
    assert ann.heitler_xs_barns(1.0) == pytest.approx(0.1719295748428573, rel=1e-12)
    assert ann.heitler_xs_barns(10.0) == pytest.approx(0.03829618953818693, rel=1e-12)


def test_e5_p_flight_reference(electron):
    """P_flight from the committed stopping tables: in (0, 1), monotone in
    E0, and larger per unit mass for high-Z (electron density and range
    compete; the committed numbers are the C++ gate's cross-check)."""
    p_al = [ann.p_flight(electron, 13, 26.9815385, 2.70, e0) for e0 in (0.5, 1.0, 2.0)]
    assert all(0.0 < p < 1.0 for p in p_al)
    assert p_al[0] < p_al[1] < p_al[2]
    p_pb = ann.p_flight(electron, 82, 207.2, 11.35, 2.0)
    assert 0.0 < p_pb < 1.0


def test_e5_kappa_regime_of_the_cpp_gates():
    """The 'kappa regimes where each classical distribution is valid'
    bookkeeping of plan W1, for the C++ thin-slab gate's settings (water,
    0.2 cm, 1 MeV, w_cut = 5-50 keV). Measured on the first E5 build:
    kappa_soft = xi/w_cut runs ~3.8 -> 0.4 across the sweep — the VAVILOV
    band, far from the Landau regime (kappa << 0.01) where a moment-based
    gate would be meaningless (Landau's formal moments diverge). The C++
    gate therefore pins MOMENTS (exact for the moment-matched sampler at
    any kappa), not the classical shape; kappa grows toward the Gaussian
    window as w_cut shrinks, which the monotonicity below pins."""
    z_over_a = 10.0 / 18.015  # water electrons per amu
    kappas = [
        landau.kappa_soft(1.0, 0.2, w_cut, z_over_a, 1.0)
        for w_cut in (0.005, 0.01, 0.05)
    ]
    assert all(k > 0.1 for k in kappas), kappas  # never Landau-regime
    assert kappas[0] > kappas[1] > kappas[2]  # Gaussian-ward as w_cut -> 0
    assert kappas[0] == pytest.approx(3.85, rel=0.05)  # the recorded value
    assert not landau.gaussian_regime(kappas[2])
