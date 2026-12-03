# Data pipeline (Phase 0; neutron extension Phase 8 N1)

Offline preprocessor that turns the EPICS2017 evaluated libraries
(EPDL/EEDL/EADL, photons + electrons + atomic relaxation) and the
ENDF/B-VIII.0 pre-processed neutron library (the official OpenMC HDF5
distribution, incident neutron + thermal S(alpha,beta)) into the NSDB
binaries the engine memory-maps at runtime. Developer-only tooling: the C++
engine and its users never touch Python. The binary layout is specified in
[`docs/data_format.md`](../../docs/data_format.md) — that document is the
engine/pipeline contract.

**The binaries in `data/processed/*.bin` are a regenerable cache (distributed as a
GitHub Release asset and fetched by `scripts/fetch_data.py`, while the
`*.json` manifests remain committed in git); the scripts here are the source of
truth.** Anyone can rebuild bit-identical binaries from scratch with the
commands below, on any platform (asserted by `tests/test_determinism.py`; see
"nobody's platform's bytes" below).

## Setup

```sh
conda create -n nse python=3.12 && conda activate nse
pip install -e "tools/data_pipeline[test]"
```

The package declares **one Python, 3.12** (`requires-python = ">=3.12, <3.13"`,
Phase 10 P4-D1): the one minor every pinned dependency accepts, and the one the
`pipeline` CI job tests on every platform.

openmc is installed from the GitHub source tree at pinned tag `v0.15.3` (it is
not on PyPI, so pip builds it from git and needs `git` on `PATH`; we only use
`openmc.data`, never the transport binary). From 0.15.1 that build is **pure
Python**: openmc's Cython extensions are gone, and its ENDF-6 float parse lives
in the `endf` package, which ships wheels. Every pin in `pyproject.toml` carries
its reason at the pin — pinned exactly is what can change a stored number
(openmc, endf) or what the suite's claims were measured under (numpy, pandas);
scipy, h5py and openmc's other imports are unpinned, and the determinism
rebuild is the check that that line is drawn in the right place.

### Platform support

Since Phase 10 P4a (`future_work.txt` FW-1 Part A) the pipeline **installs with
no C compiler and no HDF5 development libraries** on **Linux** (x86-64 and
aarch64), **macOS** (Apple Silicon) and **Windows x86-64** — and, since stage
P4b, **Windows on ARM**: every dependency arrives as a wheel, and openmc itself
is pure Python. The CI job installs it with `--only-binary=:all:` on all five
hosted runners, and
`tests/test_openmc_install.py` asserts that the installed openmc contains no
compiled extension module — so "no compiler" is checked, not inferred from a
green install on a runner that happens to have MSVC.

Until then it did not install on Windows at all. Measured 2026-08-05 on Python
3.12 + MSVC 14.51, openmc 0.13.3's `pip install` died compiling
`openmc/data/reconstruct.c` (`error C2440: cannot convert from
'__pyx_t_double_complex' to '_Dcomplex'` — MSVC has no C99 `_Complex`). That
file does not exist from openmc 0.15.1 on; `h5py` was never the problem (it has
wheels for every platform here, `win_arm64` included).

**Windows on ARM** was the last platform, and stage P4b closed it: the old pins
`numpy==1.26.4` and `pandas==2.2.3` had no `win_arm64` wheel (the first numpy
with one is 2.3.0), so there the package installed only into an emulated x64
Python. P4b moved them to numpy 2.5.3 and pandas 3.0.6 — the newest releases
with a cp312 wheel on all five platforms — after the suite and a byte-for-byte
rebuild had been re-run under them. Use the native arm64 Python 3.12.

**This never blocked anything else.** The pipeline is offline,
regeneration-only tooling; the engine, tests, and GUI read only the processed
`data/processed/*.bin` files (fetched once via `scripts/fetch_data.py`). You
never need Python 3.12 or the scientific pipeline dependencies to build, test,
run, or ship the project (only Python >= 3.9 standard library to run
`scripts/fetch_data.py`).

### The processed binaries are nobody's platform's bytes

