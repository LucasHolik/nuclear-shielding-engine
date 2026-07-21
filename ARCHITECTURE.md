# ARCHITECTURE.md

The repository **map**: what each module is, the one responsibility it owns,
and which architectural seam it implements. CLAUDE.md holds the _policy_
(conventions, philosophy, workflow); this file holds the _layout_. Read the
"Design philosophy: modified SOLID" section of CLAUDE.md first — the seams
named there are the ones mapped below.

## How to keep this file honest

Update it when a **seam** is added, moved, or retired — a new `Process`
subclass, a new tally, the geometry/navigator landing, a new top-level
directory or CMake target — **not** on every file. Seam-level changes are
rare and already significant enough to document; a per-file inventory would
rot immediately (use `git ls-files` / `tree` for that). If a change to the
transport loop is needed to add physics, the design — not this doc — is
broken (see Open/Closed in CLAUDE.md). Keep entries to a sentence or two of
_intent_; do not paste signatures.

Current milestone: **Phase 8 stage N1 (neutron data pipeline + data
layer)** — the gate stage passed with real binaries: the pipeline gained
the pinned ENDF/B-VIII.0 official OpenMC HDF5 source (`endfb80_hdf5` row,
`NSE_ENDF_MIRROR`), `extract_neutron.py` (39-nuclide preset-material
subset at 293.6 K: verbatim union grids + lin-lin `xs_lin` reaction
tables with evaluated Q, per-MT absorption partials, the derived
transport total and D8 residual lump, tabulated/Kalbach-Mann/evaporation
distributions with stored frames + interpolation codes, photon-production
lines/spectra, and the two thermal S(alpha,beta) laws), and the N1.5
gates (bitwise round-trip, Atlas 2200 m/s spot checks, B10 1/v,
distribution sanity, build determinism). Committed as TWO plain-git NSDB
files — `neutron.bin` (~70 MB) + `neutron_thermal.bin` (~40 MB), the
sublibrary split the source uses, each under GitHub's 100 MB limit so the
LFS-quota failure mode never exists. Engine side: `neutron_tables.hpp`,
`LinearXsTable` (lin-lin sibling of CrossSectionTable — the photon hot
path grew no branch), `NeutronData` / `NeutronThermalData` views, and
`Material::bind_neutron` (third independent binding: directory-driven
nuclide expansion, material union grid + flat Sigma_t, hard-erroring
thermal-law declaration). The app opens the neutron binaries non-fatally
and neutron-binds every preset. Transport (N2+) not started; every
photon/electron suite bit-for-bit.

