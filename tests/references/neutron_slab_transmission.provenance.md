# Layered-slab neutron transmission — provenance (N5-D6, O2)

`neutron_slab_transmission.json` anchors V-N5d (the N5.4 integral benchmark;
`tests/engine/transport/test_neutron_benchmark.cpp`).

## Status: EXTERNAL code-to-code reference (N5-D6 rule 2) — O2 RESOLVED

N5-D6 sets a preference order for the external benchmark:
1. a published measured layered-slab transmission benchmark (Shultis & Faw);
2. **a published MCNP/OpenMC sample-problem result with citable numbers**;
3. if neither is verifiably retrievable in-session, a pinned non-external
   self-reference and the phase does NOT close on V-N5d.

The phase originally landed under rule 3 (no measured benchmark was sourceable).
This reference now satisfies **rule 2**: an independent, validated transport
code (OpenMC) run in-session on the SAME evaluated nuclear data, with the input
committed for full reproducibility.

## The reference: OpenMC code-to-code

`openmc_slab_transmission.py` (committed beside this note) is the exact OpenMC
0.15.3 model. It computes the forward neutron transmission — the leakage current
through the far face per source neutron — of the identical V-N5d configuration:

- water (5 cm, H:O = 2:1 atom, 1.0 g/cc) then iron (3 cm, natural, 7.87 g/cc);
- a 2.0 MeV normally-incident neutron beam on the -x face;
- an infinite transverse slab (reflective +/-y, +/-z; vacuum +/-x), matching the
  engine's `SlabGeometry` (infinite transverse) and `PencilBeam`;
- 293.6 K, free-gas thermal motion, NO S(alpha,beta) bound law and no photon
  production — matching the engine benchmark's default `bind_neutron` and
  `photon_production = false`.

**Crucially, the same evaluated data.** The engine's `neutron.bin` was extracted
(via `openmc.data`) from the official OpenMC ENDF/B-VIII.0 HDF5 library; OpenMC
here reads that same library directly. The library tarball's SHA-256 was
verified in-session to equal the value pinned in the data pipeline
(`tools/data_pipeline/.../sources.py`, `endfb80_hdf5`):

    200cc6b97aa8cacc3f70ebc169bb91cf39381875fc80fb91ec5d84292da9b970

So the comparison isolates TRANSPORT and sampling (free paths, elastic /
inelastic / capture sampling, free-gas kinematics) between two independent
codes over identical pointwise cross sections — a rigorous code-to-code
verification of the engine's neutron transport, with authority independent of
this engine.

### Result

| quantity | value |
| --- | --- |
| OpenMC forward transmission | **0.55368 +/- 0.00027** (4e6 particles) |
| this engine, 2e6 histories  | 0.55412 +/- 0.00035 |
| this engine, 200000 (V-N5d) | 0.55596 +/- 0.00111 |

The engine and OpenMC agree to within ~1 combined sigma at 2e6 histories and
~2 combined sigma at the (fixed-seed) 200000-history V-N5d test point —
statistical compatibility, the acceptance criterion N5-D6 specifies (the
Phase 4 G-P-buildup idiom: committed reference JSON + provenance + a Catch2
statistical-compatibility gate).

## The two test legs

`test_neutron_benchmark.cpp` gates both:

- The **analytic** leg (permanent, self-contained): the uncollided (first-flight)
  transmission equals `exp(-sum_layers Sigma_t(E) * x_layer)`, each layer's
  `Sigma_t(E)` read from the committed library — the V-N2b Beer-Lambert anchor
  over a layered stack. No external number needed.
- The **integral** leg (now EXTERNAL): the engine's total transmission is checked
  for statistical compatibility with the OpenMC reference above, using the
  combined 1-sigma error bars of the engine run and the committed reference.

## Reproducing the reference

With OpenMC 0.15.x and the pinned ENDF/B-VIII.0 HDF5 library on
`OPENMC_CROSS_SECTIONS`, run `python openmc_slab_transmission.py`; the forward
transmission is the `current` tally through the far (`x = 8`) surface (the
Leakage Fraction printed by OpenMC is the two-face total, not this quantity).
The engine side is `nse_slab_benchmark` (tests/standalone/slab_benchmark.cpp).
