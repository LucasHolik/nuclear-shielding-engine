"""NSDB container: binary writer + Python reader.

Implements docs/data_format.md exactly — that document is the contract; this
module is one of its two implementations (the other is the C++ DataLibrary
in Phase 2). The container is generic: named little-endian arrays addressed
by (Z, table_id, component_id). It knows nothing about physics; adding a new
library or table kind never changes this module or the format version.

The reader exists so tests can round-trip (write -> read -> bitwise compare)
and so XCOM validation runs against the actual committed bytes rather than
the in-memory tables that produced them.
"""

from __future__ import annotations

import hashlib
import struct
from dataclasses import dataclass
from pathlib import Path

import numpy as np

from . import atomic, canonical

MAGIC = b"NSDB"
FORMAT_VERSION = 1
ENDIAN_MARKER = 0x01020304
HEADER_SIZE = 80
TOC_ENTRY_SIZE = 32

_HEADER_STRUCT = struct.Struct("<4sIIIQQQQ32s")
_TOC_STRUCT = struct.Struct("<HHHHQQQ")

DTYPE_F64 = 1
DTYPE_U64 = 2
_DTYPES = {DTYPE_F64: np.dtype("<f8"), DTYPE_U64: np.dtype("<u8")}

# Component ids (docs/data_format.md section 2)
COMP_E = 1  # energy / momentum-transfer grid
COMP_VALUE = 2  # cross section / factor / vector payload
COMP_LOG_E = 3
COMP_LOG_VALUE = 4
COMP_OFFSETS = 5  # spectrum tables: ragged offsets (u64)
COMP_EOUT = 6  # spectrum tables: concatenated outgoing-energy grids
COMP_PDF = 7  # spectrum tables: concatenated densities
# Neutron extension (docs/data_format.md sections 2.8-2.14)
COMP_THRESHOLD = 8  # xs_lin: scalar threshold index (u64)
COMP_SCALAR = 9  # scalar Q (xs_lin) / restriction energy U (evaporation)
COMP_N_DISCRETE = 10  # photon spectra: per-distribution line count (u64)
COMP_KALBACH_R = 11  # correlated: precompound fraction, parallel to 6
COMP_KALBACH_A = 12  # correlated: slope, parallel to 6
COMP_FRAME = 13  # scalar frame (u64): 1 = lab, 2 = centre-of-mass
COMP_INTERP = 14  # per-distribution ENDF INT code (u64)
COMP_MU_OFFSETS = 15  # tabulated_ae: second-level offsets (u64)
COMP_MU = 16  # tabulated_ae: concatenated mu grids
COMP_MU_PDF = 17  # tabulated_ae: concatenated mu densities/probabilities
COMP_MU_KIND = 18  # tabulated_ae: per-outgoing-point mu code (u64)
COMP_LINE_ENERGY = 19  # photon_lines: per-product line energy (MeV)
COMP_FLAGS = 20  # photon_lines: per-product flags (u64)

FRAME_LAB = 1
FRAME_CM = 2
# photon_lines flag bits
FLAG_CONTINUOUS = 1
FLAG_PRIMARY = 2


@dataclass(frozen=True)
class Entry:
    """One payload array. `data` must already be float64 or uint64."""

    z: int
    table_id: int
    component_id: int
    data: np.ndarray

    @property
    def dtype_code(self) -> int:
        if self.data.dtype == np.float64:
            return DTYPE_F64
        if self.data.dtype == np.uint64:
            return DTYPE_U64
        raise TypeError(f"unsupported dtype {self.data.dtype}")


class FormatError(RuntimeError):
    """Raised by the reader for any structurally invalid file."""


# --------------------------------------------------------------------------
# Table constructors: encode the per-kind component conventions of the spec.
# --------------------------------------------------------------------------


