"""The generated atomic-weights header must agree with photon.json.

Local drift protection (the C++ suite runs no Python): `emit-header` bakes
the manifest's atomic weights and payload hash into
engine/include/nse/data/atomic_weights.hpp. This checks the *committed*
header still matches the manifest, and that a fresh render is byte-stable
(deterministic, so `emit-header` produces no spurious diff).
"""

from __future__ import annotations

from pathlib import Path

import pytest

from data_pipeline import emit_header, manifest


@pytest.fixture(scope="module")
def photon_manifest(processed_dir):
    return manifest.read_manifest(processed_dir / "photon.json")


def test_committed_header_matches_manifest(repo_root, photon_manifest):
    header_path = repo_root / emit_header.HEADER_REL_PATH
    if not header_path.exists():
        pytest.skip(
            "generated header not committed yet "
            "(run `python -m data_pipeline emit-header`)"
        )
    weights = {
        int(z): float(a) for z, a in photon_manifest["atomic_weight_amu"].items()
    }
    expected = emit_header.render(weights, photon_manifest["payload_sha256"])
    assert header_path.read_text() == expected, (
        "engine/include/nse/data/atomic_weights.hpp is stale — "
        "regenerate with `python -m data_pipeline emit-header`"
    )


def test_render_is_deterministic(photon_manifest):
    weights = {
        int(z): float(a) for z, a in photon_manifest["atomic_weight_amu"].items()
    }
    sha = photon_manifest["payload_sha256"]
    assert emit_header.render(weights, sha) == emit_header.render(weights, sha)


def test_render_requires_all_100_elements(photon_manifest):
    weights = {
        int(z): float(a) for z, a in photon_manifest["atomic_weight_amu"].items()
    }
    del weights[50]
    with pytest.raises(ValueError, match="missing atomic weights"):
        emit_header.render(weights, photon_manifest["payload_sha256"])
