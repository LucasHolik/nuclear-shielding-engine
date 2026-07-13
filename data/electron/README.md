# NIST ESTAR reference tables

**Validation/regression reference only — never the runtime data source**
(the exact same policy as `data/photon/`'s XCOM files). These feed the
Phase 7 stage E1 acceptance gate (`data_pipeline validate`, permanent in
`tools/data_pipeline/tests/test_estar_validation.py`), which compares the
EEDL2017-derived stopping-power tables in `data/processed/electron.bin`
against an independently sourced dataset.

Provenance: retrieved 2026-07-13 from the NIST ESTAR database
(<https://physics.nist.gov/PhysRefData/Star/Text/ESTAR.html>, ICRU Report 37
methodology), default energy grid (10 keV – 1 GeV), one file per reference
material; each file's header records the material, ESTAR density and mean
excitation energy. Columns: kinetic energy (MeV), collision / radiative /
total mass stopping power (MeV cm²/g), CSDA range (g/cm²).

The material spread — H, Be, Al, Si, Fe, Cu, Ag, W, Pb, U, liquid water —
covers low to high Z, the W5 engine validation materials (water, Al, Pb),
a compound (water, compared through Bragg additivity, the engine's mixture
rule), and a gas-phase reference (H). Expected disagreement bands and their
physics are documented in `data_pipeline/validate_estar.py`.