Prior milestone: **Phase 7 complete (stage E5, the finishing stage)** —
condensed-history electron/positron transport is "done properly" in the
docs-7.7 sense. Three independent legs landed, each behind its own
default-off switch that draws no RNG when off (every pre-E5 suite is
bit-for-bit): **boundary-faithful stepping** (`LoopConfig::
electron_exact_boundaries`, the PENELOPE-style interrupted random hinge —
no MS step straddles two materials; sub-moves are ray-traced and truncated
at the first face, the deflection drawn lazily at a reached hinge, and the
E3 hinge-straddle re-resolution demotes to a Debug assertion);
**sub-threshold energy-loss straggling** (`LoopConfig::electron_straggling`
— the per-step soft loss becomes a moment-matched sample with variance
`Omega2 * ds` from `Material::electron_soft_loss_variance`, built cold from
the SAME committed recoil spectra the restricted stopping subtracts, so
mean/variance stay self-consistent; analytic Landau/Vavilov is a committed
validation reference, never the runtime sampler); and **positron in-flight
annihilation** (`AnnihilationProcess`, positron-only via the new
`ElectronProcess::applies(ParticleType)`, analytic Heitler — the one
closed-form channel, EEDL carries no annihilation data; registered behind a
`make_electron_processes` factory flag). Kerma mode is KEPT permanently as
a supported production path, and the U7 positron-data interim closes as a
documented permanent limitation. Prior milestone — **Phase 7 stage E4
(mixed / class-II elastic + elastic data fidelity)** — the backscatter gate
is STRICT and passes low-Z.
The E4 data investigation traced E3's low-Z over-prediction to elastic DATA
HANDLING (needle-row moment cancellation, linear interpolation across EEDL's
0.256→10 MeV angular-grid hole, and the id 11 pdf pairing with the MT=525
large-angle xs id 2 rather than the id 1 total); the fixes are all bind-time
consumption policy (stable momentum-transfer-moment integration, log-log
moment interpolation + grid densification, corrected pairing), pinned by an
analytic screened-Rutherford pipeline reference. On top, the E4 mixed
scheme mirrors E2's hard/soft split for elastic scattering: single scatters
below `MsConfig::mu_cut` fire as discrete `HardElasticProcess` events while
the soft cone stays condensed in a cone-restricted GS sampler (which removes
the small-s Legendre needle by construction); `mu_cut` off (the default) is
pure full-sphere GS bit-for-bit. electron.bin is regenerated in-repo with
the id 11 tables, so the published-data gates run everywhere. The remaining
staging errors (no straggling, hinge boundary straddle, no in-flight
annihilation) are E5's. Prior milestone — **Phase 7 stage E3 (elastic
multiple scattering)** — the electron/positron tracks gained ANGLE: a
reusable `MultipleScatteringSampler` (nse::data) reconstructs the
Goudsmit-Saunderson net-deflection distribution cold at bind time
(Legendre-moment exponentiation, the Poisson no-collision delta peeled off
for a ring-free truncated series) from the id 11 elastic angular data;
`Material` combines the per-element single-scatter moments by the mixture
rule and exposes the elastic transport mean free path; the `ElectronLoop`
grew the random-hinge deflection, the `s_max` step cap, and the MS-off /
GS-vs-Highland switches. MS changes DIRECTION only, so the strict V4 audit
closes exactly with it live. Before that — **Phase 7 stage E2 (Class II hard events + photon
coupling)** — the electron model emits the energetic
secondaries that couple the cascade back together. The continuous slowing
down splits into a *restricted* (soft) continuous loss plus discrete hard
events above configurable thresholds: hard delta rays (with the struck-shell
relaxation cascade) and hard bremsstrahlung photons, both ordinary
`ElectronProcess` objects sampled from the E1-committed EEDL spectra
(no electron.bin regeneration — the restricted stopping powers and hard
cross sections are derived cold at bind time). The photon→electron coupling
flips ON through a constructor switch on the photon Process set: Compton
recoils, photoelectrons and pair leptons become real particles for the
`ElectronLoop`, and the transported positron annihilates at its end of path.
Coupling OFF (thresholds +inf) reproduces the E1 / Phase 4-6 kerma behaviour
bit-for-bit — the permanent A/B mode and the cheap cask-scale photon path.
Validated: the strict V4 audit closes with the full coupled cascade live,
the radiative yield matches the committed stopping tables, and the delta
spectra follow analytic Møller. The remaining E2 staging errors (straight
tracks, no straggling) are deliberate; stages E3–E4 add multiple scattering
(E4 = mixed / class-II elastic for low-Z backscatter) and E5 adds
boundary-aware stepping + straggling. Later-phase work (weight windows,
neutron transport) is marked _(planned)_.

## Top-level layout

