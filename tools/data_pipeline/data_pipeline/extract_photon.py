"""EPDL (photoatomic) -> canonical tables -> NSDB entries for photon.bin.

Table ids per docs/data_format.md section 3.1. Only evaluated tables are
extracted: derived/duplicate reactions (MT=501 grand total, MT=516 pair sum)
are deliberately skipped — totals are the engine's job via summation, and
Phase 0 ships faithful evaluated data only.
"""

from __future__ import annotations

from . import binfmt, window

TABLE_PHOTOELECTRIC = 1   # MT=522, photoionisation total
TABLE_INCOHERENT = 2      # MT=504
TABLE_COHERENT = 3        # MT=502
TABLE_PAIR_NUCLEAR = 4    # MT=517
TABLE_PAIR_ELECTRON = 5   # MT=515 (triplet)
TABLE_INCOHERENT_SF = 6   # MF=27 MT=504, S(x,Z)
TABLE_COHERENT_FF = 7     # MF=27 MT=502, F(x,Z)
SUBSHELL_BASE = 100       # + EADL designator d, from MT=533+d

_XS_TABLE_FOR_MT = {
    522: TABLE_PHOTOELECTRIC,
    504: TABLE_INCOHERENT,
    502: TABLE_COHERENT,
    517: TABLE_PAIR_NUCLEAR,
    515: TABLE_PAIR_ELECTRON,
}
_FACTOR_TABLE_FOR_MT = {
    504: TABLE_INCOHERENT_SF,
    502: TABLE_COHERENT_FF,
}

# Photoionisation subshell MTs: 534 (K) .. 572 (Q3); designator = MT - 533.
_SUBSHELL_MT_LO, _SUBSHELL_MT_HI = 534, 572


def _table_for_mt(mt: int) -> int | None:
    if mt in _XS_TABLE_FOR_MT:
        return _XS_TABLE_FOR_MT[mt]
    if _SUBSHELL_MT_LO <= mt <= _SUBSHELL_MT_HI:
        return SUBSHELL_BASE + (mt - 533)
    return None


def extract(per_z: dict[int, dict]) -> list[binfmt.Entry]:
    """per_z is readers.read_photoatomic output (eV, barns, inverse Å)."""
    entries: list[binfmt.Entry] = []
    for z in sorted(per_z):
        data = per_z[z]
        for mt, (energy_ev, sigma) in sorted(data["xs"].items()):
            table_id = _table_for_mt(mt)
            if table_id is None:
                continue
            energy = energy_ev * window.EV_TO_MEV
            energy, sigma = window.collapse_duplicate_points(energy, sigma)
            energy, sigma = window.strip_zeros(energy, sigma)
            energy, sigma = window.clip(energy, sigma)
            if energy.size < 2:
                continue  # entirely outside the transport window
            entries += binfmt.xs_table(z, table_id, energy, sigma)
        for mt, (x, value) in sorted(data["factor"].items()):
            table_id = _FACTOR_TABLE_FOR_MT.get(mt)
            if table_id is None:
                continue  # anomalous scattering factors: not a v1 input
            entries += binfmt.factor_table(z, table_id, x, value)
    return entries
