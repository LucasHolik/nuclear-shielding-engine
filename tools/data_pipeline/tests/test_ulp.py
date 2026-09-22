"""The committed-log tolerance is driven from both sides (P1-A3).

Without this, a tolerance of 1.0 would also make the pipeline's suite green on
every platform, and nobody would know. It is the same precedent the Phase 9 G1
entry set for the C++ half ("+1/+3/+4 ulp on an edge passes, +5 fails").

The two regions need DIFFERENT assertions, and that is the interesting part:

  * Where an ulp of the log is the larger term (any |ln| >= 1), the +4/+5
    boundary is exact and is driven by ulp steps.
  * In the floor region (|ln| < 1) an ulp step is subnormal-small next to the
    floor, so "+5 ulp fails" is not merely untrue there but unreachable — a
    loop stepping towards the tolerance by ulp would run about 2**1074 times.
    That region's case asserts the absolute figure instead.

The arithmetic needs no numpy: `math.nextafter` and `math.ulp` walk a double
by exact ulp steps in the standard library.
"""

import math

import numpy as np
import pytest
from ulp import LOG_TOLERANCE_ULP, LOG_ULP_FLOOR, assert_log_agrees

# The magnitudes P1-D3's table was verified at. ln(sigma) for each of these has
# |ln| >= 1, so an ulp of the log is the larger of the two terms.
ULP_REGION_SIGMAS = (1e-30, 1e-10, 1e-3, 1e3, 1e10, 1e30)

# A value whose log lands inside the floor region: |ln(0.5)| = 0.693 < 1, where
# ulp(ln) = 2**-53 is half the floor.
FLOOR_REGION_SIGMA = 0.5


def _step_from_zero(x: float, n: int) -> float:
    """`x` moved `n` exact ulp steps away from zero."""
    toward = math.inf if x >= 0.0 else -math.inf
    for _ in range(n):
        x = math.nextafter(x, toward)
    return x


def _perturbed(fresh: float, n_ulp: int) -> float:
    """`fresh` moved `n_ulp` ulps, checked to have moved exactly that far.

    The check is the case's own precondition: crossing a binade boundary would
    make the step larger than `n_ulp * ulp(fresh)` and a "+5 fails" assertion
    would then pass for the wrong reason.
    """
    stored = _step_from_zero(fresh, n_ulp)
    assert abs(stored - fresh) == pytest.approx(
        n_ulp * math.ulp(fresh), rel=0, abs=0
    ), f"binade crossing: pick another magnitude than {fresh!r}"
    return stored


# ---- the ulp region: +4 passes, +5 fails ---------------------------------


@pytest.mark.parametrize("sigma", ULP_REGION_SIGMAS)
def test_ulp_region_is_where_an_ulp_of_the_log_dominates(sigma):
    """The precondition for the two cases below, asserted rather than assumed."""
    ln = math.log(sigma)
    assert abs(ln) >= 1.0
    assert math.ulp(ln) >= LOG_ULP_FLOOR


@pytest.mark.parametrize("sigma", ULP_REGION_SIGMAS)
@pytest.mark.parametrize("n_ulp", (0, 1, 3, 4))
def test_within_four_ulp_of_the_log_passes(sigma, n_ulp):
    fresh = math.log(sigma)
    stored = _perturbed(fresh, n_ulp)
    assert_log_agrees(np.array([stored]), np.array([fresh]), f"+{n_ulp} ulp")


@pytest.mark.parametrize("sigma", ULP_REGION_SIGMAS)
def test_five_ulp_of_the_log_fails(sigma):
    fresh = math.log(sigma)
    stored = _perturbed(fresh, LOG_TOLERANCE_ULP + 1)
    with pytest.raises(AssertionError, match="disagrees with this host"):
        assert_log_agrees(np.array([stored]), np.array([fresh]), "+5 ulp")


# ---- the floor region: the absolute figure, not ulp steps ----------------


def test_floor_region_is_where_an_ulp_of_the_log_does_not_dominate():
    ln = math.log(FLOOR_REGION_SIGMA)
    assert abs(ln) < 1.0
    assert math.ulp(ln) < LOG_ULP_FLOOR
    # And this is why the case below cannot be written in ulp steps: the budget
    # is eight ulps of the value here, so +5 ulp passes by design.
    assert LOG_TOLERANCE_ULP * LOG_ULP_FLOOR == 8.0 * math.ulp(ln)


def test_floor_passes_at_its_exact_figure():
    """4 * 2**-52 = 8.881784197001252e-16 passes.

    The plan quotes this as "8.9e-16", which is the rounded print of it; the
    rounded figure is just ABOVE the boundary and fails, so the case drives the
    exact one.
    """
    fresh = math.log(FLOOR_REGION_SIGMA)
    budget = LOG_TOLERANCE_ULP * LOG_ULP_FLOOR
    assert budget == pytest.approx(8.881784197001252e-16, rel=0, abs=0)
    stored = _step_from_zero(fresh, 8)  # 8 * 2**-53 == the budget, exactly
    assert abs(stored - fresh) == pytest.approx(budget, rel=0, abs=0)
    assert_log_agrees(np.array([stored]), np.array([fresh]), "floor, at budget")


def test_floor_fails_just_above_its_figure():
    """1e-15 fails — the plan's other side of the floor's boundary."""
    fresh = math.log(FLOOR_REGION_SIGMA)
    stored = fresh - 1e-15  # away from zero; ln(0.5) is negative
    assert abs(stored - fresh) > LOG_TOLERANCE_ULP * LOG_ULP_FLOOR
    with pytest.raises(AssertionError, match="disagrees with this host"):
        assert_log_agrees(np.array([stored]), np.array([fresh]), "floor, over budget")


# ---- the failure message earns its keep (P1-A1) --------------------------


def test_failure_message_names_the_table_and_the_worst_offender():
    fresh = np.log(np.array([1e-30, 1e-3, 1e3, 1e10]))
    stored = fresh.copy()
    stored[2] = _perturbed(float(fresh[2]), 9)
    with pytest.raises(AssertionError) as excinfo:
        assert_log_agrees(stored, fresh, "Z=82 table=3 ln(sigma)")
    message = str(excinfo.value)
    assert "Z=82 table=3 ln(sigma)" in message  # which array
    assert "index 2" in message  # which value
    assert "1 of 4 values are over budget" in message  # how widespread
    assert "by 9 units" in message  # how far out, in units of an ulp here


def test_non_finite_is_a_failure_not_a_silent_pass():
    fresh = np.array([1.0, np.nan])
    with pytest.raises(AssertionError, match="non-finite at index 1"):
        assert_log_agrees(fresh.copy(), fresh, "nan table")


def test_shape_mismatch_is_reported_as_such():
    with pytest.raises(AssertionError, match="shapes differ"):
        assert_log_agrees(np.zeros(3), np.zeros(4), "ragged table")