Every number a writer stores is defined by a standard, not by the host
(Phase 10 P5, `data_pipeline/canonical.py`): the precomputed `ln E` /
`ln sigma` columns are the **correctly rounded** log, electron's derived
stopping values are built from correctly rounded `ln`/`exp`, separate IEEE
operations and a correctly rounded sum, and everything else is parsed from the
evaluated files. So `build-epics` on any platform reproduces the expected
photon, electron and relaxation payloads bit for bit, and `test_determinism.py`
checks it wherever the raw data and openmc are present. Before P5 those
columns were one Linux/x86-64 machine's `np.log` — numpy's float64 log runs
through per-CPU SIMD kernels and the host libm, and none of that is
bit-reproducible across glibc, Apple's libm and the MSVC UCRT, or across x86-64
and aarch64.

**Writing a writer: take every log, exp, interpolation and integral from
`canonical`.** `tests/test_canonical_arithmetic.py` scans every module on the
path to a binary and fails on `np.log`, `np.exp`, `np.interp`, `np.trapezoid`, a
floating reduction, `**` or `@` anywhere else, naming the file and line.

**Consuming the stored logs is unchanged.** The engine, the CLI and the app bind those
columns as spans straight into the memory-mapped file and never re-derive them —
storing them is the whole point, so the log-log lookup does not pay for a
`std::log` per query — and the file is verified by a SHA-256 over its payload,
which is a statement about the bytes, not about arithmetic. A test may assert
that a stored log *describes* the same cross section the linear column does,
within a tolerance (`tests/ulp.py`), or that it IS the correctly rounded log,
exactly (`canonical.log`); it may never assert bit-equality against a fresh
`np.log`. Doing so made this suite fail on macOS and Windows against binaries
the engine reads there perfectly happily.

**The one thing not to do is regenerate locally to make a test pass.** It is
still not a fix, but the reason has changed. Before P5 it made the committed
bytes a property of the machine that built them; now a rebuild on an unchanged
pipeline reproduces them exactly, so a rebuild that DIFFERS is itself the
finding — either the pipeline code changed (then regenerating is a deliberate
change that says so) or a platform difference reached the bytes past
`canonical` (then the static guard or `canonical` has a hole, and that is what
to fix). Regenerating anyway still changes the payload SHA-256, which
desynchronises the hash embedded in the generated
`engine/include/nse/data/atomic_weights.hpp` and takes the **C++** suite red
with it until `emit-header` is re-run, and diverges from the published release
asset. Regeneration is a
deliberate, planned change (`plan.txt` D1 and P5), not a step in debugging a
test.

## The commands

```sh
python -m data_pipeline fetch          # download + SHA-256-verify EPICS2017 + the
                                       # ENDF/B-VIII.0 HDF5 tarball (~3.4 GB) into data/raw/
python -m data_pipeline build          # convert to data/processed/*.bin + manifests
                                       # (photon, electron, relaxation, neutron, neutron_thermal)
python -m data_pipeline build-epics    # photon, relaxation, electron alone (needs only EPICS2017)
python -m data_pipeline build-neutron  # the neutron pair alone (needs only the tarball)
python -m data_pipeline emit-header    # write engine/include/nse/data/atomic_weights.hpp from photon.json
python -m data_pipeline validate       # the acceptance gates: photon.bin vs data/photon/ (XCOM),
                                       # electron.bin vs data/electron/ (NIST ESTAR), and the
                                       # neutron binaries vs the committed Atlas 2200 m/s table
python -m data_pipeline all            # fetch + build + emit-header + validate
```

`emit-header` regenerates the committed C++ header of standard atomic weights
(Z = 1–100, verbatim from `photon.json`) plus `photon.bin`'s payload hash, so
the engine uses the exact A_i the Phase 0 gate used without parsing JSON at
runtime. It is a generated cache like the binaries: rerun it whenever the
binaries are rebuilt (`tests/test_emit_header.py` checks header↔manifest
agreement; the C++ suite checks the embedded hash against `photon.bin`).

`fetch` is idempotent (verified files are not re-downloaded) and hard-errors
on any hash mismatch. If the IAEA host is unreachable, point
`NSE_EPICS_MIRROR` at a directory mirror of the three `.ALL` files; if the
anl.box.com static link is unreachable, point `NSE_ENDF_MIRROR` at a mirror
serving `endfb80.tar.xz` — hashes are enforced regardless of origin. Raw
files (including the tarball and the HDF5 subset `build-neutron` extracts
from it) are gitignored and never committed.

