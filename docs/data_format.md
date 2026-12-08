# NSDB binary data format, version 1

This document is the contract between the offline data pipeline
(`tools/data_pipeline/`) and the C++ engine's `DataLibrary` (Phase 2+). The
engine is written against **this document only** - it never sees the pipeline,
Python, or any evaluated nuclear-data format. Conversely, the pipeline's
writer (`binfmt.py`) and its Python reader implement exactly what is written
here. If the format changes, `format_version` changes and this document is
updated first.

Design intent: the payload is laid out so the engine's log-log lookup loop can
memory-map the file and use the arrays in place: flat little-endian `float64`
arrays, 8-byte aligned, with `ln(E)` / `ln(sigma)` precomputed. No parsing, no
transformation, no allocation at load time beyond the mmap itself.

## 1. Container layout

A file is: **header**, **table of contents (TOC)**, **payload**. All integers
are little-endian and unsigned. All offsets are byte offsets.

### 1.1 Header (80 bytes, at offset 0)

| offset | size | field            | value / meaning                                                                |
| -----: | ---: | ---------------- | ------------------------------------------------------------------------------ |
|      0 |    4 | magic            | ASCII `"NSDB"` (`4E 53 44 42`)                                                 |
|      4 |    4 | `format_version` | `u32`, this document describes version `1`                                     |
|      8 |    4 | `endian_marker`  | `u32` `0x01020304`; reads back as `0x01020304` only on a little-endian machine |
|     12 |    4 | `header_size`    | `u32`, `80`                                                                    |
|     16 |    8 | `toc_offset`     | `u64`, byte offset of the TOC (= `80`)                                         |
|     24 |    8 | `toc_count`      | `u64`, number of TOC entries                                                   |
|     32 |    8 | `payload_offset` | `u64`, byte offset of the payload; 8-byte aligned                              |
|     40 |    8 | `payload_length` | `u64`, payload size in bytes                                                   |
|     48 |   32 | `payload_sha256` | SHA-256 of the payload bytes exactly as stored                                 |

A loader MUST reject the file if the magic, `format_version`,
`endian_marker`, or `header_size` is unexpected; if the TOC or payload extends
past the end of the file; or if the payload hash does not match
`payload_sha256`. (Hash verification may be skipped in release builds for
startup speed, but debug builds verify.)

### 1.2 TOC (at `toc_offset`, `toc_count` × 32 bytes)

Each entry is 32 bytes:

| offset | size | field          | meaning                                                                          |
| -----: | ---: | -------------- | -------------------------------------------------------------------------------- |
|      0 |    2 | `z`            | `u16` atomic number, 1–100 (0 reserved for file-level tables)                    |
|      2 |    2 | `table_id`     | `u16`, see section 3 (per-library table ids)                                     |
|      4 |    2 | `component_id` | `u16`, see section 2 (array role within a table)                                 |
|      6 |    2 | `dtype`        | `u16`: `1` = IEEE-754 binary64 (`float64`), `2` = `u64`                          |
|      8 |    8 | `count`        | `u64`, number of elements in the array                                           |
|     16 |    8 | `offset`       | `u64`, byte offset of the array **relative to `payload_offset`**; 8-byte aligned |
|     24 |    8 | `reserved`     | `u64`, `0` in version 1; readers ignore                                          |

Entries are sorted by `(z, table_id, component_id)` ascending and offsets are
non-decreasing in that order. A _table_ is the set of entries sharing
`(z, table_id)`; its component arrays that represent point pairs (e.g. `E` and
`sigma`) always have equal `count`.

### 1.3 Payload

Raw array data, nothing else. Since both dtypes are 8 bytes wide and offsets
are 8-byte aligned, arrays are contiguous with no padding in practice.

## 2. Component conventions

### 2.1 Cross-section tables (kind `xs`)

Four arrays, all `float64`, all the same `count`:

| `component_id` | contents                                               |
| -------------: | ------------------------------------------------------ |
|              1 | `E` - energy grid, **MeV**, ascending                  |
|              2 | `sigma` - cross section, **barns/atom**                |
|              3 | `ln(E)` - correctly rounded natural log of component 1 |
|              4 | `ln(sigma)` - correctly rounded natural log of comp. 2 |

Invariants (the writer enforces them; a loader may assume them):

- `E` is strictly increasing **except** that _duplicate edge pairs_ are
  permitted: exactly two consecutive equal energies, carrying the value just
  below and just above an absorption edge, in that order. Three or more equal
  consecutive energies never occur.
- Every value in every array is finite. In particular `sigma > 0` everywhere:
  threshold processes (e.g. pair production) simply **omit** points at and
  below threshold rather than storing zeros; absence of coverage below the
  first grid point _is_ the representation of "zero here".
