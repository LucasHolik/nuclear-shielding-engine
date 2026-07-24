# Layered-slab neutron transmission — provenance (N5-D6, O2)

`neutron_slab_transmission.json` anchors V-N5d (the N5.4 integral benchmark;
`tests/engine/transport/test_neutron_benchmark.cpp`).

## Status: NON-EXTERNAL self-reference — the phase stays OPEN on O2

N5-D6 sets a preference order for the external benchmark:
1. a published measured layered-slab transmission benchmark (Shultis & Faw);
2. a published MCNP/OpenMC sample-problem result with citable numbers;
3. if NEITHER is verifiably retrievable in-session, land the harness wired with
   a **pinned self-reference clearly labelled non-external**, and the phase
   **does not close** on V-N5d until a session can source the reference.

This session could not verifiably retrieve a measured layered-slab neutron
transmission benchmark with committable numbers and provenance (the candidate
sources located — Shultis & Faw *Radiation Shielding*, the CIAE leakage-spectra
benchmarks, engineering removal-cross-section white papers — were either
paywalled or did not yield a clean, transcribable transmission table in this
session). Per the Lockwood lesson (never commit a number we cannot source) the
harness therefore lands under **rule 3**:

- The **analytic** leg is a genuine, self-contained physics gate that needs no
  external number: the UNCOLLIDED (first-flight) transmission of a monoenergetic
  neutron beam through a layered slab is exactly
  `T_uncollided = exp(-sum_layers Sigma_t(E) * x_layer)`, with each layer's
  `Sigma_t(E)` read from the committed ENDF/B-VIII.0 library — the V-N2b
  Beer-Lambert anchor extended to a layered stack. This leg is a permanent
  regression.
- The **integral** leg (total transmission + secondary-photon production) is a
  pinned SELF-REFERENCE captured from this engine at a fixed seed and history
  count — it pins the code against regressions but is **NOT an external
  benchmark**. It carries no independent authority.

**Consequence (recorded in changes_N5.txt and the rough_plan Phase 8 entry):**
every other V-N5 gate is green, but V-N5d's external-benchmark requirement is
UNMET, so Phase 8 is not formally closed on O2. A follow-up session with
verifiable access to a published slab-transmission benchmark must transcribe it
here (with provenance) and replace the integral leg's self-reference; only then
does the phase close on O2.

## Configuration pinned by the self-reference

A 1D slab stack along +x: water (10 cm) then iron (5 cm), a 2.0 MeV neutron
pencil beam on the -x face, materials neutron-bound (photon-bound for the
secondary-gamma leg) against the committed binaries. The recorded quantities
(seed and history count in the test) are the uncollided transmission (checked
against the analytic exponential) and the total transmission.
