NUCLEAR SHIELDING ENGINE — ROUGH PLAN
=====================================

A Monte Carlo nuclear shielding simulator with an interactive GUI. Goal: as
good physics as reasonably possible, built as a universal multi-particle
transport harness starting with photons.


LOCKED DECISIONS
----------------
- Method:        Monte Carlo particle transport (with an analytic exponential-
                 attenuation baseline kept for validation).
- Particles:     Universal harness. Order: photons -> electrons/positrons ->
                 neutrons. Protons/heavy charged deferred.
- Data:          Use measured/evaluated pre-computed data (NOT computed from
                 first principles - not possible for nuclear, impractical for
                 bound-atomic effects). Single coherent ecosystem:
                   * EPICS2017 (EPDL photons, EEDL electrons, EADL relaxation)
                   * ENDF/B-VIII for neutrons (later)
                 Existing NIST XCOM photon data is KEPT as a validation
                 reference (regression test), not the runtime source.
- No permanent simplifications: full electron transport (condensed history)
  will be implemented properly. It is sequenced as a later phase, not skipped.
- Geometry:      CSG primitives (box, sphere, cylinder + booleans) -> build a
                 "nuclear storage container" in the GUI.
- Output:        Everything eventually - transmission, flux, dose, spectra,
                 spatial dose heatmaps. Exact headline metric decided later.
- Stack:         Cross-platform (Mac/Linux/Windows) via CMake + GLFW +
                 OpenGL3 + Dear ImGui + ImPlot (all MIT/zlib licensed).
                 Use libraries for window/input plumbing + GUI widgets; write
                 our own 3D scene rendering and all physics.
- Codebase:      Full rewrite. Keep the XCOM data files. Existing C++ (Vector3D,
                 DataProcessor, Constants) may be referenced but not required.


WHY NOT COMPUTE CROSS-SECTIONS FROM THE STANDARD MODEL
------------------------------------------------------
- Photons (QED): Compton off a free electron (Klein-Nishina) and scattering
  ANGLES are computable analytically. But photoelectric + Rayleigh totals
  depend on bound-electron wavefunctions (edges, shells) - no closed form,
  computed numerically then tabulated. XCOM is exactly that output.
- Neutrons (nuclear force): NOT computable. QCD is not solvable here.
  Resonances/capture/etc. are measured experimentally and evaluated (ENDF).
- Electrons: mix of QED formulas (Moller, bremsstrahlung) + semi-empirical
  stopping power (Bethe-Bloch) + tabulated data (EEDL/ESTAR).
Conclusion: sample interactions from evaluated data tables; use analytic
formulas only for kinematics/angles where physics gives them cleanly.


DATA PIPELINE (FIRST MILESTONE - PROJECT GATE)
----------------------------------------------
If we cannot turn evaluated libraries into clean tables, the rest of the
project fails - so this is Phase 0, done before any engine code, as a
go/no-go gate.

- Offline Python preprocessor in tools/data_pipeline/. Developer-only
  dependency; the C++ engine and its users never touch Python.
- Use openmc.data (MIT-licensed) as the single reader for all evaluated
  formats. We write NO ENDF-6/ACE/HDF5 parsing ourselves.
- Photons/electrons: read EPICS2017 (EPDL/EEDL/EADL) directly - smooth
  pointwise tables, no resonance processing involved. Coverage is
  1 eV - 100 GeV for all Z = 1-100; our transport window (~1 keV - 20 MeV)
  sits comfortably inside it.
- Neutrons (later phase): consume PRE-PROCESSED libraries (OpenMC's
  official ENDF/B-VIII HDF5 release, or LANL Lib80x ACE). Resonance
  reconstruction / Doppler broadening is NJOY's job and is already done
  in those releases - we never reimplement it.
- Raw evaluated files are NOT committed. A fetch script pins exact URLs +
  SHA-256 hashes so inputs are reproducible forever.
- Output: our own flat, little-endian, memory-mappable binary format:
  header (magic, format version, endianness marker, payload hash) +
  table of contents + 8-byte-aligned float64 arrays. Precompute
  log(E)/log(sigma) alongside linear values for the log-log hot path.
  Each binary ships with a JSON manifest (source library versions, input
  hashes, script version, date) for provenance.
- Tables are clipped to a transport window with margin (~100 eV - 100 MeV);
  the loader hard-errors on out-of-range lookups. Never extrapolate.
- Storage: processed photon/electron tables are a few MB -> plain git.
  The neutron nuclide subset (~20-40 nuclides, tens-hundreds of MB) ->
  git LFS, falling back to release assets if LFS quota becomes a problem.
  Binaries are a regenerable cache; the scripts are the source of truth.
- Acceptance test (the gate): pipeline output compared Python-side against
  the committed XCOM files across elements and energies, agreeing to ~1%.


