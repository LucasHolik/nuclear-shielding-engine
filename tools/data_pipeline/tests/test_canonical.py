"""`canonical.py`: arithmetic defined by a standard, driven both ways (P5-A1).

The cases that matter most are the HARD VALUES: inputs where a host's own log or
exp returns the wrong neighbour. Each expected result is written as a hex float
and was computed with 100-digit `decimal` in the session that wrote this file;
the host's answer beside it is what that session's machine returned (Linux
x86-64, glibc, numpy 1.26.4), so on at least that host these cases fail against
any implementation that defers to the platform. On another host the platform's
answer may differ - which is the whole point - but the expected values do not.
"""

import bisect
import math
import random
from decimal import Context, Decimal
from fractions import Fraction

import numpy as np
import pytest

from data_pipeline import canonical


def _h(s: str) -> float:
    return float.fromhex(s)


# (x, correctly rounded ln x). Found by search: the first four from photon.bin's
# lead incoherent table, where numpy's SIMD log returned the NEXT double up in
# magnitude (…515, …23f, …f48, …74a); the last four from 300,000 log-uniform
# values in [1e-10, 1e8], where glibc's scalar `math.log` was one ulp out.
HARD_LOGS = [
    ("0x1.a36e2eb1c432cp-14", "-0x1.26bb1bbb55516p+3"),
    ("0x1.cfe16582f1b51p-14", "-0x1.2381ef1f71240p+3"),
    ("0x1.6012d21a57d2ep-13", "-0x1.1626eb1af6f49p+3"),
    ("0x1.36cc354e237fep-12", "-0x1.03f62e6ad874bp+3"),
    ("0x1.c9e3fa24727dfp+12", "0x1.1cc666a8371bdp+3"),
    ("0x1.7f8c7de59fa0ap+2", "0x1.ca63b2a47807ep+0"),
    ("0x1.3cbb420d9cecep+0", "0x1.b3f8cd00290e6p-3"),
    ("0x1.cbf3fb29753a5p-2", "-0x1.99c721df4bd19p-1"),
]

# (y, correctly rounded exp y). The first three: numpy's exp was one ulp out;
# the last three: glibc's `math.exp` was.
HARD_EXPS = [
    ("-0x1.649296437f8d1p+4", "0x1.ccee2000c2805p-33"),
    ("0x1.d4087272b1120p+2", "0x1.76ec56e04c177p+10"),
    ("0x1.38a89169d3f80p+3", "0x1.119b7b9dcccc3p+14"),
    ("-0x1.0c505655a6d2ep+4", "0x1.bfc0f481c1153p-25"),
    ("-0x1.7cf63293a97bap+3", "0x1.c5663b191c837p-18"),
    ("-0x1.75bc808c19770p+1", "0x1.b9e80d6913839p-5"),
]


def _bits(a) -> np.ndarray:
    return np.asarray(a, dtype=np.float64).view(np.uint64)


# --- log ----------------------------------------------------------------------


@pytest.mark.parametrize("x, expected", HARD_LOGS)
def test_log_hard_values_are_correctly_rounded(x, expected):
    assert canonical.log(np.array([_h(x)]))[0] == _h(expected)


@pytest.mark.parametrize("x, expected", HARD_LOGS)
def test_log_decimal_path_agrees_on_hard_values(x, expected):
    """The fallback on its own, forced (a relative error bound of 1 decides
    nothing), must give the same double as the fast path did."""
    assert canonical.log(np.array([_h(x)]), _rel_err=1.0)[0] == _h(expected)


def test_log_of_one_is_positive_zero():
    out = canonical.log(np.array([1.0]))
    assert _bits(out)[0] == _bits(0.0)[()]
    assert canonical.log(np.array([1.0]), _rel_err=1.0)[0] == 0.0


@pytest.mark.parametrize(
    "bad", [0.0, -0.0, -1.0, -1e-300, math.inf, -math.inf, math.nan]
)
def test_log_refuses_non_positive_and_non_finite(bad):
    with pytest.raises(ValueError, match=r"canonical\.log"):
        canonical.log(np.array([2.0, bad]))