`build-neutron` extracts only the nuclide subset the preset materials need
(39 nuclides + 2 thermal laws, 293.6 K) from the tarball, converts through
`openmc.data`'s HDF5 readers, and writes `neutron.bin` +
`neutron_thermal.bin` - the incident/thermal sublibrary split originally kept
each file under GitHub's 100 MB limit (the binaries are now distributed as a
GitHub Release asset fetched by `scripts/fetch_data.py`,
docs/data_format.md 3.4). The neutron
build was produced with openmc 0.15.3 (conda-forge), which is the version
pinned since Phase 10 P4a, so a rebuild reproduces the manifests as well as
the payload (under the old 0.13.3 pin the payload was identical but the
manifest's `openmc_version` was not; arrays are copied verbatim — asserted by
the round-trip gate either way).

`validate` writes `data/processed/xcom_validation_report.json` and
`data/processed/estar_validation_report.json` and exits non-zero on gate
failure. The same gates run in the test suite
(`tests/test_xcom_validation.py`, `tests/test_estar_validation.py`), which
need no network and no raw files - they compare the fetched
`data/processed/*.bin` binaries against the committed XCOM / ESTAR references.

Visual spot-check (plan step 4): `python -m data_pipeline.plot_spotcheck out.png`
overlays pipeline curves and XCOM points for Pb and Al.

## Tests

```sh
python -m pytest tools/data_pipeline/tests
```

Offline and headless. Environment-gated tests: the determinism tests skip
unless `data/raw/` is populated (the neutron ones also need openmc), and
the processed-binaries tests skip if `data/processed/*.bin` are absent. The
processed-neutron gate (`tests/test_committed_neutron.py`) needs no openmc
- it reruns the 2200 m/s Atlas spot checks, the B10 1/v shape, and the
distribution-sanity sweep against the processed bytes.

### It runs in CI (Phase 10 P2-P4, `future_work.txt` FW-1)

The `pipeline` job runs this suite on **every OS and both architectures** —
`ubuntu-latest`, `ubuntu-24.04-arm`, `macos-latest`, `windows-latest` and (since
P4b) `windows-11-arm` in `.github/workflows/ci.yml`, and locally through
`scripts/ci-linux.sh pipeline`, `scripts/ci-linux-docker.sh pipeline`,
`scripts/ci-mac.sh pipeline` and `scripts\ci-windows.bat pipeline`. Every
caller runs the same one command,

```sh
python tools/data_pipeline/tests/run_suite.py [pytest args]
```

which refuses an interpreter outside `requires-python`, or a numpy, openmc or
endf other than the pin (all read from `pyproject.toml`), prints one line
naming the interpreter, its version, the machine and the pinned packages'
versions, and runs the suite with the tree on `PYTHONPATH`. It is also the
handiest way to run the suite by hand.

**Text I/O names its encoding** (`encoding="utf-8"`, and `newline="\n"` on a
write), everywhere in the package and the tests, and `tests/test_text_encoding.py`
fails on a call that does not. Without it, Windows' default code page (cp1252)
decoded the committed header's em-dash into three wrong characters and the
suite reported the header STALE — a platform difference presented as a data
defect (Phase 10 P3-D3, `docs/edge_cases.txt`).

