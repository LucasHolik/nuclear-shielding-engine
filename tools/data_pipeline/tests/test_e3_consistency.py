"""Phase 7 E3 pipeline gate (the E3 analog of E2's moment identities).

Pins the committed elastic angular tables (id 11, kind `angular`): each is a
normalised pdf over mu = cos(theta) in [-1, 1], filed under MT=525 but PAIRED
with the MT=526 TOTAL elastic cross section (id 1) — the EEDL landmine the
plan calls out — and the transport cross section it implies is finite,
positive, and bounded. Skips until electron.bin is regenerated with id 11
(the first Phase-7 binary regeneration; run `python -m data_pipeline build`
in an openmc-equipped environment).
"""

import numpy as np
import pytest

from data_pipeline import binfmt

TABLE_ELASTIC = 1  # MT=526 total elastic xs
TABLE_ELASTIC_ANGULAR = 11  # MF=26 MT=525 angular f(mu|E)
SPREAD = (1, 6, 13, 26, 82)  # H, C, Al, Fe, Pb — low to high Z


@pytest.fixture(scope="module")
def electron(processed_dir):
    return binfmt.BinFile(processed_dir / "electron.bin")


def _has_any_angular(bf) -> bool:
    return any(
        bf.has(z, TABLE_ELASTIC_ANGULAR, binfmt.COMP_E) for z in bf.elements()
    )


def _skip_if_absent(bf):
    if not _has_any_angular(bf):
        pytest.skip(
            "electron.bin carries no id 11 elastic angular tables yet — "
            "regenerate for Phase 7 E3 (`python -m data_pipeline build`)"
        )


def _distributions(bf, z):
    e_inc = bf.get(z, TABLE_ELASTIC_ANGULAR, binfmt.COMP_E)
    off = bf.get(z, TABLE_ELASTIC_ANGULAR, binfmt.COMP_OFFSETS).astype(int)
    mu = bf.get(z, TABLE_ELASTIC_ANGULAR, binfmt.COMP_EOUT)
    pdf = bf.get(z, TABLE_ELASTIC_ANGULAR, binfmt.COMP_PDF)
    dists = [(mu[off[i] : off[i + 1]], pdf[off[i] : off[i + 1]]) for i in range(len(e_inc))]
    return e_inc, dists


def test_angular_present_iff_total_elastic(electron):
    """id 11 pairs with the MT=526 total elastic xs (id 1), element by element."""
    _skip_if_absent(electron)
    for z in electron.elements():
        assert electron.has(z, TABLE_ELASTIC_ANGULAR, binfmt.COMP_E) == electron.has(
            z, TABLE_ELASTIC, binfmt.COMP_E
        )


def test_angular_pdf_is_normalised(electron):
    """Each f(mu|E) integrates to ~1 over [-1, 1] — the FULL distribution
    (MT=525), not a large-angle-only fragment — and is non-negative."""
    _skip_if_absent(electron)
    for z in SPREAD:
        if not electron.has(z, TABLE_ELASTIC_ANGULAR, binfmt.COMP_E):
            continue
        _, dists = _distributions(electron, z)
        for mu, pdf in dists:
            assert mu[0] >= -1.0 - 1e-9 and mu[-1] <= 1.0 + 1e-9
            assert np.all(pdf >= 0.0)
            assert np.all(np.diff(mu) > 0.0)
            assert np.trapz(pdf, mu) == pytest.approx(1.0, rel=0.02)


def test_transport_cross_section_bounded(electron):
    """sigma_tr(E) = sigma_el(E) * <1 - mu> is finite, positive, and bounded
    (0 <= <1 - mu> <= 2), so the MS sampler's transport-mfp foundation is
    sound at every tabulated incident energy."""
    _skip_if_absent(electron)
    for z in SPREAD:
        if not electron.has(z, TABLE_ELASTIC_ANGULAR, binfmt.COMP_E):
            continue
        e_inc, dists = _distributions(electron, z)
        e_el = electron.get(z, TABLE_ELASTIC, binfmt.COMP_E)
        s_el = electron.get(z, TABLE_ELASTIC, binfmt.COMP_VALUE)
        for (mu, pdf), energy in zip(dists, e_inc):
            mass = np.trapz(pdf, mu)
            one_minus_mu = np.trapz((1.0 - mu) * pdf, mu) / mass
            assert 0.0 <= one_minus_mu <= 2.0 + 1e-9
            if e_el[0] <= energy <= e_el[-1]:
                sigma_el = np.exp(
                    np.interp(np.log(energy), np.log(e_el), np.log(s_el))
                )
                sigma_tr = sigma_el * one_minus_mu
                assert np.isfinite(sigma_tr)
                assert 0.0 <= sigma_tr <= 2.0 * sigma_el + 1e-30