| Path                   | Owns                                                                                                                                                                                                                                                           | Seam                                                                                         |
| ---------------------- | -------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | -------------------------------------------------------------------------------------------- |
| `engine/`              | The `nse::engine` static library (`nse::engine` alias, public headers under `engine/include/nse/`). Pure C++20, **no GUI dependencies**.                                                                                                                       | The whole physics core; the engine/GUI boundary (Dependency Inversion).                      |
| `app/`                 | The `nse_app` GUI: GLFW/GL context (`platform/`), ImGui/ImPlot panels (`ui/`, incl. the live Attenuation panel and the read-only Geometry panel), our own 3D scene renderer (`render/`, drawing the cask cells as wireframe cylinders), and the startup model (`model/`: nuclear-data loading into preset Materials plus the storage-cask preset, both non-fatal on missing data). | Consumes the engine only through a narrow run/read/report interface (Interface Segregation). |
| `tools/data_pipeline/` | Offline Python preprocessor. The **only** place raw evaluated formats (ENDF-6/ACE/HDF5, via `openmc.data`) are read; emits the `.bin`/`.json` cache and the generated `atomic_weights.hpp`.                                                                    | Keeps raw-format parsing out of the engine entirely (Dependency Inversion).                  |
| `data/processed/`      | Runtime nuclear-data binaries (`photon.bin`, `electron.bin`, `relaxation.bin`, and since Phase 8 N1 `neutron.bin` + `neutron_thermal.bin` — the incident/thermal sublibrary split, each under GitHub's 100 MB limit in plain git) + JSON sidecars. A **regenerable cache**, committed for convenience, SHA-256-validated on open. | The data the engine actually memory-maps.                                                    |
| `data/photon/`         | NIST XCOM per-element text data. **Validation/regression reference only — never the runtime source.**                                                                                                                                                          | Feeds the Phase 0 XCOM acceptance gate.                                                      |
| `data/electron/`       | NIST ESTAR stopping-power/range tables (elements + water) and published electron backscatter coefficients (`backscatter_eta.txt`). **Validation/regression reference only — never the runtime source.**                                                        | Feeds the Phase 7 E1 ESTAR gate and the E3 backscatter gate.                                 |
| `docs/`                | Physics & algorithms write-up (`physics_and_simulation.typ`/`.pdf`), the binary-format contract (`data_format.md`), and `edge_cases.txt` (the running list of known edge-case behaviours — append in the same change that introduces one).                     | The design authority the engine data layer is written against.                               |
| `cmake/`               | One pinned FetchContent module per third-party dep (GLFW, ImGui, ImPlot, Catch2).                                                                                                                                                                              | Dependency pinning; GUI deps declared only under `NSE_BUILD_APP`.                            |
| `tests/`               | Catch2 unit tests, offline and headless. Mirrors `engine/`'s layout; `tests/references/` holds committed regression anchors (e.g. the G-P buildup fixture) that are never runtime inputs.                                                                      | Enforces the acceptance criteria that graduate into permanent regressions.                   |
| `rough_plan.txt`       | Locked decisions, interaction tables, milestone ladder.                                                                                                                                                                                                        | Project-level source of truth.                                                               |
| `cpp/`, `main.cpp`     | **Legacy prototype** (natural units, mass attenuation in cm²/g). May be referenced, **never extended.**                                                                                                                                                        | None — pre-rewrite code.                                                                     |

## Engine internals (`engine/include/nse/`, `engine/src/`)

### Data layer — `nse/data/` (built)

The seam that turns bytes on disk into physics-ready lookups. Each class has
one job:

- `mapped_file` — memory-maps (or reads) a file into a read-only byte span;
  owns the mapping lifetime. Knows nothing about the format.
- `nsdb` — the on-disk NSDB format constants (magic, header/TOC sizes,
  component and dtype tags). The single in-code mirror of `docs/data_format.md`.
- `data_library` — opens an NSDB blob, verifies the payload SHA-256, and hands
  out typed component spans (`f64(z, table_id, component)` etc.). The engine's
  one entry point to the on-disk data.
- `cross_section_table` — interpolates a single log-log cross-section grid
  (with edge-side handling). **Only** interpolates; no material or transport
  knowledge.
- `photon_tables` — the photon process taxonomy (photoelectric, incoherent,
  coherent, pair-nuclear, pair-electron) and their table IDs / thresholds,
  plus the per-subshell photoelectric table addressing (ids 100+d).
- `electron_tables` — the electron.bin taxonomy (elastic, bremsstrahlung,
  excitation, ionisation, the derived stopping tables 9/10, subshell
  addressing 100+d / 200+d). Sibling of `photon_tables`; E1 consumes the
  stopping tables, E2 the bremsstrahlung/ionisation cross sections and the
  spectrum tables (8, 200+d), E3/E4 the elastic angular tables (11) paired
  with the large-angle elastic xs (2) — the E4-corrected EEDL pairing.
- `spectrum_sampler` — the reusable cold-built sampler over one element's
  ragged `spectrum` table (E2): probability above / mean above a threshold
  and inverse-CDF sampling of a secondary energy, with statistical
  incident-energy bracket interpolation kept consistent so `sigma_hard =
  sigma·prob_above` and the restricted-stopping subtraction stay
  self-consistent. Consumed at bind time (building Material's flat hard-xs
  tables) and per hard event; **only** samples, no physics selection. Since
  E4 it also answers the below-cutoff complements (`prob_below` /
  `sample_below`) — the hard elastic tail restriction over the id 11 angular
  tables, whose outgoing axis is a cosine, not an energy. Since E5 it also
  answers the below-cutoff SECOND moment (`energy2_below`) — the ingredient
  of the soft-collision straggling coefficient Omega2.
- `soft_loss_sampler` — the E5 moment-matched per-step soft-loss sampler
  (header-only free function): Gaussian branch (mean >= 3 sigma,
  symmetric truncation preserving the mean exactly) or a two-point
  distribution matching both moments exactly, clamped to the overdraw
  bound. Stepping mechanics beside the Material tables, not a Process; the
  ElectronLoop calls it once per step when straggling is on.
- `multiple_scattering_sampler` — the reusable cold-built Goudsmit-Saunderson
  net-deflection sampler (E3), the angular sibling of `spectrum_sampler`.
  Built once per material from the combined single-scatter Legendre moments +
  the macroscopic elastic xs; reconstructs the compound-Poisson deflection
  distribution (coefficients `exp(-s(1-G_l))`, the no-collision delta peeled
  off) into a (energy × path-in-elastic-mfp × mu) CDF table cold, and answers
  `sample_deflection_cos(energy, path, rng)` with a flat lookup + one
  inverse-CDF draw (U4). SRP-separate from `spectrum_sampler`: two classes,
  two reasons to change; they share only the on-disk ragged encoding. E4
  rewrote the single-scatter moment integration to accumulate the
  momentum-transfer moments (1 − G_l) as positive sums (stable for EEDL's
  high-energy needle rows, where the E3 antiderivative-difference form lost
  them to cancellation); in the mixed mode the sampler condenses only the
  soft cone (`MsConfig::mu_cut`), which keeps its truncated Legendre series
  convergent by construction.
- `relaxation_tables` — the relaxation.bin taxonomy: the EADL subshell
  designator convention and the transition-table component ids. Sibling of
  `photon_tables`; the loader stays physics-free.
- `neutron_tables` — the neutron.bin / neutron_thermal.bin taxonomy (Phase 8
  N1): the z = 0 index directories, the MT-blocked table ids, the neutron
  component ids, and the `thermal_law_id` enum. Sibling of `photon_tables`.
- `linear_xs_table` — lin-lin interpolation over one neutron reaction on its
  nuclide's union grid (`LinearXsTable`, D6): sibling of
  `cross_section_table`, NOT a modification of it — the photon log-log hot
  path grew no branch. Omission convention below the stored threshold index
  (0, not an error); hard RangeError outside the grid; carries the
  evaluated Q.
- `neutron_data` — `NeutronData` / `NeutronThermalData`: bind the neutron
  DataLibraries and hand out the index directories (ZA/AWR/natural
  abundance — the engine never hard-codes either) plus per-nuclide /
  per-law typed views. Views only, no physics (the RelaxationData idiom);
  sampling and kinematics arrive with `nse/physics` at N2.
- `relaxation_data` — binds a relaxation.bin `DataLibrary` and hands out
  per-element views (designators, binding energies, occupancies, transition
  tables as parallel spans). Views only — the cascade *sampling* lives in
  `nse/physics/` (SRP), and the library must outlive it.
- `material` — composition → macroscopic cross-sections, combining per-element
  tables with atomic weights and number densities; since Phase 6 also the
  per-subshell photoelectric queries the cascade selection consumes. Since
  Phase 7 E1 it optionally carries a second, independent **electron binding**
  (`bind_electron`): total stopping power, CSDA range and inverse range as
  material-level flat tables precomputed at bind time (the range integral is
  exact per log-log segment) — the per-step queries the CSDA stepper walks.
  Since E2 the same binding, given Class II thresholds + relaxation data, also
  precomputes the **restricted** (soft-only) stopping/range tables and the
  macroscopic hard ionisation / bremsstrahlung cross sections, and holds the
  per-channel `SpectrumSampler`s the hard Processes draw from — all cold and
  flat (U4). Thresholds = +inf collapse the restricted tables onto the total
  ones and open no hard channel (the E1 A/B mode). Since E3, given an
  `MsConfig`, the binding also builds the elastic **multiple-scattering**
  layer: the per-element single-scatter moments (from id 11) mixture-combined
  into a bound `MultipleScatteringSampler`, the macroscopic elastic transport
  cross section / mean free path, and the material radiation length for the
  Highland A/B model — since E4 with log-log moment interpolation between
  the tabulated angular rows, a densified energy grid
  (`MsConfig::max_grid_ratio`), and the id 2 large-angle pairing. Given
  `MsConfig::mu_cut` (E4, default off) the same build splits the elastic
  law: cone-restricted soft moments feed the GS sampler while the hard tail
  becomes flat per-element hard-elastic channels (macroscopic hard xs +
  below-`mu_cut` tail samplers) for `HardElasticProcess`. Absent an
  `MsConfig` (the default) scattering stays unbound — the E1/E2
  straight-line behaviour, so photon-only and MS-off runs pay nothing.
  Since E5 BOTH electron-binding paths additionally precompute two flat E5
  columns: the soft-collision straggling coefficient
  `electron_soft_loss_variance` (Omega2(E; w_cut) from the recoil spectra's
  second moments — the full ionisation second moment at +inf thresholds)
  and the macroscopic Heitler in-flight annihilation cross section
  `electron_sigma_annihilation` (n_e × the analytic closed form).
  Since Phase 8 N1 it optionally carries a third independent **neutron
  binding** (`bind_neutron` over `NeutronData`): the element composition
  expanded to nuclides through the library's abundance directory, the
  material-level union energy grid with flat Sigma_t precomputed cold
  (the flight-step hot path: one binary search + lin-lin fma, no
  per-nuclide loop — per-channel splits stay per-collision work for N2),
  and the declared thermal S(alpha,beta) law validated hard (a missing
  law/H1/AWR mismatch is a bind error, never a silent fallback).
  Photon-only and electron runs pay nothing (the E3 precedent).
- `atomic_weight` / `atomic_weights` (generated) — element atomic-weight lookup;
  the `.hpp` is emitted by the data pipeline, not hand-edited.
- `sha256` — hashing for the payload-integrity check.
- `errors` — the data layer's exception types.

### Physics — `nse/physics/` (built)

The first physics seam consuming the data layer. Full SOLID applies (this is
not the hot path).

- `attenuation` — the closed-form Beer-Lambert uncollided-beam baseline
  (`T = exp(-mu x)`, mean-free-path / half- and tenth-value layers). Split by
  SRP into pure math (no data dependency, reusable by Phase 4's MC
  validation) and a thin **Material adapter** (`linear_attenuation`,
  `transmission_vs_thickness`, `attenuation_vs_energy`) — the narrow analytic
  interface the GUI consumes, handing back plain `Curve` arrays. It is the
  ground truth Phase 4's scatter-disabled Monte Carlo must reproduce.

### Foundations — `nse/core/` (built)

Header-only value types and constants shared everywhere. `Vec3` is the
engine's own trivially-copyable double-3 (the legacy `cpp/Vector3D` is not
extended); `constants` is the single home of the physics constants and the
Avogadro/barn factors the data layer aliases (one definition).

