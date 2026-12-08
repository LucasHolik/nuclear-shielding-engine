# Nuclear Shielding Engine - Rough Plan

A Monte Carlo nuclear shielding simulator (`nse::engine`, `nse_cli`, `nse_app`)
with an interactive 3D GUI. The goal is physics fidelity as high as reasonably
possible, built as a universal multi-particle transport harness starting with
photons, followed by electrons/positrons and neutrons.

## Locked Decisions

- **Method**: Monte Carlo particle transport, keeping an analytic
  exponential-attenuation baseline for validation.
- **Particles**: Universal shared-stack harness sequenced as photons,
  electrons/positrons, and neutrons (protons and heavy charged particles
  deferred).
- **Data**: Pre-computed evaluated nuclear and atomic libraries (EPICS2017
  EPDL/EEDL/EADL for photons, electrons, and atomic relaxation; pre-processed
  ENDF/B-VIII.0 for neutrons), converted offline in `tools/data_pipeline/` via
  `openmc.data` into flat, little-endian, memory-mappable NSDB binaries
  ([data_format.md](data_format.md)). Runtime binaries are distributed via GitHub
  Release `data-v1` and fetched/verified by
  [`scripts/fetch_data.py`](../scripts/fetch_data.py) (`D-003`). NIST XCOM and
  ESTAR tables remain committed under written NIST permission (`D-002`) solely as
  validation references.
- **No permanent simplifications**: Full condensed-history electron/positron
  transport is implemented in staged phases (E1-E5) rather than omitted.
- **Geometry**: CSG primitives (box, sphere, cylinder, plus boolean operations)
  supporting a multi-layer nuclear storage container in the CLI and GUI.
- **Architecture & Stack**: Pure C++20 `nse::engine` library with zero GUI or
  Python dependencies; headless `nse_cli`; cross-platform `nse_app` (CMake,
  GLFW, OpenGL 3.3 core, Dear ImGui, ImPlot, `nativefiledialog-extended`)
  supporting Linux, macOS, and Windows across x64 and ARM64 (`D-001`).

## Interactions Modelled

Many interactions spawn secondary particles of a different species (for example
neutron capture gammas producing Compton electrons and bremsstrahlung photons),
which is why all transport runs share one `ParticleStack`.

- **Photons**: photoelectric absorption (with EADL fluorescence/Auger cascades),
  Compton incoherent scattering (Klein-Nishina), Rayleigh coherent scattering,
  and pair/triplet production. Photonuclear reactions (GDR, > ~8 MeV) are
  deferred.
- **Electrons & positrons**: continuous slowing down (CSDA) plus hard Class II
  delta-ray ionisation and bremsstrahlung, elastic multiple Coulomb scattering
  (Goudsmit-Saunderson / Highland, with optional mixed elastic splitting),
  soft-loss straggling, and positron annihilation (at rest and in flight).
- **Neutrons**: elastic scattering (including thermal free-gas target motion
  and bound `S(alpha,beta)` laws), discrete and continuum inelastic scattering
  with de-excitation gammas, radiative capture `(n,gamma)`, and charged-particle
  absorption `(n,p)`, `(n,alpha)` etc. Fission `(n,f)` is deferred (hard error).

## Core Architecture

The codebase separates the pure C++ simulation library (`engine/`), the headless
CLI (`cli/`), the GUI-free application model (`app/core/`), and the OpenGL/ImGui
frontend (`app/src/`). See [ARCHITECTURE.md](../ARCHITECTURE.md) for the current
module map and public interfaces:

- **Foundations & RNG**: units/constants (`MeV`, `cm`), `Vec3`, deterministic
  per-history RNG substreams.
- **Data layer**: `MappedFile`, `DataLibrary`, `CrossSectionTable`,
  `NeutronData`, `RelaxationData`, and `Material` mixture rules.
- **Physics & Transport**: `Process` / `ProcessManager` interfaces, `Particle`,
  `ParticleStack`, `Navigator`, and generic `FlightLoop<Physics>`.