def test_log_keeps_shape():
    x = np.array([[1.0, 2.0], [3.0, 4.0]])
    assert canonical.log(x).shape == (2, 2)
    assert canonical.log(x)[1, 1] == _h("0x1.62e42fefa39efp+0")  # ln 4


def _sample() -> np.ndarray:
    """A deterministic spread: the whole positive double range, a crowd near 1
    (where ln is tiny and an ulp is subnormal-small), powers of two (where the
    range reduction's k does all the work and m = 1), and the split point of
    the reduction on both sides."""
    rng = np.random.default_rng(20260923)
    near_one = 1.0 + rng.uniform(-1e-6, 1e-6, 300)
    return np.concatenate(
        [
            10.0 ** rng.uniform(-307, 308, 1500),
            np.exp2(rng.uniform(-1074, -1022, 100)),  # subnormals
            near_one[near_one != 1.0],
            np.nextafter(1.0, [0.0, 2.0]),
            2.0 ** np.arange(-1074.0, 1024.0, 37.0),
            [5e-324, 1.7976931348623157e308],
            [0.7071067811865475, 0.7071067811865476, 1.4142135623730951],
        ]
    )


def test_log_fast_path_matches_decimal_path():
    """The two halves of `log`, compared bit for bit over the sample. Over the
    committed binaries' 1,885,080 distinct values the same comparison was run
    once, in the session that regenerated them: identical, and none needed the
    fallback (plan.txt P5 AS LANDED)."""
    x = _sample()
    assert np.array_equal(
        _bits(canonical.log(x)), _bits(canonical.log(x, _rel_err=1.0))
    )


def test_double_double_error_is_inside_its_bound():
    """`_DD_REL_ERR` (2**-80) is an argued bound; this measures it. 60 digits
    is ~2**-199, so the reference's own error is invisible here."""
    x = _sample()[::7]
    hi, lo = canonical._log_double_double(x)
    ctx = Context(prec=60)
    worst = 0.0
    for xi, h, low in zip(x.tolist(), hi.tolist(), lo.tolist()):
        if xi == 1.0:
            continue
        true = ctx.ln(Decimal(xi))
        approx = ctx.add(Decimal(h), Decimal(low))
        worst = max(worst, float(abs(ctx.divide(ctx.subtract(approx, true), true))))
    assert worst < canonical._DD_REL_ERR
    # And not vacuously: the evaluation carries far more than double precision.
    assert worst > 0.0
    assert worst < 2.0**-95


# --- the rounding test, both ways ---------------------------------------------


def test_decided_accepts_a_value_well_inside_its_interval():
    assert canonical._decided(np.array([1.0]), np.array([0.0]), 2.0**-80)[0]


@pytest.mark.parametrize(
    "lo, decided",
    [
        # ABOVE 1.0 the gap to the next double is 2**-52, so the boundary is at
        # +2**-53; BELOW it the gap is 2**-53 and the boundary at -2**-54. The
        # interval is lopsided at a power of two, and a test that used one gap
        # for both sides would get one of these rows wrong.
        (2.0**-54, True),  # halfway to the upper boundary
        (2.0**-53 - 2.0**-70, True),  # 2**-70 inside it
        (2.0**-53 - 2.0**-80, False),  # within the bound of it
        (-(2.0**-54) + 2.0**-70, True),  # 2**-70 inside the lower boundary
        (-(2.0**-54) + 2.0**-80, False),  # within the bound of it
    ],
)
def test_decided_at_a_power_of_two(lo, decided):
    assert canonical._decided(np.array([1.0]), np.array([lo]), 2.0**-80)[0] == decided


def test_decimal_path_refuses_rather_than_guesses(monkeypatch):
    """At 16 digits (~53 bits) the decimal result cannot tell which side of a
    rounding boundary ln x is on, and the path must SAY so rather than return
    its nearest double; the real ladder decides the same value."""
    x = _h(HARD_LOGS[0][0])
    monkeypatch.setattr(canonical, "_DECIMAL_PRECISIONS", (16,))
    with pytest.raises(ArithmeticError, match="not decided at 16 digits"):
        canonical._decimal_round("ln", x)
    monkeypatch.setattr(canonical, "_DECIMAL_PRECISIONS", (16, 40))
    assert canonical._decimal_round("ln", x) == _h(HARD_LOGS[0][1])