def _check_energy_grid(energy: np.ndarray, what: str) -> None:
    if energy.size < 2:
        raise ValueError(f"{what}: grid has {energy.size} points")
    if not np.all(np.isfinite(energy)) or energy[0] <= 0.0:
        raise ValueError(f"{what}: energies must be finite and positive")
    diff = np.diff(energy)
    if np.any(diff < 0):
        raise ValueError(f"{what}: energy grid decreases")
    # Duplicate edge pairs: exactly two equal consecutive energies.
    dup = np.flatnonzero(diff == 0)
    if dup.size and np.any(np.diff(dup) == 1):
        raise ValueError(f"{what}: three or more equal consecutive energies")


def xs_table(
    z: int, table_id: int, energy_mev: np.ndarray, sigma_barns: np.ndarray
) -> list[Entry]:
    """Cross-section table: E, sigma, ln E, ln sigma (spec section 2.1)."""
    energy_mev = np.ascontiguousarray(energy_mev, dtype=np.float64)
    sigma_barns = np.ascontiguousarray(sigma_barns, dtype=np.float64)
    what = f"Z={z} table={table_id}"
    if energy_mev.shape != sigma_barns.shape:
        raise ValueError(f"{what}: E and sigma lengths differ")
    _check_energy_grid(energy_mev, what)
    if not np.all(np.isfinite(sigma_barns)) or np.any(sigma_barns <= 0.0):
        raise ValueError(
            f"{what}: cross sections must be finite and > 0 (threshold "
            f"processes omit zero points; see spec section 2.1)"
        )
    # The CORRECTLY ROUNDED logs (spec section 2.1), not np.log's: this is the
    # one producer of every stored log in every binary, so this line is what
    # makes a rebuild on any platform reproduce the committed bytes (P5).
    return [
        Entry(z, table_id, COMP_E, energy_mev),
        Entry(z, table_id, COMP_VALUE, sigma_barns),
        Entry(z, table_id, COMP_LOG_E, canonical.log(energy_mev)),
        Entry(z, table_id, COMP_LOG_VALUE, canonical.log(sigma_barns)),
    ]


def stopping_table(
    z: int, table_id: int, energy_mev: np.ndarray, s_mev_barns: np.ndarray
) -> list[Entry]:
    """Stopping-power table (spec section 2.5): xs encoding, value column a
    stopping cross section in MeV·barns/atom. Same invariants as `xs`."""
    return xs_table(z, table_id, energy_mev, s_mev_barns)


def factor_table(
    z: int, table_id: int, x: np.ndarray, value: np.ndarray
) -> list[Entry]:
    """Momentum-transfer table: x, value; no logs (spec section 2.2)."""
    x = np.ascontiguousarray(x, dtype=np.float64)
    value = np.ascontiguousarray(value, dtype=np.float64)
    what = f"Z={z} table={table_id}"
    if x.shape != value.shape:
        raise ValueError(f"{what}: x and value lengths differ")
    if x.size < 2 or np.any(np.diff(x) <= 0) or x[0] < 0:
        raise ValueError(f"{what}: x grid must be strictly increasing, >= 0")
    if not np.all(np.isfinite(value)) or np.any(value < 0):
        raise ValueError(f"{what}: factor values must be finite, >= 0")
    return [Entry(z, table_id, COMP_E, x), Entry(z, table_id, COMP_VALUE, value)]


def eloss_table(
    z: int, table_id: int, energy_mev: np.ndarray, loss_mev: np.ndarray
) -> list[Entry]:
    """Energy-loss table: E, mean loss; lin-lin (spec section 2.3)."""
    energy_mev = np.ascontiguousarray(energy_mev, dtype=np.float64)
    loss_mev = np.ascontiguousarray(loss_mev, dtype=np.float64)
    what = f"Z={z} table={table_id}"
    if energy_mev.shape != loss_mev.shape:
        raise ValueError(f"{what}: E and loss lengths differ")
    _check_energy_grid(energy_mev, what)
    if not np.all(np.isfinite(loss_mev)) or np.any(loss_mev < 0):
        raise ValueError(f"{what}: energy losses must be finite, >= 0")
    return [
        Entry(z, table_id, COMP_E, energy_mev),
        Entry(z, table_id, COMP_VALUE, loss_mev),
    ]