- **Geometry, Tallies & Simulation**: CSG tree and compiled surface/cell
  navigator, flux/deposition/dose/mesh tallies, `TrackRecorder`, `.nse`
  scenarios ([scenario_format.md](scenario_format.md)), and `AsyncRun`.

## Milestone Ladder

Each phase is independently runnable and validatable. Full historical plans,
as-landed records, and gate evidence live in
[completed_plan.md](completed_plan.md).

### Phase 0 - Data pipeline (Gate) `[DONE 2026-07-06]`

Pure-Python offline preprocessor (`tools/data_pipeline/`) fetching EPICS2017
with pinned hashes and converting photon/electron/relaxation data via
`openmc.data` into NSDB binaries and provenance manifests. **Definition of
done**: Python-side validation against committed NIST XCOM tables agrees to
~1% across Z = 1-100 (`E >= 10 keV`, 19,607 comparisons, zero failures).

### Phase 1 - Skeleton `[DONE 2026-07-06]`

CMake project establishing the pure C++ `nse::engine` / `nse_app` split
(structurally enforced by `NSE_BUILD_APP=OFF`), pinned windowing/plotting
dependencies, an FBO-backed OpenGL 3.3 scene renderer, and multi-OS CI.
**Definition of done**: offline Catch2/CTest suite and CI (`build-test`,
`engine-headless`, `debug-build`, `app-smoke`) pass across Linux, macOS, and
Windows.

### Phase 2 - Data loading and materials `[DONE 2026-07-07]`

Engine data layer implementing `MappedFile`, `DataLibrary` (NSDB validation and
SHA-256 verification), `CrossSectionTable` (duplicate-edge-aware log-log
interpolation), `emit-header` atomic-weight synchronisation, and `Material`
mixture-rule cross sections. **Definition of done**: the Phase 0 XCOM gate runs
in C++ through `Material` and reproduces the exact validation report counters,
with per-rule binary corruption tests.

### Phase 3 - Analytic baseline `[DONE 2026-07-07]`

Pure Beer-Lambert exponential attenuation seam (`nse::physics::attenuation`), a
`Material` attenuation adapter, and an interactive Attenuation panel plotting
`T(x)` and `mu(E)` live in `nse_app`. **Definition of done**: exact Beer-Lambert
identities, bit-identical `mu(E)` against `Material`, and clean headless app
smoke runs with data present or absent.

### Phase 4 - Photon Monte Carlo, 1D slab `[DONE 2026-07-10]`

First transport loop with free-path sampling, process selection, Klein-Nishina
kinematics, transmission tallies, implicit capture, and Russian roulette.
**Definition of done**: statistical agreement with Phase 3 Beer-Lambert, XCOM
half-value layers, G-P gamma-ray buildup factors, and an external Geant4/MCNP
slab benchmark.

### Phase 5 - CSG geometry and navigator `[DONE 2026-07-10]`

Cold CSG builder lowering nested primitives and boolean trees into deduplicated
surfaces and postfix cell expressions behind the `Navigator` seam, plus cell
importances, geometry splitting/roulette, vacuum gap traversal, and the
storage-cask preset. **Definition of done**: 1D slab equivalence, 3D analytic
sphere checks, strict Debug energy conservation (`V4`), seeded point-in-cell
fuzzing, and 10-mfp FOM improvement.

### Phase 6 - Full photon cascade `[DONE 2026-07-12]`

EADL atomic relaxation data binding, LIFO vacancy cascade sampling (fluorescence
and Auger electrons with residual energy closure), `PairProductionProcess`
511 keV photon emission, implicit-capture secondary preservation, and
kerma/flux-folded ambient dose (`ICRU 95`). **Definition of done**: strict `V4`
audit with cascades enabled, spectral checks of 511 keV and Pb K X-ray lines,
and G-P buildup tolerances preserved.

### Phase 7 - Full electron and positron transport `[DONE 2026-07-19]`

