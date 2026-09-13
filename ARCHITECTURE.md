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

Current milestone: **Phase 9 stage G6 (3D visualisation and close-out), planned
and not started**. Its active, code-checked split is in `plan.txt`.

The most recent completed milestone is **Phase 9 stage G5 (run control, editing
and files)**.
The app opens and edits a scenario, runs or stops it, displays results with
statistical uncertainties, exports the CLI's CSV set, and saves a verified
scenario for reproduction from the command line. `nse_app_core` owns the
GUI-free run, snapshot, results, editing and file logic; `nse_app` owns the
window, panels and rendering and consumes the engine through that narrow seam.
Threaded transport (G2), mesh tallies (G3) and track capture (G4) feed the same
scenario and reporting interfaces. G5f's validation and close-out record is in
`plan_finished.txt`; the remaining pictures, including track rendering, mesh
heatmaps and camera controls, belong to G6. G6a adds a copied run scene and
compiled-cell inspection, keeping working previews independent of run results.

The previous milestone, **Phase 8 stage N5 (integral validation + close-out)** —
the storage cask runs its design case end to end: a Cf-252-like Watt source in
the cavity, neutrons moderating and capturing in the borated resin, capture
gammas riding the shared stack into the Phase 6/7 photon-electron machinery,
with an error-barred TOTAL detector-shell dose (neutron spectrum folded with a
committed ICRP-74 H\*(10) table, secondary-photon spectrum with the ICRU-95
photon table). The ONE engine seam change (N5-D2) is species-resolved flux:
`transport::Tallies` grew three optional per-species slots (`flux_photon` /
`flux_neutron` / `flux_electron`, all default null), each loop resolving its own
slot ONCE at construction (the FlightLoop `Physics` policy / the ElectronLoop's
fixed species) and scoring it beside the species-blind `flux` — one extra
null-check, no ParticleType branch, every pre-N5 run bit-for-bit (the slots
unwired). New `transport::WattSpectrumSource` (a Source DECORATOR wrapping any
inner source, overwriting the energy with a closed-form Watt draw + ceiling
resample; Cf-252 constants). The neutron dose table lands as committed
reference DATA (`tests/references/flux_to_dose_neutron_ambient.*`), folded by
the unchanged table-agnostic `FluxToDoseTable` seam. The residual-lump fraction
(D8) and the neutron FOM A/B are pure post-processing over the existing tallies
+ channel roster (no new seam). One Debug-only edit outside the N5-D2 pickup:
the `NeutronProcessManager::sigmas()` roster-walk-vs-flat-Sigma_t consistency
assert had its tolerance widened from 1e-9 to the D8 residual-clamp noise
(~1e-4), a latent N2 under-tolerance the first fast (Watt) integral run exposed
— Debug-diagnostic only, no result or stream changes. **O2 RESOLVED** (the
2026-07-25 review follow-up, N5-D6 rule 2): V-N5d's integral leg is validated
against an independent OpenMC 0.15.3 run of the identical water+iron slab on the
SAME ENDF/B-VIII.0 library `neutron.bin` was extracted from (agreement within ~1
combined sigma; committed reference + provenance + the OpenMC script under
`tests/references`). The converged cask acceptance (detector neutron flux
R = 0.060 < 10%, folded doses) is produced out-of-CI by the standalone drivers
`tests/standalone/{cask_convergence,slab_benchmark}.cpp` (which reuse the V-N5c
cask harness via `tests/engine/transport/cask_harness.hpp`); CI keeps the
bounded smoke. **Phase 8 is complete.**

Prior milestone: **Phase 8 stage N4 (thermal fidelity — free gas +
S(alpha,beta))** — neutrons thermalise for real. Engine-only (the N1 binaries
already carried every thermal table). `neutron_kinematics` grew the **free-gas
SVT target-motion sampler** (data-free math: `sample_free_gas_target` by the
constant-xs composition-rejection scheme, `free_gas_relative_energy`, and the
full vector `free_gas_elastic_outgoing`, reducing exactly to the static
identities at V_t = 0). `ElasticScatterProcess` gained the free-gas constructor
switch (below E < threshold_kT·kT and at all energies for H1, the CM table
sampled at E_rel; static above, drawing no RNG); upscatter books the bath
energy as `q_released` (the D10 ledger). `Material` grew `neutron_kT()` (293.6
K constant, no setter — N4-D1) and, for a material declaring a thermal law,
appends two H1 channels (**`thermal_inelastic`**, the bound AE law, and
**`thermal_elastic`**, the closed-form incoherent-elastic) behind the
cutoff-gated `neutron_channel_xs` (the roster walk reads xs exclusively through
that query since N4.1), rebuilding the flat Sigma_t below the cutoff with a
duplicated-abscissa edge pair. The process family gained
**`ThermalScatterProcess`** (both thermal classes: the reused
`TabulatedAESampler` for inelastic, the closed-form inverse-CDF mu for
elastic), registered unconditionally by `make_neutron_processes`
(`NeutronPhysicsOptions` grew `{free_gas, free_gas_threshold_kT}`;
S(alpha,beta) is a binding-level choice). The swap touched neither
`flight_loop.hpp`, `neutron_loop`, `simulation.cpp`, nor the roster-walk
mechanics (the Open/Closed acceptance check). Validated V-N4a..f against the
real binaries (the infinite-medium Maxwellian flux; the ledger closes with
bath exchange); photon/electron suites bit-for-bit.

Prior milestone: **Phase 8 stage N3 (inelastic + capture gammas — the
coupling stage)** — neutron-born photons ride the shared stack into the full
Phase 6/7 photon-electron machinery. New **data-layer sibling samplers**:
`PairTable` (kind 2.10 (x,y) evaluator), `NeutronSpectrumSampler` (2.12, with
the discrete-line photon prefix + closed-form `mean_energy`), `KalbachSampler`
(2.11 correlated energy-angle), `TabulatedAESampler` (2.13, reused by N4
thermal inelastic), and `NeutronPhotonProduction` (the 8000/9000+MT photon
directory reader); `neutron_kinematics` grew the two-body discrete-level
outgoing kinematics + CM->lab continuum boost + evaporation sampler.
`Material::bind_neutron` resolves, per inelastic channel, its outgoing-neutron
law and its photon source by the N3-D2 precedence, exposed as views. The
process family gained **`InelasticProcess`** and `AbsorptionProcess` grew
capture-gamma emission behind a constructor switch (off = N2 behaviour);
`make_neutron_processes(NeutronPhysicsOptions{})` moves inelastic to the
scatter side of the implicit-capture split. Validated V-N3a..g (the coupled
n->gamma->e cascade closes the strict V4 audit).

Prior milestone: **Phase 8 stage N2 (fast-region neutron transport —
elastic + lumped absorption)** — neutrons move. The flight loop was made
generic first: `detail::FlightLoop<Physics>` (an implementation detail under
`engine/src/transport/`, not installed) now holds the shared history/flight
body — void traversal, boundary/void geometry, the importance split/roulette,
implicit capture with expected-value secondaries, roulette, the weight floor,
tally scoring, `StepAudit` — with a compile-time `Physics` policy carrying the
only per-species differences (the flight-step `Sigma_t` source, the
termination rule, the collision draw). `TransportLoop` is the photon
instantiation (public header/name/ctor unchanged, verified bit-for-bit);
`NeutronLoop` the neutron one. On top: `NeutronAngularTable` (the CM elastic
angular sampler), a per-nuclide **channel roster** built by
`Material::bind_neutron` (`{MT, class, Q, xs-view}` + the bound elastic angular
sampler), the `NeutronProcess` family (`ElasticScatterProcess`,
`AbsorptionProcess` — absorb-only at N2, also serving the staged inelastic
mapping — and `ResidualAbsorptionProcess`) behind `NeutronProcessManager`, and
the driver's third stack-drain case (`neutron -> NeutronLoop`). The D10 Q
ledger landed: `StepAudit`/`RunResult` grew `q_released`/`mean_q_released` and
the strict per-history identity is now `source + vr_delta + q_released =
deposited + escaped` (photon/electron paths never write it). Validated
V-N2a..g against the real `neutron.bin`; every photon/electron suite
bit-for-bit. Absorption gammas and photon coupling are N3; free-gas + thermal
S(alpha,beta) are N4.

