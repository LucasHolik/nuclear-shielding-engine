"""Container round-trip, determinism, validation and corruption rejection."""

import numpy as np
import pytest

from data_pipeline import binfmt, canonical


def _random_entries(rng: np.random.Generator) -> list[binfmt.Entry]:
    entries = []
    for z in rng.choice(np.arange(1, 101), size=5, replace=False):
        n = int(rng.integers(2, 400))
        energy = np.sort(rng.uniform(1e-4, 100.0, n))
        energy = np.unique(energy)
        sigma = rng.uniform(1e-12, 1e6, energy.size)
        entries += binfmt.xs_table(int(z), 1, energy, sigma)
        x = np.sort(rng.uniform(0.0, 1e9, 50))
        x = np.unique(x)
        entries += binfmt.factor_table(int(z), 7, x, rng.uniform(0, 90, x.size))
        entries += binfmt.vector_table(
            int(z), 3, rng.integers(1, 40, 7).astype(np.uint64)
        )
    return entries


def test_round_trip_bit_exact(tmp_path):
    rng = np.random.default_rng(20260706)
    entries = _random_entries(rng)
    path = tmp_path / "t.bin"
    sha = binfmt.write(path, entries)
    bf = binfmt.BinFile(path)
    assert bf.payload_sha256 == sha
    assert len(bf.arrays) == len(entries)
    for e in entries:
        got = bf.arrays[(e.z, e.table_id, e.component_id)]
        assert got.dtype == e.data.dtype
        assert got.tobytes() == e.data.tobytes()  # bitwise, not just equal


def test_write_is_deterministic(tmp_path):
    rng = np.random.default_rng(7)
    entries = _random_entries(rng)
    a, b = tmp_path / "a.bin", tmp_path / "b.bin"
    binfmt.write(a, entries)
    binfmt.write(b, list(reversed(entries)))  # input order must not matter
    assert a.read_bytes() == b.read_bytes()


def test_angular_table_round_trip(tmp_path):
    # Two isotropic-ish angular distributions over mu in [-1, 1] (Phase 7 E3,
    # kind `angular`, spec 2.7): same ragged layout as spectrum, mu domain.
    e_inc = np.array([0.01, 1.0])
    dists = [
        (np.array([-1.0, 0.0, 1.0]), np.array([0.4, 0.5, 0.6])),
        (np.array([-1.0, 1.0]), np.array([0.5, 0.5])),
    ]
    entries = binfmt.angular_table(1, 11, e_inc, dists)
    path = tmp_path / "ang.bin"
    binfmt.write(path, entries)
    bf = binfmt.BinFile(path)
    # Components 1/5/6/7 present with the ragged offsets, mu preserved bitwise.
    assert bf.has(1, 11, binfmt.COMP_E)
    off = bf.get(1, 11, binfmt.COMP_OFFSETS)
    assert list(off) == [0, 3, 5]
    mu = bf.get(1, 11, binfmt.COMP_EOUT)
    assert mu.tobytes() == np.concatenate([d[0] for d in dists]).tobytes()


def test_angular_table_rejects_mu_outside_domain():
    e_inc = np.array([1.0])
    dists = [(np.array([-1.0, 1.5]), np.array([0.5, 0.5]))]  # mu > 1
    with pytest.raises(ValueError, match="mu outside"):
        binfmt.angular_table(1, 11, e_inc, dists)


def test_duplicate_keys_rejected(tmp_path):
    e = np.array([1.0, 2.0])
    s = np.array([3.0, 4.0])
    entries = binfmt.xs_table(1, 1, e, s) + binfmt.xs_table(1, 1, e, s)
    with pytest.raises(ValueError, match="duplicate"):
        binfmt.write(tmp_path / "d.bin", entries)


@pytest.fixture
def valid_file(tmp_path):
    rng = np.random.default_rng(3)
    path = tmp_path / "v.bin"
    binfmt.write(path, _random_entries(rng))
    return path


