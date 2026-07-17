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
    return [
        Entry(z, table_id, COMP_E, energy_mev),
        Entry(z, table_id, COMP_VALUE, sigma_barns),
        Entry(z, table_id, COMP_LOG_E, np.log(energy_mev)),
        Entry(z, table_id, COMP_LOG_VALUE, np.log(sigma_barns)),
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
    """Write an NSDB file; returns the payload SHA-256 hex digest.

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

    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_suffix(path.suffix + ".tmp")
    with open(tmp, "wb") as f:
        f.write(header)
        f.write(toc)
        f.write(payload)
    tmp.replace(path)
    return digest.hex()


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
            (z, table_id, component_id, dtype, count, offset, reserved) = (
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
