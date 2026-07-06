"""The Phase 0 acceptance gate as a permanent regression test.

Runs the full XCOM comparison against the committed binaries. Phase 2
re-runs the same comparison from C++.
"""

import json

import pytest

from data_pipeline import validate_xcom


@pytest.fixture(scope="module")
def report(processed_dir, xcom_dir):
    man = json.loads((processed_dir / "photon.json").read_text())
    weights = {int(z): a for z, a in man["atomic_weight_amu"].items()}
    return validate_xcom.validate(processed_dir / "photon.bin", xcom_dir,
                                  weights)


def test_gate_passes(report):
    assert report["counts"]["compared"] > 15000  # real coverage, not vacuous
    assert report["n_failures_total"] == 0, report["worst_per_process"]
    assert report["pass"] is True


def test_every_element_compared_and_passes(report):
    assert sorted(report["elements"]) == list(range(1, 101))
    failing = [z for z, el in report["elements"].items() if not el["pass"]]
    assert failing == []


def test_strict_agreement_where_libraries_are_comparable(report):
    """Direct-comparison regions stay tight: pair production must agree to
    the base 1% even though its near-threshold region is allowed 10%."""
    for process in ("pair_nuclear", "pair_electron"):
        worst = report["worst_per_process"][process]
        assert abs(worst["rel_diff"]) <= 0.01, worst
