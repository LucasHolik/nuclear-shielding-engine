"""Comparing a committed log array against a freshly computed one (P1-D2/D3).

THE RULE (P1-D2), and it is the one distinction this module exists for: a
comparison is EXACT when both sides are computed in the same process on the
same host, and TOLERANT when one side came out of a committed file.

  * `tests/test_binfmt.py` writes a table and reads it back in one process, so
    its `np.array_equal` is a genuine claim about `binfmt.xs_table` — that the
    log components are the logs of the value components and not something
    else. It stays exact.
  * `tests/test_committed_binaries.py` reads logs out of a committed file and
    compares them against a `np.log` run on whatever machine is running the
    test. numpy's float64 log goes through per-CPU SIMD kernels and the host
    libm, and no part of that is bit-reproducible across glibc, Apple's libm and
    the MSVC UCRT, or across x86-64 and aarch64. Those sites call this module.

SINCE PHASE 10 P5 THE STORED LOGS ARE THE CORRECTLY ROUNDED LOG, not one
platform's (until 2026-09-23 they were a Linux box's `np.log`, from 2026-07).
That makes one more comparison possible, and it is EXACT: stored against
`canonical.log`, in the same file, because neither side is a host's libm. It
does not make this module obsolete. A correctly rounded log is still not what
a host's `np.log` returns, so a comparison against the HOST stays tolerant, and
this is the rule for it.

The stored logs are DATA (P1-D1). The engine binds them as spans straight into
the mapped file and never re-derives them; a stored value the reader must be
able to reproduce bit-for-bit would be a value with no reason to be stored. So
what a test may legitimately assert about them is that they describe the same
cross section the linear values do, to the precision a double can carry — not
that they are the bytes this host's libm would have produced.

THE TOLERANCE (P1-D3) is 4 ulp of the log, with a floor of 4 ulp of 1.0:

    |stored - fresh| <= 4 * max(ulp(fresh), 2**-52)

WHY AN ABSOLUTE TOLERANCE ON THE LOG IS THE PHYSICAL QUANTITY: d(exp x)/exp x
= dx, so a discrepancy in a stored ln IS the relative discrepancy of the cross
section it encodes.

WHY THE `max` FORM AND NOT `np.allclose`: allclose ADDS its rtol and atol
terms, so the budget it allows drifts with magnitude — driven with
`math.nextafter`, a matched-tolerance allclose was 4.38 ulp at ln(1e-30) but
13.55 ulp at ln(0.5). A tolerance whose strength depends on where in the table
you look is one nobody can state in a sentence. The `max` form is flat: +4
passes and +5 fails at every magnitude where an ulp of the log is the larger
term, verified here at sigma = 1e-30, 1e-10, 1e-3, 1e3, 1e10 and 1e30.

WHY THE FLOOR: at sigma ~ 1 barn the log passes through zero, where an ulp is
denormal-small and a pure ulp test degenerates into bit-equality — the one
thing that cannot hold across platforms. The floor states the meaningful claim
there instead: 4 * 2**-52 = 8.9e-16, a relative agreement of 8.9e-16 on the
cross section. Against a Phase 0 acceptance gate of ~1% and a strict leg of
0.98%, that is thirteen orders of margin; this tolerance cannot hide a data
defect, and one that admitted a real one would have to be about 1e13 times
larger.

WHY 4 RATHER THAN 1 OR 2: it is the precedent, not a measurement. It is the
figure `docs/edge_cases.txt` chose for the same class of problem in C++ (the
Phase 9 G1 entry on committed doubles derived from transcendentals), and one
number for one rule is worth more than a second number defended separately.

`tests/test_ulp.py` drives the boundary from both sides, in both regions.
"""

from __future__ import annotations

import numpy as np

# 4 ulp, per P1-D3 and the G1 precedent it inherits.
LOG_TOLERANCE_ULP = 4

# An ulp of 1.0. Below |ln| = 1 an ulp of the log is smaller than this, and a
# pure ulp test would degenerate towards bit-equality; the floor is what keeps
# the claim meaningful there. 4 * 2**-52 = 8.881784197001252e-16.
LOG_ULP_FLOOR = 2.0**-52


def assert_log_agrees(stored, fresh, what: str) -> None:
    """Assert a committed log array agrees with a fresh one per P1-D3.

    `stored` is the array read out of a committed `.bin`; `fresh` is the
    `np.log` this host just computed. `what` names the array for the failure
    message — element, table id and which component — because a test that
    fails on a platform nobody here has should say WHICH value and by how much
    on the first read, not print a truncated array.

    THERE IS NO TOLERANCE PARAMETER, deliberately (P1-D4: one helper, one rule
    in it). A per-site tolerance is the shape this function exists to replace —
    three copies of the same magic constant, free to drift apart — so the rule
    lives in `LOG_TOLERANCE_ULP` and a site that wanted a different one would
    be making a different claim and should have to say so here.

    Non-finite values on either side are a failure in their own right: NaN
    compares false against every tolerance, so a helper that did not check
    would pass silently on a corrupted table.
    """
    __tracebackhide__ = True
    stored = np.asarray(stored, dtype=np.float64)
    fresh = np.asarray(fresh, dtype=np.float64)

    if stored.shape != fresh.shape:
        raise AssertionError(
            f"{what}: shapes differ, stored {stored.shape} vs fresh {fresh.shape}"
        )
    if stored.size == 0:
        raise AssertionError(f"{what}: empty array (a committed log table has >= 2)")

    finite = np.isfinite(stored) & np.isfinite(fresh)
    if not bool(finite.all()):
        i = int(np.flatnonzero(~finite)[0])
        raise AssertionError(
            f"{what}: non-finite at index {i} of {stored.size}: "
            f"stored={stored[i]!r} fresh={fresh[i]!r}"
        )

    # The unit the discrepancy is measured in: an ulp of the log where that is
    # the larger term, an ulp of 1.0 near ln = 0. np.spacing of the magnitude
    # matches math.ulp, so the boundary cases in test_ulp.py are the same
    # arithmetic as this line. Every possible unit is a power of two (an ulp is,
    # and so is the floor), so dividing by it is exact and the comparison below
    # is the one P1-D3 states rather than a rounding of it.
    unit = np.maximum(np.spacing(np.abs(fresh)), LOG_ULP_FLOOR)
    discrepancy = np.abs(stored - fresh) / unit
    worst = int(np.argmax(discrepancy))
    if discrepancy[worst] > LOG_TOLERANCE_ULP:
        raise AssertionError(
            f"{what}: the committed log disagrees with this host's np.log by "
            f"{discrepancy[worst]:.4g} units, tolerance {LOG_TOLERANCE_ULP} "
            f"(P1-D3: {LOG_TOLERANCE_ULP} * max(ulp(fresh), 2**-52)). Worst of "
            f"{stored.size} values, at index {worst}: stored={stored[worst]!r} "
            f"fresh={fresh[worst]!r} delta={stored[worst] - fresh[worst]:.6g}, "
            f"unit={unit[worst]:.6g}. "
            f"{int(np.count_nonzero(discrepancy > LOG_TOLERANCE_ULP))} of "
            f"{stored.size} values are over budget."
        )
