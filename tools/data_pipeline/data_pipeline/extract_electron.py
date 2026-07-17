"""EEDL (electroatomic) -> canonical tables -> NSDB entries for electron.bin.

Table ids per docs/data_format.md section 3.2. Consumed from Phase 7.
Stage E1 added the per-subshell ionisation recoil spectra (tables 200+d,
committed ahead for E2's delta-ray sampling too) and the derived stopping
cross sections (tables 9/10, computed in stopping.py). Stage E3 added the
elastic angular distributions (table 11, kind `angular`) for multiple
scattering.
"""

from __future__ import annotations

import numpy as np

from . import binfmt, stopping, window

TABLE_ELASTIC = 1  # MT=526, total elastic
TABLE_ELASTIC_LARGE = 2  # MT=525, large-angle elastic
TABLE_BREMSSTRAHLUNG = 3  # MT=527
TABLE_EXCITATION = 4  # MT=528
TABLE_IONISATION = 5  # MT=522, total ionisation
TABLE_EXCITATION_ELOSS = 6  # MF=26 MT=528 LAW=8
TABLE_BREMS_ELOSS = 7  # MF=26 MT=527 LAW=8
TABLE_BREMS_SPECTRUM = 8  # MF=26 MT=527 LAW=1
TABLE_COLLISION_STOPPING = 9  # derived (stopping.py); MeV*barn
TABLE_RADIATIVE_STOPPING = 10  # derived (stopping.py); MeV*barn
TABLE_ELASTIC_ANGULAR = 11  # MF=26 MT=525 LAW=2; kind `angular`, f(mu|E)
SUBSHELL_BASE = 100  # + EADL designator d, from MT=533+d
RECOIL_SPECTRUM_BASE = 200  # + EADL designator d, from MF=26 MT=533+d

_XS_TABLE_FOR_MT = {
    526: TABLE_ELASTIC,
    525: TABLE_ELASTIC_LARGE,
    527: TABLE_BREMSSTRAHLUNG,
    528: TABLE_EXCITATION,
    522: TABLE_IONISATION,
}
_ELOSS_TABLE_FOR_MT = {528: TABLE_EXCITATION_ELOSS, 527: TABLE_BREMS_ELOSS}
_SUBSHELL_MT_LO, _SUBSHELL_MT_HI = 534, 572


def _xs_table_for_mt(mt: int) -> int | None:
    if mt in _XS_TABLE_FOR_MT:
        return _XS_TABLE_FOR_MT[mt]
    if _SUBSHELL_MT_LO <= mt <= _SUBSHELL_MT_HI:
        return SUBSHELL_BASE + (mt - 533)
    return None


def _spectrum_entries(
    z: int, table_id: int, e_inc_ev: np.ndarray, dists
) -> list[binfmt.Entry]:
    e_inc = e_inc_ev * window.EV_TO_MEV
    # Clip over the incident grid (margin point kept each side); each
    # retained distribution is stored whole.
    e_inc_clipped, idx = window.clip(e_inc, np.arange(e_inc.size))
    kept = [
        (eout_ev * window.EV_TO_MEV, pdf_per_ev / window.EV_TO_MEV)
        for eout_ev, pdf_per_ev in (dists[int(i)] for i in idx)
    ]
    return binfmt.spectrum_table(z, table_id, e_inc_clipped, kept)


def _angular_entries(
    z: int, table_id: int, e_inc_ev: np.ndarray, dists
) -> list[binfmt.Entry]:
    """Elastic angular distributions: like _spectrum_entries but the outgoing
    axis mu = cos(theta) and the pdf per mu are BOTH dimensionless — only the
    incident energy grid is converted to MeV."""
    e_inc = e_inc_ev * window.EV_TO_MEV
    e_inc_clipped, idx = window.clip(e_inc, np.arange(e_inc.size))
    kept = [
        (np.asarray(mu, dtype=np.float64), np.asarray(pdf, dtype=np.float64))
        for mu, pdf in (dists[int(i)] for i in idx)
    ]
    return binfmt.angular_table(z, table_id, e_inc_clipped, kept)


def extract(
    per_z: dict[int, dict], binding_ev_by_z: dict[int, dict[int, float]]
) -> list[binfmt.Entry]:
    """per_z is readers.read_electroatomic output (eV, barns);
    binding_ev_by_z the EADL binding energies from readers.read_relaxation
    (the stopping-power derivation needs E_bind per ionised subshell)."""
    entries: list[binfmt.Entry] = []
    for z in sorted(per_z):
        data = per_z[z]
        for mt, (energy_ev, sigma) in sorted(data["xs"].items()):
            table_id = _xs_table_for_mt(mt)
            if table_id is None:
                continue  # MT=501 grand total: derived, engine sums
            energy = energy_ev * window.EV_TO_MEV
            energy, sigma = window.collapse_duplicate_points(energy, sigma)
            energy, sigma = window.strip_zeros(energy, sigma)
            energy, sigma = window.clip(energy, sigma)
            if energy.size < 2:
                continue
            entries += binfmt.xs_table(z, table_id, energy, sigma)

        for mt, (energy_ev, et_ev) in sorted(data["energy_transfer"].items()):
            table_id = _ELOSS_TABLE_FOR_MT.get(mt)
            if table_id is None:
                continue
            energy, loss = window.clip(
                energy_ev * window.EV_TO_MEV, et_ev * window.EV_TO_MEV
            )
            if energy.size < 2:
                continue
            entries += binfmt.eloss_table(z, table_id, energy, loss)

        for mt, (e_inc_ev, dists) in sorted(data["spectrum"].items()):
            if mt == 527:
                entries += _spectrum_entries(z, TABLE_BREMS_SPECTRUM, e_inc_ev, dists)
            elif _SUBSHELL_MT_LO <= mt <= _SUBSHELL_MT_HI:
                entries += _spectrum_entries(
                    z, RECOIL_SPECTRUM_BASE + (mt - 533), e_inc_ev, dists
                )

        for mt, (e_inc_ev, dists) in sorted(data.get("angular", {}).items()):
            if mt == 525:  # elastic angular distributions f(mu|E)
                entries += _angular_entries(
                    z, TABLE_ELASTIC_ANGULAR, e_inc_ev, dists
                )

        # Derived stopping cross sections (docs/data_format.md 2.5), eV*barns
        # from stopping.py, converted and windowed here like everything else.
        for table_id, (energy_ev, s_ev_barn) in (
            (
                TABLE_COLLISION_STOPPING,
                stopping.collision_stopping_xs(data, binding_ev_by_z[z]),
            ),
            (TABLE_RADIATIVE_STOPPING, stopping.radiative_stopping_xs(data)),
        ):
            energy = energy_ev * window.EV_TO_MEV
            s = s_ev_barn * window.EV_TO_MEV
            energy, s = window.strip_zeros(energy, s)
            energy, s = window.clip(energy, s)
            if energy.size < 2:
                raise ValueError(f"Z={z} table={table_id}: empty stopping table")
            entries += binfmt.stopping_table(z, table_id, energy, s)
    return entries
