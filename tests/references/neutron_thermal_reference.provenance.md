# Provenance: thermal (2200 m/s) neutron cross-section reference

Reference values for the N1 spot-check gate
(`data_pipeline/validate_neutron.py`, `tests/test_committed_neutron.py`)
and its C++ sibling (`tests/engine/data/test_neutron_regression.cpp`).

Source: the standard thermal-point (2200 m/s = 0.0253 eV) cross sections
compiled in S. F. Mughabghab, *Atlas of Neutron Resonances* (6th ed.,
Elsevier 2018) — the widely quoted constants, e.g. H-1 sigma_gamma =
0.3326(7) b, B-10 sigma_(n,alpha) = 3844(21) b, N-14 sigma_(n,p) =
1.83(3) b, Fe-56 sigma_gamma = 2.59(14) b, Pb-207 sigma_gamma =
0.712(12) b. Transcribed 2026-07-20; independently cross-checked against
the ENDF/B-VIII.0 evaluation at extraction time (all committed values
agree with the evaluation to well under their stated tolerance).

Tolerances are set at the few-percent level the evaluations agree with
the Atlas (plan N1.5); Pb-208's tiny capture value (0.23(3) mb) carries
its larger experimental uncertainty.

Deliberately **not** included (evaluation-vs-Atlas spread exceeds the
few-percent gate): C-12 capture (VIII.0 adopts ~3.86 mb against the older
3.53 mb compilation value) and O-16 capture (VIII.0 adopts ~0.170 mb
against the Atlas 0.190(19) mb). The B-10 1/v shape check is
data-internal (no external constant needed).

These values are a validation reference only, never a runtime input.
