# `.nse` scenario format, version 1

This document is the contract between the scenario reader/writer
(`engine/src/sim/scenario_io.cpp`) and everything that writes a `.nse` file by
hand or by tool (`nse_cli print`, the GUI's save, `examples/cask.nse`). It is
the sibling of `docs/data_format.md`: the format is specified **here first**,
and the parser is written against this document. If the format changes,
`format_version` changes and this document is updated first.

Design intent: a run is a *value*. A `.nse` file is the complete, textual
description of one (geometry, materials, source, physics switches, variance
reduction, tallies, seed, history count) and nothing else. It never names a
file, a library, a pointer or an engine object; everything the engine needs
beyond this file comes from the nuclear-data directory, which is a property of
the *installation*, not of the scenario. Same `.nse` + same data + same seed =
same numbers, from the GUI or the CLI.

The format is deliberately hand-rolled and zero-dependency. The engine has no
third-party dependencies (GLFW/ImGui/ImPlot/nativefiledialog-extended are
app-only, Catch2 tests-only), and a scenario file is not worth breaking that
for.

## 1. Lexical rules

A file is a sequence of LF-terminated lines, ASCII only.

- A line is, after trimming leading and trailing spaces and tabs, one of:
  - **empty** - ignored;
  - **comment** - first character `#`; ignored;
  - **section header** - `[name]`, where `name` is one of the section names in
    section 3;
  - **assignment** - `key = value`.
- In an assignment, `key` is everything before the first `=`, trimmed; `value`
  is **the rest of the line**, trimmed. There is no quoting and no escaping: a
  value runs to end of line, so `material = Borated resin` needs no quotes. A
  value may be empty (see section 3 for which keys admit that).
- Because values are **trimmed**, a text field cannot carry leading or
  trailing whitespace: `validate()` rejects such a field rather than letting it
  come back silently shortened or fail exact-match catalogue lookup. Interior
  spaces are fine (`Borated resin` is a preset name).
- `#` is a comment introducer only at the start of a line; a `#` inside a value
  is part of the value.
- **Newlines.** The writer always emits LF and opens the file in binary mode.
  The reader strips at most **one** trailing CR per line so Windows-edited files
  still load. Byte-exact round-tripping (section 5) is defined on LF files only.
- **Non-ASCII bytes are a hard error** anywhere in the file, including
  comments, preventing locale-dependent misreads across machines.

### 1.1 Value types

| type     | grammar                                                                                     |
| -------- | ------------------------------------------------------------------------------------------- |
| `bool`   | exactly `true` or `false`                                                                     |
| `int`    | decimal digits, no sign, no separators; must fit in `uint64_t`                                |
| `double` | `[+-]? ( digits [ . digits? ] \| . digits ) ( [eE] [+-]? digits )?` - see below               |
| `string` | the trimmed rest of the line                                                                  |
| `enum`   | one of a fixed set of lowercase identifiers, listed per key                                  |
| `vec3`   | exactly three `double`s separated by commas                                                   |
| `list`   | zero or more `double`s separated by commas; an empty value is the empty list                  |
| `ints`   | zero or more `int`s separated by commas                                                       |

**The `double` grammar is the format's own**, checked before conversion rather
than delegated to `num_get`. It admits a decimal real with an optional sign
and an optional decimal exponent, and nothing else: **no hex float** (`0x10`),
no `0b`, no digit separators, no trailing text. (`num_get` diverges across
standard libraries: libc++ accepts C99 hex floats while libstdc++ rejects them.)

**Range.** A double is the *nearest* binary64 to the number written:

- Too large for a double (above about `1.8e308`): hard error naming the range,
  the same shape as an integer overflow (S9).
- Too small - rounding all the way to zero (below about `4.9e-324`): hard error,
  because the value stopped existing; **a file that means zero spells it `0`**.
- Everything in between loads as the nearest double, including **subnormals**
  (e.g. `1e-320`). Because POSIX `strtod` may set `ERANGE` on subnormals (which
  glibc does and libc++ treats as a stream failure while libstdc++ forwards only
  overflow), the reader handles subnormals explicitly rather than failing on
  strict standard-library pairs.

**Locale independence.** Doubles are written and read through
`std::istringstream` / `std::ostringstream` imbued with `std::locale::classic()`
(never bare `printf`/`strtod`). The decimal point is always `.` and the list
separator is always `,`, regardless of process locale.

**Precision.** Doubles are written at `precision(17)` in `defaultfloat`,
round-tripping every IEEE-754 binary64 bit-for-bit.

**Infinities.** `inf` is legal for **exactly three** keys -
`electron_w_cut_MeV`, `electron_k_cut_MeV` and `electron_s_max` - whose
documented "no limit" state is `+inf` (no discrete secondary above threshold; no
step cap). Everywhere else `inf` is a hard error. `nan` and negative infinity
are never legal anywhere.

## 2. Strictness

The reader never guesses and never defaults silently. Each of the following is
a hard error carrying the **1-based line number** and offending text - except
S10 (when `format_version` is absent entirely) and S11, which report line **0**:

| rule | error                                                                        |
| ---- | ---------------------------------------------------------------------------- |
| S1   | a non-ASCII byte                                                             |
| S2   | a line that is neither empty, comment, section header, nor `key = value`     |
| S3   | an unknown section name                                                      |
| S4   | an unknown key, or a key outside any section (before the first header)        |
| S5   | a duplicate scalar key within one section instance                            |
| S6   | a duplicate section (for the non-repeatable sections)                        |
| S7   | a missing required key (see section 3: **every** key of a present section is required); reported against the section's header line |
| S8   | a malformed number, bool, enum, vec3 or list, or a real outside the range a double can hold - too large **or** small enough to vanish (section 1.1) |
| S9   | an integer that does not fit `uint64_t`, or a negative integer                |
| S10  | `format_version` absent, not first, or a version this build does not implement |
| S11  | a missing required section, or no `[shell]` section at all                   |
| S12  | `[shell.material]` not immediately following a `[shell]`                     |
| S13  | a shell that names **both** a preset (`material =`) and an inline `[shell.material]`, or **neither** - including an empty `material =`, which is neither |

Semantic problems (non-increasing radii, source outside geometry, unknown
preset, uncovered dose-table bins) belong to
`nse::sim::validate(const Scenario &, const data::DataSet &)`, which returns
every problem as a human-readable message without line numbers (listed by the
GUI; `compile()` throws on the first).

Two checks belong to `compile()` alone because they depend on the **bound data
window** (union/intersection of bound elements' or nuclides' evaluations,
known only after binding, which `validate()` never performs):

- **`energy_cutoff_MeV` may not sit below the floor** of any bound library
  (transport loops terminate at or below cutoff and look up cross sections
  otherwise).
- **the source may not reach above the ceiling** of any bound library
  (`energy_MeV` for `mono`, `watt_e_max_MeV` for `watt`).

Each check uses the **tightest** applicable bound, naming the library and
material that set it:

| library    | floor                              | ceiling                                            |
| ---------- | ---------------------------------- | -------------------------------------------------- |
| photon     | always (every run photon-binds)    | always: a secondary photon can carry as much energy as its parent |
| electron   | when the run transports charged particles | for an `electron`/`positron` source            |
| neutron    | never (the neutron loop floors on the data window itself) | for a `neutron` source       |

Equality is inside the window at both ends: lookups are inclusive, and the
Watt sampler draws in `(0, e_max)` so `e_max` itself is never emitted. For the
default libraries (photon ~1e-4 to 100 MeV; neutron ceiling 20 MeV), a neutron
scenario is bounded by the neutron ceiling and everything else by the photon
window.

## 3. Sections and keys

`format_version = 1` must be the **first non-comment, non-empty line** of the
file, before any section header (not inside a section).

Every section below except `[shell]` / `[shell.material]`, `[tally.mesh]` and
`[tracks]` appears exactly once and is required. `[tally.mesh]` (section 3.9)
and `[tracks]` (section 3.10) are optional on read; when present, each appears
once and carries every one of its keys. Every key listed under a present
section is required. Sections may appear in any order; `[shell]` sections are
read **in file order**, which is the geometry order (innermost first).

### 3.1 `[scenario]`

| key         | type     | meaning                                                |
| ----------- | -------- | ------------------------------------------------------ |
| `name`      | `string` | non-empty; identifies the run in reports and the GUI    |
| `seed`      | `int`    | RNG run seed; the per-history substreams derive from it |
| `histories` | `int`    | number of source histories, `>= 1`                      |

### 3.2 `[shell]` (repeatable, ordered, at least one)

The geometry is a stack of nested, coaxial, z-aligned finite cylinders centred
on the origin. Shell *i* is the space inside cylinder *i* and outside cylinder
*i-1*; shell 0 is the innermost solid cylinder. Radii and half heights must
both increase strictly outward, so every shell has a positive volume and the
ends are shielded too.

| key               | type     | meaning                                                       |
| ----------------- | -------- | ------------------------------------------------------------- |
| `label`           | `string` | non-empty display name (`Source cavity`, `Lead gamma shield`)  |
| `material`        | `string` | a preset name (section 4), non-empty. **Omitted** iff `[shell.material]` follows |
| `outer_radius_cm` | `double` | `> 0`, strictly greater than the previous shell's              |
| `half_height_cm`  | `double` | `> 0`, strictly greater than the previous shell's              |
| `importance`      | `double` | `> 0`; the cell's geometry-splitting importance                |

Neighbouring importances may differ by at most a factor of **1024** in either
direction (bounding copies per crossing; local to adjacent cells rather than
global max/min). Validation refuses an unsupported jump rather than clamping;
direct engine callers are checked at the actual crossing.

**Every shell must also have a finite, positive binary64 volume** (`pi r^2 2h`
differenced against the inner shell). Strict increase alone does not prevent
overflow above `r = 1e102` (turning the outer shell into `NaN`) or underflow to
`0` below `r = 1e-108` or between denormal ULP-close shells, so `validate()`
checks the computed volumes directly.

### 3.3 `[shell.material]` (optional, immediately after a `[shell]`)

An inline material composition for a mixture not in the preset catalogue.
Present iff the preceding `[shell]` omitted its `material` key.

| key             | type     | meaning                                                          |
| --------------- | -------- | ---------------------------------------------------------------- |
| `name`          | `string` | non-empty; the `Material`'s name                                  |
| `fraction_kind` | `enum`   | `atom` or `weight`                                                |
| `elements`      | `ints`   | atomic numbers, each in `[1, 100]`, no repeats, at least one      |
| `fractions`     | `list`   | same length as `elements`, every entry `> 0`; need not normalise, but their **sum** must be finite |
| `density_g_cm3` | `double` | `> 0`                                                             |
| `thermal_law`   | `enum`   | `none`, `h_in_h2o`, or `h_in_ch2` (bound S(alpha,beta) law)       |

`elements` and `fractions` are parallel lists so the format keeps a single list
syntax. Because `Material` normalises fractions by dividing by their sum, a sum
that overflows to `inf` would turn number densities into `NaN` or `0` (silent
vacuum) and is therefore rejected.

### 3.4 `[source]`

| key              | type     | meaning                                                            |
| ---------------- | -------- | ------------------------------------------------------------------ |
| `kind`           | `enum`   | `point_isotropic` or `pencil_beam`                                 |
| `species`        | `enum`   | `photon`, `electron`, `positron`, `neutron`                        |
| `spectrum`       | `enum`   | `mono` or `watt`                                                    |
| `energy_MeV`     | `double` | `> 0`; the emission energy for `mono`. Read but unused for `watt`   |
| `watt_a_MeV`     | `double` | `> 0`; Watt parameter *a*. Unused for `mono`                        |
| `watt_b_per_MeV` | `double` | `>= 0`; Watt parameter *b*, where `0` is the pure Maxwellian. Unused for `mono` |
| `watt_e_max_MeV` | `double` | `> 0`; the Watt resample ceiling. Unused for `mono`                 |
| `position_cm`    | `vec3`   | emission point; must lie strictly inside the outermost shell        |
| `direction`      | `vec3`   | finite; for `pencil_beam` its **length** must additionally be finite and `> 0`. Unused otherwise |

Active Watt parameters must also keep the sampler's intermediate `a*a` and
`a*a*b` finite. A non-finite sampled energy fails the run immediately; a ceiling
with negligible acceptance fails after **65536** rejected draws per emission.
The sampler never clips an energy or substitutes another spectrum to succeed.
Ordinary accepted draws retain their existing arithmetic and RNG order.

Every key is always present so the canonical form has a fixed shape; keys
unused by the active `kind`/`spectrum` are still validated for type and range
so every written token remains readable on reload (section 5). For
`pencil_beam`, `validate()` checks the vector's **length** (not just its
components) so extreme vectors such as `(1e200, 0, 0)` or `(1e-200, 0, 0)` whose
normalisation overflows or underflows are refused; for `point_isotropic`, only
component finiteness applies.