def spectrum_table(
    z: int,
    table_id: int,
    e_inc_mev: np.ndarray,
    distributions: list[tuple[np.ndarray, np.ndarray]],
) -> list[Entry]:
    """Ragged spectrum family (spec section 2.4)."""
    e_inc_mev = np.ascontiguousarray(e_inc_mev, dtype=np.float64)
    what = f"Z={z} table={table_id}"
    if len(distributions) != e_inc_mev.size:
        raise ValueError(
            f"{what}: {len(distributions)} distributions for "
            f"{e_inc_mev.size} incident energies"
        )
    if e_inc_mev.size < 1 or np.any(np.diff(e_inc_mev) <= 0):
        raise ValueError(f"{what}: incident grid must be strictly increasing")
    offsets = np.zeros(e_inc_mev.size + 1, dtype=np.uint64)
    eout_parts, pdf_parts = [], []
    for i, (eout, pdf) in enumerate(distributions):
        eout = np.ascontiguousarray(eout, dtype=np.float64)
        pdf = np.ascontiguousarray(pdf, dtype=np.float64)
        if eout.shape != pdf.shape or eout.size < 2:
            raise ValueError(f"{what}: bad distribution {i}")
        if np.any(np.diff(eout) <= 0):
            raise ValueError(f"{what}: distribution {i} grid not increasing")
        if not (np.all(np.isfinite(pdf)) and np.all(pdf >= 0)):
            raise ValueError(f"{what}: distribution {i} has bad densities")
        offsets[i + 1] = offsets[i] + eout.size
        eout_parts.append(eout)
        pdf_parts.append(pdf)
    return [
        Entry(z, table_id, COMP_E, e_inc_mev),
        Entry(z, table_id, COMP_OFFSETS, offsets),
        Entry(z, table_id, COMP_EOUT, np.concatenate(eout_parts)),
        Entry(z, table_id, COMP_PDF, np.concatenate(pdf_parts)),
    ]


def angular_table(
    z: int,
    table_id: int,
    e_inc_mev: np.ndarray,
    distributions: list[tuple[np.ndarray, np.ndarray]],
) -> list[Entry]:
    """Ragged angular family (spec section 2.7): identical byte layout to a
    spectrum table, but the outgoing axis is mu = cos(theta) in [-1, 1] and the
    density is per unit mu. Shares the spectrum writer after a domain check —
    the same-layout/different-meaning idiom `stopping` uses over `xs`."""
    what = f"Z={z} table={table_id}"
    for i, (mu, _pdf) in enumerate(distributions):
        mu = np.asarray(mu, dtype=np.float64)
        if mu.size and (mu[0] < -1.0 - 1e-9 or mu[-1] > 1.0 + 1e-9):
            raise ValueError(f"{what}: distribution {i} mu outside [-1, 1]")
    return spectrum_table(z, table_id, e_inc_mev, distributions)


# --------------------------------------------------------------------------
# Neutron table constructors (docs/data_format.md sections 2.8-2.14).
# --------------------------------------------------------------------------

_VALID_INT = (1, 2, 5)  # ENDF INT codes occurring in the extracted subset


def _check_pair_grid(e: np.ndarray, what: str) -> None:
    """Pair-table grids are non-decreasing with at most duplicate pairs
    (value discontinuities, the xs edge-pair convention)."""
    diff = np.diff(e)
    if np.any(diff < 0):
        raise ValueError(f"{what}: energy grid decreases")
    dup = np.flatnonzero(diff == 0)
    if dup.size and np.any(np.diff(dup) == 1):
        raise ValueError(f"{what}: three+ equal energies")


def _u64_scalar(z: int, table_id: int, comp: int, value: int) -> Entry:
    return Entry(z, table_id, comp, np.array([value], dtype=np.uint64))


def _f64_scalar(z: int, table_id: int, comp: int, value: float) -> Entry:
    return Entry(z, table_id, comp, np.array([value], dtype=np.float64))


