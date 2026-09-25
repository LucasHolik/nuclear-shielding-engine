"""Arithmetic whose result is defined by a standard, not by the host.

Phase 10 P5 (plan.txt P5-D2, P5-D3). THE RULE: every number that reaches a
committed binary is defined exactly - by IEEE-754 or by Python's `decimal` -
so a rebuild on any platform reproduces the committed payload bytes. This
module is the ONLY place the pipeline's writers get a log, an exp, an
interpolation or an integral; `tests/test_canonical_arithmetic.py` scans the
writer modules and fails on a transcendental, `np.interp`, `np.trapezoid`
(`np.trapz` before numpy 2) or a floating reduction anywhere else.

What is allowed, and why each one is exact everywhere:

  * IEEE-754 double +, -, *, / and sqrt as SEPARATE operations. The standard
    requires each to be correctly rounded, and a numpy ufunc performs one
    operation per element, so no compiler gets the chance to contract a
    multiply and an add into an FMA or to re-associate a sum. (A numpy C loop
    that evaluates `a*b + c` in one expression is exactly what is NOT allowed:
    whether that becomes an FMA is the build's choice, not the source's.)
  * `decimal`'s `ln` and `exp`, which the Python documentation specifies as
    correctly rounded (ROUND_HALF_EVEN) and which CPython implements in its own
    bundled libmpdec, never in the host libm.
  * Python INTEGER arithmetic, which is exact, and int / int true division,
    which CPython rounds correctly in integer code (Objects/longobject.c,
    long_true_divide) - so `exact_sum` below needs no floating-point addition
    at all.
  * Decimal-string parsing, which is correctly rounded (the linear values come
    out of the evaluated files that way, P5-O2).

What is NOT allowed: `np.log` / `np.exp` / anything from libm (per-CPU SIMD
kernels and each platform's own libm - Phase 10 P1-D2), `np.interp` (its C loop
computes `slope*(x - xp) + fp` in one expression), `np.trapezoid` (a pairwise
reduction whose grouping is numpy's, not a standard's), builtin `sum` over
floats (its algorithm changed in Python 3.12), and `math.fsum`. fsum is
correctly rounded where the FPU does plain double arithmetic, but Python's own
documentation says that on some non-Windows builds extended-precision addition
can double-round an intermediate and change the last bit - so its answer is,
in the end, the host's. (Raised in review of PR #206; it was the summation
here until then, and gave identical results on x86-64.)

THE ONE ASSUMPTION THIS MODULE MAKES ABOUT THE HOST, stated rather than implied:
binary64 arithmetic WITHOUT extended-precision intermediates. That is what
IEEE-754 double +, -, *, / mean on SSE2 (every x86-64) and on AArch64, which
are the only architectures this project builds for; it is NOT what 32-bit
x87 code does, and neither the separate-operation rule nor `log`'s
double-double fast path would hold there. The exact check in
tests/test_committed_binaries.py is what would say so, on any host it runs on.

HOW `log` IS CORRECTLY ROUNDED, AND WHY IT IS NOT SIMPLY `decimal`
------------------------------------------------------------------

The design (P5-D3) was `float(Context(prec=50).ln(Decimal(x)))` element-wise.
That is correct, and it is what `_decimal_round` below still does - but at
~55 us per value (measured on a 20,000-value sample, Linux x86-64, 2026-09-23)
the suite's exact check of the committed logs would cost ~103 s over
photon.bin's and electron.bin's 1,885,080 distinct values, past the 60 s at
which P5-O1 says to stop rather than sample (plan.txt P5 AS LANDED). So `log`
is the classical two-step correctly-rounded evaluation (Ziv's strategy, as in
CRlibm):

  1. A FAST PATH, vectorised, built from nothing but the operations above: the
     log in double-double arithmetic (about 100 bits), with an error bound, and
     a test of whether that bound decides the rounding to double. Where it
     does, the answer is the correctly rounded double, by construction.
  2. A FALLBACK for every value the fast path cannot decide: `decimal`, with
     the same kind of test at 40, 80, 160 and 320 digits.

Correct rounding has exactly one answer, so the fast path cannot change a byte
relative to the decimal-only design - it can only decline to answer. It was
compared against the decimal path over every one of those 1,885,080 values
(identical, and none needed the fallback), and `tests/test_canonical.py`
repeats the comparison on a sample and drives the fallback directly.

WHY THE ROUNDING TEST MAKES THIS RIGOROUS rather than merely accurate: a result
is returned only when the WHOLE interval [approximation - bound, approximation +
bound] rounds to one double. The decimal path's bound is exact (half a unit in
the last of `prec` digits, since `ln` is correctly rounded there), so it does
not rest on the published worst cases for double-precision log that the design
leaned on (it cited Lefevre and Muller's search, hardest case ~2**-118 from a
rounding boundary - a literature figure, never verified here); a value that
close would simply cost a higher precision. The fast path's
bound is `_DD_REL_ERR`, argued at its definition with a wide margin and checked
against the decimal path in the tests.
"""