### 3.5 `[physics]`

| key                               | type     | meaning                                                                     |
| --------------------------------- | -------- | --------------------------------------------------------------------------- |
| `photon_cascade`                  | `bool`   | atomic relaxation cascade after photoelectric absorption; needs `relaxation.bin` |
| `coupling`                        | `enum`   | `kerma` (charged secondaries deposit locally) or `coupled` (transported); `coupled` needs `electron.bin` |
| `neutrons`                        | `bool`   | bind and transport neutrons; needs `neutron.bin`                             |
| `energy_cutoff_MeV`               | `double` | `> 0`; below this a particle deposits and dies                               |
| `production_cutoff_MeV`           | `double` | `> 0`; bounds sampled cascade / de-excitation secondaries                    |
| `electron_w_cut_MeV`              | `double` | delta-ray production threshold, or `inf` (off); a finite value must exceed `energy_cutoff_MeV` and needs `relaxation.bin` |
| `electron_k_cut_MeV`              | `double` | bremsstrahlung production threshold, or `inf` (off); same two conditions as `electron_w_cut_MeV` |
| `electron_f_max`                  | `double` | in `(0, 1)`; maximum fractional energy loss per CSDA step                    |
| `electron_ms`                     | `bool`   | elastic multiple scattering                                                  |
| `electron_ms_model`               | `enum`   | `goudsmit_saunderson` or `highland`                                          |
| `electron_s_max`                  | `double` | `> 0`, or `inf` for no cap; step cap in transport mean free paths            |
| `electron_mu_cut`                 | `double` | mixed elastic split cosine, in `[-1, 1)`; `-1` is the documented "off"; above `-1` requires `electron_ms` **and** the `goudsmit_saunderson` model |
| `electron_exact_boundaries`       | `bool`   | boundary-faithful hinge stepping; requires `electron_ms`                     |
| `electron_straggling`             | `bool`   | sub-threshold energy-loss straggling                                         |
| `electron_in_flight_annihilation` | `bool`   | positron in-flight annihilation as a discrete process                        |