Five-stage condensed-history implementation (`E1` CSDA slowing down, `E2` Class
II hard delta rays and bremsstrahlung coupled back to photons, `E3`
Goudsmit-Saunderson/Highland multiple scattering, `E4` mixed elastic splitting
and low-Z backscatter data fidelity, `E5` boundary-faithful hinge stepping,
soft-loss straggling, and in-flight positron annihilation). **Definition of
done**: NIST ESTAR stopping-power gate, radiative yield and Moller checks,
low-Z backscatter gate (`|eta - ref| <= 0.07`), Landau/Vavilov straggling checks,
and strict `V4` conservation across coupled cascades.

### Phase 8 - Neutron transport `[DONE 2026-07-25]`

Five-stage neutron extension (`N1`-`N5`): ENDF/B-VIII.0 39-nuclide extraction
and thermal `S(alpha,beta)` tables (`neutron.bin`, `neutron_thermal.bin`),
generic `FlightLoop<Physics>`, elastic/inelastic/capture kinematics,
neutron-born photons into the shared stack, free-gas SVT and bound thermal
scattering, and `ICRP 74` ambient dose folding. **Definition of done**: converged
storage-cask acceptance (`R < 10%`), strict `V4` across full `n -> gamma -> e`
cascades, and ~1-sigma agreement with an independent OpenMC 0.15.3 benchmark.

### Phase 9 - GUI, scenarios, threading, and 3D visualisation `[DONE 2026-09-21]`

Six-stage product release (`G1`-`G6`): `.nse` scenario format
([scenario_format.md](scenario_format.md)), `nse_cli`, `examples/cask.nse`,
deterministic chunk-indexed multithreading (`AsyncRun` + Welford/Chan reduction),
3D DDA mesh heatmaps (`response_weighted` and `energy_binned` cross-mode
identity), thread-invariant `TrackRecorder`, GUI-free `nse_app_core` editing/run
panels, and interactive 3D camera, tracks, and heatmap slice rendering.
**Definition of done**: thread-count determinism, prefix-exact cancellation,
CLI/GUI CSV parity, cross-mode mesh identity, multi-OS/sanitiser CI, and
native desktop acceptance.

### Phase 10 - Data pipeline verification and portability `[P1-P5 LANDED 2026-09-26]`

Maintenance programme (sitting beside the milestone ladder) closing `FW-1`
Parts A and B: fixed cross-platform `libm` log comparisons using canonical
IEEE-754 rounding (`canonical.py`), enabled the `pipeline` pytest CI job on all
five Linux/macOS/Windows x64/ARM64 targets, and updated `openmc` (v0.15.3),
`numpy`, and `pandas` so `tools/data_pipeline` installs without a compiler
everywhere. **Definition of done**: bit-identical binary rebuilds verified
locally across Linux, macOS, and Windows (x64 and ARM64); four remaining
hosted-CI / `openmc 0.16.0` follow-up items are tracked in [plan.md](plan.md)
and [future_work.md](future_work.md).

### Post-Phase-9 Maintenance Programmes `[DONE 2026-12-03 to 2026-12-08]`

- **Data distribution & third-party licensing (`2026-12-03`, `D-002`,
  `D-003`)**: Recorded written NIST permission for committed XCOM/ESTAR
  validation tables and replaced Git LFS tracking of `data/processed/*.bin` with
  GitHub Release `data-v1` asset fetching and SHA-256 verification via
  `scripts/fetch_data.py`.
- **GUI overhaul & UX polish (`2026-12-07` to `2026-12-08`, PRs #227 & #228,
  `D-004`-`D-012`)**: Added lock-free live progress and immediate mid-chunk
  `Stop` (`D-008`), async startup data loading (`D-007`), `AppSettings` and
  non-spinning frame pacing (closing `FW-9` and `FW-10`), native OS file dialogs
  (`D-005`), bundled OFL typography and HiDPI scaling (`D-006`), unified
  `Tracks`/`Heatmap`/`Run` workflows (`D-009`-`D-011`), and opt-in 3D viewport
  guides and camera presets (`D-012`).
