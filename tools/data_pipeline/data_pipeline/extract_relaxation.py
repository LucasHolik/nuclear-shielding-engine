"""EADL (atomic relaxation) -> NSDB entries for relaxation.bin.

Table ids per docs/data_format.md section 3.3. Consumed from Phase 6
(fluorescence / Auger emission after photoelectric absorption).

Relaxation data is kept whole — binding and transition energies are not
window-clipped; the engine applies its own production cutoffs.
"""

from __future__ import annotations

import numpy as np

from . import binfmt, window

TABLE_DESIGNATORS = 1  # u64, ascending EADL subshell designators
TABLE_BINDING_ENERGY = 2  # f64 MeV, same order as table 1
TABLE_NUM_ELECTRONS = 3  # f64 occupancy, same order as table 1
TRANSITIONS_BASE = 100  # + designator d: transitions filling a d vacancy


def extract(per_z: dict[int, dict]) -> list[binfmt.Entry]:
    """per_z is readers.read_relaxation output (eV)."""
    entries: list[binfmt.Entry] = []
    for z in sorted(per_z):
        data = per_z[z]
        designators = np.asarray(data["subshells"], dtype=np.uint64)
        binding = (
            np.array(
                [data["binding_energy_eV"][int(d)] for d in designators],
                dtype=np.float64,
            )
            * window.EV_TO_MEV
        )
        occupancy = np.array(
            [data["num_electrons"][int(d)] for d in designators], dtype=np.float64
        )
        entries += binfmt.vector_table(z, TABLE_DESIGNATORS, designators)
        entries += binfmt.vector_table(z, TABLE_BINDING_ENERGY, binding)
        entries += binfmt.vector_table(z, TABLE_NUM_ELECTRONS, occupancy)

        for d, (secondary, tertiary, energy_ev, prob) in sorted(
            data["transitions"].items()
        ):
            table_id = TRANSITIONS_BASE + d
            energy = np.asarray(energy_ev, dtype=np.float64) * window.EV_TO_MEV
            prob = np.asarray(prob, dtype=np.float64)
            if not (np.all(np.isfinite(energy)) and np.all(np.isfinite(prob))):
                raise ValueError(f"Z={z} subshell {d}: non-finite transition")
            entries += [
                binfmt.Entry(z, table_id, 1, np.asarray(secondary, np.uint64)),
                binfmt.Entry(z, table_id, 2, np.asarray(tertiary, np.uint64)),
                binfmt.Entry(z, table_id, 3, energy),
                binfmt.Entry(z, table_id, 4, prob),
            ]
    return entries