**Scope of the `electron_*` keys.** Consumed only when the run transports
charged particles (`coupling = coupled` or source species `electron`/`positron`).
Under `kerma` with a neutral source they are inert (no electron binding, no
`ElectronProcessManager`), while still round-tripping verbatim.

**What needs `relaxation.bin`.** Only the photoelectric cascade (`photon_cascade`)
and the Class II hard-ionisation channel when `electron_w_cut_MeV` or
`electron_k_cut_MeV` is finite. A `coupled` run with `photon_cascade = false`
and both thresholds at `inf` runs without `relaxation.bin`.

### 3.6 `[vr]`

Variance reduction. Per-cell importances live on each `[shell]`.

| key                 | type     | meaning                                     |
| ------------------- | -------- | ------------------------------------------- |
| `implicit_capture`  | `bool`   | survival biasing                            |
| `roulette`          | `bool`   | Russian roulette below `roulette_weight`     |
| `roulette_weight`   | `double` | `> 0`; the roulette weight floor            |
| `roulette_survival` | `double` | in `(0, 1]`; the survival probability       |
| `weight_cutoff`     | `double` | `>= 0`; the deterministic weight floor. Must be `> 0` when `implicit_capture` is on |

Survival biasing multiplies weights downward without absorbing, so
`weight_cutoff > 0` guarantees termination even when `roulette` is off or
`roulette_survival = 1` (preventing infinite histories in non-energy-losing
channels such as coherent scattering in lead). In analog mode weight stays `1`,
so `weight_cutoff = 0` ("no floor") is permitted.

