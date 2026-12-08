# Data pipeline

Offline preprocessor that converts EPICS2017 (EPDL/EEDL/EADL: photons,
electrons and atomic relaxation) and ENDF/B-VIII.0 (OpenMC HDF5 incident
neutron and thermal S(alpha,beta)) into the NSDB binaries memory-mapped by the
engine at runtime. This is developer-only tooling: the C++ engine and its users
never invoke Python. The binary contract is specified in
[`docs/data_format.md`](../../docs/data_format.md).

**The binaries in `data/processed/*.bin` are a regenerable cache distributed as
a GitHub Release asset and fetched by `scripts/fetch_data.py`, while the
`*.json` manifests remain committed in git.** Anyone can rebuild bit-identical
binaries from scratch with the commands below on any supported platform
(asserted by `tests/test_determinism.py`).

## Setup

```sh
conda create -n nse python=3.12 && conda activate nse
pip install -e "tools/data_pipeline[test]"
```

The package targets **Python 3.12** (`requires-python = ">=3.12, <3.13"`), the
minor accepted by every pinned dependency and tested by the `pipeline` CI job.

`openmc` is installed from GitHub at pinned tag `v0.15.3` (pure Python; only
`openmc.data` is used, never the transport binary), alongside pinned `endf`,
`numpy` and `pandas`. Every dependency ships `cp312` wheels on **Linux**
(x86-64 and aarch64), **macOS** (Apple Silicon) and **Windows** (x86-64 and
ARM64), so installation requires `git` on `PATH` and **no C compiler or HDF5
development libraries** (verified on CI with `--only-binary=:all:` and asserted
by `tests/test_openmc_install.py`). Pin rationales live in
[`pyproject.toml`](pyproject.toml).

**Runtime users do not need this environment.** Building, testing, running or
shipping the C++ engine, CLI and GUI only requires the processed binaries
fetched once via `scripts/fetch_data.py` (Python >= 3.9 standard library only).

## Cross-platform determinism (`canonical.py`)

Every derived number written to an NSDB binary is defined by a standard in
[`data_pipeline/canonical.py`](data_pipeline/canonical.py), not by host `libm`
or SIMD kernels: precomputed `ln E` / `ln sigma` columns use correctly rounded
logs, electron derived stopping tables use correctly rounded `ln`/`exp`,
separate IEEE operations and correctly rounded sums, and all remaining arrays
are copied from evaluated files. `build-epics` therefore reproduces the
photon, electron and relaxation payloads bit for bit on every platform.

- **Writer rule**: take every `log`, `exp`, `interp`, `trapezoid` and floating
  reduction from `canonical`. `tests/test_canonical_arithmetic.py` statically
  scans every module on a writer's path and fails on direct NumPy equivalents
  (`np.log`, `np.exp`, `np.interp`, `np.trapezoid`, `**`, `@` or floating
  reductions).
- **Consumer and test rule**: the engine maps stored `ln E` / `ln sigma` spans
  directly to avoid per-lookup `std::log`, and payload integrity is verified by
  SHA-256. Tests may check tolerance against linear values (`tests/ulp.py`) or
  exact agreement with `canonical.log`, never bit-equality against host
  `np.log`.
- **Never regenerate locally to fix a failing test**: an unexpected rebuild
  diff indicates either an intentional pipeline change or a leak past
  `canonical`. Regenerating also changes `photon.bin`'s payload SHA-256,
  desynchronising `engine/include/nse/data/atomic_weights.hpp` until
  `emit-header` is re-run and diverging from the published release asset.

## Commands

```sh
python -m data_pipeline fetch          # download + SHA-256-verify EPICS2017 +
                                       # ENDF/B-VIII.0 HDF5 tarball (~3.4 GB) into data/raw/
python -m data_pipeline build          # build all five data/processed/*.bin + manifests
python -m data_pipeline build-epics    # photon, relaxation, electron only (needs EPICS2017)
python -m data_pipeline build-neutron  # neutron pair only (needs ENDF/B-VIII.0 tarball)
python -m data_pipeline emit-header    # write engine/include/nse/data/atomic_weights.hpp
python -m data_pipeline validate       # run XCOM, ESTAR and Atlas 2200 m/s gates
python -m data_pipeline all            # fetch + build + emit-header + validate
```