def test_corrupt_magic_rejected(valid_file):
    blob = bytearray(valid_file.read_bytes())
    blob[0:4] = b"XXXX"
    valid_file.write_bytes(blob)
    with pytest.raises(binfmt.FormatError, match="magic"):
        binfmt.BinFile(valid_file)


def test_wrong_version_rejected(valid_file):
    blob = bytearray(valid_file.read_bytes())
    blob[4] = 99
    valid_file.write_bytes(blob)
    with pytest.raises(binfmt.FormatError, match="version"):
        binfmt.BinFile(valid_file)


def test_flipped_payload_byte_rejected(valid_file):
    blob = bytearray(valid_file.read_bytes())
    blob[-5] ^= 0xFF
    valid_file.write_bytes(blob)
    with pytest.raises(binfmt.FormatError, match="SHA-256"):
        binfmt.BinFile(valid_file)


def test_truncated_file_rejected(valid_file):
    blob = valid_file.read_bytes()
    valid_file.write_bytes(blob[: len(blob) - 16])
    with pytest.raises(binfmt.FormatError):
        binfmt.BinFile(valid_file)


def test_truncated_header_rejected(valid_file):
    valid_file.write_bytes(valid_file.read_bytes()[:40])
    with pytest.raises(binfmt.FormatError):
        binfmt.BinFile(valid_file)


# ---- table constructor invariants ----------------------------------------


def test_xs_table_accepts_edge_pair():
    e = np.array([1.0, 2.0, 2.0, 3.0])
    s = np.array([1.0, 1.0, 5.0, 4.0])
    entries = binfmt.xs_table(82, 1, e, s)
    logs = {c.component_id: c.data for c in entries}
    # EXACT ON PURPOSE (P1-D2). Both sides are computed in this process, so this
    # is a genuine claim about xs_table - that the log components are the
    # CORRECTLY ROUNDED logs of the value components (Phase 10 P5) and not
    # something else, np.log's included: ln 3 below is one of the values where
    # numpy's log returns the other neighbour on at least one host. The
    # committed-binary sites in test_committed_binaries.py make the same exact
    # claim about the stored bytes, and keep P1's tolerant np.log comparison
    # beside it; see tests/ulp.py.
    assert np.array_equal(logs[binfmt.COMP_LOG_E], canonical.log(e))
    assert np.array_equal(logs[binfmt.COMP_LOG_VALUE], canonical.log(s))


def test_xs_table_rejects_triple_duplicate():
    e = np.array([1.0, 2.0, 2.0, 2.0, 3.0])
    s = np.ones_like(e)
    with pytest.raises(ValueError, match="three or more"):
        binfmt.xs_table(1, 1, e, s)


def test_xs_table_rejects_decreasing_energy():
    with pytest.raises(ValueError, match="decreases"):
        binfmt.xs_table(1, 1, np.array([2.0, 1.0]), np.array([1.0, 1.0]))


def test_xs_table_rejects_zero_and_negative_sigma():
    e = np.array([1.0, 2.0])
    for bad in (np.array([0.0, 1.0]), np.array([1.0, -1.0])):
        with pytest.raises(ValueError, match="finite and > 0"):
            binfmt.xs_table(1, 1, e, bad)


def test_xs_table_rejects_nonfinite():
    e = np.array([1.0, 2.0])
    with pytest.raises(ValueError):
        binfmt.xs_table(1, 1, e, np.array([1.0, np.inf]))


def test_spectrum_table_offsets():
    e_inc = np.array([1.0, 2.0])
    dists = [
        (np.array([0.1, 0.5, 1.0]), np.array([1.0, 2.0, 0.5])),
        (np.array([0.1, 2.0]), np.array([0.7, 0.1])),
    ]
    entries = binfmt.spectrum_table(5, 8, e_inc, dists)
    comp = {c.component_id: c.data for c in entries}
    assert comp[binfmt.COMP_OFFSETS].tolist() == [0, 3, 5]
    assert comp[binfmt.COMP_EOUT].size == 5
    assert comp[binfmt.COMP_PDF].size == 5