from __future__ import annotations

import math
from decimal import (
    ROUND_HALF_EVEN,
    Context,
    Decimal,
    Inexact,
    Overflow,
    Rounded,
)
from fractions import Fraction

import numpy as np

# --- the exact decimal path ---------------------------------------------------

# Digits tried, in order, until the rounding test decides. 40 digits is ~133
# bits, so the first rung decides all but a vanishing fraction of values; the
# ladder exists so that none needs an argument from the literature.
_DECIMAL_PRECISIONS = (40, 80, 160, 320)

# EXACT arithmetic on the boundaries of a double's rounding interval. A finite
# double is a dyadic rational, so it and the midpoint of two adjacent doubles
# are terminating decimals of at most ~770 significant digits; with traps on
# Inexact and Rounded, an operation that did round would raise rather than
# quietly weaken the test.
_EXACT = Context(prec=2000, Emin=-9999, Emax=9999, traps=[Inexact, Rounded])


def _rounding_interval(y: float) -> tuple[Decimal, Decimal]:
    """Exact (lo, hi): the reals strictly between them round to the double y.

    At the largest finite double the neighbour outward is infinity, but the
    boundary is not: reals from max + ulp/2 up round to infinity, so that side
    mirrors the gap on the inward side. Taking the infinite neighbour's
    "midpoint" would accept a result that in fact overflows.
    """
    yd = Decimal(y)
    below = Decimal(math.nextafter(y, -math.inf))
    above = Decimal(math.nextafter(y, math.inf))
    if below.is_infinite():
        below = _EXACT.subtract(yd, _EXACT.subtract(above, yd))
    if above.is_infinite():
        above = _EXACT.add(yd, _EXACT.subtract(yd, below))
    return (
        _EXACT.divide(_EXACT.add(yd, below), 2),
        _EXACT.divide(_EXACT.add(yd, above), 2),
    )


def _decimal_round(function: str, x: float) -> float:
    """The correctly rounded double of `function` ("ln" or "exp") at x.

    `decimal` rounds the result correctly to `prec` digits, so the true value
    lies within half a unit in its last digit. That interval is compared,
    exactly, with the rounding interval of the double it converts to; only if
    it lies strictly inside is the double returned. Otherwise the next, longer
    precision is tried.
    """
    d = Decimal(x)
    for prec in _DECIMAL_PRECISIONS:
        ctx = Context(prec=prec, rounding=ROUND_HALF_EVEN, Emin=-9999, Emax=9999)
        try:
            r = getattr(ctx, function)(d)
        except Overflow:  # past even decimal's Emax, e.g. exp(1e5)
            raise ValueError(f"{function}({x!r}) is outside the double range") from None
        if r.is_zero():  # ln(1): exact, and the only exact case
            return 0.0
        y = float(r)
        if not math.isfinite(y):
            raise ValueError(f"{function}({x!r}) is outside the double range")
        half_unit = Decimal((0, (5,), r.adjusted() - prec))
        lo, hi = _rounding_interval(y)
        if _EXACT.subtract(r, half_unit) > lo and _EXACT.add(r, half_unit) < hi:
            return y
    raise ArithmeticError(  # pragma: no cover - would need a 320-digit tie
        f"{function}({x!r}) not decided at {_DECIMAL_PRECISIONS[-1]} digits"
    )


