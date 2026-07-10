# Data pipeline (Phase 0)

Offline preprocessor that turns the EPICS2017 evaluated libraries
(EPDL/EEDL/EADL, photons + electrons + atomic relaxation) into the NSDB
binaries the engine memory-maps at runtime. Developer-only tooling: the C++
engine and its users never touch Python. The binary layout is specified in
[`docs/data_format.md`](../../docs/data_format.md) — that document is the
engine/pipeline contract.

**The committed binaries in `data/processed/` are a regenerable cache; the
scripts here are the source of truth.** Anyone can rebuild bit-identical
binaries from scratch with the three commands below (asserted by
`tests/test_determinism.py`).

## Setup

```sh
python -m venv .venv && source .venv/bin/activate
pip install -e "tools/data_pipeline[test]"
```

openmc is installed from the GitHub source tree at pinned tag `v0.13.3`
(it is not on PyPI; 0.13.x installs as pure Python and we only use
`openmc.data`, never the transport binary). numpy/scipy/pandas are pinned to
the newest versions compatible with that tag.

## The three commands

```sh
python -m data_pipeline fetch        # download + SHA-256-verify EPICS2017 into data/raw/
python -m data_pipeline build        # convert to data/processed/{photon,electron,relaxation}.bin + manifests
python -m data_pipeline emit-header  # write engine/include/nse/data/atomic_weights.hpp from photon.json
python -m data_pipeline validate     # the acceptance gate: compare photon.bin against data/photon/ (XCOM)
python -m data_pipeline all          # all four
```

`emit-header` regenerates the committed C++ header of standard atomic weights
(Z = 1–100, verbatim from `photon.json`) plus `photon.bin`'s payload hash, so
the engine uses the exact A_i the Phase 0 gate used without parsing JSON at
runtime. It is a generated cache like the binaries: rerun it whenever the
binaries are rebuilt (`tests/test_emit_header.py` checks header↔manifest
agreement; the C++ suite checks the embedded hash against `photon.bin`).

`fetch` is idempotent (verified files are not re-downloaded) and hard-errors
on any hash mismatch. If the IAEA host is unreachable, point
`NSE_EPICS_MIRROR` at a directory mirror of the three `.ALL` files — hashes
are enforced regardless of origin. Raw files are gitignored and never
committed.

`validate` writes `data/processed/xcom_validation_report.json` and exits
non-zero on gate failure. The same gate runs in the test suite
(`tests/test_xcom_validation.py`), which needs no network and no raw files —
it compares the _committed_ binaries against the _committed_ XCOM reference.

Visual spot-check (plan step 4): `python -m data_pipeline.plot_spotcheck out.png`
overlays pipeline curves and XCOM points for Pb and Al.

## Tests

```sh
python -m pytest tools/data_pipeline/tests
```

Offline and headless. Two tests are environment-gated: the determinism test
skips unless `data/raw/` is populated, and the committed-binaries tests skip
if `data/processed/` is absent.

## Design (modified SOLID, see CLAUDE.md)

- one module per concern: `sources` (pinned URLs+hashes, pure data) /
  `fetch` / `readers` / `extract_*` / `window` / `binfmt` / `manifest` /
  `validate_xcom`; `cli` only glues.
- `readers.py` is the **only** module that imports openmc, and openmc is the
  only code that touches ENDF-6 — grep-enforced by
  `tests/test_openmc_isolation.py`. We hand-parse no evaluated format, ever.
  (The XCOM text files are our own committed format choice, so
  `validate_xcom.py` may parse those.)
- the NSDB container (`binfmt.py`) is generic — named float64/u64 arrays
  with a TOC. Adding neutron tables in Phase 8 means new TOC entries and a
  new extractor, not a format change.
- the payload layout serves the Phase 2+ hot path: flat little-endian
  arrays, 8-byte aligned, `ln(E)`/`ln(sigma)` precomputed, mmap-and-go.

## Validation result (Phase 0 gate, recorded 2026-07-06)

`19,607` comparisons across all Z = 1–100 at every in-window XCOM grid
point: **0 failures** (see the committed report for full detail).

| region                                                           | criterion                         | worst observed           |
| ---------------------------------------------------------------- | --------------------------------- | ------------------------ |
| total-without-coherent, E ≥ 10 keV                               | 1% strict                         | **0.98%** (median 0.10%) |
| pair production (nuclear & triplet), above near-threshold region | 1% strict                         | 0.07%                    |
| photoelectric & totals, 5–10 keV                                 | 2% (documented)                   | 1.25%                    |
| photoelectric & totals, < 5 keV off-edge                         | 20% (documented)                  | 17.0%                    |
| incoherent, everywhere dominant                                  | 1.5% (documented)                 | 1.25%                    |
| coherent                                                         | excluded from gate, 100% envelope | −73.6%                   |

Documented, physics-explained deviations from the flat 1% rule (all encoded
as explicit tolerances in `validate_xcom.Config`, all counted in the
report):

1. **Near-edge exclusion** (±2% around either library's edge energies):
   XCOM and EPDL2017 place absorption edges at slightly different energies;
   a pointwise comparison there measures edge position, not data quality.
2. **Few-keV photoelectric**: XCOM (unrenormalised Scofield) and EPDL2017
   genuinely diverge below ~5 keV in the M/N-edge forest of mid/high-Z
   elements — the plan's named "known candidate" region.
3. **Incoherent 1.5%**: XCOM applies radiative/double-Compton corrections
   at high energy and treats binding slightly differently.
4. **Coherent excluded**: EPDL2017 includes anomalous scattering factors,
   XCOM does not; near edges this suppresses coherent scattering by tens of
   percent. This is a deliberate library-methodology choice (EPICS2017 is
   the locked runtime source); the 100% envelope still catches unit or
   extraction errors. Coherent never changes photon energy and is excluded
   from XCOM's own "total without coherent" for the same reason.
5. **Pair production within 2× threshold**: 10% on tiny, steeply rising
   near-threshold values (dominance filtering removes most of these anyway).

Also recorded: mass-attenuation conversion uses XCOM's conventional
reference-isotope atomic weights for elements with no standard atomic weight
(Tc, Pm, Po–Fm); EPICS2017 declares a different reference isotope for Tc,
Pu and Es, which would otherwise masquerade as a constant per-element error
of up to 2.1%. The weights used are recorded in `photon.json`.

## Committed binary sizes (investigated per plan step 8)

`photon.bin` 50.5 MB, `electron.bin` 4.1 MB, `relaxation.bin` 3.3 MB. The
plan predicted "a few MB" total; the excess is real data, not waste:
EPDL2017 (unlike EPDL97-era libraries) tabulates photoionisation on very
dense grids — the Z=1–100 median is ~6,700 points for the total and each
subshell carries its own grid (25 MB subshell tables + 20 MB totals; every
other process together is ~5 MB). Phase 0 ships the evaluation verbatim;
if Phase 2 wants a thinned fast-path grid, that becomes a documented,
tested derived artifact of the phase that needs it.
