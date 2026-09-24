"""A missing tertiary subshell is a radiative transition, under either pandas.

openmc's `AtomicRelaxation.transitions` DataFrames carry EADL's transition
table into `readers.read_relaxation`, and a RADIATIVE transition has no
tertiary subshell. How pandas spells that absence is part of what the reader
reads: pandas 2.2.3 gives `None`; pandas 3 stores the column as
`StringDtype(na_value=nan)` and gives `float('nan')` - and the reader's
original `0 if t is None else DESIGNATOR[t]` raised `KeyError: nan` on it
(Phase 10 P4-D8, measured). `readers._tertiary_designator` is the named rule:
a missing value of any spelling pandas uses is 0 (radiative), a known label is
its designator, and anything else is the KeyError it always was - an unknown
label is a data defect, not a radiative transition, so a helper that mapped
every non-string to 0 would hide one.

Driven here both ways under whichever pandas is installed, so the same cases
ran under 2.2.3 (where only `None` reaches it for real) before the pin moved,
and under 3.x after. The for-real check is the relaxation rebuild: the
relaxation.bin payload reproduced byte for byte under both pins.
"""

import math

import pytest

from data_pipeline import readers


@pytest.fixture(scope="module")
def pandas(openmc_installed):
    import pandas

    return pandas


def test_none_is_radiative(pandas):
    assert readers._tertiary_designator(None) == 0


def test_nan_is_radiative(pandas):
    assert readers._tertiary_designator(float("nan")) == 0
    assert readers._tertiary_designator(math.nan) == 0


def test_pandas_na_is_radiative(pandas):
    assert readers._tertiary_designator(pandas.NA) == 0


def test_a_known_label_is_its_designator(pandas):
    assert readers._tertiary_designator("K") == 1
    assert readers._tertiary_designator("N1") == readers.DESIGNATOR["N1"]


def test_an_unknown_label_is_still_an_error(pandas):
    with pytest.raises(KeyError):
        readers._tertiary_designator("not-a-subshell")


def test_the_installed_pandas_spells_a_missing_string_as_one_of_these(pandas):
    # What the reader actually receives, whichever pandas this is: a string
    # column with a missing entry, read back element by element as
    # read_relaxation reads df["tertiary"].
    df = pandas.DataFrame({"tertiary": ["K", None]})
    got = [readers._tertiary_designator(t) for t in df["tertiary"]]
    assert got == [1, 0]