### 3.7 `[tally]`

| key          | type   | meaning                                |
| ------------ | ------ | -------------------------------------- |
| `deposition` | `bool` | per-cell energy-deposition tally        |

### 3.8 `[tally.flux.photon]`, `[tally.flux.neutron]`, `[tally.flux.electron]`

One per species; all three sections are required (`enabled = false` switches one
off). Each is a per-cell track-length flux tally over the shells.

| key          | type     | meaning                                                                        |
| ------------ | -------- | ------------------------------------------------------------------------------ |
| `enabled`    | `bool`   | score this species                                                             |
| `edges_MeV`  | `list`   | ascending bin edges, at least 2, all `> 0` when enabled; may be empty when not  |
| `dose_table` | `string` | a dose-table name (section 4.2), or empty for no folding                       |

`enabled` scopes semantic checks (grid length/monotonicity/positivity, known
`dose_table`, midpoint coverage); representability (finite edges, printable
ASCII `dose_table` without surrounding whitespace) always applies because the
canonical writer emits every key regardless (section 5).

### 3.9 `[tally.mesh]` (optional)

A spatial tally: a regular Cartesian grid of uniform voxels laid over an
axis-aligned box, scoring track length through each voxel. Optional on read
(absent loads as disabled with the defaults below; present must carry every key)
and always emitted by the canonical writer (section 5).