INTERACTIONS TO MODEL (v1 / later / advanced)
---------------------------------------------
Photons:
  [v1]  Photoelectric absorption   -> photoelectron + fluorescence/Auger
  [v1]  Compton (incoherent)       -> recoil electron
  [v1]  Rayleigh (coherent)        -> none (direction change only)
  [v1]  Pair production            -> e- + e+ (-> annihilation later)
  [adv] Photonuclear (GDR, >~8MeV) -> neutrons, gammas

Electrons / positrons:
  [v1]   Ionization / collision loss     -> delta-ray electrons
  [v1]   Bremsstrahlung                  -> photons (couples back)
  [later]Elastic multiple Coulomb scat.  -> direction change
  [v1]   Positron annihilation           -> two 511 keV photons

Neutrons:
  [v1]   Elastic scattering       -> recoil nucleus
  [v1]   Inelastic scattering     -> de-excitation gammas
  [v1]   Radiative capture (n,g)  -> capture gammas (major for shielding)
  [later](n,p),(n,a),(n,2n)       -> charged particles / extra neutrons + gammas
  [later]Thermal scattering S(a,b)-> critical for moderators (water, poly)
  [adv]  Fission (n,f)            -> neutrons, fragments, gammas

Protons / heavy charged: DEFERRED (ionization Bethe-Bloch, nuclear reactions).

KEY CONSEQUENCE: many interactions spawn a DIFFERENT particle type (n -> capture
gamma -> Compton electron -> bremsstrahlung gamma ...). This coupled cascade is
why a universal harness with a shared particle stack is the right design.


CORE ARCHITECTURE
-----------------
Engine is a pure C++ library with NO GUI dependencies (testable/reusable).
The GUI is a thin app on top.

Foundations
  Units/Constants   - MeV, cm, element data
  Vector3D          - 3D math
  RNG               - per-thread streams (design for parallelism now)

Data layer
  CrossSectionTable - energy-indexed, log-log interpolation + edge handling
  DataLibrary       - memory-maps our preprocessed binary tables (see DATA
                      PIPELINE section). Never parses ENDF/raw formats at
                      runtime; the offline Python preprocessor owns that.
  Material          - compound: elements + fractions + density; builds
                      macroscopic cross sections via mixture rule

Physics
  Process (interface) - crossSection(E); sample(particle) -> {E deposited, secondaries[]}
  Concrete processes  - per the interaction tables above
  ProcessManager      - per particle type; selects which process fires

Transport
  Particle       - type, energy, position, direction, weight
  ParticleStack  - shared bank; KEYSTONE for coupled multi-particle transport
  Navigator      - ray/geometry intersection, distance-to-boundary
  TransportLoop  - sample free path, move, cross boundaries, invoke process,
                   push secondaries, repeat until absorbed/escaped

Geometry
  CSG primitives (box/sphere/cylinder) + booleans -> volume tree, each leaf
  assigned a Material. This is the "nuclear storage container".

Scoring
  Tally - flux, energy deposition, dose (flux-to-dose factors), spectra,
          spatial mesh for heatmaps

Driver + App
  Simulation - sample source, run histories, thread them, reduce tallies
  App        - GLFW/OpenGL window, ImGui/ImPlot panels, own OpenGL 3D scene
               (container + live particle tracks)


MILESTONE LADDER
----------------
Each phase is independently runnable and validatable.

Phase 0 - Data pipeline (GATE - see DATA PIPELINE section)  [DONE 2026-07-06]
  Pure Python, no engine code: fetch EPICS2017 (pinned hashes), convert via
  openmc.data to our binary format + manifests, validate output against the
  committed XCOM files to ~1%. If this phase fails, rethink the project
  before writing any C++. Deliverable: committed photon/electron binaries
  + regeneration scripts.
  GATE PASSED: 19,607 comparisons, Z=1-100, zero failures. Totals without
  coherent agree with XCOM to worst 0.98% / median 0.10% at E >= 10 keV
  (strict 1% criterion); pair production worst 0.07%. Documented,
  physics-explained regional tolerances (encoded in validate_xcom.Config,
  counted in the committed report data/processed/xcom_validation_report.json):
  near-edge points excluded (edge positions differ between libraries),
  few-keV photoelectric widened (unrenormalised vs renormalised Scofield;
  worst 17% off-edge below 5 keV), incoherent 1.5% (XCOM radiative
  corrections), coherent excluded from the 1% gate (EPDL2017 anomalous
  scattering factors; deliberate library choice). Binaries total ~58 MB,
  not "a few MB": EPDL2017 tabulates photoionisation on very dense grids
  (investigated + documented in tools/data_pipeline/README.md); shipped
  verbatim per the no-simplifications rule. Electron (EEDL) + relaxation
  (EADL) extraction landed in the same pass; elastic angular distributions
  and per-subshell recoil spectra deferred to Phase 7 by design.