def grid_table(z: int, table_id: int, energy_mev: np.ndarray) -> list[Entry]:
    """Union energy grid (spec 2.8): strictly increasing, no edge pairs."""
    energy_mev = np.ascontiguousarray(energy_mev, dtype=np.float64)
    what = f"Z={z} table={table_id}"
    if energy_mev.size < 2 or not np.all(np.isfinite(energy_mev)):
        raise ValueError(f"{what}: bad grid")
    if energy_mev[0] <= 0.0 or np.any(np.diff(energy_mev) <= 0):
        raise ValueError(f"{what}: grid must be positive, strictly increasing")
    return [Entry(z, table_id, COMP_E, energy_mev)]


def xs_lin_table(
    z: int,
    table_id: int,
    grid_len: int,
    threshold_index: int,
    sigma_barns: np.ndarray,
    q_mev: float | None = None,
) -> list[Entry]:
    """Cross section on the union grid (spec 2.9): lin-lin, sigma >= 0."""
    sigma_barns = np.ascontiguousarray(sigma_barns, dtype=np.float64)
    what = f"Z={z} table={table_id}"
    if threshold_index < 0 or threshold_index + sigma_barns.size != grid_len:
        raise ValueError(f"{what}: sigma length does not fit the grid")
    if not np.all(np.isfinite(sigma_barns)) or np.any(sigma_barns < 0.0):
        raise ValueError(f"{what}: sigma must be finite and >= 0")
    entries = [
        Entry(z, table_id, COMP_VALUE, sigma_barns),
        _u64_scalar(z, table_id, COMP_THRESHOLD, threshold_index),
    ]
    if q_mev is not None:
        entries.append(_f64_scalar(z, table_id, COMP_SCALAR, q_mev))
    return entries


def pair_table(
    z: int,
    table_id: int,
    e_mev: np.ndarray,
    value: np.ndarray,
    interpolation: int,
    *,
    frame: int | None = None,
    scalar: float | None = None,
) -> list[Entry]:
    """Interpolated (E, value) pair table (spec 2.10); also carries the
    evaporation-law parameters when `scalar` (U, MeV) and `frame` are given."""
    e_mev = np.ascontiguousarray(e_mev, dtype=np.float64)
    value = np.ascontiguousarray(value, dtype=np.float64)
    what = f"Z={z} table={table_id}"
    if e_mev.shape != value.shape or e_mev.size < 2:
        raise ValueError(f"{what}: bad pair table")
    _check_pair_grid(e_mev, what)
    if not np.all(np.isfinite(value)) or np.any(value < 0):
        raise ValueError(f"{what}: values must be finite, >= 0")
    if interpolation not in _VALID_INT:
        raise ValueError(f"{what}: interpolation code {interpolation}")
    entries = [
        Entry(z, table_id, COMP_E, e_mev),
        Entry(z, table_id, COMP_VALUE, value),
        _u64_scalar(z, table_id, COMP_INTERP, interpolation),
    ]
    if frame is not None:
        entries.append(_u64_scalar(z, table_id, COMP_FRAME, frame))
    if scalar is not None:
        entries.append(_f64_scalar(z, table_id, COMP_SCALAR, scalar))
    return entries


def _ragged(
    z: int,
    table_id: int,
    e_inc_mev: np.ndarray,
    dists: list[tuple[np.ndarray, np.ndarray]],
    what: str,
    *,
    increasing_outgoing: bool = True,
):
    """Shared first-level ragged validation/assembly -> (entries, offsets).

    Neutron incident grids are non-decreasing: an exactly-equal consecutive
    pair carries a distribution discontinuity (below/above, the angular
    sibling of the xs edge-pair convention); three or more equal energies
    never occur (spec 3.4)."""
    e_inc_mev = np.ascontiguousarray(e_inc_mev, dtype=np.float64)
    if len(dists) != e_inc_mev.size or e_inc_mev.size < 1:
        raise ValueError(f"{what}: distribution count mismatch")
    diff = np.diff(e_inc_mev)
    if np.any(diff < 0):
        raise ValueError(f"{what}: incident grid decreases")
    dup = np.flatnonzero(diff == 0)
    if dup.size and np.any(np.diff(dup) == 1):
        raise ValueError(f"{what}: three+ equal incident energies")
    offsets = np.zeros(e_inc_mev.size + 1, dtype=np.uint64)
    outs, pdfs = [], []
    for i, (out, pdf) in enumerate(dists):
        out = np.ascontiguousarray(out, dtype=np.float64)
        pdf = np.ascontiguousarray(pdf, dtype=np.float64)
        if out.shape != pdf.shape or out.size < 1:
            raise ValueError(f"{what}: bad distribution {i}")
        if increasing_outgoing and np.any(np.diff(out) <= 0):
            raise ValueError(f"{what}: distribution {i} grid not increasing")
        if not (np.all(np.isfinite(pdf)) and np.all(pdf >= 0)):
            raise ValueError(f"{what}: distribution {i} has bad densities")
        offsets[i + 1] = offsets[i] + out.size
        outs.append(out)
        pdfs.append(pdf)
    entries = [
        Entry(z, table_id, COMP_E, e_inc_mev),
        Entry(z, table_id, COMP_OFFSETS, offsets),
        Entry(z, table_id, COMP_EOUT, np.concatenate(outs)),
        Entry(z, table_id, COMP_PDF, np.concatenate(pdfs)),
    ]
    return entries, offsets