### RNG — `nse/random/` (built, hot path; SOLID relaxed)

The determinism keystone. `philox` is the pure counter-based bijection
(Philox-4x32-10); `Rng` is a thin per-history stream seeded by
`(run_seed, history_index)` with O(1) skip-ahead. Any draw depends only on
`(seed, history, draw#)`, never on processing order — so results are
identical regardless of thread count (proven by V5).

### Physics processes — `nse/physics/` (built; full SOLID)

The interaction seam that consumes the data layer.

- `Process` interface + `ProcessManager` — one subclass per process
  (`ComptonProcess`, `RayleighProcess`, `PhotoelectricProcess`,
  `PairProductionProcess`). Adding physics = new subclass + `add()`
  registration, **never** editing the transport loop (Open/Closed). Every
  `sample()` conserves energy and reports deposited energy + survival (Liskov,
  enforced by the V4 audit) — since Phase 6 the identity includes pushed
  secondaries: photoelectric (given `RelaxationData`; null = pure kerma, the
  A/B switch) samples the ionised subshell and its relaxation cascade, pair
  production emits the annihilation pair. `ProcessManager` owns the
  Sigma_total / Sigma_absorption / Sigma_scatter split and the partial-xs
  selections (collision / scatter / absorber) that the loop and implicit
  capture read. Since Phase 7 E2 each `Process` carries a **coupling switch**
  (a constructor flag, the Phase 6 idiom): on, Compton recoils /
  photoelectrons / pair leptons are pushed as real electrons/positrons and
  pair production defers annihilation to the transported positron's end of
  path; off (the default) is the kerma / Phase 6 behaviour bit-for-bit. The
  `make_photon_processes` factory grows the flag alongside the relaxation
  argument.
