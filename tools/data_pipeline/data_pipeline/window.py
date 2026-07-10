"""Shared table policies: transport-window clipping and zero stripping.

Every energy-gridded table is clipped to the transport window
100 eV – 100 MeV, keeping one grid point *outside* each end where the source
grid allows, so in-window interpolation never sees a table boundary. The
window is deliberately wider than the engine's transport window
(~1 keV – 20 MeV); see docs/data_format.md section 4.

Threshold processes are represented by *absence* below threshold, never by
stored zeros (whose logarithm the format cannot hold): `strip_zeros`
removes the zero-valued points evaluations place at thresholds and rejects
zeros anywhere else.

Momentum-transfer grids (form factors) and relaxation data are not energy
grids and are not clipped.
"""

from __future__ import annotations

import numpy as np

# MeV. Module-level constants: this is *the* window; changing it is a
# policy change that regenerates every binary.
WINDOW_LO = 1.0e-4
WINDOW_HI = 100.0

# Evaluations are in eV; the fixed internal unit is MeV. Converted exactly
# once, in the extract_* modules.
EV_TO_MEV = 1.0e-6


def clip(
    energy: np.ndarray,
    *values: np.ndarray,
    lo: float = WINDOW_LO,
    hi: float = WINDOW_HI,
):
    """Clip parallel arrays to the window, keeping one point outside each end.

    `energy` must be non-decreasing (duplicate edge pairs allowed). Returns
    the clipped (energy, *values) tuple. Arrays entirely outside the window
    come back empty.
    """
    energy = np.asarray(energy)
    if energy.size == 0 or energy[-1] < lo or energy[0] > hi:
        return (energy[:0],) + tuple(np.asarray(v)[:0] for v in values)

    # First index with E >= lo, then step one back for the outside margin
    # point (this also keeps both members of a duplicate pair sitting
    # exactly at the cut).
    start = int(np.searchsorted(energy, lo, side="left"))
    if start > 0:
        start -= 1

    # One past the last index with E <= hi, then one more for the margin.
    stop = int(np.searchsorted(energy, hi, side="right"))
    if stop < energy.size:
        stop += 1

    return (energy[start:stop],) + tuple(np.asarray(v)[start:stop] for v in values)


def collapse_duplicate_points(energy: np.ndarray, value: np.ndarray):
    """Drop consecutive points identical in BOTH energy and value.

    EPDL merged (total) grids occasionally carry a redundant copy of an
    above-edge point, producing energy triples like (E, E, E) with values
    (below, above, above). Removing the exact duplicates is lossless and
    restores the edge-pair convention. Points that share an energy but
    *differ* in value — real absorption-edge pairs — are never touched.
    """
    energy = np.asarray(energy)
    value = np.asarray(value)
    keep = np.ones(energy.size, dtype=bool)
    keep[1:] = (np.diff(energy) != 0.0) | (np.diff(value) != 0.0)
    return energy[keep], value[keep]


def strip_zeros(energy: np.ndarray, value: np.ndarray):
    """Drop zero-valued boundary points (threshold representation).

    Zeros may only appear as a contiguous run at either end of the table
    (evaluations tabulate sigma = 0 at a reaction threshold); a zero in the
    interior of a cross-section table is a data error and raises.
    """
    energy = np.asarray(energy)
    value = np.asarray(value)
    nonzero = np.flatnonzero(value != 0.0)
    if nonzero.size == 0:
        return energy[:0], value[:0]
    lo, hi = int(nonzero[0]), int(nonzero[-1]) + 1
    if np.any(value[lo:hi] == 0.0):
        raise ValueError("zero cross section in the interior of a table")
    return energy[lo:hi], value[lo:hi]