The job installs **the package's whole declared environment** — `pip install
--only-binary=:all: -e "tools/data_pipeline[test]"`, openmc included — since
Phase 10 P4a; until then it installed numpy and pytest alone, because openmc
0.13.3 needed a compiler. So the job is now also the check that the package
INSTALLS everywhere with no compiler. What newly runs there is what needs
openmc and nothing else: the install-purity check and the ENDF float-parse
corpus (`tests/test_endf_float_parse.py`, which compares the host C runtime's
parse of an ENDF field against Python's correctly rounded one, bit for bit —
the second host assumption beside `canonical`'s). `test_determinism.py` and
`test_neutron_roundtrip.py` need the raw evaluated data too, which CI never
fetches, so they still skip there with their declared reasons.

**The suite asserts its own size**, in `tests/conftest.py`: a run in which fewer
than `PASSED_FLOOR` cases passed, or in which any case skipped for a reason this
package does not declare, FAILS. A job whose suite quietly collapsed to
"everything skipped" would otherwise report green having tested nothing. Two
consequences worth knowing before they surprise you:

- a narrowed run (one file, `-k`, `--deselect`) does **not** check the floor,
  and prints `suite floor: NOT CHECKED - ...` so you can tell;
- an **absent** `data/processed/*.bin` is a skip, but a leftover **Git LFS
  pointer** is a hard error naming `scripts/fetch_data.py` as the remedy
  (`refuse_lfs_pointers()` in `tests/conftest.py`) - those are different states,
  and only the first one is "this machine does not have the data".

When you add cases, raise the floor to the honest count in the same change.

## Design (modified SOLID, see CLAUDE.md)

- one module per concern: `sources` (pinned URLs+hashes, pure data) /
  `fetch` / `readers` / `extract_*` / `window` / `binfmt` / `manifest` /
  `validate_xcom`; `cli` only glues. `canonical` is the one place a writer
  gets a log, an exp, an interpolation or an integral (Phase 10 P5).
- `readers.py` is the **only** module that imports openmc, and openmc is the
  only code that touches ENDF-6 — grep-enforced by
  `tests/test_openmc_isolation.py`. Since openmc 0.15.1 reads ENDF-6 through
  the `endf` package, the rule covers `endf` too: no package module imports
  it, readers.py included. We hand-parse no evaluated format, ever.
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

## Validation result (Phase 7 stage E1 gate, recorded 2026-07-13)

`1,749` comparisons (collision + radiative mass stopping power and CSDA
range at every ESTAR grid point in 10 keV – 20 MeV) across 11 reference
materials (H, Be, Al, Si, Fe, Cu, Ag, W, Pb, U, liquid water):
**0 failures** (see the committed report for full detail).

Unlike the XCOM gate this is not a ~1% comparison — EEDL2017 and ESTAR
(ICRU 37) genuinely differ in methodology. The observed worst cases behind
each tolerance, all physics-explained in `validate_estar.py`'s docstring:

| region / quantity                             | tolerance | worst observed              |
| --------------------------------------------- | --------- | --------------------------- |
| S_col, 10–100 keV (shell-model differences)   | 8%        | −5.3% (Fe, 12.5 keV)        |
| S_col, 0.1–20 MeV (density-effect / I-values) | 8%        | +7.4% (Cu, 3.5 MeV)         |
| S_col, Al & Pb, 0.1–20 MeV (tightness canary) | 2.5%      | −2.0% (Al, 0.125 MeV)       |
| S_rad, everywhere (both Seltzer–Berger)       | 5%        | +3.5% (H, 20 MeV)           |
| CSDA range, 10–100 keV                        | 10%       | −9.1% (U, 10 keV)           |
| CSDA range, 0.1–20 MeV                        | 7%        | −5.4% (Cu, 5.5 MeV)         |
| H (gas): S_col / CSDA envelope                | 16% / 11% | −14.1% / +9.2% (20 MeV)     |

The hydrogen envelope is the module docstring's gas-phase story: ESTAR's H2
gas reference keeps the relativistic rise that the density effect suppresses
in every condensed reference, and the per-atom EEDL soft-collision term does
not carry it.

## Processed binary sizes (investigated per plan step 8)

`photon.bin` 50.5 MB, `electron.bin` 13.4 MB (4.1 MB before stage E1 added
the recoil spectra and stopping tables), `relaxation.bin` 3.3 MB. The
plan predicted "a few MB" total; the excess is real data, not waste:
EPDL2017 (unlike EPDL97-era libraries) tabulates photoionisation on very
dense grids — the Z=1–100 median is ~6,700 points for the total and each
subshell carries its own grid (25 MB subshell tables + 20 MB totals; every
other process together is ~5 MB). Phase 0 ships the evaluation verbatim;
if Phase 2 wants a thinned fast-path grid, that becomes a documented,
tested derived artifact of the phase that needs it.

## Processed neutron binaries (Phase 8 N1, recorded 2026-07-20)

`neutron.bin` 70.5 MB (39 nuclides: verbatim NJOY union grids — Fe/Pb
resonance structure is most of the bulk — plus per-MT reaction tables,
distributions and photon production), `neutron_thermal.bin` 40.1 MB (the
two S(alpha,beta) laws; the three-level tabulated energy-angle
distributions dominate). N1.5 gate results: all 9 Atlas 2200 m/s spot
checks within tolerance (worst +1.07%, Al27 capture), B10 1/v shape to
0.03%, 32,949 stored distributions all normalised within 8.4e-6
(continuous) / 1.3e-7 (mu sets), family-sum vs partials consistency
within 3.7e-5, bitwise round-trip and rebuild determinism green.
