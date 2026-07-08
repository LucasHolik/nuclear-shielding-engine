# G-P buildup-factor reference — provenance

`buildup_gp.json` is a **committed regression reference**, never a runtime
input. It anchors the Phase 4 V3 scattered-field validation (plan sections 8,
9; `tests/engine/transport/test_buildup.cpp`).

## Source

The values are geometric-progression (G-P) photon **exposure/air-kerma buildup
factors** for a **point-isotropic source in an infinite medium** at 1 MeV, from
the tabulation of Harima et al. as republished in:

> J. K. Shultis and R. E. Faw, *Radiation Shielding*, American Nuclear Society.

We deliberately do **not** cite ANSI/ANS-6.4.3-1991 by name: it was
administratively withdrawn in 2001 (it missed the ANS 10-year update rule; a
revision is in progress at ORNL). The withdrawal is administrative, not a
repudiation of the underlying data, and the G-P factors are republished
independently by Shultis & Faw (plan decision D1).

The tabulated numbers are engineering data (a few-percent accuracy) and are
used here only as an order-of-magnitude / few-tens-of-percent sanity anchor.

## Geometry caveat (why the tolerance is loose)

Our Phase 4 problem is a **1-D slab with a monodirectional pencil beam**, and
the buildup we compute is `B = total transmission / uncollided transmission`.
The reference is a **point-isotropic source in an unbounded medium**. The two
geometries are physically different — a finite slab lets scattered photons leak
out the sides and back, and a pencil beam is not isotropic — so exact agreement
is not expected. The V3 test therefore checks the robust, self-consistent
physics (uncollided obeys Beer–Lambert with Σ_total; `B > 1`; `B` grows with
depth) and only *sanity-checks* magnitudes against these values within a
documented tolerance.

## Tier 2 (deferred)

The plan's Tier-2 acid test is a code-to-code comparison against Geant4 (or
published MCNP) for our *exact* 1-D slab, accepting overlapping error bars.
That requires an external transport code unavailable in this offline build
environment, so it is recorded as an explicit follow-up in the JSON
(`tier2_geant4_slab.status = "deferred"`) rather than silently dropped.
