"""Build determinism: identical inputs -> identical payload bytes.

Needs the raw EPICS2017 files (skipped otherwise), so this runs in full
pipeline environments, not in minimal offline CI. The committed-hash check
also pins the committed binaries to the current pipeline code: if extraction
logic changes, this fails until the binaries are regenerated and
recommitted — by design.

SINCE PHASE 10 P5 THIS HOLDS ON EVERY PLATFORM, not only the one that built
the binaries: every number a writer stores is defined by a standard
(data_pipeline/canonical.py), so a rebuild anywhere reproduces the committed
payload hashes. Before P5 these cases could only pass on Linux x86-64, and on
macOS arm64 the photon one failed exactly as Phase 10 P1-D6 predicted. The
exact offline check in test_committed_binaries.py proves the stored logs are
canonical without raw data; these prove the whole payload is what the writers
produce from the pinned inputs, on this host.

One case per library, because each has its own arithmetic: photon's is the
stored logs, electron's adds the derived stopping VALUES (log-log
interpolation and trapezoid integrals, stopping.py), and relaxation's has no
arithmetic beyond a unit conversion - its hash never moved at P5, and this is
what keeps checking that it does not.
"""

import json

import pytest

from data_pipeline import (
    binfmt,
    extract_electron,
    extract_photon,
    extract_relaxation,
    readers,
)


def _committed_sha(processed_dir, name: str) -> str:
    manifest = (processed_dir / f"{name}.json").read_text(encoding="utf-8")
    return json.loads(manifest)["payload_sha256"]


def _remedy(name: str) -> str:
    return (
        f"rebuild does not reproduce the committed {name}.bin — regenerate "
        "and recommit the binaries (python -m data_pipeline build-epics, then "
        "emit-header and validate). If the pipeline code did NOT change, this "
        "is a platform difference reaching the bytes: see "
        "tests/test_canonical_arithmetic.py and plan.txt Phase 10 P5."
    )


@pytest.fixture(scope="module")
def relaxation_raw(raw_dir):
    return readers.read_relaxation(raw_dir / "EADL2017.ALL")


def test_photon_build_is_deterministic(raw_dir, processed_dir, tmp_path):
    per_z = readers.read_photoatomic(raw_dir / "EPDL2017.ALL")
    sha_a = binfmt.write(tmp_path / "a.bin", extract_photon.extract(per_z))
    sha_b = binfmt.write(tmp_path / "b.bin", extract_photon.extract(per_z))
    assert sha_a == sha_b
    assert (tmp_path / "a.bin").read_bytes() == (tmp_path / "b.bin").read_bytes()
    assert sha_a == _committed_sha(processed_dir, "photon"), _remedy("photon")


def test_electron_build_reproduces_committed(
    raw_dir, processed_dir, tmp_path, relaxation_raw
):
    """ONE build, not two: the electron build spends ~50 s on correctly
    rounded exps (canonical.exp is decimal only), and reproducing a hash that
    another process - usually another machine - produced is already the
    stronger claim than two builds agreeing in one process."""
    per_z = readers.read_electroatomic(raw_dir / "EEDL2017.ALL")
    binding_ev = {z: d["binding_energy_eV"] for z, d in relaxation_raw.items()}
    sha = binfmt.write(tmp_path / "e.bin", extract_electron.extract(per_z, binding_ev))
    assert sha == _committed_sha(processed_dir, "electron"), _remedy("electron")


def test_relaxation_build_reproduces_committed(processed_dir, tmp_path, relaxation_raw):
    sha = binfmt.write(tmp_path / "r.bin", extract_relaxation.extract(relaxation_raw))
    assert sha == _committed_sha(processed_dir, "relaxation"), _remedy("relaxation")
