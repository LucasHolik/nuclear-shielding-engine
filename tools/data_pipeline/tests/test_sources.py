"""The pinned-source table is well-formed."""

import re

from data_pipeline.sources import SOURCES, by_name


def test_sources_well_formed():
    assert len(SOURCES) >= 3
    names = [s.name for s in SOURCES]
    assert len(set(names)) == len(names)
    filenames = [s.filename for s in SOURCES]
    assert len(set(filenames)) == len(filenames)
    for s in SOURCES:
        assert re.fullmatch(r"[0-9a-f]{64}", s.sha256), s.name
        assert s.url.startswith("https://"), s.name
        assert s.url.endswith(s.filename), s.name


def test_epics2017_sublibraries_present():
    for name in ("epdl2017", "eedl2017", "eadl2017"):
        assert by_name(name).library == "EPICS2017"