# --- double-double arithmetic: IEEE +, -, *, / only ---------------------------
#
# Each of these is an error-free transformation or a standard double-double
# operation (Dekker 1971; Knuth TAOCP 4.2.2). They are exact or tightly bounded
# ONLY because every line is one correctly rounded IEEE operation per element,
# evaluated in the order written - which numpy guarantees, one ufunc at a time.
# Do not "simplify" two lines into one expression: that is the FMA-contraction
# hazard P5-D2 names, reintroduced.

_SPLITTER = 134217729.0  # 2**27 + 1 (Veltkamp)


def _two_sum(a, b):
    s = a + b
    bb = s - a
    err = (a - (s - bb)) + (b - bb)
    return s, err


def _fast_two_sum(a, b):  # |a| >= |b|
    s = a + b
    err = b - (s - a)
    return s, err


def _split(a):
    c = _SPLITTER * a
    hi = c - (c - a)
    return hi, a - hi


def _two_prod(a, b):
    p = a * b
    ah, al = _split(a)
    bh, bl = _split(b)
    err = ((ah * bh - p) + ah * bl + al * bh) + al * bl
    return p, err


def _dd_add(ah, al, bh, bl):
    s, e = _two_sum(ah, bh)
    t, f = _two_sum(al, bl)
    e = e + t
    s, e = _fast_two_sum(s, e)
    e = e + f
    return _fast_two_sum(s, e)


def _dd_mul(ah, al, bh, bl):
    p, e = _two_prod(ah, bh)
    e = e + (ah * bl + al * bh)
    return _fast_two_sum(p, e)


def _dd_constant(q: Fraction) -> tuple[float, float]:
    """A rational as hi + lo, both correctly rounded (CPython's own division)."""
    hi = float(q)
    return hi, float(q - Fraction(hi))


# ln 2 to ~107 bits, from decimal (libmpdec), so the constant is as canonical as
# the rest: hi + lo with |ln 2 - hi - lo| < 2**-106.
_LN2 = Context(prec=60).ln(Decimal(2))
_LN2_HI, _LN2_LO = _dd_constant(Fraction(_LN2))

# ln m = 2*atanh(s) = 2*s * sum_{n>=0} u**n / (2n + 1), u = s*s. With m in
# [sqrt(1/2), sqrt(2)), |s| <= 3 - 2*sqrt(2) = 0.1716, so u <= 0.02944 and each
# term is ~2**-5.09 of the last: 23 terms leave a truncation below
# 0.02944**23 ~ 2**-117, well under the double-double working precision.
_ATANH_TERMS = 23
_ATANH_COEFFS = [_dd_constant(Fraction(1, 2 * n + 1)) for n in range(_ATANH_TERMS)]

# THE FAST PATH'S ERROR BOUND, relative to the result: 2**-80. The evaluation is
# ~30 double-double operations, each with relative error of order 2**-104 on
# operands of one sign (the series and its Horner steps have positive terms;
# the one addition that can mix signs, k*ln2 + ln m, has |ln m| <= 0.3466 <
# |k*ln2|/2 whenever k != 0, so it at most doubles the relative error), plus the
# series truncation (2**-117) and ln 2's representation (2**-106 per unit of k,
# k <= 1075). The honest total is below 2**-95; 2**-80 leaves a factor of
# 2**15 of margin, and costs only that a value within 2**-80 of a rounding
# boundary - about one in 2**27 - goes to the decimal path. MEASURED 2026-09-23
# against 80-digit `decimal`, over the 1,885,080 distinct values under the
# committed photon and electron logs plus 70,306 values from 5e-324 to the
# largest double: worst 2**-103.4 (at x = 1.0000006354984932), so the bound
# holds with a factor of about 2**23 to spare.
_DD_REL_ERR = 2.0**-80


