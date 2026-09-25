"""The ENDF float parse is the host C runtime's - stated and tested (P4-D4).

Every stored cross section begins as an 11-column ENDF-6 field turned into a
double. From openmc 0.15.1 that parse is the `endf` package's compiled
`float_endf`, which ends in C++ `std::atof` - as openmc 0.13.3's `endf.c`
ended in `atof`. So the committed bytes have always depended on the HOST's
`strtod` being correctly rounded. canonical.py names ONE assumption about the
host (binary64 with no extended-precision intermediates); THIS IS THE SECOND,
and it gets the same treatment: named in docs/edge_cases.txt and here, and
checked on every host the `pipeline` job runs on. glibc's `strtod` is
correctly rounded (a sweep of all 8.8 million numeric EPICS2017 fields
agreed bit for bit on Linux x86-64, plan.txt P4); Apple's agreed on every
field that reaches a byte (P5's macOS rebuild); the MSVC UCRT's is the host
this check was written for (plan.txt P4-O3).

THE ORACLE IS endf's OWN REFERENCE PARSER, `py_float_endf` - a regex that
inserts the missing `e`, then Python's `float()`, which is David Gay's
correctly rounded conversion on every host. So this file hand-parses nothing:
the rule CLAUDE.md sets for the pipeline (never hand-write ENDF parsing) holds
for its tests too. Equality is BITWISE, so a signed zero or a one-ulp
disagreement both count.

EVERY FIELD IS EXACTLY 11 COLUMNS, because that is the contract the compiled
parser implements and the only way openmc calls it (`line[:11]`, ...):
measured, a 12-character "1.234567E+6" with a leading blank is read as its
first eleven characters and comes back as 1.2345... - a different number. The
first case below pins the length, so a corpus entry that silently tests the
truncation instead of the parse cannot be added.

The full sweep over every EPICS field is NOT a case: the determinism rebuild
already proves it for every field that reaches a byte, and the machines that
lack the raw data could not run it anyway.
"""

import math
import struct

# Test data, not a data file the pipeline reads. Grouped by the parser
# weakness each group is aimed at.
CORPUS = (
    # --- the spellings EPICS2017 actually uses, copied from the three files
    # (one real field per shape found by a survey of every numeric field):
    # fixed-point with and without leading digits, E-notation with 4-6
    # significant digits, trailing blanks, an integer-valued field, and the
    # all-zero one.
    " 1000.00000",
    " .999241400",
    "-.930000000",
    "-1.00000000",
    " 274896030.",
    " 572.      ",
    "999999.    ",
    "7.         ",
    " 0.0       ",
    " 5.61488E-4",
    "5.45278E-16",
    "-1.8963E-11",
    " 1.0000E+11",
    "1.41421E+10",
    # --- the three spellings ENDF-6 allows for one number: the "e-less" form
    # (sign of the exponent with no E, the form NJOY writes), E-notation, and
    # plain fixed point - which must all agree with each other as well.
    " 1.234567+6",
    "1.234567E+6",
    "  1234567.0",
    # --- both signs, of the mantissa and of the exponent, and signed zero
    # (a parser that returns +0.0 for "-0.0" changes a stored bit).
    "-1.234567-6",
    " 1.234567-6",
    "-1.234567+6",
    "-0.0       ",
    "-0.000000+0",
    # --- the magnitudes EPICS stores at its ends: the smallest nonzero field
    # in the three files (8.1829E-39) and the largest (1.0000E+11).
    " 8.1829E-39",
    "-8.1829E-39",
    # --- outside Clinger's exact fast path (|decimal exponent| > 22): the
    # result is no longer one correctly rounded multiply or divide by an
    # exactly representable power of ten, which is where a strtod that cuts
    # corners gets it wrong.
    " 6.02214+23",
    " 1.60218-19",
    " 3.14159-30",
    " 2.71828+25",
    # --- EXACT HALFWAY CASES: the decimal value lies precisely on the
    # midpoint between two adjacent doubles, so only round-half-to-even picks
    # the right one (1e23 is the classic: it rounds DOWN, to
    # 9.999999999999999e22). Found offline with exact integer arithmetic over
    # every 6-digit mantissa at these exponents.
    "1.00000E+23",
    " 1.00000+23",
    "-1.0000E+23",
    " 7.00000+22",
    "-7.0000E+22",
    "1.00008E+22",
    "1.00064E+23",
    "1.01376E+25",
    # --- NEAR-HALFWAY: within about 1e-6 of an ulp of a midpoint, the closest
    # 6-digit mantissas found at these exponents, so a parser that computes
    # with too few guard bits lands on the wrong side.
    "4.84031E-39",
    "1.57220E-30",
    "1.59690E-16",
    " 8.57457E-4",
    # --- the edges of binary64 itself, far past anything EPICS stores: just
    # above the smallest normal, the smallest subnormal (both signs), and a
    # value near the largest finite double.
    " 2.2251-308",
    " 4.9407-324",
    "-4.9407-324",
    " 1.7976+308",
)


def _bits(x: float) -> bytes:
    return struct.pack("<d", x)


def disagreements(fields, parse, reference) -> list[str]:
    """Every field on which `parse` and `reference` differ in any bit, as
    sentences. A pure function, so it is driven both ways below with
    synthetic parsers and the real comparison needs no second rule."""
    out = []
    for field in fields:
        got, want = parse(field), reference(field)
        if _bits(got) != _bits(want):
            out.append(
                f"{field!r}: the compiled parse gives {got.hex()}, the "
                f"reference {want.hex()}"
            )
    return out


def test_every_corpus_field_is_one_endf_field():
    wrong = [f for f in CORPUS if len(f) != 11]
    assert wrong == [], f"not 11 columns: {wrong}"
    assert len(set(CORPUS)) == len(CORPUS), "a corpus entry is duplicated"


# --- the comparison, driven both ways with parsers that need no openmc ------


def test_the_comparison_passes_two_identical_parsers():
    assert disagreements(CORPUS[:5], float, float) == []


def test_the_comparison_flags_a_one_ulp_disagreement():
    def one_ulp_high(field):
        return math.nextafter(float(field), math.inf)

    found = disagreements(["  1234567.0", " 1000.00000"], one_ulp_high, float)
    assert len(found) == 2
    assert "'  1234567.0'" in found[0]


def test_the_comparison_flags_a_signed_zero():
    found = disagreements(["-0.0       "], lambda f: 0.0, float)
    assert len(found) == 1


# --- the real parsers ----------------------------------------------------------


def test_openmc_parses_through_the_compiled_endf_function(openmc_installed):
    # The corpus is only evidence about the stored bytes if the function it
    # tests is the one openmc's readers call, and only a test of the HOST
    # if that function is compiled code rather than a Python fallback.
    import endf.records
    import openmc.data.endf

    assert openmc.data.endf.float_endf is endf.records.float_endf
    assert type(endf.records.float_endf).__name__ == "builtin_function_or_method"
    assert endf.records.float_endf is not endf.records.py_float_endf


def test_the_compiled_parse_matches_the_reference_bit_for_bit(openmc_installed):
    from endf.records import float_endf, py_float_endf

    found = disagreements(CORPUS, float_endf, py_float_endf)
    assert found == [], (
        "the host C runtime's strtod rounds these ENDF fields differently from "
        "Python's correctly rounded float() - a rebuild on this host would not "
        "reproduce the committed bytes (plan.txt P4-O3; not a flake, and not a "
        "case for a platform skip):\n  " + "\n  ".join(found)
    )
