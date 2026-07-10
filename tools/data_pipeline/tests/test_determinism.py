"""Build determinism: identical inputs -> identical payload bytes.

Needs the raw EPICS2017 files (skipped otherwise), so this runs in full
pipeline environments, not in minimal offline CI. The committed-hash check
also pins the committed binaries to the current pipeline code: if extraction
logic changes, this fails until the binaries are regenerated and
recommitted — by design.
"""

import json

from data_pipeline import binfmt, extract_photon, readers


def test_photon_build_is_deterministic(raw_dir, processed_dir, tmp_path):
    per_z = readers.read_photoatomic(raw_dir / "EPDL2017.ALL")
    sha_a = binfmt.write(tmp_path / "a.bin", extract_photon.extract(per_z))
    sha_b = binfmt.write(tmp_path / "b.bin", extract_photon.extract(per_z))
    assert sha_a == sha_b
    assert (tmp_path / "a.bin").read_bytes() == (tmp_path / "b.bin").read_bytes()

    committed = json.loads((processed_dir / "photon.json").read_text())
    assert sha_a == committed["payload_sha256"], (
        "rebuild does not reproduce the committed photon.bin — regenerate "
        "and recommit the binaries (python -m data_pipeline all)"
    )