def _log_double_double(x: np.ndarray) -> tuple[np.ndarray, np.ndarray]:
    """ln x as hi + lo for finite x > 0, from IEEE operations only."""
    f, e = np.frexp(x)  # x = f * 2**e, f in [0.5, 1): exact
    low = f < 0.7071067811865476  # sqrt(1/2), rounded; any split point works
    m = np.where(low, 2.0 * f, f)  # m in [~0.7071, ~1.4142): exact
    k = (e - low).astype(np.float64)  # x = m * 2**k
    num = m - 1.0  # exact (Sterbenz: m in [1/2, 2])
    den_h, den_l = _two_sum(m, 1.0)  # m + 1, exactly
    # s = num / den to double-double: one quotient, then the exact remainder.
    q1 = num / den_h
    p, pe = _two_prod(q1, den_h)
    rem = ((num - p) - pe) - q1 * den_l
    s_h, s_l = _fast_two_sum(q1, rem / den_h)
    u_h, u_l = _dd_mul(s_h, s_l, s_h, s_l)
    acc_h, acc_l = (np.full_like(x, c) for c in _ATANH_COEFFS[-1])
    for c_h, c_l in reversed(_ATANH_COEFFS[:-1]):
        acc_h, acc_l = _dd_mul(acc_h, acc_l, u_h, u_l)
        acc_h, acc_l = _dd_add(acc_h, acc_l, c_h, c_l)
    ln_m_h, ln_m_l = _dd_mul(acc_h, acc_l, 2.0 * s_h, 2.0 * s_l)
    kl_h, kl_l = _two_prod(k, _LN2_HI)
    kl_l = kl_l + k * _LN2_LO
    return _dd_add(kl_h, kl_l, ln_m_h, ln_m_l)


def _decided(hi: np.ndarray, lo: np.ndarray, rel_err: float) -> np.ndarray:
    """Where hi is provably the correctly rounded double of hi + lo +- rel_err.

    `hi` is already the double nearest hi + lo (the final fast-two-sum makes it
    so), and the true value is within rel_err * |hi| of hi + lo. So hi is the
    answer iff that whole neighbourhood stays inside hi's rounding interval,
    whose half-widths are half the gaps to the neighbouring doubles. The margin
    is DOUBLED to absorb the rounding of the two subtractions that compute it.
    """
    half_up = (np.nextafter(hi, np.inf) - hi) / 2.0
    half_down = (hi - np.nextafter(hi, -np.inf)) / 2.0
    bound = 2.0 * rel_err * np.abs(hi)
    return (half_up - lo > bound) & (lo + half_down > bound)


# --- the public functions -----------------------------------------------------


def _as_float_array(a, what: str) -> np.ndarray:
    arr = np.asarray(a, dtype=np.float64)
    if not np.all(np.isfinite(arr)):
        raise ValueError(f"{what}: non-finite input")
    return arr


def log(a, *, _rel_err: float = _DD_REL_ERR) -> np.ndarray:
    """Correctly rounded natural log, element-wise; refuses x <= 0 and non-finite.

    `_rel_err` exists for the tests alone: a huge value sends every element to
    the decimal path, which is how that path is driven on real data.
    """
    x = _as_float_array(a, "canonical.log")
    if np.any(x <= 0.0):
        raise ValueError("canonical.log: non-positive input")
    flat = np.ascontiguousarray(x).reshape(-1)
    hi, lo = _log_double_double(flat)
    out = hi.copy()
    out[flat == 1.0] = 0.0  # exact; the series gives it too, this states it
    undecided = ~_decided(hi, lo, _rel_err) & (flat != 1.0)
    for i in np.flatnonzero(undecided):
        out[i] = _decimal_round("ln", float(flat[i]))
    return out.reshape(x.shape)


def exp(a) -> np.ndarray:
    """Correctly rounded exp, element-wise; refuses non-finite input and results
    outside the double range. Decimal only: exp is used on the build path
    (log-log interpolation of the stopping values), never by the exact check,
    so it has no fast path to argue for."""
    x = _as_float_array(a, "canonical.exp")
    flat = np.ascontiguousarray(x).reshape(-1)
    out = np.empty_like(flat)
    memo: dict[float, float] = {}
    for i, v in enumerate(flat.tolist()):
        r = memo.get(v)
        if r is None:
            r = memo[v] = _decimal_round("exp", v)
        out[i] = r
    return out.reshape(x.shape)


