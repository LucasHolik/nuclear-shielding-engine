# `.nse` scenario format, version 1

This document is the contract between the scenario reader/writer
(`engine/src/sim/scenario_io.cpp`) and everything that writes a `.nse` file by
hand or by tool (`nse_cli print`, the GUI's save, `examples/cask.nse`). It is
the sibling of `docs/data_format.md`: the format is specified **here first**,
and the parser is written against this document. If the format changes,
`format_version` changes and this document is updated first.

Design intent: a run is a *value*. A `.nse` file is the complete, textual
description of one — geometry, materials, source, physics switches, variance
reduction, tallies, seed, history count — and nothing else. It never names a
file, a library, a pointer or an engine object; everything the engine needs
beyond this file comes from the nuclear-data directory, which is a property of
the *installation*, not of the scenario. That is what makes a run reproducible:
same `.nse` + same data + same seed = same numbers, from the GUI or the CLI.

The format is deliberately hand-rolled and zero-dependency. The engine has no
third-party dependencies (GLFW/ImGui/ImPlot are app-only, Catch2 tests-only),
and a scenario file is not worth breaking that for.

## 1. Lexical rules

A file is a sequence of LF-terminated lines, ASCII only.

- A line is, after trimming leading and trailing spaces and tabs, one of:
  - **empty** — ignored;
  - **comment** — first character `#`; ignored;
  - **section header** — `[name]`, where `name` is one of the section names in
    section 3;
  - **assignment** — `key = value`.
- In an assignment, `key` is everything before the first `=`, trimmed; `value`
  is **the rest of the line**, trimmed. There is no quoting and no escaping,
  because there is nothing to escape: a value runs to end of line, so
  `material = Borated resin` needs no quotes. A value may be empty (see the
  key reference for which keys admit that).
- Because values are **trimmed**, a text field cannot carry leading or
  trailing whitespace: the file has no way to spell one. `validate()` rejects
  such a field rather than letting it come back silently shortened (and rather
  than letting an invisible trailing space surface as `unknown preset material
  'Air'` from an exact-match catalogue lookup). Interior spaces are fine —
  `Borated resin` is a preset name.
- `#` is a comment introducer only at the start of a line. A `#` inside a value
  is part of the value.
- **Newlines.** The writer always emits LF and opens the file in binary mode.
  The reader strips at most **one** trailing CR per line, so a file that has
  been through a Windows editor still loads. Byte-exact round-tripping
  (section 5) is defined on LF files only.
- **Non-ASCII bytes are a hard error**, anywhere in the file, including
  comments. The engine's own names (materials, labels, tally tables) are all
  ASCII, and a locale-dependent byte is exactly the sort of thing that reads
  back differently on another machine.

### 1.1 Value types

| type     | grammar                                                                                     |
| -------- | ------------------------------------------------------------------------------------------- |
| `bool`   | exactly `true` or `false`                                                                     |
| `int`    | decimal digits, no sign, no separators; must fit in `uint64_t`                                |
| `double` | `[+-]? ( digits [ . digits? ] \| . digits ) ( [eE] [+-]? digits )?` — see below               |
| `string` | the trimmed rest of the line                                                                  |
| `enum`   | one of a fixed set of lowercase identifiers, listed per key                                  |
| `vec3`   | exactly three `double`s separated by commas                                                   |
| `list`   | zero or more `double`s separated by commas; an empty value is the empty list                  |
| `ints`   | zero or more `int`s separated by commas                                                       |

**The `double` grammar is the format's own**, spelled out above rather than
delegated to "whatever `istringstream >> double` takes". That grammar admits a
decimal real with an optional sign and an optional decimal exponent, and
nothing else: **no hex float** (`0x10`), no `0b`, no digit separators, no
trailing text. The reason it is stated here and checked before any conversion
is that `num_get`'s grammar is *not* the same in every standard library —
libc++'s accepts a C99 hex float, libstdc++'s does not — so a file carrying
`energy_MeV = 0x10` would mean 16 MeV on one platform and be a hard error on
another. A scenario means one thing everywhere.

**Range.** A double is the *nearest* binary64 to the number written.

- A magnitude **too large** for a double (above about `1.8e308`) is a hard
  error naming the range, the same shape as an integer that does not fit
  (S9). It is a number, so "expected a number" would be the wrong thing to
  say.
- A magnitude **too small** — one that rounds all the way to zero, below about
  `4.9e-324` — is a hard error for the symmetric reason: it is not the number
  that was written, it is the total loss of it, and **a file that means zero
  spells it `0`**. That is the whole rule; there is no chosen threshold here,
  because the boundary is where the value stops existing.
- Everything in between is the nearest double, including **subnormals**:
  `1e-320` loads as the (tiny, real) value it is, exactly as `0.1` loads as
  the nearest double to `0.1`. Rounding is not the same thing as erasure.

This too is the format's decision rather than the host's. POSIX leaves it to
the C library whether a **subnormal** result of `strtod` sets `ERANGE` (it
"may"), glibc does, and libc++ forwards every `ERANGE` as a stream failure
where libstdc++ forwards only overflow — so left to the stream,
`weight_cutoff = 1e-320` (a value `validate()` accepts and the writer emits
verbatim) loads under one standard library and is unreadable under the other,
breaking section 5's round trip on whichever platform ships the strict pair.

**Locale independence.** Doubles are written and read through
`std::istringstream` / `std::ostringstream` imbued with `std::locale::classic()`
— never bare `printf`/`strtod`, which honour a global locale a GUI process may
have changed. The decimal point is always `.` and the list separator is always
`,`; a comma-decimal locale (`de_DE`) cannot change either.

**Precision.** Doubles are written at `precision(17)` in `defaultfloat`, which
round-trips an IEEE-754 binary64 exactly. `read(write(s))` reproduces every
double bit-for-bit.

**Infinities.** `inf` is a legal value for **exactly three** keys —
`electron_w_cut_MeV`, `electron_k_cut_MeV` and `electron_s_max`, whose
documented "no limit" state *is* `+inf` (no discrete secondary above the
threshold; no cap on the step). Everywhere else `inf` is a hard error. `nan`
is never legal anywhere, and negative infinity is never legal.

The set is fixed by what the ENGINE accepts, not by what is convenient to
parse: a knob whose `+inf` is a real mode and cannot be spelled here is a
capability the format has quietly removed.

## 2. Strictness

The reader never guesses and never defaults silently. Each of the following is
a hard error carrying the **1-based line number** and the offending text —
except the three whose subject is the file as a whole rather than a line
(S10 when `format_version` is absent entirely, and S11), which report line
**0** and name what is missing:

| rule | error                                                                        |
| ---- | ---------------------------------------------------------------------------- |
| S1   | a non-ASCII byte                                                             |
| S2   | a line that is neither empty, comment, section header, nor `key = value`     |
| S3   | an unknown section name                                                      |
| S4   | an unknown key, or a key outside any section (before the first header)        |
| S5   | a duplicate scalar key within one section instance                            |
| S6   | a duplicate section (for the non-repeatable sections)                        |
| S7   | a missing required key (see section 3 — **every** key of a present section is required); reported against the section's header line |
| S8   | a malformed number, bool, enum, vec3 or list, or a real outside the range a double can hold — too large **or** small enough to vanish (section 1.1) |
| S9   | an integer that does not fit `uint64_t`, or a negative integer                |
| S10  | `format_version` absent, not first, or a version this build does not implement |
| S11  | a missing required section, or no `[shell]` section at all                   |
| S12  | `[shell.material]` not immediately following a `[shell]`                     |
| S13  | a shell that names **both** a preset (`material =`) and an inline `[shell.material]`, or **neither** — including an EMPTY `material =`, which is neither |

Semantic problems — a radius that does not increase, a source outside the
geometry, an unknown preset name, a dose table that does not cover the tally
bins — are **not** the reader's business. They belong to
`nse::sim::validate(const Scenario &, const data::DataSet &)`, which returns
every problem as a human-readable message with no line numbers. One rule set,
two consumers (the GUI lists them; `compile()` throws on the first).

Two checks are `compile()`'s alone, because they are not knowable from the
file and the libraries — each compares a scenario energy with the **window of
the data actually bound**, which is a union or intersection of the bound
elements'/nuclides' evaluations and therefore exists only after a bind.
`validate()` never binds, so it cannot state them; they are `compile()`
exceptions, in the same bucket as a bind failure.

- **`energy_cutoff_MeV` may not sit below the floor** of any library the run
  binds. The transport loops terminate a particle at or below the cutoff and
  look its cross sections up otherwise, so a lower cutoff leaves a band in
  which a particle is alive and has nothing to look up.
- **the source may not reach above the ceiling** of any library the run binds
  (`energy_MeV` for `mono`, `watt_e_max_MeV` for `watt`).

Each question is answered by the **tightest** applicable bound, and the message
names the library and material that set it. Which libraries apply:

| library    | floor                              | ceiling                                            |
| ---------- | ---------------------------------- | -------------------------------------------------- |
| photon     | always — every run photon-binds    | always: a secondary photon can carry as much energy as its parent, so this is not a photon-source rule |
| electron   | when the run transports charged particles | for an `electron`/`positron` source            |
| neutron    | never — the neutron loop has no `energy_cutoff`, it floors on the data window itself | for a `neutron` source |

Equality is inside the window at both ends: the lookups are inclusive, and the
Watt sampler returns a draw in `(0, e_max)`, so `e_max` itself is never
emitted — which is what the committed cask relies on.

For the committed libraries the photon window (about 1e-4 to 100 MeV) is the
tighter one at both ends except against a neutron source, whose ceiling is
20 MeV — so a neutron scenario is refused by the neutron window and everything
else by the photon window.

## 3. Sections and keys

`format_version = 1` must be the **first non-comment, non-empty line** of the
file, before any section header. It is not inside a section.

Every section below except `[shell]` / `[shell.material]` appears exactly once
and is required. Every key listed is required. Sections may appear in any
order; `[shell]` sections are read **in file order**, which is the geometry
order (innermost first).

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

**Every shell must also have a volume**, and strict increase is not enough to
guarantee one. The volume is `pi r^2 2h` differenced against the shell inside
it, evaluated in binary64: it **overflows** to `inf` just above `r = 1e102`
(and the shell outside an infinite one then differences to `NaN`), and it
**underflows** to `0` just below `r = 1e-108` — as does the *difference*
between two shells whose volumes are denormal and a few ULPs apart, which the
strict-increase rule cannot see. `validate()` therefore checks the volumes
themselves and refuses any shell whose volume is not finite and `> 0`, naming
the shell. Those bounds are far outside any shielding geometry — a 1e102 cm
cylinder is many orders of magnitude larger than the observable universe — so
the rule is a guard against arithmetic, not a restriction on modelling.

### 3.3 `[shell.material]` (optional, immediately after a `[shell]`)

An inline material composition, for a mixture that is not in the preset
catalogue. Present iff the preceding `[shell]` omitted its `material` key.

| key             | type     | meaning                                                          |
| --------------- | -------- | ---------------------------------------------------------------- |
| `name`          | `string` | non-empty; the `Material`'s name                                  |
| `fraction_kind` | `enum`   | `atom` or `weight`                                                |
| `elements`      | `ints`   | atomic numbers, each in `[1, 100]`, no repeats, at least one      |
| `fractions`     | `list`   | same length as `elements`, every entry `> 0`; need not normalise, but their **sum** must be finite |
| `density_g_cm3` | `double` | `> 0`                                                             |
| `thermal_law`   | `enum`   | `none`, `h_in_h2o`, or `h_in_ch2` (bound S(alpha,beta) law)       |

`elements` and `fractions` are two parallel lists rather than one list of
pairs, so the format has exactly one list syntax.

"Need not normalise" is true because `Material` normalises them — and that is
also why the **sum** is constrained where the individual entries are not: both
factories divide every entry by it, so a sum that overflows to `inf` turns
every number density into `NaN` (atom form) or `0` (weight form) without
throwing, and the shell silently behaves as vacuum.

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

Every key is always present so the canonical form has a fixed shape; the keys
a given `kind`/`spectrum` does not consume are still validated for type **and
for range** but carry no physics. The range half is not decoration: an unused
key is still *written*, so a non-finite value in one would be written as a
token the reader rejects and the file could never be loaded again (section 5).
"Unused" means the run ignores it, never that `validate()` does.

The `direction` rule is on the vector's **length**, not on its components,
because `PencilBeam` normalises it: `(1e200, 0, 0)` is three finite,
writable doubles whose sum of squares overflows, and dividing each of them by
that `inf` leaves a beam pointing nowhere, while `(1e-200, 0, 0)` has no
length left to divide by. Both are refused, naming the offending vector. An
isotropic source never consumes the direction, so there only finiteness — the
representability half — applies.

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

**Scope of the `electron_*` keys.** They configure electron/positron
transport, and are consumed only when the run actually transports charged
particles — that is, when `coupling = coupled` **or** the source species is
`electron`/`positron`. Under `kerma` with a neutral source they are inert: no
electron binding happens, no `ElectronProcessManager` is built, and the loop
configuration keeps the engine defaults. They still round-trip, so switching
`coupling` to `coupled` turns on exactly the set the file describes.

**What needs `relaxation.bin`.** Two things, and `coupled` is neither of them:
the photoelectric cascade (`photon_cascade`, which is why that row names the
file) and the Class II hard-ionisation channel, which exists only when
`electron_w_cut_MeV` or `electron_k_cut_MeV` is finite — at the default `inf`
the binding ignores relaxation data and the channel's cross section is 0
everywhere. A coupled run with the cascade off and both thresholds at `inf` is
a supported mode on a `DataSet` that never loaded `relaxation.bin`.

### 3.6 `[vr]`

Variance reduction. Per-cell importances are **not** here — they live on each
`[shell]`, where a user thinks about them.

| key                 | type     | meaning                                     |
| ------------------- | -------- | ------------------------------------------- |
| `implicit_capture`  | `bool`   | survival biasing                            |
| `roulette`          | `bool`   | Russian roulette below `roulette_weight`     |
| `roulette_weight`   | `double` | `> 0`; the roulette weight floor            |
| `roulette_survival` | `double` | in `(0, 1]`; the survival probability       |
| `weight_cutoff`     | `double` | `>= 0`; the deterministic weight floor. Must be `> 0` when `implicit_capture` is on |

**Why the weight floor is conditional.** Survival biasing multiplies a
particle's weight downward at every collision and never absorbs it, so the
weight floor is what ends the history — "it guarantees termination of the
shrinking-weight swarm even with roulette off" (`WeightControl`,
`transport_loop.hpp`). With the floor at `0` the comparison never fires, not
even after the weight has underflowed to exactly zero, and a particle in a
medium with a channel that does not lower its energy (coherent scattering in
lead) never terminates — a single history runs forever. Roulette is not
accepted as a substitute: it is a separate switch that may be off, and
`roulette_survival = 1` never kills. In analog mode the weight stays 1, the
floor never fires, and `0` is a legitimate "no floor".

