"""Round-trip + determinism for neutron.bin (N1.5, the writer-pinning gate).

Needs openmc and the extracted ENDF/B-VIII.0 HDF5 subset (skipped
otherwise). Every committed array for the sampled nuclides must equal the
freshly re-extracted source arrays exactly — bitwise, after the one
documented eV -> MeV conversion.

AND EXACT IS THE RIGHT ASSERTION HERE, unlike the two committed-log sites in
`test_committed_binaries.py` that P1 made tolerant (P1-D5). The reason is that
no neutron array is derived from a transcendental: `binfmt.xs_table` is the
SINGLE producer of log arrays in this pipeline — the only `np.log` in
`binfmt.py` at all — and neutron extraction never calls it, building instead
from `xs_lin_table`, `grid_table`, `vector_table`, `pair_table`,
`neutron_angular_table`, `correlated_table`, `tabulated_ae_table`,
`neutron_spectrum_table` and `photon_lines_table`, none of which computes one.
`extract_neutron.py`'s one power site, `(awr/(awr + 1.0)) ** 2` at line 109,
is a correctly-rounded multiplication and is used only to validate the stored
LevelInelastic parameters — it never reaches a stored array. Everything else
on the path is IEEE-754 +, -, * and /, which are correctly rounded and so
identical on every platform. If a future neutron table acquires a stored log,
these two assertions become `ulp.assert_log_agrees` for that component and
this paragraph is what needs revisiting.
"""

import json

import numpy as np
import pytest

from data_pipeline import binfmt, extract_neutron, readers

SAMPLED = ["H1", "B10", "Al27", "Fe56", "Pb208"]


@pytest.fixture(scope="module")
def committed(neutron_processed):
    return binfmt.BinFile(neutron_processed / "neutron.bin")


@pytest.fixture(scope="module")
def committed_thermal(neutron_processed):
    return binfmt.BinFile(neutron_processed / "neutron_thermal.bin")


def _index_of(committed, za: int) -> int:
    table = committed.get(0, extract_neutron.DIR_ZA, binfmt.COMP_VALUE)
    return int(np.flatnonzero(table.astype(np.int64) == za)[0]) + 1


@pytest.mark.parametrize("name", SAMPLED)
def test_nuclide_roundtrip_bitwise(name, neutron_lib_dir, committed):
    raw = readers.read_incident_neutron(neutron_lib_dir / "neutron" / f"{name}.h5")
    abundance = {name: 0.5}  # arbitrary; directory not compared here
    entries, _thermal, _stats = extract_neutron.extract([raw], abundance, [])
    index = _index_of(committed, raw["ZA"])
    fresh = {(e.table_id, e.component_id): e.data for e in entries if e.z == 1}
    stored = {(t, c): arr for (z, t, c), arr in committed.arrays.items() if z == index}
    assert set(fresh) == set(stored), name
    for key in sorted(fresh):
        a, b = np.asarray(fresh[key]), stored[key]
        assert a.dtype == b.dtype and a.shape == b.shape, (name, key)
        # Exact by right, not by oversight — see the module docstring (P1-D5).
        assert np.array_equal(a, b), (name, key)


def test_thermal_roundtrip_bitwise(neutron_lib_dir, committed_thermal):
    for name in sorted(extract_neutron.THERMAL_LAW_IDS):
        raw = readers.read_thermal(neutron_lib_dir / "thermal" / f"{name}.h5")
        _n, entries, _stats = extract_neutron.extract([], {}, [raw])
        law_index = sorted(extract_neutron.THERMAL_LAW_IDS).index(name) + 1
        fresh = {(e.table_id, e.component_id): e.data for e in entries if e.z == 1}
        stored = {
            (t, c): arr
            for (z, t, c), arr in committed_thermal.arrays.items()
            if z == law_index
        }
        assert set(fresh) == set(stored), name
        for key in sorted(fresh):
            # Exact by right, as above (P1-D5).
            assert np.array_equal(np.asarray(fresh[key]), stored[key]), (
                name,
                key,
            )


def test_neutron_build_is_deterministic(neutron_lib_dir, neutron_processed, tmp_path):
    """Full rebuild reproduces the committed payload hashes — identical
    inputs, identical bytes (and re-pins the committed binaries to the
    current extraction code, the photon determinism idiom)."""
    rows = []
    for symbol in extract_neutron.subset_elements():
        rows += readers.natural_isotopes(symbol)
    rows.sort(key=lambda r: (r[1], r[2]))
    nuclides = [
        readers.read_incident_neutron(neutron_lib_dir / "neutron" / f"{n}.h5")
        for n, *_ in rows
    ]
    thermal = [
        readers.read_thermal(neutron_lib_dir / "thermal" / f"{n}.h5")
        for n in sorted(extract_neutron.THERMAL_LAW_IDS)
    ]
    abundances = {n: ab for n, _z, _a, ab in rows}
    entries, thermal_entries, _ = extract_neutron.extract(nuclides, abundances, thermal)
    sha_n = binfmt.write(tmp_path / "n.bin", entries)
    sha_t = binfmt.write(tmp_path / "t.bin", thermal_entries)
    for name, sha in (("neutron", sha_n), ("neutron_thermal", sha_t)):
        man = json.loads(
            (neutron_processed / f"{name}.json").read_text(encoding="utf-8")
        )
        assert sha == man["payload_sha256"], (
            f"rebuild does not reproduce the committed {name}.bin — "
            "regenerate and recommit (python -m data_pipeline build-neutron)"
        )