# --- exp ----------------------------------------------------------------------


@pytest.mark.parametrize("y, expected", HARD_EXPS)
def test_exp_hard_values_are_correctly_rounded(y, expected):
    assert canonical.exp(np.array([_h(y)]))[0] == _h(expected)


def test_exp_of_zero_is_one():
    assert canonical.exp(np.array([0.0]))[0] == 1.0


@pytest.mark.parametrize("bad", [math.inf, -math.inf, math.nan, 710.0, 1e5])
def test_exp_refuses_non_finite_input_and_overflow(bad):
    """1e5 overflows `decimal`'s own exponent range too, and must still be the
    same ValueError rather than decimal's Overflow."""
    with pytest.raises(ValueError, match="exp"):
        canonical.exp(np.array([1.0, bad]))


@pytest.mark.parametrize("sign", [1.0, -1.0])
def test_rounding_interval_of_the_largest_double_is_finite(sign):
    """Reals from max + ulp/2 outward round to infinity, so that is the outer
    boundary - not the 'midpoint' with infinity, which would let a result that
    overflows be returned as the largest double."""
    exact = Context(prec=2000)
    top = sign * 1.7976931348623157e308
    half_ulp = Decimal(sign * 2.0**970)  # the top binade's ulp is 2**971
    lo, hi = canonical._rounding_interval(top)
    outer, inner = (hi, lo) if sign > 0 else (lo, hi)
    assert outer.is_finite()
    assert outer == exact.add(Decimal(top), half_ulp)
    assert inner == exact.subtract(Decimal(top), half_ulp)


# --- interp -------------------------------------------------------------------


def _grid():
    rng = np.random.default_rng(17)
    xs = np.cumsum(rng.uniform(0.1, 2.0, 40))
    return xs, rng.normal(0.0, 5.0, 40)


def _interp_by_hand(x, xs, ys):
    """np.interp's formula, `slope * (x - xs[j]) + ys[j]`, in exact rationals,
    rounded two ways: after EVERY operation (what canonical.interp promises),
    and once after the multiply-add, as a build that contracts it into an FMA
    rounds it. `float(Fraction)` is correctly rounded, so neither reference
    depends on the host's floating-point unit, numpy or compiler."""
    rnd = lambda q: Fraction(float(q))  # noqa: E731 - one rounding, named
    xs, ys = xs.tolist(), ys.tolist()
    separate, fused = [], []
    for v in x.tolist():
        j = min(max(bisect.bisect_right(xs, v) - 1, 0), len(xs) - 1)
        if j == len(xs) - 1 or v == xs[j]:
            separate.append(ys[j])
            fused.append(ys[j])
            continue
        dy = rnd(Fraction(ys[j + 1]) - Fraction(ys[j]))
        dx = rnd(Fraction(xs[j + 1]) - Fraction(xs[j]))
        slope, offset = rnd(dy / dx), rnd(Fraction(v) - Fraction(xs[j]))
        separate.append(float(rnd(slope * offset) + Fraction(ys[j])))
        fused.append(float(slope * offset + Fraction(ys[j])))
    return np.array(separate), np.array(fused)


def test_interp_is_the_separately_rounded_form_bit_for_bit():
    """The claim canonical.interp exists for, checked against a reference that
    no host can reach: every step of np.interp's form rounded on its own."""
    xs, ys = _grid()
    x = np.random.default_rng(4).uniform(xs[0], xs[-1], 2000)
    separate, _ = _interp_by_hand(x, xs, ys)
    assert np.array_equal(_bits(canonical.interp(x, xs, ys)), _bits(separate))