### 3.7 `[tally]`

| key          | type   | meaning                                |
| ------------ | ------ | -------------------------------------- |
| `deposition` | `bool` | per-cell energy-deposition tally        |

### 3.8 `[tally.flux.photon]`, `[tally.flux.neutron]`, `[tally.flux.electron]`

One per species; all three sections are required, `enabled = false` switches
one off. Each is a per-cell track-length flux tally over the shells.

| key          | type     | meaning                                                                        |
| ------------ | -------- | ------------------------------------------------------------------------------ |
| `enabled`    | `bool`   | score this species                                                             |
| `edges_MeV`  | `list`   | ascending bin edges, at least 2, all `> 0` when enabled; may be empty when not  |
| `dose_table` | `string` | a dose-table name (section 4.2), or empty for no folding                       |

`enabled` scopes what the tally **means**, not what the section may hold. The
grid rules above (at least two ascending positive edges, a known table, and its
coverage) apply only when `enabled = true`. Representability applies always:
every edge must be finite and `dose_table` must be printable ASCII with no
surrounding whitespace, because the canonical form writes both keys regardless
(section 3.4) and a switched-off tally's values are therefore just as much part
of the file as a scored one's.

## 4. Named catalogues

Names are matched **exactly** (case- and space-sensitive). An unknown name is a
`validate()` problem, not a reader error — the reader does not know what a
`DataSet` has loaded.

