"""EEDL (electroatomic) -> canonical tables -> NSDB entries for electron.bin.

Table ids per docs/data_format.md section 3.2. Consumed from Phase 7.
Deliberately not extracted in Phase 0: elastic angular distributions and
per-subshell ionisation recoil spectra — Phase 7 defines what it needs from
those when its stages (E2/E3) land.
"""

from __future__ import annotations

import numpy as np

from . import binfmt, window

TABLE_ELASTIC = 1            # MT=526, total elastic
TABLE_ELASTIC_LARGE = 2      # MT=525, large-angle elastic
TABLE_BREMSSTRAHLUNG = 3     # MT=527
TABLE_EXCITATION = 4         # MT=528
TABLE_IONISATION = 5         # MT=522, total ionisation
TABLE_EXCITATION_ELOSS = 6   # MF=26 MT=528 LAW=8
TABLE_BREMS_ELOSS = 7        # MF=26 MT=527 LAW=8
TABLE_BREMS_SPECTRUM = 8     # MF=26 MT=527 LAW=1
SUBSHELL_BASE = 100          # + EADL designator d, from MT=533+d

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


def extract(per_z: dict[int, dict]) -> list[binfmt.Entry]:
    """per_z is readers.read_electroatomic output (eV, barns)."""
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
            energy, loss = window.clip(energy_ev * window.EV_TO_MEV,
                                       et_ev * window.EV_TO_MEV)
            if energy.size < 2:
                continue
            entries += binfmt.eloss_table(z, table_id, energy, loss)

        for mt, (e_inc_ev, dists) in sorted(data["spectrum"].items()):
            if mt != 527:
                continue
            e_inc = e_inc_ev * window.EV_TO_MEV
            # Clip over the incident grid (margin point kept each side);
            # each retained distribution is stored whole.
            e_inc_clipped, idx = window.clip(e_inc, np.arange(e_inc.size))
            kept = [
                (eout_ev * window.EV_TO_MEV, pdf_per_ev / window.EV_TO_MEV)
                for eout_ev, pdf_per_ev in (dists[int(i)] for i in idx)
            ]
            entries += binfmt.spectrum_table(
                z, TABLE_BREMS_SPECTRUM, e_inc_clipped, kept)
    return entries