**One mesh per scenario.** The engine carries four mesh slots (`any`, `photon`,
`neutron`, `electron`); `species` selects one (`electron` covers both electrons
and positrons, matching `[tally.flux.electron]`).

| key                | type     | meaning                                                                 |
| ------------------ | -------- | ----------------------------------------------------------------------- |
| `enabled`          | `bool`   | score this mesh                                                         |
| `species`          | `enum`   | `any`, `photon`, `neutron`, `electron` - which slot the mesh occupies    |
| `mode`             | `enum`   | `response_weighted` or `energy_binned` - see below                       |
| `lo_cm`            | `vec3`   | the box's low corner                                                    |
| `hi_cm`            | `vec3`   | the box's high corner; every component `>` `lo_cm`'s when enabled       |
| `nx`               | `int`    | voxel count along x, `>= 1` when enabled                                |
| `ny`               | `int`    | voxel count along y, `>= 1` when enabled                                |
| `nz`               | `int`    | voxel count along z, `>= 1` when enabled                                |
| `edges_MeV`        | `list`   | ascending bin edges, at least 2, all `> 0` - see "Edges serve both modes" |
| `dose_table`       | `string` | a dose-table name (section 4.2), or empty                               |
| `max_accumulators` | `int`    | construction-time memory cap, `>= 1`; default `2000000`                 |

Defaults (constructible immediately if `enabled` is flipped to `true`):

```
[tally.mesh]
enabled = false
species = any
mode = response_weighted
lo_cm = -1, -1, -1
hi_cm = 1, 1, 1
nx = 1
ny = 1
nz = 1
edges_MeV =
dose_table =
max_accumulators = 2000000
```

**The two modes:**

- `response_weighted` - **one accumulator per voxel**, scoring
  `weight × path length × R(E)`. With `dose_table` empty, `R = 1` (flux in
  1/cm^2 per source particle); with a table named, `R` is that table's dose
  coefficient (dose map directly).
- `energy_binned` - **voxels × energy bins**, scoring `weight × path length`
  into each energy bin (per-voxel spectrum).

**Edges serve both modes.** A `response_weighted` mesh with a `dose_table`
evaluates the response as a step function at each bin's geometric midpoint
`sqrt(lo·hi)` (the same rule as per-cell dose folding), so it requires `edges_MeV`
and matches `energy_binned` folded with the same table voxel-by-voxel to
round-off:

| `mode`              | `dose_table` | what the mesh holds                                                              |
| ------------------- | ------------ | -------------------------------------------------------------------------------- |
| `response_weighted` | named        | one dose number per voxel; `edges_MeV` defines the response's steps               |
| `response_weighted` | empty        | one flux number per voxel; `edges_MeV` is unused (and still has to be writable)   |
| `energy_binned`     | named        | a spectrum per voxel; `dose_table` is what the CSV slice folds it with            |
| `energy_binned`     | empty        | a spectrum per voxel; the CSV slice reports the energy-integrated flux            |