### 4.1 Preset materials

`Water`, `Aluminium`, `Iron`, `Lead`, `Concrete`, `Steel`, `Air`,
`Borated resin`. Compositions, densities and thermal laws are pinned in
`engine/src/data/presets.cpp` and asserted literal-by-literal by
`tests/engine/data/test_presets.cpp`.

### 4.2 Dose tables

| name             | table                                                              |
| ---------------- | ------------------------------------------------------------------ |
| `icru95_photon`  | ICRU Report 95 Table A.5.1a ambient dose per fluence, pSv cm²       |
| `icrp74_neutron` | ICRP Publication 74 Table A.42 H\*(10) per fluence, pSv cm²         |

## 5. Canonical form and round-tripping

The writer emits a **canonical** file:

1. `format_version = 1`, then a blank line;
2. sections in this fixed order: `[scenario]`, each `[shell]` (in geometry
   order, each optionally followed by its `[shell.material]`), `[source]`,
   `[physics]`, `[vr]`, `[tally]`, `[tally.flux.photon]`,
   `[tally.flux.neutron]`, `[tally.flux.electron]`;
3. keys within a section in the order this document lists them;
4. every key emitted explicitly — no key is omitted because it holds a
   default. The single exception is the `material` / `[shell.material]` pair,
   where exactly one of the two forms is emitted per shell (S13);