Phase 1 - Skeleton  [DONE 2026-07-06; Lucas's real-hardware window check pending]
  CMake project, core-lib/app split, deps wired (GLFW/ImGui/ImPlot via CMake
  FetchContent), an ImGui window that opens on all 3 OSes with a spinning
  "hello triangle" 3D scene. Proves the cross-platform build before any physics.
  DONE: nse::engine static lib (pure C++, zero GUI deps — enforced
  structurally by a permanent NSE_BUILD_APP=OFF CI job that never fetches
  GLFW/ImGui/ImPlot) + nse_app (GLFW/OpenGL 3.3 core profile, docked ImGui
  panels, live ImPlot frame-time graph, our own FBO-backed spinning-triangle
  renderer in app/src/render — the seed of the Phase 5/9 container view).
  Pins frozen after verifying the set compiles and the ImGui + ImPlot demo
  windows render together: GLFW 3.4 (7b6aead9), Dear ImGui v1.92.8-docking
  (b61e5634), ImPlot v1.0 (524f9fcd), Catch2 v3.9.1 (644821ce) — commit
  hashes recorded in cmake/*.cmake, one module per dep. Tests: Catch2 +
  CTest, version drift cross-check, offline/headless. CI (3-OS proof):
  build+test matrix ubuntu/macos/windows, engine-headless job, xvfb app
  smoke run (--frames 60, exits non-zero on any KHR_debug GL error), Debug
  build. Verified headless on Linux (llvmpipe): docked layout + spinning
  triangle screenshot-confirmed; the remaining human check is the window
  opening on Lucas's real machines.

Phase 2 - Data loading + materials  [DONE 2026-07-07]
  C++ DataLibrary memory-maps the Phase 0 binaries; CrossSectionTable
  (log-log interpolation + edge handling); Material class (mixture rule);
  XCOM regression test now runs in C++ in CI.
  DONE: the "data layer" SOLID seam + the hottest read path, written against
  docs/data_format.md ONLY (the format doc is the contract; the Python
  pipeline is its other implementation, never consulted at runtime).
  - nse::data::MappedFile (engine/{include,src}/nse/data): cross-platform
    read-only mmap (POSIX mmap / Windows file mapping), RAII move-only, with
    a buffer-backed plain-read fallback so mapping quirks never block
    correctness; IoError on OS failure.
  - nse::data::DataLibrary: validates + memory-maps an NSDB file, addresses
    arrays by (z, table_id, component_id) as typed spans (f64/u64), generic
    over table kinds (knows no physics). Self-contained SHA-256 (FIPS 180-4
    vectors + the three committed payload hashes) for the payload check;
    VerifyHash flag (spec allows skipping for release startup). One
    FormatError-throwing corruption test per validation rule.
  - nse::data::CrossSectionTable: duplicate-edge-aware log-log interpolation
    over one xs table; upper-bound edge convention (EdgeSide::below overload
    for the pre-edge branch) written into data_format.md 2.1 first; hard
    RangeError outside coverage, never extrapolate. Hot-path plain struct:
    spans into the mmap, one binary search, an fma in log space, no virtuals.
  - Atomic weights: new pipeline subcommand `emit-header` writes the
    generated engine/include/nse/data/atomic_weights.hpp from photon.json
    (same A_i the Phase 0 gate used) with the payload hash embedded; the C++
    committed-binary test asserts that hash equals photon.bin's, so
    regenerating a binary without the header fails the C++ suite (CI runs no
    Python). A pipeline pytest checks full header<->manifest agreement.
  - nse::data::Material: (element, fraction) list + density, atom/weight
    fraction constructors (inter-converted via A_i), mixture rule to
    macroscopic Sigma (1/cm) and mass attenuation mu/rho (cm^2/g), five
    named PhotonProcess tables, totals with and without coherent. Owns the
    threshold policy (pair terms are 0 below their first grid point; every
    other out-of-window lookup is a hard error).
  - Acceptance: the Phase 0 XCOM gate ported to a Catch2 test, run through
    the full DataLibrary -> CrossSectionTable -> single-element Material
    stack with the tolerance policy transcribed 1:1 from validate_xcom.Config
    and tied down by reproducing the committed report's counters exactly
    (compared 19607, failed 0, out_of_window 2400, near_edge 1272,
    non_dominant 8941, and the five widened-tolerance counts). Full suite
    (34 tests) green in Debug + Release, app ON + OFF; no new CI jobs — the
    new sources/tests join the existing five.

Phase 3 - Analytic baseline  [DONE 2026-07-07]
  Exponential attenuation through a slab, plotted live with ImPlot. Ground
  truth for validating the MC.
  - Engine: nse::physics::attenuation (new nse/physics/ seam) — pure
    Beer-Lambert math (T=exp(-mu x), MFP/HVL/TVL) with no data dependency,
    plus a thin Material adapter (linear_attenuation, transmission_vs_
    thickness, attenuation_vs_energy) that pulls mu(E) from a bound Material.
    Without-coherent total is the canonical baseline; with-coherent exposed
    for overlay. The engine's first physics consumer of Material.
  - App: startup DataLibrary load (--data-dir / NSE_DATA_DIR / compile-time
    default; non-fatal on missing data) building preset Materials (Water,
    Aluminium, Iron, Lead, Concrete); a dockable Attenuation panel recomputes
    and replots T(x) and mu(E) live from the engine adapter every frame.
  - Acceptance: Beer-Lambert identities exact/tight; data-backed adapter mu
    matches Material's totals bit-for-bit; full suite (47 tests) green in
    Debug + Release, app ON + OFF; headless nse_app --frames smoke run green
    with data present and absent; no new CI jobs.

Phase 4 - Photon MC, 1D slab. [DONE 2026-07-10]
  Free-path sampling, process selection, Klein-Nishina angles, transmission
  tally; implicit capture + Russian roulette (weights from day one).
  Validate vs Phase 3 + XCOM half-value layers + gamma-ray buildup factors
  (G-P coefficients per Shultis & Faw; the ANSI/ANS-6.4.3 standard that first
  published them was administratively withdrawn in 2001) plus a Geant4/MCNP
  code-to-code slab check. First real Monte Carlo.

Phase 5 - CSG geometry + navigator  [DONE 2026-07-10]
  Build the container, ray-trace through multi-material volumes; cell
  importances + splitting. Photon MC in 3D.
  DONE: two-layer geometry per the modified-SOLID split. Cold builder
  (nse::geometry::Shape — Box/Sphere/Cylinder + Union/Intersection/
  Difference, validating factories; CsgGeometryBuilder pairs shapes with
  Materials) compiles to the classic flat surface/cell runtime: a
  deduplicated Surface array (three species only — axis-aligned plane,
  sphere, axis-aligned infinite cylinder; boxes lower to 6 planes, finite
  cylinders to quadric + 2 caps) plus per-cell postfix sense expressions
  and AABBs. Ray kernels are plain functions on a type enum (stable
  quadratic roots; >1e-12 cm crossing tolerance so on-boundary starts
  never take a zero step). v1 restrictions: axis-aligned/translated
  primitives, NON-overlapping cells; no acceleration structures (measured
  unnecessary at cask scale).
  - CsgNavigator implements the same Navigator contract as SlabGeometry —
    TransportLoop needed zero geometry edits. distance_to_boundary
    iterates the current cell's crossings until the expression actually
    flips (pseudo-crossings skipped inside the navigator); on-surface
    senses resolve by direction of motion, position-only find_cell by the
    documented f >= 0 convention. Robustness pinned by the named cases
    (grazing, shared faces, corners, on-boundary starts) and a seeded
    point_in_cell fuzzer (uniqueness, no zero steps, crossing lands in a
    different cell) run as ordinary CI tests.
  - Validation: slab equivalence (Phase 4 stack as CSG boxes reproduces
    Beer-Lambert and the SlabGeometry full-physics run within error
    bars); 3D analytic anchors (point source in homogeneous and two-shell
    spheres hits e^(-mu R) closed forms); per-cell track-length flux (D8:
    TrackLengthTally grew a region axis, Phase 4 whole-geometry semantics
    untouched) matches the analytic uncollided shell integral; V4 audit
    strict in analog, V5 same-seed determinism over CSG.
  - Cell importances + geometry splitting/roulette: per-cell importance
    array on WeightControl (transport concern, navigator stays purely
    geometric); split/roulette applied generically at the loop's existing
    cell-change branch; integer ratios split deterministically (exact
    books), non-integer floor+Bernoulli, downward crossings roulette.
    Post-review hardening 2026-07-11: every stochastic weight game books
    its energy delta into StepAudit::vr_delta, so the driver's strict
    per-history audit stays live under ALL VR modes (no off-switch), and
    unclaimed space is vacuum — transport crosses interior voids/gaps and
    re-enters, escaping only when nothing lies ahead.
    Copies ride the existing ParticleStack and the history's RNG
    substream (thread-count determinism untouched). On a 10-mfp lead
    problem the factor-2-per-cell map is unbiased vs baseline VR and
    lifts the FOM ~27x, largest-score diagnostic clean.
  - Storage-cask preset (app/src/model/storage_cask): nested cylinders —
    air cavity, steel liner, lead gamma shield, borated resin (photon-only
    until Phase 8), steel outer shell, air detector shell — rendered as
    the scene view's wireframe (the Phase 1 triangle retired on schedule)
    with a read-only Geometry panel; compiled to the engine geometry at
    startup when data is present. The cask smoke test (engine-side twin
    with the lead subdivided for VR) transports 1 MeV photons end to end:
    detector-shell flux with R ~ 7% at 40k histories.
  - Acceptance: full suite (130 tests) green in Debug + Release, app ON +
    OFF; xvfb smoke run renders the cask with and without data. New
    Materials: Steel, Air, Borated resin presets.

Phase 6 - Full photon cascade  [DONE 2026-07-12]
  Fluorescence, annihilation photons - complete photon-side secondaries via
  the particle stack. Charged secondaries deposit locally (kerma
  approximation) until Phase 7.
  DONE: photon-side secondaries complete, behind the existing Process seam
  (no per-process loop code; plan.txt has the work-package detail).
  - Relaxation data layer: relaxation_tables/RelaxationData views over the
    committed relaxation.bin (EADL2017); Material additionally binds the
    per-subshell photoelectric tables (photon.bin ids 100+d) and exposes
    the subshell-share queries. No data-pipeline changes were needed.
  - Vacancy cascade sampler (nse::physics): LIFO vacancy stack, production
    cutoff (default = the 1 keV transport cutoff), and the residual-closure
    rule — deposit = binding(d0) - sum(emitted), never trusting EADL
    energies to close; an overdrawing photon deposits locally. Validated:
    exact closure property over the committed data, chi-square of K
    transitions vs EADL probabilities, K fluorescence yields Pb ~0.96 /
    Cu ~0.44 (Krause), mean Pb K-alpha ~74 keV.
  - PhotoelectricProcess (cascade ctor; nullptr = pure kerma A/B switch)
    samples struck element -> ionised subshell (per-subshell macroscopic
    shares; closed channels unpickable by coverage) -> cascade; photons
    ride the stack isotropically, collided=true. PairProductionProcess
    (both channels) deposits E - 2 m_e c^2 and emits the back-to-back
    511 keV pair at the creation point (interim until Phase 7 E5).
  - Implicit capture fixed for secondaries (the one loop change, inside
    the generic WeightControl policy): expected-value absorption via
    ProcessManager::select_absorber + a phantom-copy sample() carrying
    w*Sigma_a/Sigma_t, so absorption-born photons are not deleted. Books
    close exactly per collision; V4 stays strict in every VR mode.
  - Kerma dose reporting (nse::tally::dose): deposition -> Gy per source
    particle (caller-supplied mass), and flux-spectrum folding with a
    committed conversion-coefficient table (ICRU 95 Table A.5.1a
    kerma-approximation ambient dose; tests/references provenance note).
  - Acceptance: V4 per-history audit EXACT (Debug assert) in analog and
    implicit-capture modes with cascades on; ensemble balance under
    roulette + splitting on the cask; V5 same-seed determinism re-proven;
    511 keV line dominates its spectral neighbours behind lead (exactly
    two 0.511 MeV photons per analog pair event); Pb K X-ray cluster
    (72-88 keV) decisively above the cascade-off continuum; cascade-off
    A/B bit-exact for the pure-kerma set and thin-water A/B within
    statistics; G-P buildup re-check with cascades holds the Phase 4
    tolerances; cask smoke (now full cascade) detector-shell flux R < 10%
    plus an absorbed-dose readout. Performance spot check (Release, 40k
    histories, cask): cascade set 2.2x the kerma set's wall clock, with
    the detector flux up ~3% (annihilation + fluorescence are real
    signal) at slightly better R — accepted as measured; the production
    cutoff is the knob if it ever shows up hot, no speculative
    acceleration (Phase 5 policy). Full suite green in Debug + Release,
    app ON + OFF. App startup additionally opens relaxation.bin
    (non-fatal) and exposes it for the cascade-enabled process set;
    richer GUI dose surfacing deliberately waits for Phase 9.

Phase 7 - Full electron/positron transport  [DONE 2026-07-19: E1 2026-07-13, E2 2026-07-13, E3 2026-07-14, E4 2026-07-17, E5 2026-07-19]
  The big one, built as five validated stages (see docs/, section 7.7):
  E1 CSDA slowing-down -> E2 Class II hard events (delta rays, brems,
  couples back to photons) -> E3 multiple scattering -> E4 mixed / class-II
  elastic (low-Z backscatter) -> E5 boundary crossing + straggling. Done
  properly, one stage at a time.
  E1 DONE: EEDL-derived stopping powers + recoil spectra in electron.bin
  with the committed NIST ESTAR acceptance gate (calibrated tolerances in
  validate_estar.py); Material electron binding (stopping power / CSDA
  range / inverse, exact per log-log segment); per-type transport dispatch
  in the driver (photon loop untouched, bit-for-bit); straight-line CSDA
  ElectronLoop; positron end-of-range annihilation with the 2 m_e c^2
  budget convention. plan.txt has the stage detail and measured numbers.
  E2 DONE: Class II split — restricted (soft) continuous loss + hard delta
  rays (with the struck-shell relaxation cascade) and hard bremsstrahlung as
  ElectronProcess objects, derived cold from the E1-committed spectra (no
  regen); photon->electron coupling flipped on via a constructor switch on
  the photon Process set (Compton/photoelectron/pair leptons transported,
  positron annihilates end-of-path), coupling-off reproduces Phase 4-6 kerma
  bit-for-bit. Validated: strict V4 with the full coupled cascade, radiative
  yield vs the stopping tables, delta spectra vs analytic Moller. plan.txt
  has the measured thresholds/tolerances.
  E3 DONE: elastic multiple scattering — Goudsmit-Saunderson by Legendre-
  moment exponentiation (the no-collision delta peeled off for a ring-free
  reconstruction), cold-built into a reusable MultipleScatteringSampler and
  the elastic transport tables in Material; the ElectronLoop grows the
  random-hinge deflection, the s_max step cap, and the MS-off/GS/Highland
  switches; MS changes direction only, so V4 closes exactly. MS-off is the
  E1/E2 straight line bit-for-bit. Data-format contract + pipeline for the
  id 11 elastic angular tables (MF=26 MT=525) are in place; the electron.bin
  regen and the published-data backscatter gate run in the openmc-equipped
  pipeline environment (wired + auto-skipping until then). plan.txt has the
  full stage detail, the resolved open questions, and the regen caveat.
  E4 DONE: mixed / class-II elastic + elastic data fidelity. The E3 low-Z
  backscatter residual was traced to elastic DATA HANDLING (needle-row
  moment cancellation, linear interpolation across EEDL's 0.256->10 MeV
  angular-grid hole, and the id-11-pairs-with-id-2 large-angle pairing),
  all fixed as bind-time consumption policy and pinned against a committed
  analytic screened-Rutherford reference; electron.bin regenerated in-repo
  with the id 11 tables. On top, the mixed scheme mirrors E2's hard/soft
  split for elastic scattering (MsConfig::mu_cut; HardElasticProcess +
  soft-cone GS; default off = pure GS bit-for-bit). The backscatter gate
  graduated to the strict |eta - ref| <= 0.07 form and passes low-Z in both
  the mixed and pure-GS modes. plan.txt has the measured numbers.
  E5 DONE (closes Phase 7): boundary-faithful stepping (the interrupted
  random hinge — no condensed-history step straddles two materials; the E3
  hinge-straddle re-resolution demotes to a Debug assertion), sub-threshold
  soft-loss straggling (moment-matched to the committed recoil spectra via
  Material's Omega2 coefficient; Landau/Vavilov committed as validation
  references), and positron in-flight annihilation (analytic Heitler, a
  positron-only ElectronProcess; the 2 m_e c^2 budget now spendable
  mid-flight). Each leg is a default-off switch drawing no RNG when off —
  every pre-E5 suite bit-for-bit. Kerma mode is KEPT permanently; the U7
  positron-data interim closes as a documented permanent limitation.
  plan.txt has the measured numbers and the Phase 7 close-out.
  RECORD RETIRED (2026-07-19, post-merge): the Phase 7 engineering record —
  plan.txt (staged detailed plans, measured numbers, resolved open
  questions, close-out) and changes_E1..E5.txt (per-stage change summaries
  + review records) — was removed from the tree once the phase merged.
  Every "plan.txt has ..." pointer above and in code/test comments resolves
  in git history (last present at the Phase 7 review merge, PR #37).
  Follow-ups carried forward for a later plan:
    * commit the published calorimetric layered-media benchmarks (Lockwood
      et al. SAND79-0414 / digitised EGS-PENELOPE curves) from a session
      with verifiable access, provenance-noted, and tighten the layered
      interface gate against them (the E5 environment caveat);
    * decide whether the recommended production electron switch set
      (w_cut = k_cut = 0.01 MeV, GS + mixed mu_cut = 0.9, exact
      boundaries, straggling, in-flight annihilation) flips on by default
      — a post-Phase-7 cleanup BY PLAN, not silently (measured A/B costs
      are in the retired plan's E5 RESULTS block);
    * intrinsic secondary emission angles stay a documented permanent
      limitation (docs/edge_cases.txt) until a plan decides otherwise.

Phase 8 - Neutron transport  [N1-N5 landed 2026-07-24; O2 external benchmark
  + converged cask acceptance CLOSED in the 2026-07-25 review follow-up]
  Extend the data pipeline to pre-processed ENDF/B-VIII (nuclide subset,
  git LFS); elastic, inelastic, capture; capture gammas feed back into
  photon transport. S(alpha,beta) thermal scattering for moderators.
  N1 DONE: data pipeline + data layer - the pinned ENDF/B-VIII.0 OpenMC HDF5
  source, extract_neutron.py (39-nuclide preset subset at 293.6 K), the NSDB
  neutron.bin + neutron_thermal.bin (~70 + ~40 MB, plain git), the engine
  data layer (neutron_tables, LinearXsTable, NeutronData, Material::
  bind_neutron). plan.txt has the pipeline gates.
  N2 DONE: fast-region transport - elastic scatter off static nuclei + all
  absorption as local absorption; the generic FlightLoop<Physics> extraction
  (TransportLoop = photon instantiation bit-for-bit, NeutronLoop = neutron),
  the D10 Q ledger. V-N2a..g green.
  N3 DONE: inelastic + capture gammas - neutron-born photons ride the shared
  stack into the Phase 6/7 photon-electron machinery; the sampler-family
  siblings (PairTable, NeutronSpectrumSampler, KalbachSampler,
  TabulatedAESampler, NeutronPhotonProduction), InelasticProcess. V-N3a..g.
  N4 DONE: thermal fidelity - free-gas SVT target motion + bound
  S(alpha,beta) (H in H2O / CH2); ThermalScatterProcess. V-N4a..f.
  N5 LANDED (2026-07-24): integral validation + close-out. The storage cask
  runs end to end - a Cf-252 Watt source (WattSpectrumSource decorator),
  neutrons moderating and capturing in the borated resin, capture gammas into
  the photon-electron cascade, error-barred TOTAL detector-shell dose (neutron
  spectrum folded with a committed ICRP-74 H*(10) table, photons with the
  ICRU-95 table). The one engine seam change: species-resolved flux slots
  (N5-D2). V-N5a/b/c/e/f green as CI regressions; the strict Debug V4 audit
  closes over the full coupled n->gamma->e cascade in the real cask geometry.
    RECORDED - CONVERGED (2026-07-25 follow-up, tests/standalone/
    cask_convergence.cpp, 20000 kerma histories, importance map ON): detector
    neutron flux R = 0.060 (< 10% - the acceptance target MET); capture-gamma
    flux R = 0.008; TOTAL detector dose 2.09e-5 pSv per source neutron (neutron
    2.03e-5 + photon 5.6e-7); resin lumped-residual fraction ~3e-7 (negligible -
    D8 confirmed); neutron FOM with-map 2.76x without-map (R 0.060 vs 0.140 at
    20000 - D12 for neutrons); wall-clock ~31 ms/history (kerma) / ~260 ms
    (coupled). Coupled arm (O4 cross-check) total dose 2.37e-5 pSv/src, within
    the (400-history) noise of the kerma value - electron transport barely moves
    a flux-folded ambient dose, as N5-D8(a) reasoned.
    N5-D8 close-out decisions (by the numbers): (a) O4 - the cask dose headline
    DEFAULTS TO KERMA (coupling ~8x the cost for a flux-folded ambient dose it
    barely moves; coupled = recorded cross-check), resolving the Phase 7 carried
    follow-up; (b) neutron transport DEFAULT OFF in the cask GUI preset (a
    usable run is minutes, not interactive; Phase 9 surfaces the toggle either
    way - the engine default stays full N3+N4 physics).
    O2 RESOLVED (2026-07-25 follow-up, N5-D6 rule 2): the V-N5d integral leg is
    now checked for statistical compatibility against an independent OpenMC
    0.15.3 run of the identical water+iron slab on the SAME ENDF/B-VIII.0 library
    neutron.bin was extracted from (tarball sha256 re-verified in-session). OpenMC
    forward transmission 0.55368 +/- 0.00027; this engine 0.55412 +/- 0.00035 at
    2e6 histories - agreement within ~1 combined sigma. Committed reference +
    provenance + the OpenMC script under tests/references. Both formerly-open
    items are closed; Phase 8 is complete.

Phase 9 - GUI / visualization polish  [G1-G6g landed; the phase CLOSED
  2026-09-21, when the platform acceptance the foot of this entry used to list
  was reported done. Complete.]
  Interactive source & geometry editing, live 3D particle tracks, dose
  heatmaps, spectra, threaded runs with progress.
  G1 DONE (2026-08-05): the scenario seam. sim::Scenario is plain data with no
  member functions; compile() -> RunSetup and validate() are free functions
  over it; the .nse text format round-trips byte-exactly; nse_cli (validate /
  print / run / --csv) drives the same path the GUI does, so any figure the GUI
  reports is reproducible from a shell. examples/cask.nse became THE cask, read
  by the app, the CLI and the unit tests alike - the three-way hand-copy the
  phase opened with is gone. V-P9g, V-P9h green.
  G2 DONE: threaded runs, progress, cancellation. The reduction is a left fold
  in ascending chunk index, so a run is bit-identical at any thread count
  (D4's one deliberate last-ulp shift against pre-Phase-9 results is the only
  number the phase moved, and it is recorded); MomentAccumulator moved to the
  Welford/Chan (count, mean, M2) form with a merge down the whole tally stack;
  AsyncRun, the observer window and prefix-exact cancellation. V-P9a, V-P9d,
  V-P9i green. The sanitiser leg gained its tsan job here.
  G3 DONE: the mesh tally. A 3D-DDA voxel walk behind one null check in the
  hot path, sparse per-history commits, and TWO modes that are the same
  arithmetic rearranged - response-weighted (cheap) and energy-binned
  (spectrum per voxel) - which agree voxel by voxel to round-off. That identity
  is what makes the cheap dose map trustworthy. V-P9b, V-P9c green.
  G4 DONE: track capture. TrackRecorder + Instrumentation record polylines and
  score nothing; the recorded set is invariant under the chunk size as well as
  the thread count, which no tally is; the observer callback is the only
  race-free way to read a running recorder, so it is part of the recorder's
  contract. V-P9e green, as refined at G4-D4/G4-D6.
  G5 DONE (2026-09-11): the app's run control, results and editing, over a
  GUI-free core (nse_app_core) that a headless suite tests and a configure-time
  scan keeps GUI-free. Run/Results/Geometry/Source/Physics & VR/Tallies/Files
  panels, live validation every frame, the memory ceiling a run is refused
  above, and the app's CSV export byte-identical to the CLI's but for the one
  wall-clock row. The headless scripted pass (--frames / --autorun) and its
  panel-coverage assertion land here. V-P9f's G5 half, V-P9j.
  G6 DONE: 3D visualisation and close-out, in seven parts - scene identity,
  camera, interactive snapshots, tracks, heatmap values, heatmap rendering, and
  the phase gate (G6g). Orbit/pan/zoom/reset over a camera the core owns;
  species-coloured, energy-shaded track polylines with a fade; a dose slice
  drawn from the mesh with one colour table shared by the picture and its
  legend, a click that selects a voxel and is answered against the picture it
  was aimed at, and a display cap that keeps a 1 x 65,536 plane from becoming a
  texture nothing can hold. G6g added the one thing no check had ever done -
  driving a REAL run's tracks and dose slice all the way to the renderer - and
  wrote the close-out record. V-P9f whole, V-P9j with four smoke arms.
  WHAT CLOSED IT, and it was the same set for every part since G6b: the Mac
  runner, the Windows runner, the Linux Docker runner, both sanitiser jobs on
  any machine but a Linux one, every hosted leg, and native hands-on acceptance
  on a real desktop - including the interactive half of the close-out
  demonstration (the camera by hand, the mesh-mode edit a voxel spectrum needs,
  Save/reopen, and the app-side CSV comparison). Those needed machines and a
  display the sessions that built the phase did not have, so they were Lucas's
  throughout; he reports them done, and that acceptance is what closes the
  phase. It is recorded as his acceptance rather than as a run, because no
  session recorded their numbers. The whole Phase 9 record, gate by gate and
  part by part - what WAS run in each session and what was not - retired into
  plan_finished.txt with the close-out, and plan.txt is empty until the next
  phase opens it.

Validation threads throughout: XCOM for photon totals, half-value-layer checks,
spot-checks against published benchmarks or Geant4.

PORTABILITY GOAL (backlog): the whole stack should build and run on EVERY
platform natively - Linux, macOS (incl. arm64), and Windows incl. ARM Windows.
The C++ engine + GUI + tests already build cross-platform (CI covers Linux /
macOS / Windows). The gap is the offline data pipeline (tools/data_pipeline):
it installs on Linux/macOS but NOT on Windows, worst on ARM Windows, because the
pinned numpy/h5py/scipy/pandas/openmc stack lacks win-arm64 wheels (see
tools/data_pipeline/README.md "Platform support"). This blocks nothing today -
the committed data/processed/*.bin are a regenerable cache the runtime reads
directly, so no Python is needed to build/test/run - but "works anywhere" wants
the pipeline portable too. Likely fixes: relax the version pins to wheel-shipping
releases, drop the h5py/HDF5 dependency, or ship the pipeline as a container/CLI
needing no host Python.
STATUS (2026-09-24): MET FOR THE PIPELINE by Phase 10 P4 - P4a (Linux, macOS,
Windows x86-64) and P4b (ARM Windows); the real-hardware runs are recorded in
plan.txt V-P10d (future_work.txt FW-1).


DATA SOURCES (reference)
------------------------
- NIST XCOM (existing photon data, validation) - photon mass attenuation coefs
- EPICS2017 / EPDL / EEDL / EADL - photons + electrons + atomic relaxation
  (same library family Geant4 "Livermore" models use)
- ENDF/B-VIII (IAEA / NNDC) - neutrons
- JANIS - convenient tabular exports for prototyping neutron data