**Accumulator cap and memory.** `nx × ny × nz × bins` must not exceed
`max_accumulators` (checked in `validate()` and at construction). The default
`2000000` allows a 128^3 response-weighted mesh or 64^3 × 8 bins; at 41 bytes
per accumulator, 2M accumulators cost 78 MiB per tally (11 copies = 860 MiB on
8 threads via the reduction pool; the refusal quotes both numbers).

**`enabled` split and divisibility.** Representability (finite `lo_cm`/`hi_cm`,
finite `edges_MeV`, printable trimmed `dose_table`) always applies; semantic
checks apply only when `enabled = true` (same rule as section 3.8). When
enabled, `validate()` and mesh construction also verify that `extent / count`
is finite and `> 0` on every axis and that the voxel volume
`edge_x × edge_y × edge_z` is finite and `> 0` (preventing boxes ~10^150 cm or
~10^-120 cm across from yielding zero or `NaN` fluxes). A mesh whose `species`
a run does not transport is legal and scores zero.

**Worked example** (the 8^3 photon dose map in `examples/cask.nse`, inscribed
inside the outermost r = 100 cm, half-height 150 cm cylinder so no corner voxel
falls in unclaimed void; 512 × 1 accumulator = 20 KiB):

```
[tally.mesh]
enabled = true
species = photon
mode = response_weighted
lo_cm = -70, -70, -145
hi_cm = 70, 70, 145
nx = 8
ny = 8
nz = 8
edges_MeV = 0.01, 0.01637893706954064, 0.026826957952797256, ... , 10
dose_table = icru95_photon
max_accumulators = 2000000
```

### 3.10 `[tracks]` (optional)

An **instrument**, not a tally: records particle trajectory polylines for 3D
visualisation without scoring or computing error bars, hence top-level rather
than under `[tally]`. Optional on read (absent loads with recording off and the
defaults below; present must carry every key) and always emitted **last** by the
canonical writer (section 5).

| key                      | type   | meaning                                                                         |
| ------------------------ | ------ | ------------------------------------------------------------------------------- |
| `enabled`                | `bool` | record tracks                                                                    |
| `max_histories`          | `int`  | record only particles whose history index is below this, `>= 1`                  |
| `max_vertices_per_track` | `int`  | a track that reaches this stops appending and is marked truncated, `>= 1`        |
| `max_vertices`           | `int`  | the total across every track, `>= 1`; the cap that makes the footprint a bound   |

Defaults (constructible immediately if `enabled` is flipped to `true`):

```
[tracks]
enabled = false
max_histories = 8
max_vertices_per_track = 2048
max_vertices = 20000
```

Every cap must be `>= 1` whether `enabled` is true or false (preventing a
contradictory enabled-with-zero-budget state). `max_histories` gates on the
**history index** (primary plus all secondaries), making the recorded set
independent of thread count and chunk size. Tracks hitting the per-track cap are
marked truncated; tracks finding no remaining total budget are dropped whole,
with dropped-track and dropped-vertex counters recording the deficit. Memory
footprint is bounded at construction by `max_vertices` per slot multiplied by
`sim::reduction_pool_slots()` (pool slots plus master).

## 4. Named catalogues

Names are matched **exactly** (case- and space-sensitive). An unknown name is a
`validate()` problem, not a reader error (the reader does not inspect `DataSet`).

### 4.1 Preset materials

`Water`, `Aluminium`, `Iron`, `Lead`, `Concrete`, `Steel`, `Air`,
`Borated resin`. Compositions, densities and thermal laws are pinned in
`engine/src/data/presets.cpp` and asserted literal-by-literal by
`tests/engine/data/test_presets.cpp`.

### 4.2 Dose tables

| name             | table                                                              |
| ---------------- | ------------------------------------------------------------------ |
| `icru95_photon`  | ICRU Report 95 Table A.5.1a ambient dose per fluence, pSv cm^2      |
| `icrp74_neutron` | ICRP Publication 74 Table A.42 H\*(10) per fluence, pSv cm^2        |

