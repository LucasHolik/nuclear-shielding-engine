"""Offline evaluated-data preprocessor for the nuclear shielding engine.

Phase 0 of the project: fetch the EPICS2017 sublibraries (EPDL/EEDL/EADL),
convert them via openmc.data into the NSDB binary format specified in
docs/data_format.md, and validate the photon output against the committed
NIST XCOM reference files.

Developer-only tooling: nothing in the engine imports or requires Python.
"""

__version__ = "0.1.0"