def _interp_entry(z, table_id, codes, what) -> Entry:
    codes = np.asarray(codes, dtype=np.uint64)
    if not all(int(c) in _VALID_INT for c in codes):
        raise ValueError(f"{what}: interpolation codes {set(codes.tolist())}")
    return Entry(z, table_id, COMP_INTERP, codes)


def neutron_spectrum_table(
    z: int,
    table_id: int,
    e_inc_mev: np.ndarray,
    dists: list[tuple[np.ndarray, np.ndarray, int, int]],
    frame: int,
) -> list[Entry]:
    """Neutron-use spectrum (spec 2.12): (eout, pdf, INT, n_discrete) per
    incident energy. n_discrete > 0 is the photon-spectrum line prefix."""
    what = f"Z={z} table={table_id}"
    n_disc = np.asarray([d[3] for d in dists], dtype=np.uint64)
    # Validate segment-wise monotonicity: line prefix and continuum
    # separately (spec 2.12).
    for i, (out, pdf, _code, nd) in enumerate(dists):
        out = np.asarray(out)
        # Line-prefix entries are unordered (stored as evaluated); only
        # the continuum segment must be an increasing grid.
        if out.size > nd + 1 and np.any(np.diff(out[nd:]) <= 0):
            raise ValueError(f"{what}: dist {i} continuum not increasing")
    entries, _ = _ragged(
        z,
        table_id,
        e_inc_mev,
        [(d[0], d[1]) for d in dists],
        what,
        increasing_outgoing=False,
    )
    entries.append(_interp_entry(z, table_id, [d[2] for d in dists], what))
    entries.append(_u64_scalar(z, table_id, COMP_FRAME, frame))
    if np.any(n_disc > 0):
        entries.append(Entry(z, table_id, COMP_N_DISCRETE, n_disc))
    return entries


def correlated_table(
    z: int,
    table_id: int,
    e_inc_mev: np.ndarray,
    dists: list[tuple[np.ndarray, np.ndarray, int, np.ndarray, np.ndarray]],
) -> list[Entry]:
    """Kalbach-Mann energy-angle (spec 2.11): (eout, pdf, INT, r, a) per
    incident energy; always centre-of-mass."""
    what = f"Z={z} table={table_id}"
    entries, _ = _ragged(z, table_id, e_inc_mev, [(d[0], d[1]) for d in dists], what)
    r = np.concatenate([np.asarray(d[3], dtype=np.float64) for d in dists])
    a = np.concatenate([np.asarray(d[4], dtype=np.float64) for d in dists])
    n_out = sum(len(d[0]) for d in dists)
    if r.size != n_out or a.size != n_out:
        raise ValueError(f"{what}: r/a not parallel to eout")
    if not np.all(np.isfinite(r)) or np.any(r < 0) or np.any(r > 1):
        raise ValueError(f"{what}: Kalbach r outside [0, 1]")
    if not np.all(np.isfinite(a)):
        raise ValueError(f"{what}: non-finite Kalbach a")
    entries.append(Entry(z, table_id, COMP_KALBACH_R, r))
    entries.append(Entry(z, table_id, COMP_KALBACH_A, a))
    entries.append(_interp_entry(z, table_id, [d[2] for d in dists], what))
    entries.append(_u64_scalar(z, table_id, COMP_FRAME, FRAME_CM))
    return entries