## 5. Canonical form and round-tripping

The writer emits a **canonical** file:

1. `format_version = 1`, then a blank line;
2. sections in fixed order: `[scenario]`, each `[shell]` (in geometry order,
   each optionally followed by its `[shell.material]`), `[source]`, `[physics]`,
   `[vr]`, `[tally]`, `[tally.flux.photon]`, `[tally.flux.neutron]`,
   `[tally.flux.electron]`, `[tally.mesh]`, `[tracks]` (both optional sections
   are always emitted last);
3. keys within a section in the order this document lists them;
4. every key emitted explicitly (only `material` vs `[shell.material]` is
   mutually exclusive per S13);
5. one blank line between sections, no comments, LF newlines, no trailing blank
   line beyond the final `\n`;
6. **no trailing whitespace on any line.** An empty value is written `key =`,
   not `key = `, preventing `git diff --check`, `git am`, or editors from
   breaking byte-exact round-tripping.

Two guarantees, both pinned by test:

- **byte-exact forward round trip**: for a canonical file `f`,
  `write(read(f)) == f`, byte for byte;
- **field-exact reverse round trip**: for any `Scenario s` accepted by
  `validate()`, `read(write(s))` equals `s` field by field with bit-identical
  doubles.

`validate()` enforces the four invariants needed for round-tripping (which the
type system alone does not guarantee):

- no text field with surrounding whitespace (reader trims on load);
- no non-finite double outside the three `inf`-admitting keys, including in
  unused keys or disabled sections;
- no out-of-range enum value in `ParticleType` or `ThermalLaw` (writer refuses
  with `std::invalid_argument` rather than emitting an unreadable token);
- no shell holding both a preset name and an inline composition (S13, which
  otherwise silently drops the inline composition on write).

A hand-written file satisfies `read(write(read(f))) == write(read(f))` (writing
normalises it).

## 6. Versioning

`format_version` is `1`, the only version this build implements:

- **Adding a new optional key or a new section keeps `format_version = 1`.**
  Because the reader ships with the writer, existing files continue to load
  with the new feature disabled (`[tally.mesh]` and `[tracks]` both landed as
  version-1 additions whose appended sections carry `enabled = false`, leaving
  run outputs bit-for-bit unchanged). Older readers handed a newer file fail
  loudly on S3/S4 with the unknown name and line number.
- **Removing a key, renaming one, or changing what a value means bumps the
  version.** The reader rejects any version it does not implement, quoting the
  supported range.

## 7. Worked example

The committed reference scenario is `examples/cask.nse` (the storage cask: a
Cf-252 Watt neutron source in the cavity of six nested shells, kerma coupling,
importance splitting outward to a detector shell, with neutron and
secondary-photon spectra folded to ambient dose). It is what
`nse_cli run examples/cask.nse` runs and what the app opens at startup.

```
format_version = 1

[scenario]
name = Storage cask
seed = 1312148059
histories = 2000

[shell]
label = Source cavity
material = Air
outer_radius_cm = 40
half_height_cm = 90
importance = 1

# ... four more shells ...

[shell]
label = Detector shell
material = Air
outer_radius_cm = 100
half_height_cm = 150
importance = 16

[source]
kind = point_isotropic
species = neutron
spectrum = watt
energy_MeV = 1
watt_a_MeV = 1.025
watt_b_per_MeV = 2.926
watt_e_max_MeV = 20
position_cm = 0, 0, 0
direction = 0, 0, 1

[physics]
photon_cascade = true
coupling = kerma
neutrons = true
energy_cutoff_MeV = 0.001
production_cutoff_MeV = 0.001
electron_w_cut_MeV = 0.05
electron_k_cut_MeV = 0.05
# ... the remaining electron switches ...

[vr]
implicit_capture = true
roulette = true
roulette_weight = 0.001
roulette_survival = 0.5
weight_cutoff = 1e-12

[tally]
deposition = true

[tally.flux.neutron]
enabled = true
edges_MeV = 1e-08, 2.9177729906913334e-08, 8.5133992252078471e-08, ...
dose_table = icrp74_neutron
```

(The example above is abridged for readability; the committed file is
canonical, so every key is present and every double is written at full
precision.)