- `ElectronProcess` / `ElectronProcessManager` (Phase 7 E2) — the minimal
  parallel electron-side seam (D-E2-3), sibling of `Process` /
  `ProcessManager`. `HardIonisationProcess` (delta ray + the struck-shell
  relaxation cascade) and `HardBremsProcess` (photon) read the Material's
  bind-time hard cross sections and sample secondaries from its bound
  `SpectrumSampler`s; the manager is a flat proportional selection over
  `macro_xs` (electrons run analog at E2, so no scatter/absorb split). Since
  E4 the set includes `HardElasticProcess` — the discrete large-angle half
  of the mixed / class-II elastic split: it rotates the primary by a cosine
  drawn from the Material's tail-restricted angular sampler and moves no
  energy (V4-inert); its `macro_xs` is 0 on materials without a
  mixed-elastic binding, so registering it is free on every pre-E4
  configuration. Since E5 the seam is particle-type aware
  (`ElectronProcess::applies(ParticleType)`, default true) and the set
  gains the positron-only `AnnihilationProcess` (in-flight two-gamma
  annihilation on the analytic Heitler cross section; the event samples
  the photon split from the closed-form Heitler CDF, pushes a
  non-collinear photon pair carrying E_kin + 2 m_e c², and kills the
  primary), registered by `make_electron_processes` behind a default-off
  factory flag. The manager's `sigma_hard_total`/`select` take the
  particle type. Unifying the two process families waits for Phase 8's
  neutrons.