def tabulated_ae_table(
    z: int,
    table_id: int,
    e_inc_mev: np.ndarray,
    dists: list[tuple[np.ndarray, np.ndarray, int, list]],
    frame: int,
) -> list[Entry]:
    """Tabulated energy-angle (spec 2.13): (eout, pdf, INT, mu_tables) per
    incident energy; each mu table is (mu, pdf_or_prob, code) with code 0 =
    discrete cosines."""
    what = f"Z={z} table={table_id}"
    entries, _ = _ragged(z, table_id, e_inc_mev, [(d[0], d[1]) for d in dists], what)
    entries.append(_interp_entry(z, table_id, [d[2] for d in dists], what))
    entries.append(_u64_scalar(z, table_id, COMP_FRAME, frame))

    mu_offsets = [0]
    mu_parts, mu_pdf_parts, mu_kinds = [], [], []
    for i, (out, _pdf, _code, mu_tables) in enumerate(dists):
        if len(mu_tables) != len(out):
            raise ValueError(f"{what}: dist {i} mu tables not per eout point")
        for j, (mu, p, code) in enumerate(mu_tables):
            mu = np.ascontiguousarray(mu, dtype=np.float64)
            p = np.ascontiguousarray(p, dtype=np.float64)
            if mu.shape != p.shape or mu.size < 1:
                raise ValueError(f"{what}: dist {i} mu[{j}] bad shape")
            if mu[0] < -1.0 - 1e-9 or mu[-1] > 1.0 + 1e-9:
                raise ValueError(f"{what}: dist {i} mu[{j}] outside [-1, 1]")
            if np.any(np.diff(mu) < 0):
                raise ValueError(f"{what}: dist {i} mu[{j}] decreasing")
            if not (np.all(np.isfinite(p)) and np.all(p >= 0)):
                raise ValueError(f"{what}: dist {i} mu[{j}] bad densities")
            if code != 0 and code not in _VALID_INT:
                raise ValueError(f"{what}: dist {i} mu[{j}] code {code}")
            mu_offsets.append(mu_offsets[-1] + mu.size)
            mu_parts.append(mu)
            mu_pdf_parts.append(p)
            mu_kinds.append(code)
    entries.append(
        Entry(z, table_id, COMP_MU_OFFSETS, np.asarray(mu_offsets, np.uint64))
    )
    entries.append(Entry(z, table_id, COMP_MU, np.concatenate(mu_parts)))
    entries.append(Entry(z, table_id, COMP_MU_PDF, np.concatenate(mu_pdf_parts)))
    entries.append(Entry(z, table_id, COMP_MU_KIND, np.asarray(mu_kinds, np.uint64)))
    return entries


def photon_lines_table(
    z: int,
    table_id: int,
    products: list[dict],
) -> list[Entry]:
    """Photon-production directory (spec 2.14). Each product dict carries
    'yield' (e_mev, value, INT), 'flags' (FLAG_*), 'line_energy_mev'."""
    what = f"Z={z} table={table_id}"
    if not products:
        raise ValueError(f"{what}: no products")
    offsets = [0]
    e_parts, y_parts, codes, lines, flags = [], [], [], [], []
    n_continuous = 0
    for i, p in enumerate(products):
        e, y, code = p["yield"]
        e = np.ascontiguousarray(e, dtype=np.float64)
        y = np.ascontiguousarray(y, dtype=np.float64)
        if e.shape != y.shape or e.size < 2:
            raise ValueError(f"{what}: product {i} bad yield grid")
        _check_pair_grid(e, f"{what}: product {i}")
        if not np.all(np.isfinite(y)) or np.any(y < 0):
            raise ValueError(f"{what}: product {i} bad yield values")
        if code not in _VALID_INT:
            raise ValueError(f"{what}: product {i} yield code {code}")
        offsets.append(offsets[-1] + e.size)
        e_parts.append(e)
        y_parts.append(y)
        codes.append(code)
        lines.append(p["line_energy_mev"])
        flags.append(p["flags"])
        if p["flags"] & FLAG_CONTINUOUS:
            n_continuous += 1
    if n_continuous > 1:
        raise ValueError(f"{what}: {n_continuous} continuous photon products")
    return [
        Entry(z, table_id, COMP_OFFSETS, np.asarray(offsets, np.uint64)),
        Entry(z, table_id, COMP_EOUT, np.concatenate(e_parts)),
        Entry(z, table_id, COMP_PDF, np.concatenate(y_parts)),
        Entry(z, table_id, COMP_INTERP, np.asarray(codes, np.uint64)),
        Entry(z, table_id, COMP_LINE_ENERGY, np.asarray(lines, np.float64)),
        Entry(z, table_id, COMP_FLAGS, np.asarray(flags, np.uint64)),
    ]