- `fetch` is idempotent and hard-errors on any SHA-256 mismatch. Set
  `NSE_EPICS_MIRROR` (directory of the three `.ALL` files) or `NSE_ENDF_MIRROR`
  (mirror serving `endfb80.tar.xz`) if upstream hosts are unreachable; hashes
  are still enforced. `data/raw/` is gitignored.
- `build-neutron` extracts the preset material subset (39 nuclides and 2
  thermal S(alpha,beta) laws at 293.6 K) through `openmc.data` (`v0.15.3`) and
  writes `neutron.bin` and `neutron_thermal.bin`
  ([`docs/data_format.md`](../../docs/data_format.md) sections 3.4-3.5).
- `emit-header` writes standard atomic weights (`Z = 1-100` from
  `photon.json`) and `photon.bin`'s payload SHA-256 into
  `engine/include/nse/data/atomic_weights.hpp` (`tests/test_emit_header.py`
  and the C++ suite verify header-manifest-binary agreement).
- `validate` writes `data/processed/xcom_validation_report.json` and
  `data/processed/estar_validation_report.json` and exits non-zero on failure.
  The test suite runs the same gates offline against `data/processed/*.bin`
  (`tests/test_xcom_validation.py`, `tests/test_estar_validation.py`,
  `tests/test_committed_neutron.py`).
- Visual spot-check: `python -m data_pipeline.plot_spotcheck out.png` overlays
  pipeline curves and XCOM points for Pb and Al.

## Tests and CI

```sh
python -m pytest tools/data_pipeline/tests
python tools/data_pipeline/tests/run_suite.py [pytest args]
```

`run_suite.py` checks the Python minor and pinned package versions against
`pyproject.toml` before running `pytest`. All tests run offline and
headlessly; `test_determinism.py` and `test_neutron_roundtrip.py` skip unless
`data/raw/` is populated, and processed-binary checks skip when
`data/processed/*.bin` are absent.

The `pipeline` CI job runs `run_suite.py` across all five runners
(`ubuntu-latest`, `ubuntu-24.04-arm`, `macos-latest`, `windows-latest`,
`windows-11-arm`) in `.github/workflows/ci.yml` and the matching local scripts
under `scripts/`, installing with `--only-binary=:all:` to enforce zero-compiler
installs and running `tests/test_openmc_install.py` and
`tests/test_endf_float_parse.py` (comparing C `strtod` against Python's
correctly rounded parse bit for bit).

- **Explicit UTF-8 text I/O**: every file read/write in the package and tests
  must specify `encoding="utf-8"` (and `newline="\n"` on writes), guarded by
  `tests/test_text_encoding.py` (see [`docs/edge_cases.md`](../../docs/edge_cases.md)).
- **Suite floor and LFS guard** ([`tests/conftest.py`](tests/conftest.py)):
  unfiltered runs fail if fewer than `PASSED_FLOOR` cases pass or any unexpected
  skip occurs. Absent `data/processed/*.bin` skips processed-binary tests,
  whereas leftover Git LFS pointers trigger a hard error via
  `refuse_lfs_pointers()` directing callers to `scripts/fetch_data.py`. When
  adding tests, update `PASSED_FLOOR` in the same change.

## Design

Follows modified SOLID (see [`AGENTS.md`](../../AGENTS.md)):

- One module per concern: `sources` (pinned URLs/hashes), `fetch`, `readers`,
  `extract_*`, `window`, `binfmt`, `manifest`, `validate_*` and `canonical`,
  with `cli` only wiring commands.
- `readers.py` is the sole module importing `openmc`, and no package module
  imports `endf` directly (enforced by `tests/test_openmc_isolation.py`).
  Evaluated libraries are never hand-parsed (`validate_xcom.py` parses only our
  committed XCOM reference text files).