5. one blank line between sections, no comments, LF newlines, no trailing
   blank line beyond the final `\n`;
6. **no trailing whitespace on any line.** A key whose value is empty is
   written `key =`, not `key = `. The reader trims either way, so this is not
   about meaning — it is about the other tools that touch the file.
   `git apply --whitespace=fix` (what `git am` does by default) and any editor
   that strips trailing space on save would otherwise rewrite a canonical file
   into one the writer no longer reproduces, breaking the byte-exact guarantee
   below through an edit nobody made. `git diff --check` calls such a line an
   error, and it was right: `examples/cask.nse` carried two.

Two guarantees, both pinned by test:

- **byte-exact forward round trip**: for a canonical file `f`,
  `write(read(f)) == f`, byte for byte;
- **field-exact reverse round trip**: for any `Scenario s` that `validate()`
  accepts, `read(write(s))` equals `s` field by field, with every double
  bit-identical.

The `validate()` qualifier on the second guarantee is load-bearing, and the
rules that earn it are the ones a file cannot express. All four are
`validate()` problems, so a scenario that passes it can always be written and
read back:

- a text field with surrounding whitespace (section 1) would come back
  trimmed;
- a non-finite double outside the three keys that admit `inf` (section 1.1)
  would be written as a token the reader rejects — **including in a key the
  run does not consume**, since the canonical form writes every key regardless
  (section 3.4). "Does not consume" covers both a value this `kind`/`spectrum`
  ignores *and* a whole section this run switches off: a `[tally.flux.*]` with
  `enabled = false` still writes its `edges_MeV` and its `dose_table`, so both
  are held to the same representability rules as a scored tally's
  (section 3.8);
