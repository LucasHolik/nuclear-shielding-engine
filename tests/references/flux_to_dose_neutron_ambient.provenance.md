# Neutron flux-to-dose conversion coefficients — provenance

`flux_to_dose_neutron_ambient.json` is a **committed regression reference**,
never a runtime input. It is the neutron sibling of `flux_to_dose_ambient.json`
(the photon table); the Phase 8 N5 cask run folds the neutron flux spectrum
with it and the secondary-photon spectrum with the photon table, since the two
species fold with different dose tables (N5-D2). It anchors the V-N5a unit gate
(`tests/engine/tally/test_dose.cpp`) through the same table-agnostic
`nse::tally::FluxToDoseTable` / `fold_flux_to_dose` helper (Phase 6 D6).

## Source

Conversion coefficients from **neutron fluence to ambient dose equivalent
H\*(10)** (pSv·cm²), from:

> ICRP Publication 74, *Conversion Coefficients for Use in Radiological
> Protection against External Radiation* (1996), **Table A.42**, H\*(10)
> ambient dose equivalent per unit neutron fluence.

The 55 (energy, coefficient) pairs were transcribed verbatim in-session from
the MCNP `DE`/`DF` dose-function cards (`de65` energies, `df65` coefficients,
labelled `ICRP-74 Table A.42  H*(10)  Ambient dose equivalent (pSv-cm^2)`)
reproduced as an appendix listing in:

> R.J. Traub, *Calculation of Ambient (H\*(10)) and Personal (Hp(10)) Dose
> Equivalent from a 252Cf Neutron Source*, **PNNL-19273** (Pacific Northwest
> National Laboratory, March 2010), calculation-sheet pages 121–123 (retrieved
> from pnnl.gov in-session, 2026-07-24).

Spot anchors: thermal 2.53e-8 MeV → 10.6 pSv·cm²; the ~1 keV minimum
1.0e-3 MeV → 7.90 pSv·cm²; 1.0 MeV → 416 pSv·cm²; the fast peak 2.0e1 MeV →
600 pSv·cm².

## Why ICRP-74 H\*(10) (and not the ICRU 95 operational quantity)

The photon table was transcribed from ICRU Report 95 (the current
operational-quantity recommendation). The equivalent neutron ambient-dose set
in ICRU 95 was not verifiably retrievable in this session, so — per the
Lockwood lesson (never commit a number we cannot source) and the N5-D1
fallback — the classic **ICRP-74 H\*(10)** neutron set is used, which was
verifiably sourced from PNNL-19273 above. It is the widely reproduced neutron
ambient dose-equivalent reference, spans 1e-9 MeV (below the thermal peak) to
201 MeV (well above the 20 MeV Watt/library ceiling), and covers the whole
transported cask spectrum with room to spare. The dose machinery is
table-agnostic, so swapping to an ICRU 95 neutron set later is a data change
with zero engine edits.

## Shape note

Unlike the photon table (monotone rising), the neutron h\*(E) is
non-monotonic: a thermal shoulder (~10–13 pSv·cm² below ~1 eV), a broad
minimum near 1 keV (~7.7 pSv·cm²), a steep rise through the resonance/fast
region to a peak of 600 pSv·cm² near 20 MeV, then a fall above the pion
threshold. Every tabulated value is positive, so log-log interpolation between
points (the shielding-code convention `FluxToDoseTable` implements) is
well-defined throughout. The numbers are radiological-protection reference data
(per-cent-level tabulation accuracy); the unit test uses exact table values at
grid points and hand-computed log-log interpolants between them.