def neutron_angular_table(
    z: int,
    table_id: int,
    e_inc_mev: np.ndarray,
    dists: list[tuple[np.ndarray, np.ndarray, int]],
    frame: int,
) -> list[Entry]:
    """Neutron angular table: the `angular` kind (spec 2.7) plus the frame
    scalar and per-distribution interpolation codes (spec 3.4)."""
    what = f"Z={z} table={table_id}"
    for i, (mu, _pdf, _code) in enumerate(dists):
        mu = np.asarray(mu, dtype=np.float64)
        if mu.size and (mu[0] < -1.0 - 1e-9 or mu[-1] > 1.0 + 1e-9):
            raise ValueError(f"{what}: distribution {i} mu outside [-1, 1]")
    entries, _ = _ragged(z, table_id, e_inc_mev, [(d[0], d[1]) for d in dists], what)
    entries.append(_interp_entry(z, table_id, [d[2] for d in dists], what))
    entries.append(_u64_scalar(z, table_id, COMP_FRAME, frame))
    return entries


def vector_table(z: int, table_id: int, values: np.ndarray) -> list[Entry]:
    """Single bare array under component 2 (spec section 2.6)."""
    values = np.ascontiguousarray(values)
    if values.dtype not in (np.dtype(np.float64), np.dtype(np.uint64)):
        raise TypeError(f"vector table dtype {values.dtype} unsupported")
    if values.dtype == np.float64 and not np.all(np.isfinite(values)):
        raise ValueError(f"Z={z} table={table_id}: non-finite values")
    return [Entry(z, table_id, COMP_VALUE, values)]


# --------------------------------------------------------------------------
# Writer
# --------------------------------------------------------------------------


def write(path: Path, entries: list[Entry]) -> str:
    """Write an NSDB file whole (data_pipeline/atomic.py); returns the payload
    SHA-256 hex digest."""
    data, sha = encode(entries)
    atomic.write_file(Path(path), data)
    return sha


def encode(entries: list[Entry]) -> tuple[bytes, str]:
    """An NSDB file's bytes and its payload SHA-256 hex digest.

    Output is deterministic: entries are sorted by (z, table_id,
    component_id) and laid out contiguously, so identical inputs yield
    identical bytes.
    """
    entries = sorted(entries, key=lambda e: (e.z, e.table_id, e.component_id))
    keys = [(e.z, e.table_id, e.component_id) for e in entries]
    if len(set(keys)) != len(keys):
        dupes = sorted({k for k in keys if keys.count(k) > 1})
        raise ValueError(f"duplicate TOC keys: {dupes[:5]}")

    payload_parts = []
    toc = bytearray()
    offset = 0
    for e in entries:
        data = np.ascontiguousarray(e.data)
        if data.ndim != 1:
            raise ValueError("entries must be 1-D arrays")
        raw = data.astype(data.dtype.newbyteorder("<"), copy=False).tobytes()
        assert offset % 8 == 0 and len(raw) % 8 == 0
        toc += _TOC_STRUCT.pack(
            e.z, e.table_id, e.component_id, e.dtype_code, data.size, offset, 0
        )
        payload_parts.append(raw)
        offset += len(raw)

    payload = b"".join(payload_parts)
    digest = hashlib.sha256(payload).digest()
    payload_offset = HEADER_SIZE + len(toc)
    header = _HEADER_STRUCT.pack(
        MAGIC,
        FORMAT_VERSION,
        ENDIAN_MARKER,
        HEADER_SIZE,
        HEADER_SIZE,
        len(entries),
        payload_offset,
        len(payload),
        digest,
    )

    return b"".join((header, toc, payload)), digest.hex()