def test_interp_matches_np_interp_fused_or_not():
    """np.interp evaluates `slope*(x - xp) + fp` as ONE C expression, and
    whether the compiler contracts it into an FMA is the build's choice: the
    x86-64 wheels round twice and agree with canonical.interp bit for bit,
    while the macOS arm64 and Windows-on-ARM wheels (numpy 2.5.3) round once.
    Where the sum nearly cancels, the product's rounding error is many ulps of
    the result (up to 241 on this grid), so no ulp bound on the result can hold
    for both; this compared within one ulp until Lucas's Mac and ARM VM went
    red on it. What is exact on every host is that np.interp gives, element by
    element, one of the two roundings C permits - anything else is a finding."""
    xs, ys = _grid()
    x = np.random.default_rng(4).uniform(xs[0], xs[-1], 2000)
    separate, fused = _interp_by_hand(x, xs, ys)
    theirs = _bits(np.interp(x, xs, ys))
    assert np.all((theirs == _bits(separate)) | (theirs == _bits(fused)))
    # The grid does tell the two apart, so the "or" above is not vacuous.
    assert not np.array_equal(_bits(separate), _bits(fused))


def test_interp_is_exact_at_the_nodes():
    xs, ys = _grid()
    assert np.array_equal(_bits(canonical.interp(xs, xs, ys)), _bits(ys))


def test_interp_clamps_at_the_ends_like_np_interp():
    xs, ys = _grid()
    x = np.array([xs[0] - 5.0, xs[0], xs[-1], xs[-1] + 5.0])
    assert np.array_equal(canonical.interp(x, xs, ys), np.interp(x, xs, ys))
    assert canonical.interp(x, xs, ys).tolist() == [ys[0], ys[0], ys[-1], ys[-1]]


def test_interp_edge_pairs_take_the_upper_value_like_np_interp():
    """Duplicate grid points - absorption-edge pairs - including one at the top
    of the grid, where the slope would divide by zero if it were ever used."""
    xs = np.array([1.0, 2.0, 2.0, 3.0, 4.0, 4.0])
    ys = np.array([1.0, 2.0, 5.0, 6.0, 7.0, 9.0])
    x = np.array([1.5, 2.0, 2.5, 3.5, 4.0, 5.0])
    assert np.array_equal(canonical.interp(x, xs, ys), np.interp(x, xs, ys))


def test_interp_refuses_mismatched_tables():
    with pytest.raises(ValueError, match=r"canonical\.interp"):
        canonical.interp([1.0], [1.0, 2.0], [1.0])


def test_interp_singleton_clamps_and_preserves_shape():
    for x in (0.0, np.array([[-1.0, 0.0], [1.0, 2.0]]), np.empty((0, 2))):
        out = canonical.interp(x, [0.0], [-0.0])
        assert out.shape == np.shape(x)
        assert np.array_equal(_bits(out), _bits(np.full(np.shape(x), -0.0)))


def test_interp_refuses_empty_tables():
    with pytest.raises(ValueError, match=r"canonical\.interp"):
        canonical.interp(1.0, [], [])


@pytest.mark.parametrize(
    "xs, ys",
    [
        ([0.0, 1e-310, 1.0], [1.0, 2.0, 3.0]),
        ([-1.0, 0.0, 1e-310, 1.0], [0.0, 1.0, 2.0, 3.0]),
        ([1.0, 2.0, 3.0], [1e308, -1e308, 1e308]),
        ([0.0, 0.0, 1e-310, 1.0, 1.0], [1.0, 2.0, 3.0, 4.0, 5.0]),
    ],
)
def test_interp_nodes_and_clamps_do_not_evaluate_unused_slopes(xs, ys):
    x = np.array([xs[0] - 1.0, *xs, xs[-1] + 1.0])
    expected = np.interp(x, xs, ys)
    with np.errstate(all="raise"):
        actual = canonical.interp(x, xs, ys)
        scalar = canonical.interp(xs[0], xs, ys)
    assert np.array_equal(_bits(actual), _bits(expected))
    assert scalar == expected[1]


def test_interp_mixes_nodes_and_genuine_intervals():
    xs = [0.0, 1e-310, 1.0, 2.0]
    ys = [1.0, 2.0, 3.0, 5.0]
    x = np.array([[0.0, 1.5], [2.0, 0.5]])
    with np.errstate(all="raise"):
        actual = canonical.interp(x, xs, ys)
    assert actual.shape == x.shape
    assert np.array_equal(actual, np.interp(x, xs, ys))