- `relaxation` — the vacancy-cascade sampler over `RelaxationData` views:
  LIFO vacancy stack, one transition per vacancy, production cutoff, and the
  residual-closure rule (deposit = binding − emitted, never trusting EADL
  energies to add up) that keeps the V4 audit exact.
- `kinematics` — pure, data-free sampling math (Compton energy, momentum
  transfer, exact Klein-Nishina via Kahn below / Koblinger-style direct
  inversion above the crossover, direction rotation); unit-tested in isolation.
- `attenuation` — the Phase 3 analytic baseline (unchanged).

### Geometry / Navigator — `nse/geometry/` (built; Interface Segregation)

`Navigator` is the narrow interface transport sees — `find_cell` /
`distance_to_boundary` / `material`, nothing else (the boundary query also
takes the caller's current cell as an optional pure-performance hint, so a
searching implementation can skip rediscovering on every flight step the
cell transport already tracks). Unclaimed space (`kOutside`) is **vacuum**:
transport flies straight across interior voids and gaps between cells and
re-enters on the far side; a particle escapes only when no geometry lies
ahead. Two implementations:
`SlabGeometry` (the Phase 4 1D stack along +x, kept as the regression
baseline) and the Phase 5 CSG stack, itself split along the modified-SOLID
line:

- `csg` **builder layer** (cold, full SOLID): `Shape` — validated
  Box/Sphere/Cylinder primitives and Union/Intersection/Difference nodes —
  and `CsgGeometryBuilder`, which pairs shapes with Materials and
  `compile()`s them to the flat runtime form (deduplicated surface array +
  per-cell postfix sense expressions + AABBs). What tests, presets, and the
  GUI construct.