Prior milestone: **Phase 8 stage N1 (neutron data pipeline + data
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
| `app/`                 | The GUI application, in two halves since Phase 9 G5-D1. `app/core/` is `nse_app_core`, the app's **GUI-free logic**: the startup model (a thin adapter over `nse::data::DataSet` + the engine preset catalogue — non-fatal on missing data) and, beside it, the cask CELLS: what the wireframe and the Geometry table need of a scenario's shells, derived from whatever shells the scenario currently holds and needing no nuclear data at all. Since G5e that derivation is ALL `storage_cask` is — the load it used to carry retired into the file model below, which is the app's one loader. Then the run snapshot and its publisher, the **run controller**, which since G5b owns the app's ONE compiled `sim::RunSetup` (the cask no longer compiles one: two would be two TallySets and two sets of bound Materials over one DataSet), and since G5c the **results view-model** — every number the Results panel draws, as plain data over (invariants, snapshot, state, result), with each field pinned against the engine writer that owns it — and the **CSV export** beside it, which writes the same files `nse_cli run --csv` writes because since G5c-D5 the file set and its dispatch are one definition in `nse::sim::report` that both readers share, and since G5d the **edit model** — THE scenario the app is editing, which the controller is handed a COPY of at `start()` (so an edit can never reach a compiled run), the dirty flag against the last saved value, live `validate()` split into the scenario's own problems and this installation's missing libraries, and the numeric reader every box in the app goes through, which refuses a typed "-1" rather than wrapping or clamping it — and the **memory budget** beside it, the GUI's own policy over `sim::run_footprint`: a fixed 4 GiB ceiling (overridable by `NSE_MEMORY_BUDGET_MIB`) that the controller REFUSES to start a run above, naming the figure, the copies and the thread count. That is the enforcement G3-O4 handed to the GUI: what nothing bounded was the pool multiplication and the track caps, which R31 declines to bound on purpose because "the CLI reports either as a run failure" — an answer a GUI does not have, since in a GUI the box IS the machine. Since G5e it also holds the **file model** — the app's ONE loader (the startup load and a user's Open are the same call, so there is one error surface, and a scenario that will not parse is a message carrying its line number with the model it had still standing) and its ONE writer, whose save is VERIFIED: the canonical bytes are written to a string, read back and compared field-for-field before the target file is opened, so the round trip the engine guarantees only for scenarios `validate()` accepts is CHECKED for the ones it does not, and a scenario that would not survive is refused with the file untouched. The bytes are `nse_cli print`'s because they are the same writer and there is no second one. Beside it: `new_scenario()`, the smallest scenario `validate()` accepts, and the recent list — a small text file of the app's own, one UTF-8 path per line, whose PATH is a value the app is handed (`main()` resolves the platform location) so that a headless run is handed none and can write none. The core also owns the frame-time accumulator used by the scripted pass's exit report, with complete-frame samples supplied by the GUI loop. `app/src/` is `nse_app` itself: GLFW/GL context (`platform/`), ImGui/ImPlot panels (`ui/` — the Run and Results panels, the live Attenuation panel, and since G5d the four EDITING panels over the edit model: Geometry (the shell stack, add/remove/move), Source, Physics & VR (with D13's recommended electron set as a one-click named preset) and Tallies (the flux, mesh and recorder SPECS, and the mesh slice request — the pictures of those are G6's), and since G5e the **Files** panel, with the File menu and the dirty-close guard beside it on the menu bar rather than in the panel: a docked window that is not the selected tab never runs its body, so a guard drawn in a panel would cancel the close and show nothing), and our own 3D scene renderer (`render/`, drawing the cask cells as wireframe cylinders, selected from the copied run scene by default or from an explicit working preview, with graphics conversion checked in the core). A panel may format, lay out and call; it may not derive — every number it draws comes from a core function with a case in `tests/app/`. | Consumes the engine only through a narrow run/read/report interface (Interface Segregation); the core/GUI cut is what makes that testable with no window. |
| `cli/`                 | The `nse_cli` executable (Phase 9 D14): `run` / `validate` / `print` over a `.nse` scenario, linking `nse::engine` only. Built in **every** configuration, including `NSE_BUILD_APP=OFF`, where CI also RUNS it — the headless exercise of the exact run path the GUI drives. | The engine/consumer boundary, proven without a GUI. |
| `examples/`            | Committed `.nse` scenarios, canonical form. `cask.nse` is the project's ONE reference scenario (Phase 9 G1-D11) — the tests, the CLI and the app all read it. | The reference input; changing it changes all three. |
| `tools/data_pipeline/` | Offline Python preprocessor. The **only** place raw evaluated formats (ENDF-6/ACE/HDF5, via `openmc.data`) are read; emits the `.bin`/`.json` cache and the generated `atomic_weights.hpp`.                                                                    | Keeps raw-format parsing out of the engine entirely (Dependency Inversion).                  |
| `data/processed/`      | Runtime nuclear-data binaries (`photon.bin`, `electron.bin`, `relaxation.bin`, and since Phase 8 N1 `neutron.bin` + `neutron_thermal.bin` — the incident/thermal sublibrary split, each under GitHub's 100 MB limit in plain git) + JSON sidecars. A **regenerable cache**, committed for convenience, SHA-256-validated on open. | The data the engine actually memory-maps.                                                    |
| `data/photon/`         | NIST XCOM per-element text data. **Validation/regression reference only — never the runtime source.**                                                                                                                                                          | Feeds the Phase 0 XCOM acceptance gate.                                                      |
| `data/electron/`       | NIST ESTAR stopping-power/range tables (elements + water) and published electron backscatter coefficients (`backscatter_eta.txt`). **Validation/regression reference only — never the runtime source.**                                                        | Feeds the Phase 7 E1 ESTAR gate and the E3 backscatter gate.                                 |
| `docs/`                | Physics & algorithms write-up (`physics_and_simulation.typ`/`.pdf`), the binary-format contract (`data_format.md`), the scenario-format contract (`scenario_format.md`), and `edge_cases.txt` (the running list of known edge-case behaviours — append in the same change that introduces one).                     | The design authority the engine data layer is written against.                               |
| `cmake/`               | One pinned FetchContent module per third-party dep (GLFW, ImGui, ImPlot, Catch2), plus `no_gui_includes.cmake` — the configure-time scan that keeps `app/core` free of GUI headers (G5-D1), driven both ways by a ctest case of its own. | Dependency pinning; GUI deps declared only under `NSE_BUILD_APP`, and the app's core checked to stay off them. |
| `tests/`               | Catch2 unit tests, offline and headless. Mirrors `engine/`'s layout; `tests/cli/` covers the CLI policy that is linkable (`nse_cli_io`) and `tests/app/` the app's GUI-free core (`nse_app_core`), both in the same binary and in every configuration; `tests/process/` drives `nse_cli`/`nse_app` as processes, for the contracts `main()` owns, and holds the CMake-script cases that check the project's own guards; `tests/references/` holds committed regression anchors (e.g. the G-P buildup fixture) that are never runtime inputs. The foot of `tests/CMakeLists.txt` asserts the suite's own SIZE, so a case that stops registering on one platform is an error rather than a smaller green run — and, since G2c, the population of the `[threads]` LABEL as well, because that label is the sanitiser leg's TSan job in its entirety and a case quietly losing its tag would thin the only check here that can see a data race. | Enforces the acceptance criteria that graduate into permanent regressions.                   |
| `scripts/lint/` | The static checks that are not formatters, and the one place in the repository with a Python **seam** of its own. `check_thread_safety.py` asks **clang's AST** whether the engine still holds anything writable that two workers would share (plan.txt D16 / plan_finished.txt G2-D1(b)) — every static-storage or thread-storage variable and every `mutable` member, against a declared allowlist in `thread_safety_rules.txt`. The command is a wiring file; the work is in `thread_safety/`, cut on one reason to change each: `environment` (the clang toolchain), `rules` (the rules file's format), `classify` (what one declaration MEANS — the module every review pass lands in, callable on a single cursor with no filesystem behind it), `scan` (how the engine's code is REACHED, and proving every file was), `report` (findings against the rules, and every sentence said out loud). `result` is the vocabulary those five speak — the **codes**, which are the interface, where the English is not. Two drivers: `check_thread_safety_units.py` enumerates the classifier one declaration at a time, in-process; `check_thread_safety_selftest.py` drives the whole command over synthetic trees for reach and exit codes. Both assert on codes, never on prose, and between them every code the checker can emit is provoked by something — including the two that were declared undrivable until G2b-C0e drove them, one through Objective-C++ and one by shadowing the bindings on a subprocess's PYTHONPATH. A third tool, `mutate_thread_safety.py`, is the instrument the review passes have always used, committed: it disables one guard at a time and asserts which driver notices, against a declared ledger. It is **not in any job** — a sweep is the self-test times the number of guards — and is run when the checker itself changes, on the same cadence argument that keeps the sanitiser leg out of the fast gate. A fourth entry point, `check_thread_safety_all.py`, is the **definition of what the job runs**: the two drivers and the command, cheapest first, stopping at the first failure. It exists because that order and those paths were written out in ci.yml and both Linux runners with nothing comparing them — `ci parity` reads job names and platforms, never a job's body — so all three could have drifted while staying green; ci.yml now calls it once per named step and the runners call it bare, and it doubles as the way to run these checks without the formatters. It runs in the `lint` job rather than under ctest because libclang has no business in the engine's build, and it reads one host's AST, so every preprocessor-skipped region is declared with a reason and an undeclared one is an error. | Keeps the G2 threading claim true after the audit that established it. |
| `scripts/` + `.github/workflows/` | The CI **legs**, each the same jobs in two places — local runners and a hosted workflow. Two of them: `main` (`ci.yml` ↔ `scripts/ci-*`), the fast gate run before a push; and `sanitiser` (`sanitisers.yml` ↔ `scripts/sanitiser/*`), two jobs on demand: the whole suite under ASan+UBSan, and since G2c the **threaded** cases under TSan — a separate build, because the two sanitisers claim the same shadow memory, which the root `CMakeLists.txt` refuses outright and a ctest case pins. They are separate legs because of **cadence** — ~50 min measured against ~2 — and a slow job inside the fast gate is a job that gets skipped by hand. Within a leg the halves must stay in lockstep, job for job and **platform for platform**; see the CI convention in `CLAUDE.md`. A hosted run can be narrowed to one job and one platform from the dispatch dropdowns — the runners have always taken a job list as arguments, and **architecture** is the one axis they cannot offer, a local runner being stuck with the machine it started on. The narrowing only ever SUBTRACTS from the literal platform list each job declares, which is what keeps the parity check reading the same matrix it always did. The runners are the CI most changes actually see, so a job present in one and absent from the other is a check nobody runs — which is why the lockstep is no longer a convention but a ctest case (`tests/process/check_ci_parity.cmake`), reading the job/OS matrix out of both sides of every declared leg and refusing rather than guessing; a workflow belonging to no leg is itself an error there. A deliberate gap is declared at the job in the workflow. The app-smoke coverage assertion is the binary's exit code: every panel must draw in the docked layout, with one diagnostic per missing panel, so the runners carry no separate coverage rule. | Keeps "it passed locally" and "it passed in CI" the same claim. |
| `rough_plan.txt`       | Locked decisions, interaction tables, milestone ladder.                                                                                                                                                                                                        | Project-level source of truth.                                                               |
| `plan.txt`             | Shared decisions, validation gates and risks for the current phase, plus only the work that has not landed. A completed part moves out rather than remaining as a second copy.                                                                                | The active detailed plan.                                                                    |
| `plan_finished.txt`    | Completed work packages, as-landed accounts, review findings and measurements moved from `plan.txt` when each part closes. Historical identifiers remain stable so code and documentation references keep resolving.                                            | The durable completed-plan record.                                                           |
| `future_work.txt`      | Known problems and deferred work not scheduled into a phase, with what it would take to close each. Distinct from `docs/edge_cases.txt`, which records behaviour that is correct and staying.                                                                   | The debt register; read it when planning a phase.                                            |

## Engine internals (`engine/include/nse/`, `engine/src/`)

### Data layer — `nse/data/` (built)

The seam that turns bytes on disk into physics-ready lookups. Each class has
one job:

- `presets` — the name → composition catalogue (Phase 9 G1-D1).
  `MaterialComposition` is plain, text-writable data and `make_material()` is
  the unbound `from_*_fractions` call it names; the module knows no library, no
  file and no binding policy. One composition per name in the project — the
  app's and the cask harness's rival copies are gone.
- `data_set` — the run's nuclear data, opened once and bound through one door
  (Phase 9 G1-D2). Resolves `<dir>/processed/*.bin`, opens each of the five
  libraries **independently and non-fatally** with a per-file error string (the
  GUI must open with no data), and applies bindings in the fixed order photon →
  neutron (+ declared thermal law) → electron. Non-copyable and non-movable: a
  bound `Material` views its libraries, so the Phase 2 lifetime rule is now
  enforced by the type.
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
- `factor_table` — lin-lin interpolation over one momentum-transfer table (the
  incoherent scattering function S(x,Z) / the coherent form factor F(x,Z)).
  SRP sibling of `cross_section_table`, and NOT a mode of it: S is
  legitimately 0 at x = 0, so log space is unusable and the two interpolate
  differently.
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
  per-law typed views. Views only, no physics (the RelaxationData idiom).
- `neutron_angular_table` — `NeutronAngularTable` (Phase 8 N2, N2-D5): the
  reusable cold-bound centre-of-mass angular sampler over one neutron
  `angular` table (the elastic law, id 3002). SRP **sibling** of
  `spectrum_sampler` (they share only the ragged on-disk encoding, the same
  split as `linear_xs_table` vs `cross_section_table`): validates frame == CM
  and the per-row ENDF INT codes (1/2), and answers `sample_mu(E, rng)` by the
  statistical incident-energy bracket + within-row inverse-CDF. The elastic
  `Process` boosts CM → lab with `neutron_kinematics`.
- `pair_table` / `neutron_spectrum_sampler` / `kalbach_sampler` /
  `tabulated_ae_sampler` / `neutron_photon_production` — the Phase 8 N3
  neutron secondary-distribution samplers (SRP **siblings** of
  `spectrum_sampler` / `neutron_angular_table`; they share only the ragged
  on-disk encoding). `PairTable` evaluates a kind-2.10 (x,y) table (yields,
  applicability weights, evaporation theta+U); `NeutronSpectrumSampler` (2.12)
  samples continuum outgoing energies and photon spectra (with the
  discrete-line prefix) and answers a closed-form `mean_energy`;
  `KalbachSampler` (2.11) and `TabulatedAESampler` (2.13) are the correlated
  energy-angle laws (the latter reused by N4 thermal inelastic);
  `NeutronPhotonProduction` reads the 8000/9000+MT photon-production directory.
  All cold-bound, consumed per collision; nothing runs per flight step and no
  virtuals are added (the D7 hot-path line holds).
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
  per-nuclide loop), and the declared thermal S(alpha,beta) law validated
  hard (a missing law/H1/AWR mismatch is a bind error, never a silent
  fallback). Since Phase 8 N2 the same binding also builds, per nuclide, a
  **channel roster** (`{MT, class, Q, LinearXsTable view}` per reaction,
  N2-D2) and binds the MT=2 elastic angular sampler (a missing one is a hard
  bind error) — the per-collision data the `NeutronProcess` family walks;
  new queries (`neutron_channel`, `neutron_channel_xs`,
  `sample_neutron_elastic_mu`) expose them, views only. Since Phase 8 N4, when
  a thermal S(alpha,beta) law is declared the binding appends two H1 channels
  (`thermal_inelastic` over the thermal library, `thermal_elastic` tabulated
  from its closed form) behind the cutoff-gated `neutron_channel_xs` (the walk
  reads xs exclusively through that query since N4.1), rebuilds the flat
  Sigma_t below the cutoff with a duplicated-abscissa edge pair, and binds the
  thermal AE sampler + elastic parameters for `ThermalScatterProcess`;
  `neutron_kT()` is the 293.6 K constant (no setter — N4-D1). Photon-only and
  electron runs pay nothing (the E3 precedent).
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
engine's own trivially-copyable double-3; `constants` is the single home of
the physics constants and the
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
  particle type. The three process families (photon / electron / neutron)
  are NOT unified — each has a genuinely different contract (kerma switch +
  coupling flag / applies(type) / the Q ledger + joint draw); the
  modified-SOLID line asks the seams to be clean, not identical (D11).
- `NeutronProcess` / `NeutronProcessManager` (Phase 8 N2, N2-D2/D3) — the
  neutron-side seam, the third parallel family. A neutron collision is a
  joint `(nuclide, channel)` draw, so a `NeutronProcess` carries no cross
  section of its own (those live per-channel in the Material roster); the
  manager walks `(nuclide × channel)` accumulating `N_i sigma_c(E)` and
  dispatches the selected channel to the registered process that `handles()`
  its class (Open/Closed: N3 swapped the class behind inelastic/absorption with
  no walk edit — an empty diff over the walk mechanics, flight_loop.hpp and
  simulation.cpp is the acceptance check). `ElasticScatterProcess` (CM sample +
  boost, recoil deposited locally, survives), `AbsorptionProcess` (the one
  class behind every D8 absorption-with-photon channel — since N3 it emits
  capture/absorption gammas under the D10 budget behind a constructor switch,
  off = the N2 absorb-only behaviour, and serves the staged inelastic mapping
  only in the N2-equivalence configuration), the Phase 8 N3 **`InelasticProcess`**
  (the discrete levels via two-body kinematics + their CM angular table, the
  continuum via law dispatch over the stored Kalbach / tabulated_ae / spectrum /
  evaporation law, both emitting de-excitation gammas under the budget; the
  neutron survives, net q_released = 0), the Phase 8 N4 **`ThermalScatterProcess`**
  (both thermal classes of a bound-law material: `thermal_inelastic` sampling
  the bound lab-frame `TabulatedAESampler`, `thermal_elastic` with E_out = E_in
  and the closed-form inverse-CDF mu; registered unconditionally, inert without
  a law), and `ResidualAbsorptionProcess` (the D8 lump). Since N4
  `ElasticScatterProcess` also carries the free-gas switch (target Maxwellian
  motion below the threshold and always for H1; upscatter books q_released).
  Every `sample()` honours the D10 ledger: deposited + survivor +
  secondaries == E_in + q_released. The manager's `sigma_total` is the flat
  material lookup (the flight-step hook); `sigmas()` walks the roster and
  Debug-asserts consistency with the flat total; `sample_collision` /
  `sample_scatter` / `sample_absorber` mirror the photon manager's roles so
  the shared loop's implicit-capture block works unchanged (D12) — since N3 a
  transported inelastic channel sits on the SCATTER side of the split (a
  surviving channel must not sit on the implicit-capture kill side).
  `make_neutron_processes(NeutronPhysicsOptions{})` is the registration-only
  factory; its defaults are the full N3+N4 physics (photon production +
  inelastic transport + free gas), the switches off reproducing the earlier
  stages bit-for-bit. S(alpha,beta) has no process switch — it is a
  binding-level choice (declare the law or not), because the replacement
  changes Sigma_t and free paths, not just collision sampling (N4-D6).
- `relaxation` — the vacancy-cascade sampler over `RelaxationData` views:
  LIFO vacancy stack, one transition per vacancy, production cutoff, and the
  residual-closure rule (deposit = binding − emitted, never trusting EADL
  energies to add up) that keeps the V4 audit exact.
- `kinematics` — pure, data-free sampling math (Compton energy, momentum
  transfer, exact Klein-Nishina via Kahn below / Koblinger-style direct
  inversion above the crossover, direction rotation); unit-tested in isolation.
- `neutron_kinematics` — the neutron elastic sibling (Phase 8 N2, header-only
  inline): the `eq:elastic` identities — `alpha(A)`, outgoing lab energy, lab
  cosine from a CM cosine, and the direction update over the shared rotation
  helper. Since N3 also the general non-elastic outgoing kinematics: the
  two-body discrete-level outgoing (energy, lab cosine) from Q + AWR (reducing
  to the elastic identities at Q=0, asserted), the CM->lab boost of a sampled
  continuum pair, and the closed-form evaporation-energy sampler. Since N4 the
  free-gas thermal-motion math (N4-D2): `sample_free_gas_target` (constant-xs
  SVT composition-rejection), `free_gas_relative_energy` (E_rel, the target-at-
  rest-equivalent energy), and the full vector `free_gas_elastic_outgoing`
  (target velocity, v_cm, CM rotation about v_rel, back to the lab), reducing
  exactly to the static identities at V_t = 0 (asserted). Data-free, unit-tested.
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
parameter since E1, default photon). Since Phase 8 N5 `WattSpectrumSource` is a
Source **decorator** (N5-D3): it wraps any inner source and overwrites the
emitted energy with a closed-form Watt fission-spectrum draw (exact
Maxwellian-shift construction + a resample above the data-window ceiling), so
position/direction/species sampling is never duplicated — the Cf-252 cask
source is `WattSpectrumSource` over `PointIsotropic`. The source seam owns
parameter-arithmetic validation (shared with scenario preflight) and bounded
rejection failure; neither the GUI nor the transport loop implements sampling
recovery or substitutes a spectrum.

Since Phase 8 N2 the free-flight/collide inner loop is a compile-time
template, `detail::FlightLoop<Physics>` (in `engine/src/transport/flight_loop.hpp`
— an implementation detail behind the seam, **not** installed under
`include/`). It owns everything species-independent: free-path sample,
min(collision, boundary), move + score, cross or collide, the `WeightControl`
VR policy applied generically (implicit capture with expected-value
secondaries, roulette, the weight floor, the per-cell importance
split/roulette at the one cell-change branch), tally scoring, and the
`StepAudit` bookkeeping (`vr_delta` + the D10 `q_released`). The `Physics`
policy carries only the per-species differences (N2-D1): the flight-step
`Sigma_t` source, the termination rule, and collision sampling. `TransportLoop`
is the PHOTON instantiation — its public header, name and constructor
unchanged, a `PhotonPhysics` policy wrapping the `ProcessManager`, held via a
pimpl so the detail template stays out of the public header (verified
bit-for-bit). `NeutronLoop` is the neutron instantiation (`NeutronPhysics`:
flat union-grid `Sigma_t`, the data-window termination rule with no `E_cut`,
the joint (nuclide, channel) Q-ledger draw). Because the VR block is literally
shared code, implicit capture / roulette / importances carry to neutrons for
free (D12). The Navigator stays purely geometric; every stochastic weight game
books its energy delta into `StepAudit::vr_delta`, and every neutron reaction's
Q into `StepAudit::q_released`, which is what keeps the driver's per-history
audit live under VR and the nuclear ledger.
The VR seam shares its supported crossing-ratio bound with scenario preflight;
the concrete loop checks actual crossings before split-count conversion. The
photon policy applies its configured energy floor on entry as well as after
collisions, so sub-cutoff primaries and secondaries deposit before any flight.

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

Since Phase 9 G4 this namespace holds something that is neither a loop nor one
of the value types above: `TrackRecorder`, plus the `Instrumentation` wiring
struct that carries it into the loops. A recorder is an **instrument**, not a
tally — it reduces nothing, has no variance and never settles, and its
correctness criterion is literal rather than statistical: the polyline either is
where the particle went or it is not. It is
CONCRETE rather than an interface (G4-D1) because `vertex()` is called once per
scored move, which CLAUDE.md's hot-path rule puts out of reach of a virtual
call; off is a null pointer, exactly as the tally slots are. What it keeps is
the tallies' **merge chain** — `clone_empty()` / `merge()` / `clear()` — which
is what lets it ride the chunked reduction as a `sim::ChunkPartial` member. Two
flat arrays, one of vertices and one of tracks naming ranges in it (G4-D9), both
reserved from the caps at construction, so a recording run allocates once and
neither array can reallocate under a push in the hot path. A vertex is the end
of a **scored move** and not of every position assignment (G4-D4): the skipped
assignments — void hops, the split copy's boundary bump — all move the particle
along its current direction with no rotation, so every skipped position lies on
the segment between the two recorded vertices bracketing it and the polyline
stays geometrically exact. Its determinism is stronger than any tally's: tracks
accumulate in history order and partials fold in ascending chunk index, and
truncation keeps a PREFIX of that order, so the recorded set is a function of
the three caps alone — invariant under the chunk size as well as the thread
count, which no tally is, because the chunk selects a tally's summation order.

`Instrumentation` is the SEAM, and it is the reason a second instrument will
cost no signature. The three loops and `Simulation` take it as a trailing
defaulted parameter beside `Tallies` — a wiring struct with a slot list, not a
`TrackRecorder *` — for the same reason `Tallies` is not four tally pointers. It
is also the third parameter of `sim::RunObserver::on_progress` (G4-D15), which
is the only race-free way to read a run's state WHILE IT RUNS: that callback is
made from inside the merge critical section, so an out-of-callback read of a
recorder the workers are merging into is a data race in fact and not merely in
type. `RunSetup` owns the recorder (G4-D11) rather than `TallySet`, whose one
line says it owns and views *tallies* — which is also what leaves `AsyncRun`
untouched by the whole stage.

### Tallies — `nse/tally/` (built; SRP)

`MomentAccumulator` is the one home of the statistics (mean, variance, std
error, relative error, FOM, largest-score diagnostic), and
`BinnedHistoryAccumulator` the one home of the per-history buffer/commit
machinery every binned tally composes. Since Phase 9 G2a the accumulator stores
`(count, mean, M2, max)` — Welford, merged by Chan's parallel-axis identity —
rather than `(sum x, sum x²)`, so its accuracy no longer depends on the tally's
spread-to-mean ratio (plan O9); there is deliberately no `sum()`.
The same stage made the tallies a MERGE CHAIN:
`MomentAccumulator → BinnedHistoryAccumulator → each tally → sim::ChunkPartial`,
each link carrying `clone_empty()` / `merge()` / `clear()`. The shape lives with
the tally that knows it (regions, edges, volumes, mode), so the reduction above
never learns what a mode or an edge grid is. The buffered tallies also carry a
`dirty()` flag — set on score, cleared on commit, maintained in Release as well
as Debug — because "a history is open" cannot be read off the buffer: a history
that scored nothing is legal and leaves all zeros. Merging or clearing a dirty
tally is a hard error rather than the silent loss of exactly one history, and a
score that lands out of range still opens the history, in both binned tallies
alike.
`SurfaceTally`, `TrackLengthTally`
(energy-binnable, and since Phase 5 optionally binned per cell — "flux in
the detector shell" — with the whole-geometry mode's semantics unchanged),
and `EnergyDepositionTally` each score through `weight` and commit once per
history so correlated events don't fake the error down. `dose` (Phase 6 D6)
is the pure post-processing seam from tally results to dose figures:
deposition → Gy per source particle (caller supplies the mass), and an
energy-binned flux spectrum folded with a caller-supplied
`FluxToDoseTable` (the committed reference coefficient sets live in
`tests/references/flux_to_dose_ambient.*` for photons and, since Phase 8 N5,
`flux_to_dose_neutron_ambient.*` for neutrons — ICRP-74 H\*(10); never runtime
inputs). The seam is table-agnostic, so folding a neutron spectrum needed zero
dose-code edits (N5-D1). Since Phase 9 G1-D8 the coefficients themselves live in
`dose_tables` and are addressable **by name** (`icru95_photon`,
`icrp74_neutron`), because a `TallySpec` names its table as text and both the
CLI and the GUI fold a dose; the two test fixtures are one-line forwarders, so
these are the only coefficients any RUN reads. The suite deliberately keeps a
SECOND transcription — `tests/engine/tally/test_dose.cpp` re-types both
reference JSONs and pins all 172 numbers point by point — because forwarding
alone left the tables comparing themselves (G1 review P2).
Since Phase 9 G3a there is also a **spatial** estimator, and it is three
objects rather than one because the three have three different failure modes
(G3-D1). `MeshGrid` is pure geometry — a regular Cartesian grid over an AABB,
the index arithmetic, the segment clip and the Amanatides-Woo walk, handing
`(voxel, path length)` to a **template** callback (once per voxel of every
flight segment is hot-path territory, so no virtual and no `std::function`).
`SparseHistoryAccumulator` is `BinnedHistoryAccumulator`'s contract at mesh
sizes: the per-history commit costs what the history TOUCHED, and the zeros the
untouched voxels are owed — real samples, not an omission — are folded in once
per chunk by `MomentAccumulator::add_zeros`, which is Chan's combination
against a partial of `(count n, mean 0, M2 0)` and therefore O(1) per voxel
however many histories were missed (G3-D3, plan O2: an unconditional sweep over
5.2M accumulators costs more than the transport it measures). That leaves the
per-voxel counts legitimately behind the history count between a commit and the
next `settle()`, so settling is EXPLICIT and an unsettled read is a refusal, on
the same model as the `dirty` flag (G3-D4): every reader throws, `merge()`
refuses an unsettled source and settles itself. `MeshTally` is the composition
— two modes fixed at construction (response-weighted, one accumulator per
voxel; energy-binned, voxels × bins for the per-voxel spectrum), the flux
normalisation `mean per-history score / voxel volume` that `TrackLengthTally`
uses per cell, the merge chain, and a construction-time cap on total
accumulators whose message quotes both the per-tally footprint and the pool
multiple. `MeshResponse` is the mode-A weighting and is deliberately a **step
function over the same bins the fold uses** (G3-D5): a continuous response
would differ from `fold_flux_to_dose` by the curvature of h(E) across a bin, so
V-P9c could only ever be an approximation; the geometric-midpoint rule both
routes evaluate at lives in one function, `tally::bin_midpoint_energy`. Since
G3b the wiring struct carries four mesh slots and the flight loops score them
(below), and since G3c a SCENARIO can ask for one: `[tally.mesh]` compiles to a
`MeshTally` that `TallySet` owns and views into the slot its `species` names.

Since Phase 8 N5 the `transport::Tallies` wiring struct also carries three
optional **per-species track-length slots** (`flux_photon` /
`flux_neutron` / `flux_electron`): a coupled cask must tally neutron and
secondary-photon flux apart (they fold with different dose tables), so each loop
scores its own slot beside the species-blind `flux`. `TrackLengthTally` itself
is untouched (SRP: pure accumulation; the split lives in the wiring). All slots
default null, so pre-N5 suites are bit-for-bit; when all wired the partition
`flux_photon + flux_neutron + flux_electron == flux` holds bin by bin to
round-off (V-N5e).

Since Phase 9 G3b the same struct carries four **mesh** slots (`mesh` /
`mesh_photon` / `mesh_neutron` / `mesh_electron`, G3-D7) that mirror the flux
four exactly, resolved and scored the same way and default null. The loops hand
the mesh a SEGMENT — `(origin, direction, length)`, the pre-move position and
the loop's own `d`, never the endpoint (G3-D2) — so a one-voxel mesh containing
the geometry stores bit-for-bit what a whole-geometry `TrackLengthTally` stores
rather than agreeing with it to a tolerance. The electron loop scores one
segment PER STRAIGHT SUB-MOVE of a condensed-history step (G3-D8): with
multiple scattering on, a step is two straight moves with a rotation between
them, and laying its length along the chord would put path length through
voxels the electron never entered — a defect that conserves the total exactly
and only a spatial estimator can see, which is why its test is positional
rather than a sum. Nothing draws RNG for a mesh, so a mesh-off run is
bit-for-bit AND draw-for-draw what it was before the slots existed.

Since Phase 9 G3c a `Scenario` carries **one** `MeshTallySpec` (G3-D9) and
`TallySet` is where it becomes a tally: `make_mesh()` builds it beside
`make_flux()` and one `switch(species)` in `view()` chooses among the four
slots, `any` being the species-blind one. `compile()` names no tally and gains
no branch — it never did, and the containment rule's intent (variability
concentrates in one designated place per seam) is met by the TU that already is
that place. `RunSetup` gains no member either: the reader is `TallySet::mesh()`.
One `edges_MeV` serves both modes (G3c-D2), because a mode-A dose mesh weights
each score by a `MeshResponse` built over those same bins — which is what makes
the cross-mode identity a flip of one key rather than an approximation, and
what `validate()`'s R25–R30 have to keep true: every throw site in `MeshGrid`,
`MeshTally` and `MeshResponse::from_flux_to_dose` has a rule stated through the
SAME arithmetic, so a scenario `validate()` accepts cannot throw out of
`compile()`.

### Simulation driver — `nse/sim/` (built; engine/GUI boundary)

`Simulation` owns geometry + processes + source + config + RNG seed, runs N
histories with per-history substreams, commits tallies, reduces to a
`RunResult`, and runs the strict per-history energy audit in Debug in
**every** mode: the loop books each stochastic weight game (roulette
kills/boosts, non-integer split residuals) into `StepAudit::vr_delta` and
every neutron reaction's Q into `StepAudit::q_released`, so the grown identity
`source + vr_delta + q_released = deposited + escaped` closes exactly per
history even with VR on (both deltas are 0 for photon/electron analog
transport). Since Phase 7 E1 the stack-drain point routes each popped particle
**by type** — photons to `TransportLoop`, electrons/positrons to
`ElectronLoop`, and since Phase 8 N2 neutrons to `NeutronLoop`, anything else
a hard error — and books positron source energy as kinetic + 2 m_e c² (the
annihilation budget). The thin non-virtual switch over three fixed loop
objects stays the smallest correct thing; no `Transporter` interface is minted
(a virtual interface with three fixed implementations and no plugin story
would be ceremony, and per-history dispatch is not the hot path — D11). It
optionally holds an `ElectronProcessManager*` (the Class II hard-event set,
Phase 7 E2) and a `NeutronProcessManager*` (the neutron process set, Phase 8
N2), each handed to its loop; `RunResult` reports `mean_q_released` so
Release-mode tests can check the ledger closure. Since Phase 9 G2b it does all
that IN CHUNKS: `run(n, opts)` cuts the histories into blocks, transports each
into a `ChunkPartial` of its own — on the calling thread alone or on a pool of
workers claiming from one atomic counter — and folds them into the caller's
tallies in ASCENDING CHUNK INDEX under one mutex. The order is the whole point:
execution order is free and load-balances a heavy tail, merge order is a pure
function of `(N, chunk)`, so the same run gives bit-identical moments at one
thread and at sixty-four. Since G3c the three pieces of that arithmetic —
`chunk_count`, `reduction_workers` and `reduction_pool_slots` — are free
functions `run()` itself calls rather than computes inline, because a second
reader appeared: the CLI prints a meshed run's memory footprint, and the pool
multiple is a number that must not be spelled twice (`mesh_tally.cpp` quotes an
avowedly illustrative figure in a refusal thrown before any run exists, and
points at the function). Since G5d there is a THIRD reader and it asks EARLIER
than either — a GUI must answer "what will this cost" while the user is still
typing, before there is anything compiled to ask — so `mesh_footprint` (a mesh
spec's accumulators, with the mode deciding the bins and both overflow guards
as flags) and `run_footprint` (that, plus the recorder's reservation in DOUBLE,
times the pool slots) sit beside those three. `scenario_validate.cpp`'s R27
second half READS the first rather than spelling it, and the CLI's pre-run
block prints from the second: one definition, three readers, which is what
keeps the figure a user is refused with, the figure they are told before a run,
and the number the pool actually allocates the same arithmetic. A cancel is
polled before each claim and never inside
a chunk, so a cancelled run's master is the left fold of a PREFIX and is
bit-identical to an uncancelled run of the history count it reports; an
exception is a run-level failure, and the one belonging to the lowest chunk
index is the one rethrown, so a run that throws throws the same thing at 1
thread and at 8. This is the narrow run/read/report interface the GUI consumes
— no engine internals leak. _(Weight windows: planned.)_

Since Phase 9 G1 this directory also holds **the answer to "what IS a run?"**,
which is the stage's headline seam:

- `scenario` — a run as a VALUE: plain aggregates, no member functions, every
  field writable as text (`docs/scenario_format.md`). The containment rules that
  keep it from becoming a god object are written into the header as the review
  test for later changes: a new `Process` needs no edit here, a new source or
  tally kind is one enum value plus one branch in `scenario_compile.cpp`, and a
  field that cannot be written to a text file does not belong. `validate()` is
  the one SEMANTIC rule set over it — pure, total, returning every problem as a
  sentence naming the field, so the GUI can list them and `compile()` can throw
  on the first.
- `run_setup` / `scenario_compile` — `compile(Scenario, DataSet)` is the ONE
  place a run is assembled (de-duplicate materials by composition, bind, build
  the nested-shell CSG and its navigator, compute per-cell volumes, wire the
  `TallySet`, source, `LoopConfig` and process managers). Since G4d it also owns
  the run's ONE INSTRUMENT: a `[tracks]` section compiles to an optional
  `transport::TrackRecorder` held HERE and not by the `TallySet` — a recorder
  scores nothing, and a `TallySet` owns and views tallies — handed to the loops
  through `instrumentation()` beside `tallies().view()`. Owning it here is what
  makes `AsyncRun` need no edit at all: it calls `make_simulation(setup).run()`
  and holds no tallies of its own, so the recorder reaches a live run without
  touching that seam. `RunSetup` owns the lot
  and is non-copyable and non-movable behind `unique_ptr`: the Watt decorator
  holds its inner source by reference, `CompiledCell` holds a `Material *`, and a
  bound `Material` views the `DataSet` — a move would dangle all three.
  `scenario_compile.cpp` is the DESIGNATED place variability concentrates;
  nothing else grows. It is also where the POST-BIND refusals live: two
  questions — is `energy_cutoff_MeV` below some bound grid's floor, is the
  source above some bound grid's ceiling — asked over every library the run
  binds and answered by the tightest bound, naming the library and material
  that set it. Those cannot be `validate()` rules: a window is a
  union/intersection of the bound evaluations, so it exists only after a bind,
  and `validate()` asks the `DataSet` for availability and never for physics.
- `tally_set` — the owning bundle of the tally objects a run scores into, handing
  out the `transport::Tallies` view. It gets NO `clone_empty()` / `merge()`, and
  the reversal is deliberate (G2-D4): `Simulation` scores through the wiring
  struct and half the suite hands it hand-wired locals, so a TallySet-shaped
  chunk partial would leave those runs on a second summation order. The partial
  is one level down — see `chunk_partial` — and the spec and volumes stay for
  what they always did, building the set and feeding the report.
- `chunk_partial` — one worker's PRIVATE copy of the wired slots, and the
  ordered fold back into the master (G2-D4). `ChunkPartial` clones one empty
  tally per non-null slot of a `transport::Tallies`, hands out its own `view()`
  for the loops to score through, and `merge_into()`s the master in the caller's
  order; a merged partial is `clear()`ed and re-used rather than reallocated.
  It refuses aliased slots (the rule itself lives beside `transport::Tallies`,
  and `Simulation`'s constructor calls the same function — two slots on one
  object are double-committed per history, so such a run cannot be built at
  all), refuses a wiring it was not cloned from, refuses a master — or an
  audit — that is the partial's own, and refuses to fold or clear a
  partial with an OPEN history (G2-D5) — each all-or-nothing, so a refusal leaves
  the master untouched. Since G3b it also refuses a mesh partial that was never
  SETTLED (G3-D4), with the checks rather than inside the tally's own merge, for
  that same all-or-nothing reason. Every `merge()` in the chain below it refuses
  to be merged with itself, naming the layer that was asked. A `static_assert` on
  `sizeof(transport::Tallies)` breaks
  the build when a slot is added, because an uncloned slot would read zero at
  every thread count and no cross-thread comparison could see it. G3b's four mesh
  slots arrived exactly that way — four optionals, four clone/merge/clear lines
  and a bumped assertion, with the pool, the drain and the back-pressure
  untouched. **G4c's TRACK RECORDER arrived the same way at T6**, with one
  difference: it is not a tally slot, so it travels in its own wiring struct
  (`transport::Instrumentation`) and reaches the constructor, `merge_into()` and
  a second view (`instrumentation()`) as a TRAILING DEFAULTED argument beside
  the tallies — which leaves every pre-G4 construction and fold compiling
  unchanged. It brings four refusals of its own at the same door: a recorder
  present on one side of the fold and not the other (the check that makes the
  default safe rather than a silent chunk-shaped hole), a master recorder that
  IS the partial's own, an unfinished track — the open-history rule read
  over a track (G4-D8) — and two recorders gated at different `max_histories`,
  which are pictures of different history sets. The last three are refusals
  `TrackRecorder::merge` also makes; they stand HERE as well because its throw
  comes from inside the fold, with every tally already merged, which is the one
  thing the all-or-nothing rule above exists to prevent. A second `static_assert`,
  on `sizeof(transport::Instrumentation)`, guards the instrument wiring the way
  the first guards the tally wiring.
  Since G2b the reduction in `Simulation::run` is its caller: one partial per
  pool slot, cloned from the caller's wiring and re-used chunk after chunk.
- `scenario_io` — the strict `.nse` reader and the canonical writer. Syntax only
  (line numbers, unknown keys); semantics belong to `validate()`. Doubles go
  through classic-locale streams at 17 digits, so a process-wide comma-decimal
  locale cannot change a byte and every double round-trips bit-exactly — and the
  reader defines its own decimal grammar and range rule rather than inheriting
  `num_get`'s, which differs between standard libraries, so a `.nse` file means
  the same thing on every platform we ship. The writer has no placeholder
  token: a `Scenario` holding a value the format cannot spell is refused, never
  written as something the reader would reject (`validate()` says so first, in
  the user's terms — that is what scopes the round-trip guarantee).
- `run_options` / `async_run` — **how a run is DRIVEN**, and the whole of the
  engine/GUI boundary for a LIVE one (G2b). `RunOptions` carries the two knobs
  and says which of them changes the answer: `chunk` selects the SUMMATION
  ORDER (the reduction is a left fold of per-chunk partials in ascending chunk
  index, so the last ulps of every error bar are a function of it), `threads`
  does not (V-P9a). Both are on `nse_cli`'s command line since G2c, which is
  what makes the chunk default a compatibility constant rather than a tuning
  knob — a scenario file does not carry one, so every committed expectation
  runs at 1024. `RunObserver` is the one interface a GUI implements to
  watch a run — called from inside the merge critical section, so the tallies
  it is handed are valid for the call's duration and for nothing longer. Since
  G4c it is handed the run's INSTRUMENTS beside them (`transport::Instrumentation`,
  G4-D15): the same lock, the same window, the same clauses, plus one the
  recorder brings — snapshot what you need, never copy the track set per call,
  because the window is the merge critical section. What it buys is the property
  a live track panel rests on: the recorded set is COMPLETE AND UNCHANGING from
  the first callback after chunk `(min(max_histories, n_histories) - 1) / chunk`
  has merged — the `min` because a run shorter than its own history gate records
  to its last chunk, where the property arrives with the final callback rather
  than before it. `run_options.hpp` is the one spelling of that formula and this
  sentence quotes it; the two must not drift. It is a struct rather than a
  `TrackRecorder *` precisely so a second instrument changes no signature and
  breaks no implementer.
  `AsyncRun` puts a run on a thread of its own and is the Run button's engine
  half: start / request_cancel / running / wait, a state machine whose every
  entry is a refusal rather than a surprise, and a destructor that cancels and
  joins rather than detaching. Both are std-only and engine-side — no ImGui, no
  callback the engine invented, nothing a headless test cannot drive — which is
  the Interface Segregation half of the boundary: the GUI depends on these two
  headers and on `RunResult`, never on the reduction behind them.
- `report` — the text report and the CSV interchange format (headers, units and
  column order fixed and pinned by golden-string test). It lives here rather than
  in the CLI because the Results panel exports the same bytes in G5. Locale
  independence is a property of each public writer, not of the lines inside it:
  every one opens with the private `ImbueClassic` guard, so the integer columns
  are covered as well as the doubles. Nothing here throws — the dose fold
  answers `available = false` for the three things it declines, including a cell
  index the run does not have, and since G3c `write_mesh_slice_csv` answers an
  out-of-range plane the same way, with its header and no rows. That writer is
  the mesh's export and is a **plane**, since a 3D array has no natural CSV:
  one row per in-plane voxel with the voxel centre in cm beside it, so a row can
  be placed whichever axis was cut. What its `value` column MEANS is a function
  of the setup alone (the mode plus the dose table), so it is named in
  `summary.csv`'s `mesh_quantity` row rather than in a column whose unit
  changes — a deliberate addition to that file's contract, on G2-D10's
  precedent, pinned by row rather than by header. Since G4e it also carries the
  **track export**, `write_tracks_csv` — one row per vertex, the track's own six
  fields repeated down its rows — and three more summary rows,
  `tracks_recorded` / `tracks_dropped` / `vertices_dropped`. Those two halves
  are one promise: the counters say how much of the picture is missing and the
  export's `truncated` column says which tracks it went from, and a consumer
  needs both because the flag alone cannot see a track that never started. Like
  the mesh slice it is written whenever `--csv` is, header and no rows when the
  scenario asked for no tracks. Like the mesh slice, too, it carries no user
  text in any column — every field is a number or an engine-controlled word —
  so nothing in it goes through the RFC 4180 quoting the label and material
  columns of the deposition and spectrum files need.
  Since G5c it also owns **which files a `--csv` export is** and which writer
  fills each — `CsvFile`, `csv_files()`, `csv_file_name()`, `write_csv()` —
  because `nse_cli` and the app's Results panel are two readers of one
  statement (G5c-D5). It was two lists in the CLI's `main()` before that, and
  they came apart once: a file appended to the table with no branch in the
  dispatch was written with the right NAME and another file's contents, at exit
  0, with every check green. The dispatch is a switch with **no `default:`**,
  which is the whole of what turns that into a build failure — an enumerator
  with no case is `-Wswitch` under the `NSE_WERROR=ON` every job configures.
  It still writes no files: the caller supplies the stream, so the CLI reports
  a failure with the message and exit code it always did and the app reports
  one through its own fence.

## Build & target topology

Three first-class CMake targets from the root `CMakeLists.txt` (plus two
support libraries, `nse_cli_io` and `nse_app_core`):

- `nse_engine` (`nse::engine`) — always built.
- `nse_cli` — always built (Phase 9 D14). Links `nse::engine` only, so it comes
  up in the `NSE_BUILD_APP=OFF` configuration too, where CI additionally RUNS it
  against `examples/cask.nse` (validate, byte-exact print-idempotence, a short
  run). That is how a GUI phase gets tested: the exact run path the GUI drives,
  exercised headlessly. The same three checks run in the `build-test` job on all
  **three** OSes, because the byte comparison is there to catch a newline
  translation and Windows is the only platform that can perform one. Its
  process-level contract — the exit-code table, the stdout/stderr split, the
  flag matrix — is pinned by ctest cases driven through
  `tests/process/run_process_case.cmake`; `main()` is not linked into
  `nse_tests`, so that contract cannot be asserted from inside the Catch2
  suite. The same harness drives `nse_app`'s argument handling, on the cases
  that refuse before a window is opened and therefore need no display.
  Since G2c it is also the **first consumer of the reduction**: `--threads N`
  and `--chunk C` reach `RunOptions`, and the `engine-headless` job runs the
  reference scenario at one thread and at four with an explicit chunk and
  compares the exported CSVs byte for byte — V-P9a at the process level, on
  every OS and both architectures. That check is one script
  (`scripts/check_cross_thread_csv.cmake`) called by all five CI files, because
  `ci parity` compares job names and never a job's body. Its own three rules —
  arms really threaded, `summary.csv` out of the comparison, no file of zeros —
  are driven from the suite through its `COMPARE_ONLY` seam
  (`tests/process/check_cross_thread_csv_rules.cmake`): a check whose rules have
  never been watched go red reports green over nothing, which is what one of
  those three was doing for two of the three files it compares. Since G3c
  `mesh_slice.csv` is a fourth compared file, and it is the one the comparison
  buys most from — a mesh is a per-voxel reduction whose zero samples are folded
  in once per CHUNK, so the number of chunks a thread claimed is arithmetic that
  has to cancel exactly.
- `nse_cli_io` — the one piece of `nse_cli` that is NOT behind `main()`: the
  I/O-failure policy (`cli/src/cli_io.hpp`), linked by both `nse_cli` and
  `nse_tests`. It exists because "a failed write to the primary output stream
  is a failure, not a success" was reachable only by redirecting stdout to
  `/dev/full`, a **Linux** device — so on macOS and Windows the rule had no
  test at all. Taking an `std::ostream` puts it behind a seam a `std::streambuf`
  can drive, which needs no device and behaves identically on every platform.
  The process cases against `/dev/full` remain, and pin the other half: that
  `main()` actually routes each command's exit through it.
- `nse_app_core` — the app with the GUI taken off (Phase 9 G5-D1), added
  **outside** the `NSE_BUILD_APP` branch for the same reason `nse_cli` sits
  outside it: it is the part of a front end that can be exercised headlessly.
  It is built whenever something links it — the GUI, or the tests — and by
  nothing else: `nse_cli` links the engine and `nse_cli_io` alone, so a
  CLI-only build (`-DNSE_BUILD_APP=OFF -DNSE_BUILD_TESTS=OFF`) compiles no app
  code at all.
  It links `nse::engine` and the standard library and nothing else, and it buys
  three things a core behind `NSE_BUILD_APP` could not — the **sanitiser leg
  reaches it** (both halves of that leg configure the app OFF, deliberately, and
  the snapshot publisher is the only new threaded object in the stage, so TSan
  is the only instrument that can see a race in it); the **test floors stay
  unconditional** (`tests/app/` is inside `nse_tests` in every configuration);
  and the dependency direction becomes **structural**, because the GUI deps are
  declared only inside that branch and a library compiled outside it cannot
  include a header that was never fetched. That last one holds in one
  configuration out of two — with the app ON the headers are present, and glad
  is vendored in the tree in every configuration — so it is **checked**:
  `cmake/no_gui_includes.cmake` refuses a configure whose `app/core` includes
  ImGui/ImPlot/GLFW/glad/GL, and `tests/process/check_no_gui_includes.cmake`
  drives that scan both ways, one planted include per pattern plus the tree as
  it stands. The cost is that `NSE_BUILD_APP=OFF` now means "no GUI code is
  compiled" rather than "no app code is compiled"; the guarantee people rely on
  — the engine has no GUI dependency, and nothing fetches GLFW headlessly — is
  untouched, and the option's own help text says so.
  What is IN it, by seam: `preset_materials` and `storage_cask` (the startup
  model), `run_snapshot` (what one frame may see of a run, as plain data plus
  pure functions), `snapshot_publisher` (the stage's one threaded object,
  filling that from inside the engine's merge critical section),
  `run_controller` (the state machine, the compiled run's ownership and the
  exception fence), and since G5c `results_view` — **the numbers a Results
  panel draws**. That last one is where the stage's central claim is made
  testable: it is a pure function over (`RunInvariants`, `RunSnapshot`,
  `RunState`, `optional<RunResult>`), and every field it produces has a case
  comparing it to the `nse::sim::report` writer that owns that number — the
  CSV writers for everything they carry, at `==` rather than a tolerance,
  because those print seventeen significant digits and a binary64 round-trips
  through that; the `MomentAccumulator` itself for the figure of merit and the
  largest single-history score, which no CSV carries. It derives nothing the
  engine already computes, and every value it carries says whether a run
  MEASURED it, so a run of no histories draws dashes rather than an
  accumulator's zeros. `results_export` is the other half of that part: it
  writes the whole `--csv` set through the engine's own definition of it, and
  is a CORE function taking a directory so a case can call it with no window.
  The controller is the only thing that hands it a setup and a result, and it
  REFUSES while a run is in flight — not for tidiness: the engine's writers
  read the master tallies with no lock and a worker folds into those same
  objects under the merge lock, so that refusal is the one thing between a
  button press and a torn read.
  G6a adds `run_scene`: plain spatial metadata copied at compile/start into
  `RunInvariants`, including shells, bounds, mesh box/counts and compiled cell
  descriptions. Postfix tokens become ordered text once, with surface senses
  and parameters; panels never traverse CSG arrays. This replaces the former
  RunShape count reader, including its regression. The controller assigns a
  generation shared by the result snapshots, defaults to run geometry, and
  hides the discarded scene immediately on New/Open while a worker joins.
  `preview_scene` needs no data libraries, checks float graphics conversion,
  and supplies independent working geometry. `select_scene` suppresses result
  overlays in preview mode. The renderer consumes the selected plain cylinder
  buffer; editing, compiled inspection and drawing retain separate concerns.
- `nse_app` — built only when `NSE_BUILD_APP=ON` (default). GUI deps are
  `include()`d **only inside that branch**, so `-DNSE_BUILD_APP=OFF` never even
  downloads them — the structural guarantee that the engine has no GUI
  dependency. CI runs the engine-only configuration as its own job to keep that
  true. Since G5-D1 it is the GUI half alone: it LINKS `nse_app_core` rather
  than compiling the model itself.

Tests build under `NSE_BUILD_TESTS=ON` (default) and pull in Catch2 — plus
`Threads::Threads` for the tests' OWN threads. The engine has had its since
G2b (`nse_engine` links `Threads::Threads` PUBLIC, which is the one thing that
stage changed outside `nse/sim`), so this is a declaration of what those
sources use rather than a link they would otherwise lack: one case runs the
shared const object graph from several `std::thread`s at once, because the D16
audit's central claim — that nothing a run reaches is writable — can
otherwise only be reviewed, never executed. `NSE_WERROR` gates
warnings-as-errors (ON in CI). Full build/test/run commands live in
`README.md`.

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
                                                        tallies ──► sim::Simulation ──► sim::report
```

Since Phase 9 G1 the *assembly* of all that is one path, entered from a value:

```
examples/*.nse  ──►  sim::read_scenario  ──►  sim::Scenario   (plain data)
    (or the GUI's editable model, or a test's mutated copy)         │
                                              sim::validate ◄──────┤ (every frame)
                                                                   ▼
                       nse::data::DataSet  ──►  sim::compile  ──►  sim::RunSetup
                                                                   │
                                            sim::make_simulation ──┤──► RunResult
                                                                   ▼
                                                  sim::report  ──►  text / CSV
```

Raw evaluated formats are read **only** in the Python pipeline; the C++ engine
sees nothing but the NSDB binary described in `docs/data_format.md`.