# --- trapz --------------------------------------------------------------------


def test_trapz_matches_np_trapezoid_within_rounding():
    """Same per-interval areas, different summation: agreement to a few ulp of
    the result on a smooth, positive integrand (measured: exact or 1 ulp)."""
    x = np.linspace(0.0, 3.0, 1001)
    y = np.exp(-x) * (1.0 + x * x)
    assert canonical.trapz(y, x) == pytest.approx(np.trapezoid(y, x), rel=4e-16)


def test_trapz_sums_exactly_where_naive_summation_does_not():
    """Areas 2**53, 1, 1. Summed left to right, 2**53 + 1 rounds (to even) back
    to 2**53 twice over; the exact sum 2**53 + 2 is a double, and `exact_sum`
    returns it. x = 0,1,2,3 and y chosen so the areas are exactly those."""
    x = np.array([0.0, 1.0, 2.0, 3.0])
    y = np.array([2.0**54 - 2.0, 2.0, 0.0, 2.0])
    naive = 0.0
    for area in (2.0**53, 1.0, 1.0):
        naive += area
    assert naive == 2.0**53  # the case discriminates
    assert canonical.trapz(y, x) == 2.0**53 + 2.0


def test_trapz_refuses_mismatched_arrays():
    with pytest.raises(ValueError, match=r"canonical\.trapz"):
        canonical.trapz([1.0, 2.0], [1.0])


# --- exact_sum ----------------------------------------------------------------


def _reference_sum(values) -> float:
    """An INDEPENDENT route to the correctly rounded sum: every double is an
    exact decimal, so a Decimal sum at 2000 digits is exact (a finite double
    has at most ~770 significant digits, and 1,100 of them span the whole
    range), and float(Decimal) rounds through CPython's string conversion -
    not through the int / int division `exact_sum` uses."""
    ctx = Context(prec=2000, Emin=-9999, Emax=9999)
    total = Decimal(0)
    for v in values:
        total = ctx.add(total, Decimal(v))
    return float(total)


def _hard_sums():
    rng = random.Random(2026)
    cases = [
        [2.0**53, 1.0, 1.0],  # naive left-to-right loses both ones
        [1e308, -1e308, 5e-324],  # total cancellation, then a subnormal
        [1e16, 1.0, -1e16, 1.0],  # the ones survive only if nothing rounds
        [0.1] * 10,  # the classic
        [5e-324] * 7,  # a subnormal result
        [1.7976931348623157e308, -1.7976931348623157e308, 3.0],
        [],
    ]
    for _ in range(300):
        n = rng.randint(1, 40)
        cases.append(
            [rng.choice((-1.0, 1.0)) * 10.0 ** rng.uniform(-300, 300) for _ in range(n)]
        )
    return cases


def test_exact_sum_is_the_correctly_rounded_sum():
    for values in _hard_sums():
        assert canonical.exact_sum(values) == _reference_sum(values), values


def test_exact_sum_catches_what_naive_summation_loses():
    naive = 0.0
    for v in (1e16, 1.0, -1e16, 1.0):
        naive += v
    assert naive == 1.0  # left to right, the first 1.0 is absorbed
    assert canonical.exact_sum([1e16, 1.0, -1e16, 1.0]) == 2.0


@pytest.mark.parametrize("bad", [math.inf, -math.inf, math.nan])
def test_exact_sum_refuses_non_finite(bad):
    with pytest.raises((ValueError, OverflowError)):
        canonical.exact_sum([1.0, bad])


# --- the decimal path against an independent reference -------------------------


def test_decimal_path_is_what_it_claims_on_random_values():
    """Spot-check `_decimal_round` against 100-digit decimal rounded once:
    independent of the ladder and the interval test."""
    rnd = random.Random(8)
    ctx = Context(prec=100)
    for _ in range(200):
        x = 10.0 ** rnd.uniform(-30, 30)
        assert canonical._decimal_round("ln", x) == float(ctx.ln(Decimal(x)))
        y = rnd.uniform(-60.0, 60.0)
        assert canonical._decimal_round("exp", y) == float(ctx.exp(Decimal(y)))