def interp(x, xs, ys) -> np.ndarray:
    """Lin-lin interpolation, clamped at the ends exactly as `np.interp` is.

    Written as separate ufunc steps - search, subtract, divide, multiply, add -
    in `np.interp`'s own algebraic form, `slope * (x - xs[j]) + ys[j]`, so it
    agrees with `np.interp` bit for bit where the platform's build does not
    fuse that expression (the x86-64 wheels). Where it does (numpy 2.5.3's arm64
    wheels on macOS and Windows, seen on Lucas's machines 2026-09-25) the two differ by the product's rounding
    error, which near cancellation is many ulps of the result - that
    difference is the host's, and is exactly what this function removes. Nodes and clamped queries copy their ordinate
    directly, without evaluating an unused slope; a singleton table is constant.
    """
    x = np.asarray(x, dtype=np.float64)
    xs = np.asarray(xs, dtype=np.float64)
    ys = np.asarray(ys, dtype=np.float64)
    if xs.ndim != 1 or xs.shape != ys.shape or xs.size == 0:
        raise ValueError(
            "canonical.interp: xs and ys must be non-empty, 1-D, same length"
        )
    if xs.size == 1:
        return np.full(x.shape, ys[0], dtype=np.float64)
    flat = x.reshape(-1)
    # Last equal node wins at duplicate edge pairs. Clipping also selects the
    # correct endpoint for queries outside the grid.
    j = np.clip(np.searchsorted(xs, flat, side="right") - 1, 0, xs.size - 1)
    out = ys[j].copy()
    between = (j < xs.size - 1) & (flat > xs[j])
    k = j[between]
    dx = np.subtract(xs[k + 1], xs[k])
    dy = np.subtract(ys[k + 1], ys[k])
    slope = np.divide(dy, dx)
    offset = np.subtract(flat[between], xs[k])
    out[between] = np.add(np.multiply(slope, offset), ys[k])
    out[np.isnan(flat)] = np.nan
    return out.reshape(x.shape)


# Every finite double is an integer multiple of 2**-1074 (the smallest
# subnormal), so scaled by 2**1074 each one is an exact Python int.
_SUM_SCALE_BITS = 1074


def exact_sum(values) -> float:
    """The correctly rounded sum of finite doubles, by exact integer arithmetic.

    Each value becomes the integer n * 2**(1074 - k) where value = n / 2**k
    (`float.as_integer_ratio` is exact, and k <= 1074), the integers are added
    exactly, and the total is divided by 2**1074 once - int / int, which
    CPython rounds correctly in integer code. No floating-point addition
    happens, so no FPU precision mode, summation order or library can reach
    the result. ~0.4 us per value: 940,098 areas in the electron build cost
    0.4 s.
    """
    total = 0
    for v in values:
        num, den = float(v).as_integer_ratio()  # raises on inf and nan
        total += num << (_SUM_SCALE_BITS - (den.bit_length() - 1))
    return total / (1 << _SUM_SCALE_BITS)


def trapz(y, x) -> float:
    """Trapezoid integral of y over x, summed by `exact_sum`.

    The per-interval areas are separate ufunc steps, as `np.trapezoid` computes
    them; only the SUM differs, and it is the one thing that needed to:
    `np.trapezoid` ends in numpy's pairwise `add.reduce`, whose grouping is a
    property of numpy's source rather than of a standard.
    """
    y = np.asarray(y, dtype=np.float64)
    x = np.asarray(x, dtype=np.float64)
    if y.ndim != 1 or y.shape != x.shape:
        raise ValueError("canonical.trapz: x and y must be 1-D and the same length")
    widths = np.subtract(x[1:], x[:-1])
    heights = np.add(y[1:], y[:-1])
    areas = np.divide(np.multiply(widths, heights), 2.0)
    return exact_sum(areas.tolist())
