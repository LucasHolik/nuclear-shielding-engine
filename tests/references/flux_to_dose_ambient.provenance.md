# Photon flux-to-dose conversion coefficients — provenance

`flux_to_dose_ambient.json` is a **committed regression reference**, never a
runtime input. It anchors the Phase 6 D6 route-(b) dose helper
(`nse::tally::FluxToDoseTable` / `fold_flux_to_dose`;
`tests/engine/tally/test_dose.cpp`).

## Source

Conversion coefficients from **photon fluence to ambient dose, calculated
using the kerma-approximation method** (h\*, pSv·cm²), from:

> ICRU/ICRP joint report, *Operational Quantities for External Radiation
> Exposure* (published as **ICRU Report 95**, 2020), Table A.5.1a, credited
> there to Endo (2017).

The 31 (energy, coefficient) pairs were transcribed verbatim from Table
A.5.1a of the report draft hosted at icrp.org
(`ICRU and ICRP Draft Joint Report Operational Quantities for External
Radiation Exposure.pdf`, retrieved 2026-07-12). Spot anchors: 0.10 MeV →
0.519 pSv·cm², 1.0 MeV → 4.49 pSv·cm².

## Why the kerma-approximation table (and not ICRP-74 H\*(10))

Two deliberate choices:

1. **Kerma approximation**: our engine transports photons with charged
   secondaries depositing locally (kerma) until Phase 7. Table A.5.1a is the
   report's kerma-approximation evaluation — the conversion is exactly as
   consistent with the transport fidelity as the tallies it folds.
2. **Ambient dose (ICRU 95) rather than ambient dose equivalent H\*(10)
   (ICRP 74)**: ICRU 95 is the current operational-quantity recommendation,
   replacing H\*(10). The rough plan named "ANSI/ANS-6.1.1 / ICRP-74 style"
   as the *pattern* (a committed dose-per-fluence table folded over a flux
   spectrum); the machinery is table-agnostic — a user can construct
   `FluxToDoseTable` from any published coefficient set (H\*(10),
   ANSI/ANS-6.1.1, effective dose) without engine changes.

The numbers are radiological-protection reference data (per-mill-level
tabulation accuracy); the unit tests use exact table values at grid points
and hand-computed log-log interpolants between them.