- Window coverage: for non-threshold processes the grid spans at least the
  transport window `[1e-4, 100]` MeV (usually with exactly one point outside
  each end, see section 4). For threshold processes the grid starts at the
  first energy with a non-zero cross section and extends past the upper
  window edge.
- Interpolation rule: log-log (linear in `ln E` → `ln sigma`) between grid
  points. Lookup outside `[E[0], E[last]]` is a **hard error** - never
  extrapolate.
- Edge-side convention: the zero-width segment of a duplicate edge pair is
  never used for interpolation: segments on either side stop at the edge, so
  the discontinuity is never smeared. A lookup exactly **at** a duplicated
  energy returns the **above-edge** (second) tabulated value (upper-bound
  semantics: a photon at exactly the edge energy can ionise the shell).
- **Components 3 and 4 are the CORRECTLY ROUNDED natural logs of components
  1 and 2**: each is the double nearest the exact `ln` of the stored value
  (IEEE-754 round-to-nearest, ties to even; `ln 1` is `+0.0`). That is a
  property of the arithmetic, not of the machine that wrote the file, so a
  rebuild on any platform writes the same bytes (since Phase 10 P5; before it,
  these were one platform's `np.log`).
- **They are still STORED DATA, not a derivation the reader should repeat.**
  The engine consumes them as data, binding them as spans into the mapped
  file, verified by the payload SHA-256: storing them is what spares the hot
  path a `log` per lookup. A reader that does re-derive them has two honest
  options: compare against a CORRECTLY ROUNDED log exactly (the pipeline's
  suite does this for every stored log, through
  `tools/data_pipeline/data_pipeline/canonical.py`), or against the host's
  own `log` **within a tolerance** (4 ulp, floored at an ulp of 1.0; see
  `docs/edge_cases.md`), because a host `log` is not required to be
  correctly rounded: glibc, Apple's libm and the MSVC UCRT disagree in the
  last place, as do x86-64 and aarch64 kernels of the same library. What is
  never valid is requiring bit-equality with a host `log`.
  Readers additionally expose an explicit below-side lookup that returns the
  pre-edge (first) value at that energy, for consumers that need the
  pre-edge branch (e.g. validation against references with duplicated edge
  rows); transport never uses it. At a non-duplicated grid point both sides
  return the same tabulated value.

### 2.2 Momentum-transfer tables (kind `factor`)

Form factors / scattering functions. Two `float64` arrays of equal `count`:

| `component_id` | contents                                                                                                |
| -------------: | ------------------------------------------------------------------------------------------------------- |
|              1 | `x` - momentum transfer, **inverse ångströms** (as evaluated in ENDF MF=27), strictly increasing from 0 |
|              2 | value - dimensionless `F(x,Z)` or `S(x,Z)`                                                              |

No log arrays (the value is legitimately 0 at `x = 0`). Values are finite and
non-negative. Interpolation: linear-linear.

### 2.3 Energy-loss tables (kind `eloss`)

Mean energy transfer as a function of incident energy. Two `float64` arrays:

| `component_id` | contents                                                        |
| -------------: | --------------------------------------------------------------- |
|              1 | `E` - incident energy grid, MeV, same monotonicity rule as `xs` |
|              2 | mean energy loss at `E`, MeV                                    |

Interpolation: linear-linear. Same window/no-extrapolation rules as `xs`.

### 2.4 Spectrum tables (kind `spectrum`)

Ragged family of secondary-energy distributions, one distribution per
incident-energy grid point (EEDL bremsstrahlung photon spectra):

| `component_id` | dtype | contents                                                                                                |
| -------------: | ----- | ------------------------------------------------------------------------------------------------------- |
|              1 | f64   | `E_inc` - incident energy grid, MeV, strictly increasing, `n` points                                    |
|              5 | u64   | `offsets` - `n + 1` indices into components 6/7; distribution `i` occupies `[offsets[i], offsets[i+1])` |
|              6 | f64   | `E_out` - concatenated outgoing-energy grids, MeV, strictly increasing within each distribution         |
|              7 | f64   | `pdf` - concatenated probability densities, **per MeV**, normalised as evaluated                        |

Within one distribution, interpolate `pdf` linearly in `E_out` (EEDL is
evaluated with `LEP = 2`, linear-linear). `offsets[0] = 0` and
`offsets[n] = count(component 6) = count(component 7)`.

### 2.5 Stopping-power tables (kind `stopping`)

Derived stopping cross sections (Phase 7 E1). Encoded exactly like `xs`
tables (four `float64` arrays, components 1–4: `E`, value, `ln E`,
`ln value`), same grid invariants, log-log interpolation, same
window/no-extrapolation rules, but the value column is a **stopping cross
section in MeV·barns/atom**, not an evaluated cross section:

- collision: `S_col(E) = sigma_exc(E)·W_exc(E) + Σ_d sigma_ion,d(E)·(E_bind(d)
  + E_recoil,d(E))`, the mean recoil energy per subshell integrated from the
  recoil spectra (section 2.4 encoding) and interpolated log-log between the
  spectra's incident grid points; subshell binding energies are the EADL
  values (the same ones stored in `relaxation.bin`).
- radiative: `S_rad(E) = sigma_brems(E)·k(E)` from the bremsstrahlung cross
  section and mean photon energy.

Values are strictly positive; grid points below the lowest open channel are
omitted (absence of coverage = zero, as for threshold `xs` processes). The
engine converts to MeV/cm via number densities and the mixture rule.

Unlike an evaluated `xs` value, the value column here is COMPUTED, so its last
bits are the writer's arithmetic. Every step of that arithmetic is defined by
a standard (since Phase 10 P5): the log-log interpolation uses correctly
rounded `ln`/`exp`, the lin-lin interpolation is separate IEEE operations, and
the recoil-spectrum integrals are summed correctly rounded. A rebuild on any
platform therefore reproduces these values bit for bit, like components 3 and
4.

### 2.6 Vector tables (kind `vector`)

A single bare array (relaxation data, the neutron file directory). The
array is stored under `component_id = 2` with the dtype given in its TOC
entry. Element order is significant and defined per table in section 3.

### 2.7 Angular tables (kind `angular`)

Ragged family of scattering-angle distributions, one distribution per
incident-energy grid point (Phase 7 E3; EEDL elastic angular distributions).
**Encoded exactly like the `spectrum` kind (section 2.4)** (the same four
component arrays with the same ragged-offset layout), but the outgoing axis is
the scattering-angle cosine `mu = cos(theta)` in `[-1, 1]`, dimensionless,
rather than an outgoing energy in MeV:

| `component_id` | dtype | contents                                                                                                |
| -------------: | ----- | ------------------------------------------------------------------------------------------------------- |
|              1 | f64   | `E_inc` - incident energy grid, MeV, strictly increasing, `n` points                                    |
|              5 | u64   | `offsets` - `n + 1` indices into components 6/7; distribution `i` occupies `[offsets[i], offsets[i+1])` |
|              6 | f64   | `mu` - concatenated `cos(theta)` grids, **dimensionless in `[-1, 1]`**, strictly increasing within each distribution |
|              7 | f64   | `pdf` - concatenated angular densities, **per unit `mu`**, normalised so `∫ f(mu) dmu = 1` over `[-1, 1]` |

Within one distribution, interpolate `pdf` linearly in `mu` (EEDL evaluates
the elastic angular law with `LEP`-style linear-linear interpolation).
`offsets[0] = 0` and `offsets[n] = count(component 6) = count(component 7)`.

Minting a distinct `angular` kind (rather than overloading `spectrum`) keeps
the component-6/7 units honest: a reader must not be told component 6 is
"outgoing energy, MeV" for one `table_id` and "cos(theta), dimensionless" for
another. This is the same same-layout/different-meaning idiom the `stopping`
kind (2.5) applies to the `xs` layout. Adding a kind does not change the
container (`format_version` stays 1); it shares the ragged writer/validator in
`binfmt.py`. The raw evaluated pdf is committed as-is; no Legendre
coefficients or transport moments are baked in (those are derived cold at bind
time by the engine, so no runtime-policy quantity is pinned into the
regenerable cache).

**Neutron extension (Phase 8, sections 2.8–2.14):** neutron tables reuse this
ragged layout and extend the component-id space. The full component-id roster:

| `component_id` | dtype | role (per-kind meaning defined in its section)                          |
| -------------: | ----- | ----------------------------------------------------------------------- |
|              1 | f64   | energy / incident-energy / x grid                                        |
|              2 | any   | value array (sigma, factor, vector payload, parameter list)              |
|              3 | f64   | `ln` of component 1 (photon/electron `xs` only)                          |
|              4 | f64   | `ln` of component 2 (photon/electron `xs` only)                          |
|              5 | u64   | ragged offsets, first level (`n + 1` entries)                            |
|              6 | f64   | concatenated outgoing grids (energy or mu)                               |
|              7 | f64   | concatenated densities / probabilities                                   |
|              8 | u64   | scalar `threshold_index` (`xs_lin`, 2.9)                                 |
|              9 | f64   | scalar: reaction `Q` (`xs_lin`) or restriction energy `U` (`evaporation`) |
|             10 | u64   | per-distribution discrete-line count (`spectrum` in neutron use, 2.12)   |
|             11 | f64   | Kalbach `r` (precompound fraction), parallel to component 6 (2.11)       |
|             12 | f64   | Kalbach `a` (slope), parallel to component 6 (2.11)                      |
|             13 | u64   | scalar reference frame: `1` = laboratory, `2` = centre-of-mass           |
|             14 | u64   | per-distribution interpolation code (ENDF INT: 1, 2, or 5)               |
|             15 | u64   | ragged offsets, second level (mu tables per outgoing point, 2.13)        |
|             16 | f64   | concatenated second-level mu grids (2.13)                                |
|             17 | f64   | concatenated second-level mu densities / probabilities (2.13)            |
|             18 | u64   | per-outgoing-point mu representation (0 = discrete, else INT code; 2.13) |
|             19 | f64   | per-photon-product line energy, MeV (2.14)                               |
|             20 | u64   | per-photon-product flags (2.14)                                          |

### 2.8 Energy grids (kind `grid`)

One bare `float64` array under `component_id = 1`: the per-nuclide union
energy grid, MeV, strictly increasing (the processed library's grid kept
verbatim (eV-scale resonance structure included), converted to MeV). Every
`xs_lin` table of the same `z` references this grid by index. Neutron grids
are **not** window-clipped: coverage is the evaluation's own range
(~1e-11 MeV to 20+ MeV).

### 2.9 Cross sections on the union grid (kind `xs_lin`)

A reaction cross section tabulated on its nuclide's `grid` table:

| `component_id` | dtype | contents                                                             |
| -------------: | ----- | -------------------------------------------------------------------- |
|              2 | f64   | `sigma`, barns/atom - length `grid_len - threshold_index`            |
|              8 | u64   | scalar `threshold_index`: index of the first covered grid point      |
|              9 | f64   | scalar reaction `Q`, MeV (present on reaction channels; absent on the derived total/residual tables) |

Interpolation is **linear-linear** (NJOY-processed pointwise data is
linearised to tolerance by construction; log-log would be wrong across
resonances). No `ln` arrays. `sigma >= 0` is permitted: resonance windows
and interference dips evaluate to ~0; the `> 0` rule of the photon `xs`
kind does **not** carry over. Below `threshold_index` the value is 0 by the
omission convention; lookup outside the grid itself is a hard error.

### 2.10 Interpolated pair tables (kind `pair`)

A general `(x, y)` lin-scale pair table with an explicit interpolation code:
photon-production yields and multi-law applicability weights:

| `component_id` | dtype | contents                                                        |
| -------------: | ----- | --------------------------------------------------------------- |
|              1 | f64   | `E` - incident energy grid, MeV, non-decreasing (duplicate pairs carry value discontinuities, the xs edge-pair convention; never three equal) |
|              2 | f64   | value (photons per reaction, or probability), finite, `>= 0`    |
|             14 | u64   | scalar ENDF interpolation code: 1 histogram, 2 lin-lin, 5 log-log |

Single interpolation region only (the pipeline hard-errors on multi-region
sources rather than approximating them). The same grid convention applies
to the per-product yield grids inside `photon_lines` tables (2.14).

### 2.11 Correlated energy-angle, Kalbach-Mann (kind `correlated`)

Continuum reactions evaluated with the Kalbach-Mann systematics: the
`spectrum` ragged layout (components 1, 5, 6, 7) plus two parallel `f64`
components carrying the tabulated precompound fraction `r` and slope `a`
per outgoing-energy point (components 11 and 12, both the same length as
component 6), a per-distribution interpolation code array (component 14,
length `n`) for the outgoing-energy pdf, and the frame scalar
(component 13; Kalbach-Mann is always centre-of-mass, `2`). Sampling the
angle is closed-form given `(r, a)`.

### 2.12 Neutron spectrum tables (`spectrum`, neutron use)

Outgoing-energy distributions of continuum neutron reactions and of
continuous photon production reuse the `spectrum` layout (2.4) with three
additions:

- component 13 - scalar frame (neutron continua may be evaluated in either
  frame; photon spectra are laboratory).
- component 14 - per-distribution ENDF interpolation code for the pdf
  (histogram spectra are common in ACE-derived data and are stored
  verbatim, never resampled).
- component 10 (photon spectra only) - per-distribution count of
  **discrete-line entries**: within distribution `i`, the first
  `n_discrete[i]` entries of components 6/7 are discrete lines (component
  6 the line energy (MeV), component 7 the line **probability**, not a
  density), and the remaining entries are the continuous tabulated pdf.
  Mixture weights are folded into the stored values so each distribution's
  total (line probabilities + continuum integral) preserves the evaluation.
  Line-prefix entries keep their evaluated order (unsorted); the continuum
  segment is a strictly increasing grid.

### 2.13 Tabulated energy-angle (kind `tabulated_ae`)

Fully tabulated correlated energy-angle distributions (ACE LAW=61 continua
and thermal S(alpha,beta) incoherent inelastic): the `spectrum` layout for
the outgoing-energy pdf plus a second ragged level giving the mu
distribution at every outgoing-energy point:

| `component_id` | dtype | contents                                                                                     |
| -------------: | ----- | -------------------------------------------------------------------------------------------- |
|              1 | f64   | `E_inc` grid, MeV, `n` points                                                                |
|              5 | u64   | first-level offsets, `n + 1`, into components 6/7                                            |
|              6 | f64   | concatenated `E_out` grids, MeV (`n_out` total points)                                       |
|              7 | f64   | concatenated outgoing-energy pdf, per MeV                                                    |
|             13 | u64   | scalar frame                                                                                 |
|             14 | u64   | per-distribution interpolation code for the energy pdf, `n`                                  |
|             15 | u64   | second-level offsets, `n_out + 1`, into components 16/17                                     |
|             16 | f64   | concatenated mu grids per outgoing point, dimensionless in `[-1, 1]`                         |
|             17 | f64   | concatenated mu densities (per unit mu) **or** discrete-cosine probabilities                 |
|             18 | u64   | per-outgoing-point mu representation: `0` = discrete cosines (component 17 holds equiprobable-style probabilities), else the ENDF INT code of a tabulated mu pdf |

### 2.14 Photon-production directory (kind `photon_lines`)

One table per reaction with photon production: every photon product's yield
and, for discrete-photon products, the line itself. One entry per product:

| `component_id` | dtype | contents                                                                                        |
| -------------: | ----- | ----------------------------------------------------------------------------------------------- |
|              5 | u64   | offsets, `n_products + 1`, into components 6/7 (product `j`'s yield table occupies `[offsets[j], offsets[j+1])`) |
|              6 | f64   | concatenated per-product yield energy grids, MeV                                                |
|              7 | f64   | concatenated per-product yield values, photons per reaction                                     |
|             14 | u64   | per-product yield interpolation code, `n_products`                                              |
|             19 | f64   | per-product line energy, MeV (`0` for the continuous-spectrum product)                          |
|             20 | u64   | per-product flags: bit 0 = continuous spectrum (its distribution lives in the reaction's photon `spectrum` table), bit 1 = primary photon (line energy is `E_gamma + AWR/(AWR+1) * E_n`) |

At most one continuous-spectrum product per reaction (asserted by the
pipeline against the whole extracted subset). Photon **angular** data is not
stored: neutron-born photons are sampled isotropically in the laboratory
frame (documented approximation, `docs/edge_cases.md`).

## 3. Libraries and table ids

One file per library. `table_id` meanings are **per-library**. Subshells are
identified by their EADL subshell _designator_: 1 = K, 2 = L1, 3 = L2,
4 = L3, 5 = M1, …, 37 = Q1, 38 = Q2, 39 = Q3 (the standard EADL ordering).
Table id `100 + d` addresses the per-subshell table for designator `d`.

### 3.1 `photon.bin` - photoatomic data (EPDL2017)

Source: EPICS2017 EPDL sublibrary, ENDF-6 translation. All elements Z = 1–100.

| `table_id` | kind     | contents (ENDF origin)                                                                               |
| ---------: | -------- | ---------------------------------------------------------------------------------------------------- |
|          1 | `xs`     | photoelectric absorption, total (MF=23, MT=522)                                                      |
|          2 | `xs`     | incoherent (Compton) scattering (MF=23, MT=504)                                                      |
|          3 | `xs`     | coherent (Rayleigh) scattering (MF=23, MT=502)                                                       |
|          4 | `xs`     | pair production, nuclear field (MF=23, MT=517); threshold 2·mₑc² ≈ 1.022 MeV                         |
|          5 | `xs`     | pair production, electron field / triplet (MF=23, MT=515); threshold 4·mₑc² ≈ 2.044 MeV              |
|          6 | `factor` | incoherent scattering function S(x,Z) (MF=27, MT=504)                                                |
|          7 | `factor` | coherent form factor F(x,Z) (MF=27, MT=502)                                                          |
|    100 + d | `xs`     | photoelectric absorption of subshell d (MF=23, MT=533+d); present only for subshells the element has |

### 3.2 `electron.bin` - electroatomic data (EEDL2017)

Source: EPICS2017 EEDL sublibrary, ENDF-6 translation. All elements Z = 1–100.

| `table_id` | kind       | contents (ENDF origin)                                                       |
| ---------: | ---------- | ---------------------------------------------------------------------------- |
|          1 | `xs`       | elastic scattering, total (MF=23, MT=526)                                    |
|          2 | `xs`       | elastic scattering, large-angle (MF=23, MT=525)                              |
|          3 | `xs`       | bremsstrahlung (MF=23, MT=527)                                               |
|          4 | `xs`       | excitation (MF=23, MT=528)                                                   |
|          5 | `xs`       | ionisation, total (MF=23, MT=522)                                            |
|          6 | `eloss`    | excitation mean energy loss (MF=26, MT=528, LAW=8)                           |
|          7 | `eloss`    | bremsstrahlung mean energy transfer (MF=26, MT=527, LAW=8)                   |
|          8 | `spectrum` | bremsstrahlung outgoing-photon spectra (MF=26, MT=527, LAW=1, LANG=1, LEP=2) |
|          9 | `stopping` | collision stopping cross section, MeV·barn (derived; section 2.5)            |
|         10 | `stopping` | radiative stopping cross section, MeV·barn (derived; section 2.5)            |
|         11 | `angular`  | elastic scattering angular distributions, `f(mu\|E)` (MF=26, MT=525, LAW=2; section 2.7) |
|    100 + d | `xs`       | ionisation of subshell d (MF=23, MT=533+d)                                   |
|    200 + d | `spectrum` | ionisation recoil spectra of subshell d (MF=26, MT=533+d, LAW=1, LANG=1, LEP=2) |

The recoil spectra tabulate the **slower** of the two outgoing electrons
(EEDL convention): each distribution's support ends at `(E_inc −
E_bind(d))/2`. This is pinned by a pipeline test. Tables 9/10/200+d were
added by Phase 7 stage E1; adding table ids is not a container format
change (`format_version` stays 1).

Table 11 (elastic angular distributions, kind `angular`, section 2.7) was
added by Phase 7 stage E3 for multiple scattering. **EEDL convention pinned by
a pipeline test (corrected by the E4 data investigation):** the angular
distribution `f(mu|E)` filed under MT=525 is the **large-angle** distribution
(its support is cut at `mu = 0.999999` at every incident energy), so the
magnitude it pairs with is the MT=525 **large-angle** cross section (table
id 2), not the MT=526 total (table id 1). The two cross sections coincide
below the per-element forward-needle crossover (~0.8 MeV for C rising to
~8 MeV for Au) and diverge above it, where the `mu > 0.999999` needle
(deflections < 0.1°) carries the difference; the needle is transport-
negligible and the engine drops it. The pdf normalises to 1 over its
tabulated support; the engine derives the elastic transport cross section
`σ_tr(E) = σ_525(E) · ∫ (1 − mu) f(mu|E) dmu` cold at bind time,
interpolating the momentum-transfer moments `1 − G_l` **log-log in incident
energy** between tabulated rows (the EEDL angular grid is sparse, with a
0.256 → 10 MeV hole; the evaluation's declared TAB2 lin-lin interpolation is
not transport-faithful across it (see the analytic screened-Rutherford
cross-check in `test_e4_consistency.py`).

### 3.3 `relaxation.bin` - atomic relaxation (EADL2017)

Source: EPICS2017 EADL sublibrary, ENDF-6 translation. All elements Z = 1–100.
Relaxation data is **not** window-clipped: binding and transition energies
below 100 eV are kept verbatim; the engine applies its own cutoffs.

| `table_id` | kind     | contents                                                                 |
| ---------: | -------- | ------------------------------------------------------------------------ |
|          1 | `vector` | subshell designators of this element, `u64`, ascending; length `n_ss`   |
|          2 | `vector` | binding energy per subshell, `f64`, MeV; same order as table 1          |
|          3 | `vector` | electron occupancy per subshell, `f64`; same order as table 1           |
|    100 + d | table    | transitions that fill a vacancy in subshell d, four equal-length arrays: |

Transition table components (one row per transition):

| `component_id` | dtype | contents                                                                                                         |
| -------------: | ----- | ---------------------------------------------------------------------------------------------------------------- |
|              1 | u64   | designator of the subshell the filling electron comes from                                                       |
|              2 | u64   | designator of the subshell the emitted (Auger) electron comes from; `0` for radiative (fluorescence) transitions |
|              3 | f64   | transition energy, MeV                                                                                           |
|              4 | f64   | probability (per vacancy in subshell d, as evaluated)                                                            |

Subshells with no evaluated transitions (outermost shells) have no
`100 + d` table.

### 3.4 `neutron.bin` - incident-neutron data (ENDF/B-VIII.0)

Source: the OpenMC official pre-processed ENDF/B-VIII.0 HDF5 neutron
library (NJOY 2016.68; resonances reconstructed, Doppler-broadened),
293.6 K temperature only. The nuclide subset is the union of the nuclides
of the preset materials, natural elements expanded to their naturally
occurring isotopes (the exact list lives in the manifest and is asserted
against the preset materials by a pipeline test).

Incident-neutron data lives in `neutron.bin`; the thermal S(alpha,beta)
laws live in a companion file, **`neutron_thermal.bin`** (section 3.5):
the same split the source libraries use (ENDF thermal sublibrary / the
OpenMC `c_*.h5` files), keeping each binary archive shard well-sized (the
container has no multi-file concept to break; sharding is format-legal).
Per `D-003`, `data/processed/*.bin` binaries are not committed to git or
tracked by Git LFS; they are distributed as a GitHub Release asset
(`data-v1`) fetched and SHA-256 verified by `scripts/fetch_data.py`
against `data/processed/*.json`.

#### Nuclide addressing and the `z = 0` directory

The TOC `z` field holds a **nuclide index** (1..N in file order), not an
atomic number: ZA values do not fit u16's 1–100 convention. A file-level
directory under `z = 0` maps indices to identities:

| `(z, table_id)` | kind     | contents                                                                     |
| --------------- | -------- | ---------------------------------------------------------------------------- |
| (0, 1)          | `vector` | u64, length N: ZA per nuclide index (ZA = 1000·Z + A)                        |
| (0, 2)          | `vector` | f64, length N: AWR per nuclide index (target mass / neutron mass: the kinematics input; never re-derived from atomic weights) |
| (0, 3)          | `vector` | f64, length N: natural abundance per nuclide index (atom fraction of its element; 0 for nuclides not naturally occurring) |

#### Per-nuclide table ids

`table_id` is blocked by kind, offset by the ENDF reaction number MT
(MT < 1000 always):

| `table_id`  | kind           | contents                                                                     |
| ----------- | -------------- | ---------------------------------------------------------------------------- |
| 1           | `grid`         | the union energy grid every `xs_lin` of this nuclide references              |
| 2           | `xs_lin`       | derived **residual** absorption (see below); no Q component                  |
| 1000 + MT   | `xs_lin`       | reaction cross section, with `threshold_index` and evaluated `Q`             |
| 2000 + MT   | see below      | neutron-product energy / energy-angle distribution, slot 0                   |
| 3000 + MT   | `angular`      | neutron-product angular distribution, slot 0 (with components 13/14)         |
| 4000 + MT   | see below      | energy / energy-angle distribution, slot 1 (multi-law reactions)             |
| 5000 + MT   | `angular`      | angular distribution, slot 1                                                 |
| 6000 + MT   | `pair`         | slot-0 applicability weight vs energy (present only for multi-law reactions) |
| 7000 + MT   | `pair`         | slot-1 applicability weight vs energy                                        |
| 8000 + MT   | `photon_lines` | photon-production directory of reaction MT                                   |
| 9000 + MT   | `spectrum`     | the continuous photon product's spectrum (neutron-use `spectrum`, 2.12)      |

The `2000/4000 + MT` table's kind is one of `spectrum` (uncorrelated
tabulated energy), `correlated` (Kalbach-Mann), or `tabulated_ae`,
distinguished by its components (Kalbach `r` present → `correlated`;
second-level mu offsets present → `tabulated_ae`; otherwise `spectrum`).
An evaporation-law reaction stores kind **`pair`**-shaped data under
`2000 + MT` (components 1 (E grid, MeV), 2 (theta(E), MeV), 14 (INT
code), 9 (restriction energy U, MeV), 13 (frame)): the analytic law's
parameters verbatim, sampled closed-form by the engine.

Stored reactions (v1 transport set, D8):

- **MT = 2** elastic: `xs_lin` + `angular` (centre-of-mass, asserted).
- **MT = 51–90** discrete inelastic levels: `xs_lin` (Q = −E_level) +
  `angular` (centre-of-mass). The outgoing energy is two-body kinematics
  from Q and AWR; nothing else is stored (the source `LevelInelastic`
  parameters are asserted consistent with Q/AWR by the pipeline).
- **MT = 91** continuum inelastic: `xs_lin` + its evaluated distribution
  shape (`correlated`, `tabulated_ae`, `spectrum` + `angular`, or
  evaporation parameters: whatever the evaluation carries; frame stored).
- **MT = 102** radiative capture and **MT = 103–107 / 600–849**
  charged-particle absorption: `xs_lin` + Q + photon tables. Where the
  per-level partials (600–649 (n,p), 650–699 (n,d), 700–749 (n,t),
  750–799 (n,3He), 800–849 (n,alpha)) exist they are stored (each with
  its own Q and photon data), and the redundant family sums MT 103–107
  are **omitted**; a family MT is stored only when the file carries no
  partials for it. Pipeline gate: where both exist in the source, the
  family sum matches the partial sum at interpolation-noise level.
- **Table id 2, residual**: the sum of every remaining real reaction
  present (neutron-multiplying / multi-particle thresholds: 5, 11, 16,
  17, 22–45, 108–117, ...) on the union grid: an exact identity, not a
  subtraction. Fission MTs hard-error (out of scope). The residual
  fraction per nuclide is recorded in the manifest.
- **1001 (total)**: derived transport total = elastic + levels + continuum
  + capture + absorption channels + residual, summed on the union grid:
  the engine's flight-step Sigma_t source, exact by construction. (The
  source library stores no MT=1; redundant sums MT 3/4 are never stored.)

Photon production is stored for the transported reactions and for the
summary reactions the evaluation attaches it to (MT 3/4 in ACE-derived
files); a `photon_lines`/`spectrum` table under `8000/9000 + MT` never
implies an `xs_lin` at `1000 + MT`. Reaction yields for neutron products
of transported reactions are asserted to be exactly 1.

### 3.5 `neutron_thermal.bin` - thermal S(alpha,beta) laws

Companion of `neutron.bin` (same source, same manifest discipline). The
TOC `z` field is a **thermal-law index** (1..T in file order), with its
own `z = 0` directory:

| `(z, table_id)` | kind     | contents                                                    |
| --------------- | -------- | ----------------------------------------------------------- |
| (0, 2)          | `vector` | f64, length T: AWR of the bound nuclide per index           |
| (0, 4)          | `vector` | u64, length T: `thermal_law_id` per index                   |

`thermal_law_id` enum: `1` = H in H2O (binds to H1), `2` = H in CH2 /
polyethylene (binds to H1). Adding a law extends this enum here first.

Per-law tables:

| `table_id` | kind           | contents                                                              |
| ---------- | -------------- | --------------------------------------------------------------------- |
| 1          | `grid`         | incoherent inelastic energy grid (up to the law's cutoff, ~5–10 eV)   |
| 1001       | `xs_lin`       | incoherent inelastic cross section on grid 1 (barns per bound atom)   |
| 2001       | `tabulated_ae` | incoherent inelastic secondary distribution (laboratory frame)        |
| 21         | `vector`       | f64 `[sigma_b, W]`: incoherent **elastic** bound cross section (barns) and Debye-Waller integral (1/MeV); both xs and mu closed-form; absent when the law has no elastic reaction |

A thermal evaluation carrying any other representation (coherent elastic,
discrete-form inelastic) is a pipeline hard error; extend this section
first. The law's cutoff energy is `grid[last]`; its AWR matches the bound
nuclide's. Below the cutoff the bound law **replaces** free-atom elastic
for the designated nuclide (D7/D9).

#### Neutron units and invariants

- Energies MeV, cross sections barns, pdfs per MeV / per unit mu,
  converted from the source's eV **once, at extraction** (Debye-Waller W:
  1/eV → 1/MeV).
- Union energy grids (`grid` tables) strictly increasing; no duplicate
  edge pairs. **Incident-energy grids of ragged distribution tables** are
  non-decreasing: an exactly-equal consecutive pair carries a distribution
  discontinuity (below/above, the angular sibling of the photon xs
  edge-pair convention); three or more equal energies never occur.
- Frames: elastic and discrete levels are centre-of-mass (asserted);
  continuum frames stored per table (component 13); photon spectra and
  thermal laws laboratory.
- Not window-clipped (section 2.8); the photon/electron transport window
  of section 4 does not apply to neutron tables.

## 4. Transport window (photon/electron libraries)

All energy-gridded photon/electron tables are clipped to the transport window
**100 eV – 100 MeV** (`1e-4` – `1e2` MeV) with margin: where the source grid
extends beyond the window, exactly one grid point is kept outside each end so
that interpolation anywhere _inside_ the window never touches a boundary
segment. The engine's own transport window (~1 keV – 20 MeV) sits strictly
inside. Out-of-range lookup is a hard error; the data intentionally does not
support extrapolation.

## 5. Units

| quantity              | unit                         |
| --------------------- | ---------------------------- |
| energy                | MeV                          |
| cross section         | barns/atom (1 b = 1e-24 cm²) |
| momentum transfer     | inverse ångströms            |
| probability / factors | dimensionless                |

Conversion to macroscopic quantities (cm⁻¹, cm²/g) is the engine's job via
material composition and `N_A / A`.

## 6. Manifests

Every `<library>.bin` ships with `<library>.json` alongside, carrying provenance
metadata: source library name and version, source file URLs and SHA-256
hashes, pipeline package version and git commit, generation date, transport
window, units, element list, and the binary's `payload_sha256` (hex). The
manifest's `payload_sha256` ties it to its binary; a loader may cross-check.
Manifests are JSON with UTF-8 encoding; the engine does not need them to
load data.

## 7. Regeneration

The binaries are a regenerable cache. `tools/data_pipeline/README.md`
documents the commands (`fetch`, `build` (or `build-epics` and
`build-neutron` separately), `emit-header`, `validate`) that rebuild and
re-validate them from the pinned upstream sources. Rebuilding from identical
inputs yields an identical `payload_sha256` **on any platform**: every number
a writer stores is either parsed from the evaluated file (correctly rounded)
or computed by arithmetic a standard defines exactly (section 2.1's logs,
section 2.5's stopping values). For `photon.bin`, `electron.bin` and
`relaxation.bin` that has held since Phase 10 P5 and is checked by the
pipeline's determinism tests. The neutron libraries store no log and nothing
else derived from a transcendental; their computed arrays (the transport
total, the residual) are fixed-order sums of evaluated partials, plain IEEE
additions (Phase 10 P1's sweep).