- `binfmt.py` writes a generic NSDB container (named `float64`/`uint64` arrays
  with a TOC), flat 8-byte-aligned little-endian payloads with precomputed
  `ln(E)` / `ln(sigma)` for direct runtime memory-mapping.

## Validation gates and processed binaries

### XCOM photon gate (`validate_xcom.py`)

`19,607` comparisons across `Z = 1-100` at every in-window XCOM grid point: **0
failures**.

| Region | Criterion | Worst observed |
| --- | --- | --- |
| Total without coherent, E >= 10 keV | 1% strict | **0.98%** (median 0.10%) |
| Pair production (nuclear & triplet), above near-threshold | 1% strict | 0.07% |
| Photoelectric & totals, 5-10 keV | 2% (documented) | 1.25% |
| Photoelectric & totals, < 5 keV off-edge | 20% (documented) | 17.0% |
| Incoherent, everywhere dominant | 1.5% (documented) | 1.25% |
| Coherent | Excluded, 100% envelope | -73.6% |

Documented methodology deviations in `validate_xcom.Config`: near-edge
exclusion (±2% around either library's edge energies), < 5 keV M/N-edge
photoelectric divergence, 1.5% high-energy incoherent radiative/binding
corrections, excluded coherent scattering (EPDL2017 anomalous scattering
factors vs XCOM), and 10% pair-production tolerance within 2x threshold. Mass
attenuation uses XCOM's reference-isotope atomic weights for elements without
standard atomic weights (`Tc`, `Pm`, `Po-Fm`; recorded in `photon.json`).

### ESTAR electron gate (`validate_estar.py`)

`1,749` comparisons (collision/radiative mass stopping power and CSDA range at
every ESTAR grid point in 10 keV - 20 MeV across 11 reference materials: H, Be,
Al, Si, Fe, Cu, Ag, W, Pb, U, liquid water): **0 failures**.

| Region / quantity | Tolerance | Worst observed |
| --- | --- | --- |
| S_col, 10-100 keV (shell-model differences) | 8% | -5.3% (Fe, 12.5 keV) |
| S_col, 0.1-20 MeV (density effect / I-values) | 8% | +7.4% (Cu, 3.5 MeV) |
| S_col, Al & Pb, 0.1-20 MeV (tightness canary) | 2.5% | -2.0% (Al, 0.125 MeV) |
| S_rad, everywhere (Seltzer-Berger) | 5% | +3.5% (H, 20 MeV) |
| CSDA range, 10-100 keV | 10% | -9.1% (U, 10 keV) |
| CSDA range, 0.1-20 MeV | 7% | -5.4% (Cu, 5.5 MeV) |
| H (gas): S_col / CSDA envelope | 16% / 11% | -14.1% / +9.2% (20 MeV) |

ESTAR's H2 gas reference retains the relativistic rise suppressed in condensed
references, explaining the wider H gas envelope.

### Neutron gate and processed binary sizes

- **Sizes**: `photon.bin` 50.5 MB (dense EPDL2017 photoionisation and subshell
  grids), `electron.bin` 14.9 MB, `relaxation.bin` 3.3 MB, `neutron.bin` 70.5
  MB (39 nuclides on verbatim NJOY union grids), `neutron_thermal.bin` 40.1 MB
  (2 S(alpha,beta) laws).
- **Neutron gate (`validate_neutron.py` / `tests/test_committed_neutron.py`)**:
  all 9 Atlas 2200 m/s spot checks pass (worst +1.07%, Al27 capture), B10 `1/v`
  shape holds within 0.03%, all 32,949 stored distributions are normalised
  within 8.4e-6 (continuous) / 1.3e-7 (mu sets), and family-sum vs partials
  agree within 3.7e-5.

See [`docs/completed_plan.md`](../../docs/completed_plan.md) and
[`docs/future_work.md`](../../docs/future_work.md) for historical pipeline phases
and deferred items.