- `surface` **kernel layer** (hot path, SOLID relaxed): flat `Surface`
  records of exactly three species (axis-aligned plane, sphere, axis-aligned
  infinite cylinder — boxes and finite cylinders lower to these) with plain
  free functions (`sense`, `distance_to_surface`) switching on a type enum;
  no virtual dispatch per flight step.
- `CsgNavigator`: `Navigator` over the compiled form. Boundary robustness
  lives here — crossings iterate until the cell expression actually flips
  (pseudo-crossings never reach transport), sub-tolerance distances are
  excluded, on-surface senses resolve by direction of motion. v1: cells must
  be non-overlapping (Debug + fuzzer enforced); no acceleration structures
  (cask-scale geometries don't need them — measured before adding).

### Transport — `nse/transport/` (built, hot path; SOLID relaxed)

The value types and the inner loops. `Particle` (trivially copyable, `weight`
first-class) and `ParticleStack` (flat LIFO secondary bank — since Phase 6
carrying real physics secondaries, not just split copies); `Source`
interface + `PencilBeam` / `PointIsotropic` (species a constructor
parameter since E1, default photon); `TransportLoop` — free-path
sample, min(collision, boundary), move + score, cross or collide, apply the
`WeightControl` VR policy generically, roulette, E_cut. Contains no
per-process code: the Phase 6 implicit-capture fix (expected-value
secondaries — the absorbed weight fraction runs a `select_absorber`-chosen
process on a phantom copy so absorption-born photons ride the stack) stays
inside the generic VR policy. `WeightControl` carries the optional per-cell importance
map (Phase 5): the loop splits/roulettes generically at its one
cell-change branch, pushing split copies onto the stack — a transport/VR
concern, so the Navigator stays purely geometric. Every stochastic weight
game books its energy delta into `StepAudit::vr_delta`, which is what keeps
the driver's per-history audit live under VR.

`ElectronLoop` (Phase 7 E1) — the condensed-history sibling: straight-line
CSDA stepping for electron/positron primaries over the Material electron
binding (step = min(f_max energy-loss step, boundary, residual range);
energy update by range inversion; terminal/sub-cutoff residuals deposit
locally; stopped positrons push the two 511 keV annihilation photons —
end-of-range annihilation, W4). Structurally separate from `TransportLoop`
(U1): the photon loop is never edited for electron physics. E1 electrons
run analog (no `WeightControl`) and score flux + deposition only. Since E2
the stepper walks the **restricted** range table and grows one more
competitor in its `min()` step: a hard-event free path sampled from the
Material's macroscopic hard cross section. When it wins, the loop fires the
selected `ElectronProcess` at the step end, which pushes the delta / brems /
cascade secondaries onto the shared stack. An optional
`ElectronProcessManager*` (nullptr = pure E1 CSDA) selects the hard set;
`LoopConfig` carries the `w_cut` / `k_cut` thresholds. Since E3, with
`LoopConfig::electron_ms` on, the step grows a final `s_max` transport-mfp
cap and applies the net elastic deflection via the **random hinge** (interior
steps rotate the direction between two straight sub-moves; a boundary-limited
step keeps the crossing point exact and rotates the outgoing direction).
Multiple scattering is continuous stepping mechanics, not a Process — it is
NOT added to `ElectronProcessManager`; the deflection comes from the bound
`MultipleScatteringSampler` (GS) or the Highland model, selected by
`LoopConfig::electron_ms_model`. MS changes direction only, so `StepAudit`
and the V4 audit are untouched. MS off (the default) draws no MS RNG — the
E1/E2 straight line bit-for-bit. Since E4 a mixed-elastic Material binding
(soft-cone GS + discrete hard elastic) is guarded for consistency: running
it without MS, with the Highland model, or without an
`ElectronProcessManager` would silently drop the large-angle tail and is a
hard error; the hard elastic event itself rides the existing E2 free-path /
fire machinery with no loop edits. Since E5 the loop carries the two
finishing-stage switches, both default OFF and drawing no RNG when off:
`electron_exact_boundaries` (requires MS; the interrupted random hinge —
the step drops the pre-emptive boundary cap, the hinge is picked first,
each straight sub-move is ray-traced and truncated at the first face
crossed, soft loss / track length / deposition are booked for the path
actually walked in the cell it was walked in, and the deflection is drawn
lazily at a reached hinge only) and `electron_straggling` (the sampled
soft loss via `data::sample_soft_loss`; the audit books the sampled loss,
so V4 stays exact per history). The hard free-path total became
type-aware (in-flight annihilation is positron-only).

### Tallies — `nse/tally/` (built; SRP)

`MomentAccumulator` is the one home of the statistics (mean, variance, std
error, relative error, FOM, largest-score diagnostic), and
`BinnedHistoryAccumulator` the one home of the per-history buffer/commit
machinery every binned tally composes. `SurfaceTally`, `TrackLengthTally`
(energy-binnable, and since Phase 5 optionally binned per cell — "flux in
the detector shell" — with the whole-geometry mode's semantics unchanged),
and `EnergyDepositionTally` each score through `weight` and commit once per
history so correlated events don't fake the error down. `dose` (Phase 6 D6)
is the pure post-processing seam from tally results to dose figures:
deposition → Gy per source particle (caller supplies the mass), and an
energy-binned flux spectrum folded with a caller-supplied
`FluxToDoseTable` (the committed reference coefficient set lives in
`tests/references/flux_to_dose_ambient.*`, never as a runtime input).

### Simulation driver — `nse/sim/` (built; engine/GUI boundary)

`Simulation` owns geometry + processes + source + config + RNG seed, runs N
histories with per-history substreams, commits tallies, reduces to a
`RunResult`, and runs the strict per-history energy audit in Debug in
**every** mode: the loop books each stochastic weight game (roulette
kills/boosts, non-integer split residuals) into `StepAudit::vr_delta`, so
`source + vr_delta = deposited + escaped` closes exactly per history even
with VR on. Since Phase 7 E1 the stack-drain point routes each popped
particle **by type** — photons to `TransportLoop`, electrons/positrons to
`ElectronLoop`, anything else a hard error (a thin non-virtual dispatch;
a Transporter interface waits for Phase 8's neutrons) — and books positron
source energy as kinetic + 2 m_e c² (the annihilation budget). Since Phase 7
E2 it optionally holds an `ElectronProcessManager*` it hands the
`ElectronLoop` (the Class II hard-event set); the caller wires it together
with the coupled photon Process set and matching-threshold Materials. This is the
narrow run/read/report interface the GUI consumes — no engine internals
leak. _(Weight windows: planned.)_

## Build & target topology

Two first-class CMake targets from the root `CMakeLists.txt`:

- `nse_engine` (`nse::engine`) — always built.
- `nse_app` — built only when `NSE_BUILD_APP=ON` (default). GUI deps are
  `include()`d **only inside that branch**, so `-DNSE_BUILD_APP=OFF` never even
  downloads them — the structural guarantee that the engine has no GUI
  dependency. CI runs the engine-only configuration as its own job to keep that
  true.

Tests build under `NSE_BUILD_TESTS=ON` (default) and pull in Catch2 only.
`NSE_WERROR` gates warnings-as-errors (ON in CI). Full build/test/run commands
live in `README.md`.

## Data flow (end to end)

```
evaluated libraries (EPICS2017 / ENDF)         [external]
        │  openmc.data
        ▼
tools/data_pipeline/  ──►  data/processed/*.bin  +  atomic_weights.hpp
        │                          │
        │ (regenerable cache, SHA-256 stamped)
        ▼                          ▼
nse::data::DataLibrary  ──►  CrossSectionTable / Material  ──►  ProcessManager
                                                                   │
                                    RNG ──► Source ──► TransportLoop (Navigator)
                                                                   │
                                                        tallies ──► sim::Simulation ──► app/ GUI
```

Raw evaluated formats are read **only** in the Python pipeline; the C++ engine
sees nothing but the NSDB binary described in `docs/data_format.md`.