- an **enum value outside the set this document names** — a `species` that is
  not one of the four, a `thermal_law` that is not one of the three. A
  `Scenario` is plain data and the type system does not stop one:
  `ParticleType` has a fixed underlying type, so all 256 byte values are
  values of it, and three thermal laws occupy a two-bit range that holds four.
  The writer has no placeholder to emit for such a value and refuses
  (`std::invalid_argument`) rather than writing a token the reader would
  reject. The rule matters most for the case that needs no cast at all: the
  day the engine's `ParticleType` gains a species this format does not spell,
  every scenario using it would otherwise validate clean and save to a file
  that could never be opened again;
- a shell holding *both* a preset name and an inline composition (S13's
  value-side half): the writer emits only the preset, so the composition would
  be dropped silently. The file has no way to spell both, and neither does a
  scenario that validates.

Note how differently they fail. A non-finite double throws on read-back and an
unspellable enum on write, both loudly; the double material form parses
cleanly and returns a *different* scenario, which is the quieter and therefore
worse of the three shapes.

A hand-written file need only satisfy the weaker
`read(write(read(f))) == write(read(f))` — writing normalises it.

## 6. Versioning

`format_version` is `1`, and this is the only version this build implements.
The rule, fixed now so the first real break cannot be argued about later:

- **Adding a new optional key or a new section keeps `format_version = 1`.**
  The reader always ships with the writer, so a newer engine reading its own
  newer file is not a compatibility question. An older engine reading a newer
  file fails on S3/S4 with the offending name and line — a clear error, not a
  silent misread.
- **Removing a key, renaming one, or changing what a value means bumps the
  version.** The reader rejects any version it does not implement, by number,
  quoting the supported range in the message.

Within Phase 9 this means the mesh tally's `[tally.mesh]` (stage G3) and the
track recorder's `[tracks]` (stage G4) land as version 1 additions.

## 7. Worked example

The committed reference scenario is `examples/cask.nse` — the Phase 8 storage
cask: a Cf-252 Watt neutron source in the cavity of six nested shells, kerma
coupling, importance splitting outward to a detector shell, with neutron and
secondary-photon spectra folded to ambient dose. It is what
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