# --------------------------------------------------------------------------
# Reader
# --------------------------------------------------------------------------


class BinFile:
    """Read-only view of an NSDB file, fully validated on open."""

    def __init__(self, path: Path):
        self.path = Path(path)
        blob = self.path.read_bytes()
        if len(blob) < HEADER_SIZE:
            raise FormatError(f"{path}: shorter than the header")
        (
            magic,
            version,
            endian,
            header_size,
            toc_offset,
            toc_count,
            payload_offset,
            payload_length,
            digest,
        ) = _HEADER_STRUCT.unpack_from(blob)
        if magic != MAGIC:
            raise FormatError(f"{path}: bad magic {magic!r}")
        if version != FORMAT_VERSION:
            raise FormatError(
                f"{path}: format version {version}, expected {FORMAT_VERSION}"
            )
        if endian != ENDIAN_MARKER:
            raise FormatError(f"{path}: bad endianness marker {endian:#x}")
        if header_size != HEADER_SIZE or toc_offset != HEADER_SIZE:
            raise FormatError(f"{path}: unexpected header/TOC layout")
        toc_end = toc_offset + toc_count * TOC_ENTRY_SIZE
        if toc_end > len(blob) or payload_offset != toc_end:
            raise FormatError(f"{path}: TOC does not fit / payload misplaced")
        if payload_offset % 8 != 0:
            raise FormatError(f"{path}: payload offset not 8-byte aligned")
        if payload_offset + payload_length != len(blob):
            raise FormatError(f"{path}: file length does not match header")
        payload = blob[payload_offset:]
        if hashlib.sha256(payload).digest() != digest:
            raise FormatError(f"{path}: payload SHA-256 mismatch (corrupt file)")
        self.payload_sha256 = digest.hex()

        self.arrays: dict[tuple[int, int, int], np.ndarray] = {}
        prev_key = None
        for i in range(toc_count):
            (z, table_id, component_id, dtype, count, offset, _reserved) = (
                _TOC_STRUCT.unpack_from(blob, toc_offset + i * TOC_ENTRY_SIZE)
            )
            key = (z, table_id, component_id)
            if prev_key is not None and key <= prev_key:
                raise FormatError(f"{path}: TOC not sorted at entry {i}")
            prev_key = key
            if dtype not in _DTYPES:
                raise FormatError(f"{path}: unknown dtype {dtype} at entry {i}")
            if offset % 8 != 0:
                raise FormatError(f"{path}: unaligned array at entry {i}")
            end = offset + count * 8
            if end > payload_length:
                raise FormatError(f"{path}: entry {i} extends past payload")
            self.arrays[key] = np.frombuffer(
                payload, dtype=_DTYPES[dtype], count=count, offset=offset
            )

    # -- convenience accessors -------------------------------------------

    def elements(self) -> list[int]:
        return sorted({z for (z, _, _) in self.arrays if z > 0})

    def tables(self, z: int) -> list[int]:
        return sorted({t for (zz, t, _) in self.arrays if zz == z})

    def get(self, z: int, table_id: int, component_id: int) -> np.ndarray:
        return self.arrays[(z, table_id, component_id)]

    def has(self, z: int, table_id: int, component_id: int = COMP_E) -> bool:
        return (z, table_id, component_id) in self.arrays

    def xs(self, z: int, table_id: int):
        """(E, sigma, ln E, ln sigma) of a cross-section table."""
        return (
            self.get(z, table_id, COMP_E),
            self.get(z, table_id, COMP_VALUE),
            self.get(z, table_id, COMP_LOG_E),
            self.get(z, table_id, COMP_LOG_VALUE),
        )
