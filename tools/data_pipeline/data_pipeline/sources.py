"""Pinned upstream data sources: URLs and SHA-256 hashes.

This module is data, not code. Adding a new library (e.g. ENDF/B-VIII
neutron files in Phase 8) means adding rows here and, if it is a new payload
type, a new extractor module — never changing the fetch/convert machinery.

The hashes were recorded from the first verified download (2026-07-06) and
freeze the inputs forever: a hash mismatch on fetch is a hard error, never a
warning.
"""

from __future__ import annotations

from dataclasses import dataclass


@dataclass(frozen=True)
class Source:
    name: str          # short identifier, also used in manifests
    filename: str      # name under the raw-data cache directory
    url: str
    sha256: str        # hex digest of the file as downloaded
    library: str       # human-readable library identification
    sublibrary: str


# The EPICS2017 archive on the IAEA Nuclear Data Section server. The main
# /epics/ page tracks the newest release (EPICS2023); the 2017 release is
# permanently archived under /epics2017/. ENDF2017/ holds the ENDF-6
# translations (one concatenated file per sublibrary, all elements Z=1-100).
_EPICS2017_BASE = "https://www-nds.iaea.org/epics2017/ENDF2017"

SOURCES: tuple[Source, ...] = (
    Source(
        name="epdl2017",
        filename="EPDL2017.ALL",
        url=f"{_EPICS2017_BASE}/EPDL2017.ALL",
        sha256="b582d416782a58f3e232c885ca0a21c47195535564988c1e4c8c246e4896f28c",
        library="EPICS2017",
        sublibrary="EPDL (photoatomic)",
    ),
    Source(
        name="eedl2017",
        filename="EEDL2017.ALL",
        url=f"{_EPICS2017_BASE}/EEDL2017.ALL",
        sha256="f2e8eabee8f92ca8d719dcbf77f8a70b9417724f76db66737ee9fd7477d0fd73",
        library="EPICS2017",
        sublibrary="EEDL (electroatomic)",
    ),
    Source(
        name="eadl2017",
        filename="EADL2017.ALL",
        url=f"{_EPICS2017_BASE}/EADL2017.ALL",
        sha256="3e95100afbbacb3cab7df47cfeb8bcd15fe4a63f60b0a12b13a281e0b19189f0",
        library="EPICS2017",
        sublibrary="EADL (atomic relaxation)",
    ),
)


def by_name(name: str) -> Source:
    for s in SOURCES:
        if s.name == name:
            return s
    raise KeyError(f"unknown source {name!r}")
