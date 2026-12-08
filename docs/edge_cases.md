EDGE CASES — RUNNING LIST
=========================

Known edge cases and deliberate edge-case *behaviours* of the engine, kept
as raw material for the final write-up. Each entry says what happens, why
it is acceptable (or what guards it), and where it is pinned (code /
test). Add entries as they are discovered; date the section if it lands
with a phase. Nothing here is a known bug — bugs get fixed, not listed.

Seeded 2026-07-11 from the Phase 5 implementation + post-review fixes.


SURFACE KERNELS (engine/src/geometry/surface.cpp)
-------------------------------------------------

* Exact tangent = miss. A ray exactly tangent to a sphere/cylinder
  (discriminant <= 0) reports no crossing: grazing rays pass through
  rather than producing a length-zero chord. Pinned by the "grazing ray
  tangent to the cavity" navigator test.

* Sub-tolerance crossings are excluded. Candidate distances at or below
  kSurfaceTolerance (1e-12 cm) are treated as "on the surface, moving off
  it", so an on-boundary particle never takes a zero step. CAVEAT: the
  tolerance family is ABSOLUTE (cm) and sized for cm-scale geometries;
  coordinates in the 1e4 cm range would approach double rounding
  (eps * 1e4 cm ~ 2e-12 cm) and the family would need retuning. All four
  constants and their required ordering live in surface.hpp; the
  TransportLoop constructor static_asserts the bump clears the tolerance.

* Rays parallel to a plane (or along a cylinder axis) never cross it
  (+inf), even when arbitrarily close to the surface.

* The quadratic solver uses the stable q-form, so from-on-the-surface and
  near-grazing starts do not lose the small root to cancellation. Pinned
  by the near-tangent robustness cases in test_surface.cpp.


CSG MEMBERSHIP AND COMPILATION (engine/src/geometry/csg.cpp)
------------------------------------------------------------

* On-surface membership is half-open and deterministic. Position-only
  find_cell resolves exactly-on-surface points by the f >= 0 convention:
  a shared box face belongs to the cell above it; a sphere/cylinder
  surface belongs to the side where f >= 0 (the outside/shell side).
  During crossings the direction-resolved cell_contains_along is used
  instead, so the entered side wins. Pinned by the shared-face tests and
  the point_in_cell fuzzer (exactly one cell claims every point).

* The on-surface band scales with quadric radius (2 * r *
  kOnSurfaceDistance). For radii >= 5 cm the band exceeds the 1e-9 cm
  transport bump, i.e. a just-bumped point can still sit "on" a large
  cylinder/sphere for membership-along purposes. Harmless by design:
  direction resolution picks the side the ray is heading toward, which is
  the side the bump moved it to.

* Exactly tangential graze within the band (directional derivative == 0)
  falls back to the position-only sign of f, so rounding noise picks the
  side. Measure-zero configuration; fuzzer-pinned.

* Surface deduplication is EXACT-VALUE only. Two planes at analytically
  equal but floating-point-different coordinates (0.1 + 0.2 vs 0.3) get
  distinct records, so cells meant to share a face can be separated by a
  sub-rounding sliver of unclaimed space. Build adjacent cells from
  identical literals/expressions (the presets do). Note that since the
  post-review fixes such a sliver is traversed as vacuum rather than
  killing the particle, so the failure mode is a ~1e-17 cm untracked gap,
  not a lost history.

* An empty intersection produces an inverted AABB (min > max). Deliberate:
  the AABB early-out then rejects every point, exactly as the expression
  itself would.

* Cell expressions deeper than 64 evaluation-stack slots are rejected at
  compile() time (per cell), so the hot-path evaluator never range-checks.

* D4 (non-overlapping cells) is NOT validated at build time — only by the
  Debug assert in find_cell and the fuzzer. Overlapping cells in a
  Release build silently resolve to the lowest cell index. The builder
  cannot check overlap cheaply and does not try (documented in csg.hpp).


NAVIGATION AND TRANSPORT (engine/src/geometry/csg_navigator.cpp,
engine/src/transport/transport_loop.cpp)
----------------------------------------------------------------

* Unclaimed space is VACUUM (post-review decision, 2026-07-11). A
  particle crossing into space no cell claims — interior void, gap
  between cells, concave outer boundary — flies straight across and
  re-enters; it escapes only when no geometry lies ahead. A particle BORN
  in unclaimed space likewise flies in (or escapes, counted, keeping the
  energy books whole). Consequence to remember: an ACCIDENTAL hole in a
  geometry silently streams particles — there is no lost-particle
  diagnostic (MCNP-style "lost particle = error" was considered and
  rejected). Model voids where you want scoring as explicit air/vacuum
  cells, as the cask preset does. Pinned by the "unclaimed space is
  vacuum" Beer-Lambert anchors (gap, cavity, born-in-vacuum).

* Corner-graze sliver skip during a void hop. When a ray re-enters the
  geometry exactly at a cell corner (within the on-surface band,
  ~1e-10 cm), the position-only probe and the direction-resolved entry
  scan can disagree and the traversal may skip the corner cell entirely.
  The skipped path length is bounded by the band (~sub-nanometre), so no
  measurable score or collision probability is lost. Same rounding class
  the fuzzer pins.

* Void hops are bounded (kMaxVoidHops = 64 consecutive unclaimed
  stretches per flight leg). Exhaustion degrades to escape rather than
  hanging. No physical geometry approaches the bound; it guards
  pathological/degenerate inputs only.

* The boundary-crossing iteration is bounded at 4 * (cell's surfaces) + 8.
  Each surface contributes at most two real crossings, so the bound is
  unreachable for well-formed cells; Debug asserts on exhaustion, Release
  returns the last candidate distance.

* The distance_to_boundary current-cell HINT is pure performance. A
  verified hint must equal what the scan would find (D4 uniqueness); any
  unverified/invalid hint falls back to the scan. Same-trajectory
  behaviour is pinned by the CSG-vs-SlabGeometry same-seed equivalence
  test.

* Transmission tally convention in 3D: any FINAL escape with
  direction.x > 0 scores as "transmission" — a slab-era convention that,
  for closed 3D geometries, means "forward-hemisphere escapes". The 3D
  analytic tests therefore use escaped ENERGY, not the transmission
  tally, for spherical anchors.

* Split copies start one boundary bump (1e-9 cm) inside the new cell;
  the continuing original starts exactly on the boundary. Copies
  therefore fly 1e-9 cm less than the original — immeasurable, but it is
  an asymmetry to remember if bit-exact copy/original comparisons are
  ever wanted.

* Integer-ratio split exactness is exact only to an ulp for odd ratios
  (3 * (w/3) rounds back to w only by round-to-even ties). The audit
  tolerance (1e-9 relative) absorbs it; the unit test asserts at 1e-12.

* Ratios within 1e-9 (relative) of an integer split deterministically and
  consume NO random number; anything else uses floor + Bernoulli and
  consumes exactly one uniform. Relevant when reasoning about RNG-stream
  alignment between runs whose importance maps differ slightly.

* The per-history energy audit holds in EVERY mode: each stochastic
  weight game (roulette kill/boost of both kinds, non-integer split
  residual) books its energy delta into StepAudit::vr_delta and the
  driver asserts source + vr_delta = deposited + escaped within 1e-9
  (relative) in Debug. The tolerance absorbs accumulated FP rounding over
  thousands of events per history; it is not a physics allowance.
  CORRECTED IN PLACE (the G1 review, P12): the identity GREW a term at
  Phase 8 N2 and this entry did not. Every neutron reaction books its Q
  into StepAudit::q_released, so what the driver asserts today is
  source + vr_delta + q_released = deposited + escaped (simulation.cpp;
  the N2 section below records the ledger). Both extra terms are 0 for
  photon and electron analog transport, which is why the sentence above
  stayed true of everything it was written about - but this file is the
  current-state register, and the audit is one identity, not two.

* The deterministic weight floor (weight_cutoff) fires before the
  roulette check and deposits the remainder locally — energy-conserving,
  unlike roulette; it never fires in analog mode (weight stays 1).


TALLIES (engine/include/nse/tally/)
-----------------------------------

* TrackLengthTally has two region semantics fixed at construction:
  whole-geometry mode IGNORES the region argument (everything scores in
  the single row); per-cell mode DROPS segments in regions beyond the
  volume list. They are deliberately different — do not merge the modes
  without preserving both meanings.

* Energy-binned tallies silently drop segments outside the bin edges
  (out of the tallied spectrum). A segment exactly ON the bottom edge
  scores in the first bin; exactly on the top edge scores in the last
  bin.

* EnergyDepositionTally ignores out-of-range regions by design (energy
  escaping to vacuum is not deposited anywhere).

* EVERY ERROR BAR IN THE PROJECT MOVED IN ITS LAST ULPS at Phase 9 G2a
  (2026-08-11), once, everywhere at once. MomentAccumulator stopped storing
  (sum x, sum x^2) and started storing (count, mean, M2) — Welford, merged by
  Chan (plan O9 / G2-D2). The physics is untouched: identical per-history
  scores drawn from identical substreams, added up by a different route. What
  moved is the last few digits of any variance, standard error, R or FOM;
  fluxes and doses are means and move only at the 1e-16 level, if at all.
  MEASURED BEFORE COMMITTING: the CI-sized cask smoke
  (`nse_cask_convergence 400 20 0x4E35CA5B`) is digit-for-digit unchanged at
  the six significant figures it prints, including the peak-bin R and the FOM
  A/B, and every N5 bound stayed green without being re-derived.
  ACCEPTABLE, and it is why the change was affordable at all: no committed
  test pins an error bar to a frozen constant at bit precision. Every
  bit-exact assertion in the suite compares two runs made INSIDE one test
  through the SAME call, so a uniform change to the accumulator moves both
  arms identically (the O1 sweep, re-run on this source at G2a-C2).
  THE PROPERTY BOUGHT, which is what the change was for: accuracy no longer
  depends on the SHAPE of the tally. The old route obtained an answer of size
  N*sigma^2 by subtracting two quantities of size N*mean^2, a conditioning
  penalty of (mean/sigma)^2. On a sample with spread/mean ~ 1e-7 that leaves
  no correct digits — measured here at 70% relative error against an exactly
  known variance, where the new form is exact to the last bit. Deep-penetration
  tallies have sigma > mean and were never in trouble, which is the point: the
  old form's accuracy was a property of the tally you happened to write.
  Pinned by "the accumulator's precision does not depend on the data's shape"
  in test_tallies.cpp, over a sample whose variance is exact in binary.

* THERE IS NO sum(). A total is spelled mean() * count() at the call site,
  deliberately: a derived sum() looks exactly like stored state where it is
  read, so a test comparing two runs' sum() would pass while the spread it was
  meant to pin had gone. The comparison helper the suite uses compares what is
  STORED — (count, mean, M2, max).

* "A HISTORY IS OPEN" IS A FLAG, NOT AN INSPECTION (Phase 9 G2-D5). A history
  that scored nothing is legal and leaves the buffer all zeros, which is
  indistinguishable from a committed one - so the buffered tallies carry a
  `dirty` bool, set in score() and cleared in commit(), and merging or
  clearing a dirty tally throws. It is maintained in RELEASE as well as Debug,
  deliberately: a flag that existed only in Debug would make the two builds
  different shapes, and this one is the difference between "a chunk silently
  lost one history's scores" and an exception naming the tally. Cost is one
  predictable store on a line the score just wrote.
  CONSEQUENCE WORTH KNOWING: score() marks the history open even when the
  score lands out of range and nothing is buffered. That is intentional - the
  flag means "a score arrived during this history", and out-of-range scoring
  is a normal event (energy leaving the tallied regions), not an error.
  THE FLUX TALLY DID NOT DO THIS WHEN THE FLAG LANDED, and the two binned
  tallies disagreed about the very case this paragraph uses as its example.
  EnergyDepositionTally passes an out-of-range region straight to the buffer,
  which flags it; TrackLengthTally returned early on both an untallied region
  and an energy outside the edges, so a history whose every segment missed the
  tallied range left the tally looking clean and a merge or a clear would have
  dropped it from N without a word. Fixed at G2a review by routing both cases
  to an out-of-range BIN instead of returning: "out of range is ignored" now
  has one home, the buffer, and both tallies reach it the same way. Pinned by
  "an ignored score still opens the history, in both binned tallies" in
  test_tallies.cpp.

* TWO TALLY SLOTS POINTING AT ONE OBJECT WERE ALWAYS WRONG, and are now
  refused (Phase 9 G2-D4). commit_tallies() commits each non-null slot once
  per history, so an object wired into two slots is committed TWICE per
  history and its history count is inflated - its mean is halved and its
  error bar is meaningless. Nothing in the tree does this, and nothing ever
  detected it either. ChunkPartial's constructor throws std::invalid_argument
  on aliased slots, because a partial cannot clone one object into two without
  double-merging it.
  AND SO DOES A RUN, from the second G2a review on: the rule is one function
  beside the wiring struct it constrains (transport::require_distinct_tally_
  slots) and Simulation's CONSTRUCTOR calls it, so a run wired that way cannot
  be built - in Release as well as Debug, and for hand-wired callers as much as
  compiled ones, since it is the hand-wired ones that can make the mistake. It
  was labelled as a landmine for one stage before it was closed, which is
  recorded here because the labelling is what made the closing obvious.
  THE SAME RULE POINTING THE OTHER WAY, added at G2a review: a master wiring
  that points at the PARTIAL's own tallies is refused too. It passes every
  other check by construction - the slots line up and the shapes match,
  because they are the same objects - and then merges each accumulator with
  itself, which under Chan's formula is not an error but an answer: the
  history count doubles and the second moment with it. Checked across all
  slot pairs, not index by index, because folding the partial's flux into its
  own flux_photon is the same fault. The rule also sits on the OBJECTS, not
  only at the reduction's door: every merge() in the chain refuses `this ==
  &other` and names itself, and refuses it whatever the tally's shape or
  emptiness - a guard that fires only when there is something to corrupt is
  one nobody can rely on.
  AND THE AUDIT IS CHECKED SEPARATELY, because the slot checks cannot see it:
  the four per-history energy books are not part of the wiring struct, and
  they fold LAST. A partial handed its own audit therefore passed every check
  there was, merged all seven tallies correctly, and doubled the four books on
  the way out - the version of the fault that leaves the tallies looking
  right. Refused at the same door, at the second G2a review pass.

* THE THREAD-SAFETY SCAN REFUSED A CONST POINTER TO A FUNCTION (Phase 9 G2a
  review R8) - RETIRED at G2b, along with the scan itself. It was a false
  positive on `void (*const kHandler)(int) = nullptr;`, whose `const` sits
  inside the declarator where a text scan reading leading specifiers could not
  see it. The replacement asks clang for the object's TYPE, which is
  const-qualified, so the shape is simply accepted; it is in the checker's
  self-test as an accepted construct, which is where a retired edge case
  belongs.

* THE THREAD-SAFETY CHECK SEES ONE PLATFORM'S CODE, AND SAYS WHICH LINES IT DID
  NOT SEE (Phase 9 G2b). It reads clang's AST rather than the source text, so a
  declaration inside an inactive `#if` branch is not merely unparsed - it is not
  in the AST at all. Three regions of engine/src/data/mapped_file.cpp are the
  whole of that today (the Windows halves of its include block, `release()` and
  `map()`), and they are DECLARED, line range and reason, under [unscanned] in
  scripts/lint/thread_safety_rules.txt. Acceptable because the gap cannot grow
  quietly: the checker reports every preprocessor-skipped region it meets, an
  undeclared one is an error, and a declaration that no longer matches a real
  skipped region is an error too - so a new `#if` fails the check until somebody
  writes down what they put behind it. The Windows branch was read by hand at
  the D16 audit and declares only function locals; its POSIX twin, which IS
  scanned, is the same shape.

* AND IT RUNS ON LINUX ONLY, which is a REDUCTION in reach and is recorded as
  one (Phase 9 G2b). The text scan it replaced was a ctest case and ran wherever
  ctest ran - three OSes, no dependencies. The AST checker needs libclang and a
  clang installation, which have no business in the engine's build, so it lives
  in the lint job beside the formatters. What is lost is not coverage of code
  but coverage of HOSTS: the engine's sources are the same bytes everywhere, and
  the one construct whose visibility genuinely differs by platform is the
  `#if defined(_WIN32)` branch above - which the text scan could read and this
  one cannot, and which is why that entry exists rather than being folded into
  this one.

* MERGING IS NOT ASSOCIATIVE, and nothing claims it is. Chan's combination in
  floating point is order-dependent in its last ulps, like every other
  floating-point sum. What the reduction promises instead is that the master
  is the LEFT FOLD of the partials in ascending chunk index, and that the
  partial sequence is a pure function of (histories, chunk size) — so results
  are identical at any thread count because the ORDER is fixed. A test named
  "merge is associative" would be asserting something false about doubles.


PHOTON CASCADE (Phase 6, 2026-07-12; engine/src/physics/relaxation.cpp,
engine/src/physics/process.cpp, engine/src/transport/transport_loop.cpp)
------------------------------------------------------------------------

* EADL transition energies do NOT close exactly against the binding
  energies (they are independently evaluated). The cascade sampler never
  trusts them to add up: the local deposit is the CLOSING RESIDUAL
  binding(d0) - sum(emitted photons), and a sampled radiative photon that
  would overdraw the remaining budget is deposited locally instead of
  emitted. The residual is provably >= 0 and the V4 audit stays exact.
  Pinned by the closure property test and the overdraw toy in
  test_relaxation_cascade.cpp.

* EADL carries ~117 transitions with tabulated energy exactly 0 (mostly
  Coster-Kronig between near-degenerate subshells, e.g. Mg-Si L2<-L3;
  3 radiative). Harmless: a 0-energy photon is always below the
  production cutoff and joins the local deposit; a 0-energy Auger row
  still propagates both vacancies. The committed-data spot check asserts
  energy >= 0 (not > 0) for exactly this reason.

* Subshell selection normalises over the per-subshell photoelectric
  tables, NOT against the total photoelectric table: the subshell sum
  tracks the total only to interpolation noise (~0.1% for Pb at 200 keV),
  but only RELATIVE shares matter for picking the ionised subshell. A
  closed channel has no coverage below its edge, so it can never be
  picked (the same absence-is-zero convention as pair thresholds).

* Elements whose relaxation data has no evaluated transitions (H, He, ...)
  or whose photon library carries no subshell tables deposit the whole
  photon energy locally — exactly the pre-Phase-6 behaviour. Likewise any
  subshell the two libraries disagree on (unknown designator, binding
  above the incident energy) falls back to a local deposit rather than a
  hard error: transport must not die on a data mismatch.

* The cascade's vacancy stack is a fixed array of 128 (LIFO). Overflow —
  unreachable for physical EADL data, where every transition moves
  vacancies strictly outward — silently drops the pushed vacancy; its
  energy joins the local deposit via the closure rule, so even a
  malformed library cannot break the energy books.

* The sampler's TERMINATION also rests on the strictly-outward invariant
  (a cyclic transition graph, e.g. K filled from K, would loop forever
  emitting nothing once the budget is spent). RelaxationData therefore
  validates filling > d and (ejected == 0 or ejected > d) for every
  transition row at load -> FormatError, turning a would-be hang on
  malformed data into a loud failure. Verified to hold for every row of
  the committed EADL2017 binary. Pinned by the "inward or
  self-referential transitions are rejected" tests.

* Compton (incoherent) shell vacancies are deliberately NOT relaxed in
  v1: EPDL carries no per-shell incoherent split, and for shielding
  totals the recoil-atom fluorescence is small against the
  photoelectric-driven fluorescence. Known approximation, documented in
  the physics write-up; revisit if a validation anchor demands it.

* Pair production below 2 m_e c^2 is physically impossible and the data
  grids start at threshold, but the interpolation-shielded corner (an
  energy exactly at a grid edge) deposits everything locally instead of
  emitting unphysical photons. The annihilation pair is emitted from the
  CREATION point, back-to-back with isotropic first direction — the
  documented interim until Phase 7 E5 (end-of-path + in-flight
  annihilation).

* Implicit capture uses expected-value secondary generation (D5): the
  absorbed weight fraction runs a real absorber sample() on a phantom
  copy, so fluorescence/annihilation photons ride the stack with weight
  w * Sigma_a/Sigma_t instead of being deleted. Consequence for RNG
  alignment: implicit-capture mode consumes MORE draws per collision than
  Phase 4/5 did (select_absorber + the absorber's own draws), so same-seed
  bitwise comparisons across engine versions are meaningless in VR mode
  (within one build, V5 determinism is untouched). Analog mode draws are
  unchanged when the cascade is off.

* Fluorescence photons are emitted isotropically and carry
  collided = true, so they can never inflate the uncollided
  (never-scattered) transmission tally; same for annihilation photons.


ELECTRON/POSITRON CSDA TRANSPORT (Phase 7 E1, 2026-07-13;
engine/src/transport/electron_loop.cpp, engine/src/data/material.cpp)
---------------------------------------------------------------------

* Straight lines, no straggling, smeared radiative loss — the E1 staging
  errors, deliberate and docs-sanctioned (docs section 7.7).
  Electron/positron primaries follow straight lines while losing energy
  continuously via the TOTAL (collision + radiative) stopping power, so:
  penetration depth overshoots truth (no detours until E3's multiple
  scattering), every same-energy history has the same path length (no
  straggling until E5), and bremsstrahlung energy deposits along the
  track instead of leaving as photons (until E2). Depth-dose SHAPE is
  therefore only qualitatively right; energy TOTALS are exact (V4).
  The E1 water depth-dose curve is recorded as
  tests/references/e1_depth_dose_water.txt for the E3-E5 A/B comparisons.
  RESOLVED at E3 for the DIRECTION half: multiple scattering (below) gives
  the tracks angle, so penetration depth and lateral spread are now
  physical and backscatter emerges; the no-straggling / same-path-length
  half remains E5's.
  RESOLVED at E5 (2026-07-19) for the STRAGGLING half:
  LoopConfig::electron_straggling samples the per-step soft loss from a
  moment-matched distribution (mean unchanged, variance Omega2 * ds from
  the committed recoil spectra) — the deposited-energy distribution now
  fluctuates history-to-history; see the E5 section below for what the
  fluctuation model deliberately still neglects.

* Positrons transport on ELECTRON stopping-power tables (U7 interim).
  EEDL2017 is an electron library; evaluated positron stopping powers are
  not in our ecosystem. The difference is a few per cent (positron
  collision stopping differs via the Bhabha-vs-Moller exchange term and
  the radiative term differs near the nucleus) — the standard first
  approximation. Revisit at E2 when Bhabha-vs-Moller sampling makes the
  distinction physical.

* Positron audit convention (U3): a positron primary books source energy
  E_kinetic + 2 m_e c^2 (the annihilation budget) at emission. A STOPPED
  positron spends the budget as two back-to-back 511 keV photons from the
  stopping point (isotropic axis, collided = true, end-of-transported-path
  — the first half of the docs' finishing-stage promise; in-flight
  annihilation is E5's). An ESCAPING positron carries the unspent budget out with it,
  booked as escaped energy — physically the annihilation happens outside
  the geometry. Pinned by the W4 positron accounting tests.
  SHARPENED at E5 (2026-07-19): with the AnnihilationProcess registered
  (make_electron_processes(..., in_flight_annihilation = true)) the budget
  is also spendable MID-flight — the event pushes two photons whose lab
  energies sum to E_kin + 2 m_e c^2 and kills the primary, so the at-rest
  terminate() pair cannot double-fire. The escaping-positron rule is
  unchanged.

* Sub-cutoff / range-exhausted residual deposits locally: the terminal
  E <= energy_cutoff remainder (and, at the range-table floor, the ~100 eV
  residual the tables cannot resolve) joins the local deposit, keeping V4
  exact by construction. The residual-range step is terminal by
  construction in the stepper — termination is decided from the STEP
  (ds == residual range), not from the post-step energy, where a rounding
  ulp above the cutoff would produce a zero-length next step.

* Track-length flux scores at the PRE-step energy for the whole step,
  like the photon loop's per-flight convention; with continuous loss this
  systematically attributes the segment to its highest energy. Correct in
  the fine-step limit (f_max controls it); an energy-binned electron
  spectrum sees bin edges shifted by at most one f_max fraction.

* Electron transport does NOT consult WeightControl (analog always in E1):
  importance splitting/roulette/implicit capture are collision-physics
  policies; electron ranges are millimetres, so deep-penetration VR has
  nothing to buy. An importance map on the geometry affects photons only
  (including annihilation photons pushed by stopped positrons). Revisit
  when a stage has a physical need. Surface (transmission/uncollided)
  tallies are likewise photon-beam diagnostics and are not scored by the
  electron loop.
  CORRECTED IN PLACE (the G1 review, P5): "affects photons only" was true
  when written and stopped being true at Phase 8 N2, which made NeutronLoop
  a second detail::FlightLoop instantiation - so the crossing block, and
  with it the whole WeightControl policy, carries to neutrons unchanged
  (D12). An importance map affects PHOTONS AND NEUTRONS; the cask leans on
  the neutron half, and "V-N5c FOM: the importance map improves the neutron
  FOM" measures it. What is still true, and is the point of the entry, is
  the ELECTRON exemption. Corrected rather than superseded: this file is the
  current-state register.

* Materials must be bind_electron()-ed before an electron/positron enters
  them — a hard std::logic_error, not a silent kerma fallback (unlike the
  photon cascade's data-mismatch fallbacks: a missing stopping table
  cannot be approximated). Photon-only setups never call bind_electron
  and are untouched.

* The E1 stopping tables are the TOTAL stopping power (ids 9/10 summed):
  restricted stopping powers arrive with E2's Class II split, which will
  keep total-S mode reachable behind a config switch for its A/B
  validation (U6).


ELECTRON/POSITRON CLASS II HARD EVENTS + PHOTON COUPLING (E2, 2026-07-13)
-------------------------------------------------------------------------

* Restricted stopping is the TOTAL minus the spectrum-integrated hard mean
  (D-E2-1), computed cold at bind time from the SAME committed spectra the
  hard events sample (id 8, 200+d) and the total tables (id 9/10). Because
  id 9/10 were built from the LAW=8 mean transfers (id 6/7) while the hard
  subtraction integrates the differential spectra (id 8, 200+d), the two
  estimates of the mean can disagree by a few per cent (<=7% for radiative
  across 10 keV-20 MeV; pinned by the pipeline consistency gate
  test_e2_consistency.py). The restricted stopping is therefore floored at
  1e-4 of the total so the range table stays monotone and finite even where
  the subtraction would (from that inconsistency) overshoot; the floor never
  binds in the transport window with sane thresholds. V4 stays EXACT
  regardless — it is bookkeeping, not mean-matching: every hard event books
  primary loss == local deposit + pushed secondary energies exactly.

* Hard-ionisation binding is removed from the primary and fed to the Phase 6
  relaxation cascade (the plan's D-E2-1 shorthand subtracts only the delta
  kinetic W; the implemented and physically-correct split subtracts B + W
  for hard events, since ejecting a bound electron costs B, and B must be
  removed from the continuous channel to feed the cascade without creating
  energy). The subshell binding is read from relaxation.bin at bind time
  (a cold read; the hot path stays flat) — Material::bind_electron requires
  a RelaxationData when the thresholds are finite.

* Class II thresholds are +inf by default: the restricted range table equals
  the total (E1) range table, no hard channel opens, no hard-event RNG is
  drawn, and electron transport is bit-for-bit E1. This is the permanent
  kerma-grade A/B mode (U6). The photon coupling flip is likewise off by
  default: Compton/photoelectric/pair reproduce the Phase 4-6 kerma /
  cascade behaviour bit-for-bit (the entire pre-E2 suite passes unchanged).

* Hard-event free path is sampled at the STEP-START energy but the event
  fires at the STEP-END energy (after the restricted continuous loss). Over
  a step the cross section can drift (bounded by f_max); if the hard xs has
  fallen to zero by the step end the event FIZZLES (the process selection
  returns null) and the electron simply continues — a delta-tracking-style
  null collision, unbiased and rare at f_max = 5%. The optical-depth
  accumulation refinement is noted for E3 if a step-size bias appears.

* Secondary-positron annihilation books with vr_delta = 0. A positron made
  by coupled pair production carries kinetic energy only; its 2 m_e c^2 rest
  mass came from the parent photon's energy (already the source term), and
  reappears as the two 511 keV photons at its end-of-path — so the whole
  history closes WITHOUT booking an annihilation budget (unlike a SOURCE
  positron, whose rest mass the driver books as +2 m_e c^2). The coupled
  pair event deposits nothing and pushes e-/e+ sharing E - 2 m_e c^2; the
  "missing" 2 m_e c^2 is stored as rest mass and released at annihilation.
  Pinned by the V4-with-full-coupling audit.

* Secondary angles are kerma-grade at E2 (D-E2-5): photoelectrons and pair
  leptons isotropic, Compton recoils along the exact recoil direction from
  momentum conservation, delta rays along the Moller two-body recoil angle,
  brems photons along the UNDEFLECTED electron direction. The primary
  electron is not deflected by a hard event (multiple scattering is E3).
  Fine emission angles wash out of every dose distribution until E3 gives
  the tracks angle, so energy totals — what E2 validates — are unaffected.
  RESOLVED at E3 for the dominant part: the electron direction now evolves
  via multiple scattering (below), so brems photons and delta rays are born
  along a physically-meaningful MS-evolved direction with no new code — only
  the frame the SAME emission models fire into is now correct (D-E3-5). The
  INTRINSIC emission-angle distributions (Sauter-Gavrila photoelectron
  angles, brems tip-angle, sampled pair opening angle) stay kerma-grade —
  not required by the E3 gate, deferred.

* Positron hard deltas keep the U7 electron-tables interim (D-E2-4): EEDL
  has no evaluated positron recoil spectra, so positrons sample hard deltas
  from the electron recoil spectra (a few-per-cent shape error on the hard
  tail, now physical rather than hidden). Analytic Bhabha sampling is the
  eventual fix, deferred. Pair energy sharing is an equal split at E2; a
  sampled split is an E3+ refinement.


ELECTRON/POSITRON MULTIPLE SCATTERING (Phase 7 E3, 2026-07-14;
engine/src/data/multiple_scattering_sampler.cpp, material.cpp,
engine/src/transport/electron_loop.cpp)
---------------------------------------------------------------------

* MS changes DIRECTION only, never energy — so the strict V4 audit closes
  EXACTLY with multiple scattering live, with NO new bookkeeping (U3): the
  per-step energy loss is still the restricted range-table book from E2, and
  the deflection deposits nothing. Verified in Debug across the Goudsmit-
  Saunderson and Highland models (test_electron_multiple_scattering.cpp).

* MS is OFF by default (LoopConfig::electron_ms = false): the loop draws NO
  MS random numbers (net angle, azimuth, hinge) and is the E1/E2 straight-
  line stepper bit-for-bit — the same "draw nothing when the channel is
  closed" guard the E2 thresholds use. The s_max step cap is inert with MS
  off. Enabling MS on a material NOT bound with an MsConfig
  (bind_electron(..., ms)) is a hard std::logic_error.

* The random-hinge / boundary interaction is the named E3 imperfection E5
  fixes. Interior steps use the full random hinge (a uniform hinge point,
  the direction rotated between two straight sub-moves). A BOUNDARY-limited
  step instead moves straight to the boundary — keeping the crossing point
  EXACT — and rotates only the OUTGOING direction, deferring the sub-move
  split across the face. An interior hinge can still nudge the particle
  across a nearby face; the loop re-resolves the cell from the landed
  position (find_cell) so the geometry state stays valid, but the deposit
  for that step was booked in the pre-move cell — a bounded straddle error,
  E5's boundary-aware stepping is its rigorous fix. MS-off transport never
  hits any of this.
  RESOLVED at E5 (2026-07-19): LoopConfig::electron_exact_boundaries (the
  interrupted random hinge, D-E5-1) ray-traces every hinge sub-move and
  truncates the step at the first face crossed — no MS step straddles two
  materials, positions stay in-cell by construction, and the legacy
  find_cell re-resolution demotes to a Debug assertion in exact mode. The
  legacy reconciliation above remains reachable with the switch off (the
  default; U6 bit-for-bit floor).

* Positrons scatter on ELECTRON elastic angular data (U7 interim, sharpened
  once more: E1 stopping, E2 Moller deltas, E3 elastic angles). EEDL has no
  evaluated positron elastic distributions; the electron/positron elastic
  difference is a small (few-per-cent, larger only at low E / high Z) shape
  effect on an already-approximate MS step. A positron-specific correction
  is the eventual fix, deferred (no positron-transport gate before Phase 8
  forces it).

* GS reconstruction peels off the Poisson no-collision delta. The net-angle
  distribution is exp(-s) * delta(mu-1) (zero elastic collisions over the
  step) plus a smooth continuous part; the sampler represents the delta as
  an explicit CDF jump at mu = 1 and reconstructs only the continuous part
  from the truncated Legendre series. Without this split the truncated
  series rings badly near mu = 1 when the no-scatter mass is large. A step
  with path_length <= 0 (or below the tabulated s floor) returns cos = 1
  (no deflection) exactly.

* The published-data MS gates are wired but SKIP until electron.bin carries
  the id 11 elastic angular tables (the E3 binary regen, an openmc-equipped
  pipeline step not run in the merge environment): the backscatter eta(Z,E)
  acid test (test_electron_backscatter.cpp vs data/electron/
  backscatter_eta.txt), transverse spread, the GS-vs-Highland RMS cross-
  check, and the depth-dose SHAPE assertion. The MS physics/mechanics are
  fully validated against synthetic closed-form data unconditionally; only
  the absolute-accuracy-vs-published half awaits the regen (the E3 data-regen
  caveat).
  [RESOLVED at E4, 2026-07-17: electron.bin regenerated in-repo with the
  id 11 tables; the backscatter gate now runs everywhere and is STRICT. The
  skip guard remains only as a stale-binary safety.]

* Small-s / very-forward-peaked reconstruction fallback (added in review,
  2026-07-17). A screened-Rutherford elastic law has Legendre moments out to
  l ~ 1/sqrt(screening) (hundreds); at small s (few elastic collisions per
  step) the net-deflection distribution is nearly the single-scatter needle
  itself, so the L=64-term series is truncated mid-tail and rings, and the
  max(f,0) clamp leaves spurious backward mass. Cells whose reconstruction
  clamps away more than ~5% of the continuous mass are flagged at build time;
  the sampler then draws a Rayleigh small-angle deflection using the EXACT
  <1-cos> from the moments instead of the CDF. This is an APPROXIMATION that
  drops the genuine (but ~1e-4) plural large-angle tail at small s; it is
  acceptable because the true backscatter there is negligible and the
  surface backscatter that matters is built from long (large-s) steps that
  keep their full tail. Verified against a direct compound-Poisson reference:
  the sampler now matches at s = 6/60/600 (was 100x off in the mean and 1000x
  off in P(back) at s=6) and the transport backscatter is s_max-independent
  (was diverging as s_max shrank). Exactly one uniform is drawn either way, so
  V5 determinism is unchanged. Pinned by test_multiple_scattering_sampler.cpp
  ("strongly forward-peaked law is faithful at small s").

* Low-Z / high-energy backscatter is OVER-predicted (pure-GS limitation,
  deferred to E4). After the two review fixes (moment renormalisation and the
  small-s fallback above), the fixed pure-Goudsmit-Saunderson condensed-
  history model reproduces DIFFUSIVE mid/high-Z backscatter well (Au ~0.52 vs
  published 0.48) but over-predicts low-Z / high-energy backscatter (C at 1
  MeV ~0.17 vs 0.045; Al ~0.37 vs 0.11). The over-prediction is s_max-
  independent (so it is NOT the random hinge) and the sampler matches direct
  Monte Carlo (so it is NOT the reconstruction): it is the data-derived
  transport cross section being effectively too strong at high E (range/lambda_tr
  ~ 2.6 at 1 MeV where the low-E value ~0.9 gives the right eta), and/or the
  structural limit of PURE condensed history for a regime dominated by rare
  SINGLE large-angle events rather than diffusion. The physically correct fix
  is the E4 mixed / class-II elastic scheme (discrete hard elastic events +
  restricted-cone soft GS).
  Until then the backscatter gate (test_electron_backscatter.cpp) is
  recalibrated to assert the properties the model holds (emergence, bounded,
  the high-Z anchor) and reports the full published-data comparison as INFO,
  with the strict |eta - ref| <= 0.08 form named as the E4 graduation target.
  [RESOLVED at E4, 2026-07-17: the over-prediction was DATA HANDLING, not
  the condensed-history method — see the E4 section below. With the fixes,
  pure GS matches the published eta at every committed reference point
  (worst |diff| 0.038 at 20k histories) and the gate is strict at tol 0.07.]


ELASTIC DATA HANDLING + MIXED / CLASS-II ELASTIC (Phase 7 E4, 2026-07-17;
engine/src/data/multiple_scattering_sampler.cpp, material.cpp,
engine/src/physics/electron_process.cpp, tools/data_pipeline)
---------------------------------------------------------------------

* The id 11 elastic angular pdf is EEDL's LARGE-ANGLE distribution: its
  support is cut at mu = 0.999999 at every incident energy, so it pairs
  with the MT=525 large-angle cross section (id 2), not the MT=526 total
  (id 1) — the two coincide below the per-element forward-needle crossover
  (C 0.79 / Al 2.0 / Cu 3.2 / Au 7.9 MeV) and diverge above. The engine
  DROPS the mu > 0.999999 forward needle from multiple scattering entirely:
  each such collision deflects by < 0.1 degrees, and even at 20 MeV in Al
  (needle xs ~ 7x the large-angle xs) its Sigma_tr contribution is a few
  tens of per cent of an already transport-irrelevant scale (electron range
  >> lambda_tr everywhere MS matters). Acceptable, pinned by
  test_e4_consistency.py (MT semantics + support cut).

* The engine deliberately OVERRIDES the evaluation's declared incident-
  energy interpolation for the angular tables. EEDL's TAB2 says INT=2
  (lin-lin in E), but the grid has a 0.256 -> 10 MeV hole across which
  lin-lin (and any linear-in-value scheme) over-predicts the mid-gap
  <1 - mu> by 2-9x — the E3 low-Z backscatter residual. The engine
  interpolates the momentum-transfer moments ln(1 - G_l) linearly in ln E
  (log-log), which tracks the analytic screened-Rutherford evolution to
  tens of per cent; the policy is pinned data-side against that committed
  analytic reference (data_pipeline/elastic_reference.py,
  test_e4_consistency.py) so it cannot rot silently. The union energy grid
  is densified at bind time (MsConfig::max_grid_ratio, default 1.25) so the
  sampler's internal linear row-blend is benign.

* Moment integration is needle-stable by construction (E4 rewrite): the
  single-scatter moments are accumulated as q_l = int (1 - P_l) f dmu
  (positive sums, stable 1 - P_l recurrence, theta-resolved quadrature)
  rather than as antiderivative differences, whose ~1e-4 absolute error
  swamped the true 1 - G_1 ~ 1e-5 of EEDL's >= 10 MeV needle rows (they
  collapsed to "no deflection" — the seed the log-log interpolation then
  amplified across the whole gap). Machine-exact for the closed-form toy
  laws; pinned by the needle test in test_multiple_scattering_sampler.cpp.

* Mixed / class-II elastic (MsConfig::mu_cut, default OFF = pure GS
  bit-for-bit): single scatters with mu < mu_cut fire as discrete
  HardElasticProcess events; the GS sampler condenses only the cone
  [mu_cut, 1] with restricted, renormalised moments. The hard event moves
  NO energy: the ~eV nuclear recoil of an elastic collision is neglected
  (standard electron-transport practice; it is orders of magnitude below
  the 1 keV transport cutoff), so V4 is untouched by construction. The
  recommended coupled-run setting is mu_cut = 0.9 (measured sweep at
  E4); eta is insensitive to the exact cutoff — the split
  is self-consistent (verified by the isotropic split-identity test).
  A mixed-bound material without MS on, with the Highland model, or without
  an ElectronProcessManager is a hard std::logic_error (silently dropping
  the tail is a physics bug, not a mode). In mixed mode the E3 small-s
  Rayleigh fallback stops being load-bearing (the cone removes the needle),
  but remains for the pure-GS A/B mode. A mu_cut at or above a row's
  tabulated support cut (EEDL cuts every id 11 row at 0.999999, so any
  mu_cut in [0.999999, 1) passes the bind-time mu_cut < 1 check) leaves an
  empty soft cone and is rejected per row with the no-soft-cone-mass
  FormatError at bind time — a physically useful cutoff sits well below the
  support cut anyway (post-merge review fix; pinned in
  test_material_scattering.cpp).

* Positron hard elastic rides the U7 electron-data interim (fourth
  sharpening: E1 stopping, E2 Moller deltas, E3 elastic angles, E4 the
  discrete hard tail).

* Test-case names must be ASCII. CMake's catch_discover_tests parses the
  test binary's `--list-tests --reporter json` output with `string(JSON)'
  (jsoncpp), whose UTF-8 byte handling depends on `char` signedness. A
  non-ASCII byte in a TEST_CASE name (two em-dashes, U+2014, once slipped
  in) parses fine where `char` is signed (x86_64) but makes discovery fail
  with "string sub-command JSON failed parsing json string ... value,
  object or array expected" where `char` is unsigned (AArch64 — e.g. the
  arm64 CI Docker container on Apple Silicon). Fix: keep TEST_CASE names
  ASCII (use "-" not "—"). Unrelated: -Wno-psabi in CMakeLists.txt silences
  GCC's informational std::pair<double,double> parameter-passing note that
  only fires on AArch64.


PHASE 7 E5 — BOUNDARY-FAITHFUL STEPPING, SOFT STRAGGLING, IN-FLIGHT
ANNIHILATION (2026-07-19; engine/src/transport/electron_loop.cpp,
engine/src/data/material.cpp, engine/src/physics/electron_process.cpp)
----------------------------------------------------------------------

* All three E5 legs ship behind DEFAULT-OFF switches that draw NO RNG when
  off (the U6 idiom): LoopConfig::electron_exact_boundaries,
  LoopConfig::electron_straggling, and the make_electron_processes
  in_flight_annihilation factory flag. Every pre-E5 stream is bit-for-bit
  with the switches off — the entire pre-E5 suite is the proof. The
  recommended production set (all three ON, with the E2/E4 recommended
  thresholds) is the E5 recommendation.

* Credited-deflection second-order bias on truncated steps (D-E5-1,
  recorded not fixed): in exact-boundary mode the hinge deflection is
  sampled for the FULL intended step length s, but a post-hinge face
  truncation walks only tau + d of it — the applied deflection slightly
  over-credits the walked path. The bias vanishes with s_max -> 0 and is
  the standard PENELOPE-accepted trade; the truncated hard free path needs
  NO correction (the exponential free path is memoryless, so resampling
  next step is unbiased). A step truncated BEFORE its hinge applies no
  deflection at all — the deflection deficit is recovered statistically by
  the uniform hinge position (the PENELOPE argument).

* Straggling fluctuates ONLY the sub-w_cut ionisation ("soft") channel
  (D-E5-2): the hard delta/brems events already fluctuate the
  above-threshold loss event-by-event (that is what Class II is for), so
  layering full Landau on top would double-count. NEGLECTED, deliberately:
  excitation-channel variance (EEDL gives only sigma_exc and a mean —
  transfers are eV-scale, negligible against sub-w_cut ionisation) and
  soft-radiative (< k_cut) fluctuations (standard practice). Analytic
  Landau/Vavilov is the committed VALIDATION reference
  (data_pipeline/landau_reference.py), never the runtime sampler; the
  runtime sampler is moment-matched to the SAME committed spectra the
  restricted stopping subtracts, so mean and variance stay self-consistent
  by construction.

* Straggling sampler branches and clamps (data/soft_loss_sampler.hpp): the
  Gaussian branch (mean >= 3 sigma) truncates SYMMETRICALLY about the mean
  (mean preserved exactly; ~0.3% tail mass clipped at the branch point);
  the two-point branch ({0, x} matching both moments exactly) clamps x to
  the overdraw bound with p rescaled — mean exact, variance distorted
  downward in the low-energy corner (measured, test_electron_e5_data.cpp).
  A range-exhausted step still terminates on the STEP decision (the E1
  rule): with straggling on, its sampled remainder deposits locally in the
  same cell — the sub-range tail of the range-straggling distribution is
  not transported past the mean CSDA range. Bounded by one f_max fraction
  of E per history and invisible to the thin-slab/layered gates (which
  never exhaust the range); recorded, not fixed.

* The Omega2 straggling coefficient rides BOTH bind_electron paths: at
  w_cut = +inf (the E1/kerma A/B binding) it is the FULL ionisation second
  moment, and on toy libraries without recoil spectra it is 0 — straggling
  there is degenerate-deterministic (the sampler returns the mean and
  draws nothing), which keeps toy fixtures exact.

* In-flight annihilation runs on the analytic Heitler two-gamma cross
  section (free electron AT REST) — a deliberate, documented deviation
  from evaluated-data-first: EEDL is an electron library and carries no
  annihilation data, so there is no evaluation to prefer (the U7 family;
  same justification as Highland's X_0). Neglected, permanently: target
  binding and Doppler broadening of the 511 keV line, and the one- and
  three-gamma channels (standard transport-code practice). The photon
  pair is non-collinear in flight (two-body kinematics, transverse
  momentum balanced by the shared azimuthal plane).

* The U7 positron ledger CLOSES at Phase 7 exit as a documented permanent
  model limitation (fifth and final sharpening): positrons ride ELECTRON
  data for stopping (E1), hard deltas (E2, Moller-not-Bhabha), elastic
  angles (E3), the hard elastic tail (E4), and annihilate on a free
  at-rest target electron (E5). No positron-specific evaluated data is on
  the horizon; analytic Bhabha sampling and a positron elastic correction
  remain the named eventual fixes.

* Intrinsic secondary emission angles remain kerma-grade PERMANENTLY (the
  D-E2-5 remainder, now a recorded limitation rather than a staged debt):
  photoelectrons and pair leptons emit isotropically, brems photons along
  the electron direction (no tip-angle distribution), pair energy sharing
  is the equal split, and Sauter-Gavrila photoelectron angles are not
  sampled. The MS-evolved track frame (E3) resolved the dominant part.

* Kerma mode is KEPT permanently (D-E5-4): docs 7.7 names it "a correct
  fallback at every point" and it is the cheap cask-scale photon mode. No
  E1-E4 A/B switch is retired at E5 (they are the regression floors); a
  post-Phase-7 cleanup may revisit switches by plan, not silently.


PHASE 8 N1 — NEUTRON DATA: LUMPED CHANNELS, PHOTON PRODUCTION,
THERMAL LAWS AND THE URR
--------------------------------------------------------------

* Phase 8 N1 (neutron data): the lumped-residual channel (D8). The
  neutron-multiplying / multi-particle thresholds present in the
  evaluations ((n,2n), (n,np), MT=5 "anything", and the tiny (n,2p)/
  (n,2alpha)-class absorptions MT 108-117) are stored SUMMED as one
  derived residual table per nuclide; on selection (from N2) the neutron
  dies and deposits its kinetic energy locally, Q booked 0, its photons
  never emitted. Bounded and MEASURED, not assumed: the pipeline records
  the residual fraction of the transport total per nuclide in
  neutron.json (these thresholds live above ~5-8 MeV; the extreme is
  H2's breakup tail, which dominates its total only far above the cask
  spectrum), and N5 quantifies the effect over the cask spectrum.
  (n,2n) as a real multiplying channel is the first follow-up candidate —
  a new NeutronProcess subclass, no loop edit.

* Phase 8 N1: absorption channels with NO evaluated photon-production
  data deposit their whole energy budget (E_n + Q) locally — physically
  right for the pure charged-product channels (micron-range products, the
  kerma logic; e.g. B10 (n,alpha0) to the Li-7 ground state), an
  approximation where the evaluation simply omits the gammas. Counted per
  nuclide in neutron.json ("photonless_absorption_mts"), never silent.

* Phase 8 N1: neutron-born photons will be emitted ISOTROPICALLY in the
  lab (from N3) — the evaluations' photon angular distributions are
  dropped at extraction (docs/data_format.md 2.14). The same
  intrinsic-angles limitation already recorded for Phase 6/7 secondaries;
  capture/de-excitation gammas are nearly isotropic in practice.

* Phase 8 N1: concrete's hydrogen binds the H-in-H2O thermal law (its
  water is chemically bound, not free H2O) — the standard approximation
  (plan O3). O-in-H2O and C-in-CH2 stay free-gas at N4 (no S(alpha,beta)
  tables bound for them; standard practice). One temperature: 293.6 K.

* Phase 8 N1: two entries of the CH2 thermal inelastic pdf (and only
  those) carry sub-noise NEGATIVE values (~-2e-28, single-precision ACE
  ancestry at a distribution tail). The extractor zeroes values within
  -1e-12 * max|pdf| and hard-errors on anything larger, so the committed
  format's pdf >= 0 invariant holds without masking a real data error.

* Phase 8 N1: unresolved-resonance-region self-shielding (probability
  tables) is out of scope v1 — the pre-processed pointwise data carries
  the smooth infinitely-dilute average through the URR (the standard
  no-ptable treatment). Revisit only if a validation gate implicates it.


PHASE 8 N2 — THE NEUTRON LOOP: NO ENERGY CUTOFF, AND THE RECOIL LEDGER
----------------------------------------------------------------------

* Phase 8 N2: neutrons have NO energy cutoff (thermal neutrons ARE the
  signal). A neutron ends by absorption, escape, roulette, the weight
  floor, or falling below the material's data-window floor
  (mat.neutron_e_min(), ~1e-11 MeV): on reaching a collision or entering a
  material below the floor it deposits weight * E locally and is counted
  (via the audit). Permanent behaviour, not a staging error - the floor is
  the evaluation's own coverage, far below any physical interest. A neutron
  ABOVE the window ceiling (mat.neutron_e_max()) is a configuration error
  (a source outside the evaluated data), a hard error; static targets at N2
  guarantee transport itself never up-scatters past it.

* Phase 8 N2: elastic scattering deposits the recoiling nucleus's kinetic
  energy (E_in - E_out) LOCALLY as kerma - the recoil range is negligible
  (microns to nanometres for the nuclei here), so treating it as a local
  deposit is physically right, not an approximation. The neutron survives
  with the reduced energy; energy is conserved exactly (q_released = 0).


PHASE 8 N3 — NEUTRON-BORN PHOTONS: THE PER-COLLISION BUDGET AND THE
CHANNELS THE EVALUATIONS DO NOT COVER
-------------------------------------------------------------------

* Phase 8 N3: neutron-born photons ARE emitted isotropically in the lab
  (the N1 note now in effect) - capture, absorption-partial and
  de-excitation gammas all sample rng.isotropic_direction(). The data
  stores no photon angulars (data_format 2.14); capture/de-excitation
  gammas are nearly isotropic in practice. Extends the Phase 6/7
  intrinsic-angles entry.

* Phase 8 N3: the per-collision photon budget rule (D10) biases individual
  events but keeps the strict V4 audit exact. E_available = E_n_lost + Q
  (absorption) or E_in - E_out (inelastic); sampled gammas spend it IN
  DIRECTORY ORDER (N3-D6), and a sampled photon that would overdraw the
  remaining budget is NOT emitted - its energy deposits locally. For a
  capture CASCADE whose evaluated photon energy sits at ~S_n (e.g. Fe56,
  evaluated ~7.8 MeV vs budget ~7.65 MeV) this biases the emitted photon
  energy measurably downward (sampled ~4.8 MeV), the deposited remainder
  making up the difference. This is deliberate: we never trust evaluated
  average multiplicities/spectra to close per event (they do not); the
  bias closes toward the evaluated line where the budget is not tight
  (H1's single 2.2246 MeV line is exact). Pinned by V-N3a.

* Phase 8 N3: discrete inelastic levels whose evaluation attaches no
  photon table (and no covering MT 3/4 summary) fall back to a SINGLE
  gamma of the level energy (-Q), isotropic - the standard treatment when
  finer data is absent. Across the committed subset 541 (nuclide, level)
  channels use this fallback (pinned by the resolution-reference test);
  the rest resolve to their own or a summary photon directory.

* Phase 8 N3: for MIXED nuclides (own-MT photon tables coexisting with the
  MT 3/4 summary), the summary serves only channels without their own
  table, and its yields - photons per SUMMARY-reaction event - are applied
  per covered-channel event (the standard ACE-style treatment). A
  documented approximation whose spectral effect the V-N3a/b/c gates bound.

* Phase 8 N3: a continuum-inelastic (MT=91) outgoing energy sampled from an
  evaluated AVERAGE spectrum can exceed E_in (a distribution-tail
  artifact); it is CLAMPED to E_in. The budget rule keeps the ledger exact
  regardless. Counted implicitly - the clamp only fires in the tail.

* Phase 8 N3: channels whose evaluation carries NO photon data (the
  manifest's photonless_absorption_mts - e.g. B-10 (n,alpha0) MT=800 to
  the Li-7 ground state, and 265 channels across the subset) emit nothing
  and deposit their whole E_available budget locally (charged products +
  recoil, the D8 kerma logic). Never silent - counted by the pipeline and
  pinned by the resolution-reference test.


PHASE 8 N4 — THERMAL SCATTERING: FREE GAS AND S(alpha,beta)
-----------------------------------------------------------

* Phase 8 N4: free-gas upscatter books its energy gain as q_released (the
  D10 ledger). A thermal elastic collision off a MOVING target can ADD
  energy to the neutron (dE = E_out - E_in > 0); that energy is drawn from
  the material thermal bath, so it is booked as q_released (deposited = 0)
  exactly as capture books +S_n, keeping the strict V4 identity
  source + vr_delta + q_released = deposited + escaped exact with no
  tolerance. Downscatter books the recoil as deposited (q_released = 0).
  Permanent D10 behaviour; pinned by V-N4b.

* Phase 8 N4: incoherent-elastic S(alpha,beta) scattering (thermal_elastic,
  present for H in CH2) transfers NO energy - momentum is exchanged with
  the bound lattice, not the single nucleus. E_out = E_in exactly,
  deposited = 0, q_released = 0; only the direction changes (the closed-form
  mu sampler). The standard incoherent-elastic treatment.

* Phase 8 N4: the free-gas target-velocity sampler uses the constant-cross-
  section SVT scheme (MCNP/OpenMC) with NO Doppler-broadening rejection
  correction (no DBRC). This is the standard treatment: none of our
  nuclides has a low-lying resolved resonance near 293.6 K where DBRC
  matters (that is a heavy-actinide / U-238 concern), and the pointwise
  data is already Doppler-broadened at the one library temperature.
  Revisit only if a validation gate ever implicates it.

* Phase 8 N4: the O-in-H2O, C-in-CH2, and concrete-hydrogen scatterers are
  treated as a FREE GAS (only the designated H1 in water/polyethylene gets
  its bound S(alpha,beta) law; concrete's hydrogen borrows the H-in-H2O law,
  O3). Standard practice - the bound-atom corrections for these are second
  order next to hydrogen's. Now IN EFFECT (D9/O3); revisit only if a
  validation gate says otherwise.

* Phase 8 N4: the thermal_elastic cross section is closed-form
  (sigma_b (1 - e^{-4EW})/(4EW)) but is TABULATED once at bind time onto the
  below-cutoff material union grid, so both the flat Sigma_t sum and the
  per-channel query read one definition and the walked-sum == flat Sigma_t
  Debug assert stays EXACT below the cutoff (N4-D4). The tabulation-vs-
  closed-form deviation is at interpolation-noise level on the dense thermal
  grid (measured, not guessed); bind-time refinement points would be added
  only if a measurement argued for them.

* Phase 8 N4: a free-gas relative energy E_rel below the elastic angular
  table's first incident row is CLAMPED to that row (the existing
  NeutronAngularTable row-bracket convention, now exercised at thermal
  energies). The sub-eV angular distribution is smooth and near-isotropic,
  so the clamp is immaterial.

* Phase 8 N4: a free-gas outgoing energy above the material window ceiling
  (a Maxwellian-tail-impossible event in practice) is clamped to the
  ceiling with the excess deposited locally, keeping transport inside the
  evaluated window without crashing (the N2-D6 hard-error rule stays for
  SOURCE energies; transport itself can now up-scatter). Counted; expected
  count is zero over any realistic run.


PHASE 8 N5 — THE FISSION SOURCE, THE RESIDUAL LUMP AND THE CASK
BENCHMARK
---------------------------------------------------------------

* Phase 8 N5 (D8, the residual-lump measurement made concrete): the lumped
  neutron-multiplying residual ((n,2n)/(n,3n)/... above ~5-8 MeV) is deposited
  locally with Q booked 0. The flux-weighted residual fraction of Sigma_t over
  the borated-resin layer of the cask spectrum is NEGLIGIBLE - measured at the
  ~5e-7 level (well below 1e-6), because a Cf-252 Watt spectrum has a thin tail
  above the multiplying thresholds and the resin has already moderated it. The
  bounded, deliberate approximation D8 promised, now quantified over the real
  cask spectrum (V-N5c / N5-D5). (n,2n) as a real multiplying channel remains
  the first follow-up-phase candidate.

* Phase 8 N5 (the Watt ceiling resample, N5-D3): WattSpectrumSource resamples
  the whole energy draw when it lands at or above the material data-window
  ceiling (20 MeV for the cask library), because a neutron above the ceiling is
  a hard error (N2-D6). The clipped fraction for a Cf-252 spectrum at 20 MeV is
  of order 1e-6 (measured, V-N5b) - negligible. The variable draw count is
  per-history-substream-safe (the N4 free-gas precedent).

* Phase 8 N5 (the roster-walk consistency assert, exposed by the first fast
  integral run): the Debug NeutronProcessManager::sigmas() assert that the
  walked channel sum equals the flat Sigma_t was written (N2-D2) assuming exact
  equality, but the D8 residual clamp makes the walk exceed the flat MT=1 total
  by interpolation noise wherever MT1 - transported dips negative and clamps to
  0. This is invisible below ~3 MeV (where every pre-N5 neutron test lived) but
  reaches ~2e-5 relative in the fast inelastic regime (Al-27 near 8.6 MeV). The
  assert tolerance was widened from 1e-9 to 1e-4 (the clamp-noise level, with
  margin); it still catches a genuine walk defect (orders larger). Permanent,
  Debug-diagnostic only - no result or RNG stream depends on it.

* Phase 8 N5 (the O4 delta is not isolated to the photon channel under VR
  splitting): a coupled cask run's NEUTRON flux is NOT bit-identical to the
  kerma-arm neutron flux at the same seed. Neutrons alone would drain first and
  reproduce, but importance SPLITTING pushes neutron split-copies onto the same
  per-history LIFO stack the secondary photons/electrons use, and that stack is
  drained against ONE per-history RNG substream - so enabling electron coupling
  (more stack entries) shifts the draining order and thus the neutron draws.
  Expected and benign (both arms are unbiased estimators of the same means); it
  just means the kerma-vs-coupled O4 dose delta cannot be read as a pure
  photon-channel difference at fixed seed.

* Phase 8 N5 (O2 benchmark, N5-D6 rule 2 - RESOLVED 2026-07-25 review
  follow-up): V-N5d's integral leg is validated against an EXTERNAL code-to-code
  reference - an independent OpenMC 0.15.3 run of the identical water+iron slab
  on the SAME ENDF/B-VIII.0 library neutron.bin was extracted from (tarball
  sha256 re-verified in-session). The engine and OpenMC agree on the forward
  transmission within ~1 combined sigma (0.55412 +/- 0.00035 vs 0.55368 +/-
  0.00027 at 2e6 histories). The comparison isolates transport/sampling over
  identical evaluated data (not a data check). The analytic uncollided leg stays
  a self-contained permanent physics anchor. See
  tests/references/neutron_slab_transmission.{json,provenance.md} and
  openmc_slab_transmission.py. (Original session landed under rule 3 with a
  non-external self-reference; that debt is now cleared.)


PHASE 9 G1 — THE DATA LAYER: THE PRESET CATALOGUE AND DataSet
-------------------------------------------------------------

* Phase 9 G1 (G1-D3, the "Air" composition merge, 2026-07-26): two different
  mixtures were alive in the project under the name "Air". The app preset was
  NIST dry air - weight {N 0.755, O 0.232, Ar 0.013} at 1.205e-3 g/cm^3 - and
  the engine-side cask harness used atom {N 0.79, O 0.21} at the same density,
  a convenience approximation with no argon. Phase 9 puts the catalogue in the
  engine (nse::data::presets), so one of them had to win, by plan and in
  writing rather than silently. The NIST mixture wins: it is the physically
  correct composition, it is the one a user already sees in the app, and the
  data supports it (the neutron pipeline's preset table already lists Ar for
  Air, so the merged mixture binds for photon, neutron and electron alike).
  CONSEQUENCE: the cask's cavity and detector shells change medium, so their
  RNG streams decorrelate and every cask number moves at the statistical-noise
  level. Measured at 400 kerma histories / seed 0x4E35CA5B, before -> after:
  detector neutron flux 1.0545e-07 -> 1.0062e-07 (R = 0.350 both, so ~0.13
  sigma), capture-gamma flux 2.9323e-07 -> 2.9142e-07 (R = 0.051, ~0.12 sigma),
  neutron dose 3.1125e-05 -> 2.9627e-05 pSv/src, photon dose 5.890e-07 ->
  5.843e-07 pSv/src, total dose 3.1714e-05 -> 3.0212e-05 pSv/src, resin
  residual fraction 2.83e-07 -> 1.98e-07, ensemble energy residual -1.12e-02 ->
  +1.17e-03. Every N5 gate is a bound or an in-test A/B comparison, so all of
  them stayed green with no bound re-derived (verified by running, not
  assumed). The converged numbers recorded in rough_plan.txt are re-recorded at
  the Phase 9 close-out from a fresh cask_convergence run - they are not left
  stale and not quietly edited to smoke values. This is the ONE physics change
  in stage G1; V-P9h ("rewiring is inert") is asserted from the commit after
  this one onwards.
  CORRECTED by the G1 review (P1, 2026-07-28), which checked all eight
  compositions against the external source instead of against the copies they
  were merged from: "NIST dry air" above is NIST dry air ROUNDED. The published
  mixture is C 0.000124, N 0.755267, O 0.231781, Ar 0.012827 at 1.20479e-3
  g/cm^3; the catalogue carries the three majors at three decimals and drops
  the trace carbon, which is exactly why its fractions sum to 1.000 on the
  nose. Deliberate and left as it stands - 1.2e-4 by weight of carbon in a
  cavity/detector medium is far below the statistical noise the entry above
  measures - but it is an approximation and the entry claimed a reference
  composition. The provenance of all eight, with the deviations named, is now
  in engine/src/data/presets.cpp beside the literals.

* Phase 9 G1 review (P1, 2026-07-28): nse::data::DataSet::bind REFUSES a
  BindRequest that carries data for a binding it did not ask for - a declared
  thermal S(alpha,beta) law without `neutron`, or restricted electron
  thresholds or a multiple-scattering config without `electron`. Each of those
  three fields is read only inside its own binding, so such a request used to
  succeed and drop the field silently: a caller that filled a request from a
  MaterialComposition wholesale got back a material quietly missing the law it
  had asked for, and got it just as quietly when there was no
  neutron_thermal.bin to honour it with. The stage's own rule (nse_cli
  --data-dir on `print`, and --threads while the engine was still
  single-threaded - G2c gave that one real behaviour, and the doctrine outlived
  the example) is that accepted-and-refused beats ignored, so it throws, with
  the other preconditions, before anything is bound. Unrestricted (+inf)
  thresholds are the DEFAULT and mean "no Class II channel", so they are not
  data a request carries and are never refused. No caller in the tree
  constructs such a request, so no cask number moves.

* Phase 9 G1 review (P1, 2026-07-28): every DataSet error string names the file
  it came from, and DataSet is what guarantees it. The library reader prefixes
  the path itself, but the three DERIVED views (RelaxationData, NeutronData,
  NeutronThermalData) are handed an already-open library and have none to name,
  so a structurally valid file with a bad directory reported "neutron
  directory: ZA not ascending/unique" and nothing else - a message the app's
  preset panel shows verbatim. DataSet now supplies the path when the message
  does not already carry it, so it appears exactly once either way.


PHASE 9 G1 — THE SCENARIO SEAM: THE .nse FORMAT, compile() AND THE
TEST HARNESS
------------------------------------------------------------------

* Phase 9 G1 (the .nse newline contract, G1-D7): the scenario writer always
  emits LF and opens files in binary mode; the reader tolerates and strips at
  most ONE trailing CR per line, so a scenario that has been through a Windows
  editor still loads. Byte-exact round-tripping (write(read(f)) == f) is
  therefore defined on LF files ONLY - a CRLF file loads to the same Scenario
  but writes back as LF, which is a normalisation, not a loss. `nse_cli print`
  puts stdout into binary mode on Windows for the same reason: text-mode CRLF
  translation would silently break the byte comparison CI uses to catch exactly
  this class of bug (G1-O5).

* Phase 9 G1 (analytic shell volumes, G1-O3): compile() computes each cell's
  volume in closed form (pi r^2 * 2h differences) because the v1 geometry IS the
  parametric nested-shell stack. That is exact here and wrong in general: a CSG
  tree with arbitrary primitives and booleans has no closed-form volume, and a
  flux tally divides by one. When the general tree editor lands (deferred, D11),
  it needs a volume source - user-supplied per cell, or stochastic (ray/point
  sampling with its own error bar). Recorded now so the limitation is visible
  when that editor is designed rather than discovered later as a wrong flux.

* Phase 9 G1 (importances off is spelled as all-ones): LoopConfig's importance
  column is always wired from the scenario, and "no importance map" is expressed
  as every shell importance equal to 1 rather than as an empty column. The two
  are bit-for-bit identical: the crossing block computes a ratio of exactly 1
  and takes neither the split nor the roulette branch, so no RNG is drawn
  (flight_loop.hpp). One representation, not two - pinned by test in
  tests/engine/sim/test_run_setup.cpp.

* Phase 9 G1 (the electron switches are inert under kerma): the [physics]
  electron_* keys configure electron/positron transport and are consumed only
  when the run actually transports charged particles - coupling = coupled, or an
  electron/positron source. Under kerma with a neutral source no electron
  binding happens, no ElectronProcessManager is built, and LoopConfig keeps the
  engine defaults, so such a run is identical to a pre-Phase-9 hand-wired one.
  The keys still round-trip, which is the point: examples/cask.nse carries the
  coupled arm's thresholds (0.05 MeV) while running kerma, and flipping
  `coupling` turns on exactly the set the file already describes. Documented in
  docs/scenario_format.md 3.5.

* Phase 9 G1 (a ';' in a Catch2 TEST_CASE name breaks test discovery, found and
  fixed in-stage): CatchAddTests.cmake (Catch2 v3.9.1, line 156) expands the
  cut-down test listing UNQUOTED - `string(JSON single_test GET ${test_listing}
  ${idx})` - so a semicolon anywhere in the listing splits that argument in two
  and the JSON parse fails with a syntax error pointing at an arbitrary line.
  Because Catch2 SHUFFLES --list-tests output, whether it breaks depends on
  where the offending name lands: the Phase 7 test name "A/B: kerma vs coupled
  both conserve; coupling lets energy escape" had been there since Phase 7 and
  failed roughly half of all builds. Intermittent is worse than always. The name
  lost its semicolon and CLAUDE.md's test-naming convention gained the rule
  beside its existing non-ASCII sibling (same seam, different failure mode).


PHASE 9 G1 REVIEW — R1-R6 AND THE PHASED BUG HUNT (P0 ONWARD)
--------------------------------------------------------------

* Phase 9 G1 review (what a .nse file cannot express, so validate() forbids it):
  the reverse round-trip guarantee - read(write(s)) == s field for field - is
  scoped to scenarios validate() ACCEPTS, and THREE rules earn that scope rather
  than merely decorating it. (1) Values are trimmed when read, so a text field
  with a leading or trailing space cannot survive a write/read cycle: it comes
  back shorter, silently. (2) The writer emits +inf as `inf`, which the reader
  legally accepts for exactly electron_w_cut_MeV, electron_k_cut_MeV and
  electron_s_max, so a non-finite double anywhere else writes a token the reader
  rejects. (3) A shell may hold a preset name or an inline composition but never
  both: the writer emits only the preset, so the composition would be dropped on
  save. All three were reachable - `name = "cask "`, a non-finite source double,
  and a preset name left standing beside a composition each validated clean and
  then failed to round trip - so all three are now validate() problems, and
  tests/engine/sim/test_scenario_io.cpp pins the coupling from the I/O side so
  relaxing any of them fails there.
  CORRECTED IN PLACE (the later G1 review pass on electron_s_max, below): this
  entry originally named TWO inf-legal keys and cited electron_s_max = +inf as
  the reachable case for rule (2), because that pass closed the hole by
  forbidding the value. That was the wrong half: +inf s_max is an engine mode,
  the reader now takes it, and it is NOT a validate() problem. Rule (2) itself
  stands unchanged - only the key set it excepts, and the example, were wrong.
  Left corrected rather than superseded, because this file is the current-state
  register and two entries disagreeing is worse than one being edited.
  The whitespace rule pays a second dividend:
  the catalogues match names EXACTLY, so an invisible trailing space used to
  surface as "unknown preset material 'Air'". NOTE the two failure SHAPES: (1)
  and (3) come back as a different scenario, quietly, while (2) throws on
  read-back - and the quiet one is the dangerous one, because a GUI Save
  reports success and the loss surfaces only on the next Load.
  EXTENDED IN PLACE (the P7 pass over the writer): there is a FOURTH rule, and
  it sits one type-system layer below the other three. An ENUM field can hold a
  value the format has no spelling for - a Scenario is plain data, ParticleType
  has a fixed underlying type so all 256 byte values are values of it, and
  ThermalLaw's three laws sit in a two-bit value range that holds four - and
  the writer used to emit `?` for one and carry on, producing a file no reader
  accepts, with write_scenario_file truncating the user's existing file to do
  it. Neither cast is undefined behaviour, so both are reachable today; the
  reach that needs no cast at all is the day ParticleType gains a species the
  .nse tables do not, when every scenario using it would validate clean and
  save to a file that could never be opened again. validate()'s R24 now refuses
  such a value (by SWITCH, so -Wswitch makes that day a compile error rather
  than a runtime surprise) and the writer throws std::invalid_argument instead
  of inventing a token. The four rules have three failure shapes between them:
  (1) and (3) come back as a different scenario quietly, (2) throws on
  read-back, (4) throws on write.

* Phase 9 G1 review (an "unused" key is still a WRITTEN key): the canonical form
  emits every key of every section always, so the source doubles a given
  kind/spectrum does not consume - energy_MeV under `watt`, the three watt_*
  parameters under `mono`, `direction` under `point_isotropic` - are still
  written to the file. Range-checking them only inside the branch that READS
  them is therefore not a saving but a hole: `energy_MeV = inf` with
  `spectrum = watt` validated clean, saved, and produced a file the reader
  legally refused. validate() now checks every source double unconditionally,
  and docs/scenario_format.md 3.4 says so. THE RULE: consumption and
  representability are different questions, and a validate() rule may be
  conditioned on the former only when the writer is too. `direction` also shows
  why ORDER matters within a rule - norm2() of an infinite direction is +inf,
  which sails past the "non-zero for a pencil beam" test, so finiteness has to
  be asked first.

* Phase 9 G1 review (electron_mu_cut needs electron_ms, and used to be silently
  inert without it): mu_cut is a BINDING-level choice - compile() carries it in
  the MsConfig it hands Material::bind_electron, and it builds an MsConfig at
  all only when electron_ms is on. So `electron_mu_cut = 0.9` with
  `electron_ms = false` condensed no soft cone and built no discrete hard
  elastic channel: the run behaved exactly as if mu_cut were -1, with nothing
  said. That is the failure mode G1 rejected elsewhere by design (nse_cli's
  --data-dir on `print` is ACCEPTED AND REFUSED rather than ignored; --threads
  was the example when this was written, and G2c made it a working flag -
  which changes the example and not the rule), so validate() now
  reports it, following R12's precedent - the rule lives inside
  transports_electrons(), because like every other electron switch it is inert,
  legitimately, under kerma with a neutral source.

* Phase 9 G1 review (locale independence is a property of the FUNCTION, not of
  each line in it): nse::sim::report promised in its header that its CSVs are an
  interchange format independent of the process locale, and its DOUBLES were -
  they went through classic-locale stringstreams. Its INTEGERS were not: the
  history count, the seed and the cell/bin indices were streamed straight to the
  caller's stream, so under a globally imbued grouping locale
  `histories,1234567` came out `histories,1.234.567` - a separator that splits a
  CSV field, not a cosmetic difference. The scenario writer had already learned
  this and guards with an ImbueClassic; report.cpp now shares that guard
  (engine/src/sim/classic_locale.hpp) and every public writer opens with it.
  WHY THE EXISTING LOCALE TEST MISSED IT: it exercised only
  write_deposition_csv, whose sole bare integer is a cell index below 1000, so
  no grouping could occur. A locale test must include a value large enough to
  group and cover the writer that prints a COUNT.
    EXTENDED BY P8, because that last sentence was the right lesson drawn one
    writer short: covering "the writer that prints a COUNT" leaves the four
    that print only INDICES unpinned, and all four were. See the P8 entry at
    the end of this file for the measurement and the case that now pins all
    six.

* Phase 9 G1 review (an empty `material =` is neither material form): the value
  model spells "inline composition" as an EMPTY preset name, so a shell whose
  `material` key is present but empty used to slip past S13 and become an inline
  material the user never wrote - validate() then reported three problems about
  a [shell.material] section that is not in the file. The reader now hard-errors
  on it, at the line the key is typed on, and says which of the two forms to
  use. Recorded because the underlying asymmetry survives: empty-preset-means-
  inline is still how a Scenario built in CODE spells it, and only the FILE
  makes the empty spelling ambiguous.

* Phase 9 G1 review (the app's preset load fails in two stages, not one) -
  RETIRED at G5f (G5f-D4), along with the second stage itself. As written: the
  Attenuation panel plots photon cross sections and nothing else, so a neutron
  library that opens but cannot bind a preset must leave the photon curves
  standing. PresetMaterials bound photon first and committed, then bound
  neutron onto COPIES and committed only on success; a stage-2 exception set
  neutron_error_ and left entries_ alone, and PresetMaterials kept its own
  neutron_error_ rather than forwarding the DataSet's, because the DataSet's is
  EMPTY when the file opened fine and it was the bind that threw. WHY IT IS
  RETIRED: the consumer that string protected never arrived. No panel and no
  case ever read `neutron_error()` or its five siblings (the G5f readiness pass
  grepped every consumer), and the question they were kept for - which library
  do I have, and if not why not - is answered per frame by `validate()` through
  `EditModel::unavailable()` (G5d-D4), in the engine's own words. A bind whose
  success or failure nothing can observe is startup work with no consumer, so
  the stage went with the accessors and the constructor has one stage and one
  reason to fail. What the app lost is EARLY detection, at startup, of a
  neutron library that opens but cannot bind a preset; that failure is now
  reported where G5-O5 says it must be, by `compile()` when Run is pressed,
  through the controller's message. The photon half of the argument stands and
  is all that is left: a missing photon.bin still leaves the list empty with a
  reason, and the window still opens.

* Phase 9 G1 review (committed doubles derived from transcendentals are NOT
  bit-comparable across platforms): examples/cask.nse carries its 35 tally bin
  edges as 17-digit literals, and the drift check in
  tests/engine/sim/test_run_setup.cpp re-derives the same grid in code with
  `lo * std::pow(hi / lo, i / n)` and compares. That comparison was exact, which
  made it a test of the host libm rather than of the file: std::pow is NOT
  required to be correctly rounded, and the three libms this project ships
  against disagree in the last place (glibc's pow is correctly rounded; Apple's
  and the MSVC UCRT's are accurate to about 1 ulp). The literals were generated
  on Linux/glibc, so the check could fail on macOS or Windows over a difference
  with no physical meaning - and it would have looked like a data or format
  problem, which it is not. The edges are now compared WITHIN 4 ULP and the rest
  of the Scenario still compares exactly, field for field, including the edge
  COUNT. Verified both ways: +1/+3/+4 ulp on an edge passes, +5 fails, and the
  three real drift modes are still caught (a retuned edge, a dropped bin, an
  unrelated field). THE RULE this leaves behind: a committed double that came
  out of pow/exp/log may be compared to a re-derivation only with a tolerance.
  sqrt is exempt - IEEE-754 requires it correctly rounded, which is why the
  geometric bin midpoints (cask_harness.hpp, fold_flux_to_dose) stay exact.
  CORRECTED IN PLACE (Phase 10 P1, 2026-09-22): this entry used to close "no
  .bin file is involved, and identical nuclear data on every platform would not
  have changed this". That was true of THIS defect and false of the rule, which
  had a second home in a suite nobody ran - the data pipeline's own tests, where
  the same mistake was live against the committed binaries. See the next entry.

* Phase 10 P1, 2026-09-22 (A COMMITTED DOUBLE DERIVED FROM A TRANSCENDENTAL IS
  ONE PLATFORM'S ANSWER, AND THE RULE HAS TWO HOMES, ONE PER LANGUAGE): the
  entry above states the rule - a committed double that came out of pow/exp/log
  may be compared to a re-derivation only with a tolerance - and fixed the C++
  home of it. This is the other home, found when Lucas ran the data pipeline's
  suite on macOS and Windows on 2026-09-21: it FAILED against the binaries
  committed in git and passed only after regenerating them locally, while the
  engine, the CLI and the app read the same committed bytes on those machines
  perfectly happily.
  THE SITE. data/processed/*.bin carries precomputed ln E and ln sigma columns
  so the log-log hot path does not pay for a std::log per lookup;
  data_pipeline.binfmt.xs_table is their single producer and computes them with
  np.log. Two assertions in tools/data_pipeline/tests/test_committed_binaries.py
  compared those stored columns against a np.log recomputed on the machine
  running the test, with np.array_equal - one over two photon tables, one over
  every element's collision- and radiative-stopping tables, 85,076 values
  (CORRECTED IN PLACE at Phase 10 P5, 2026-09-23, by counting: this said "a
  couple of million", which was never measured). numpy's float64 log goes through per-CPU SIMD kernels and the host
  libm, and no part of that is bit-reproducible across glibc, Apple's libm and
  the MSVC UCRT, or across x86-64 and aarch64. The binaries were generated on
  Linux, so on another platform the stored bytes are Linux's answer and np.log
  returns that platform's, and over that many values a last-place disagreement
  is a certainty rather than a risk. It explained all three reported symptoms:
  fails off Linux, "fixed" by regenerating (the comparison becomes one against
  itself), and the engine unaffected - CrossSectionTable binds ln_e_/ln_sigma_
  as spans straight into the mapped file and never re-derives them.
  WHAT IT COSTS, and this is the part worth carrying forward: a committed log
  array IS one platform's answer, permanently. [AMENDED at Phase 10 P5,
  2026-09-23: no longer - the stored logs are now the CORRECTLY ROUNDED log,
  which no platform owns, and one comparison may therefore be exact: against a
  correctly rounded log (see the P5 entry below). What stays true is the rest
  of this paragraph, for every comparison against a HOST log.] Every reader
  therefore either
  consumes it as DATA - which is what the engine does, and what the SHA-256 over
  the payload is for - or compares it with a tolerance. Nothing may compare it
  exactly with a host log. The tolerance is the same 4 ulp the C++ home uses, floored at 4 ulp
  of 1.0 because ln passes through zero at sigma ~ 1 barn where a pure ulp test
  would degenerate into the bit-equality that cannot hold:
  |stored - fresh| <= 4 * max(ulp(fresh), 2**-52). An absolute tolerance on a
  log is the physically meaningful one (d(exp x)/exp x = dx, so a discrepancy in
  a stored ln is the relative discrepancy of the cross section it encodes), and
  8.9e-16 relative against a Phase 0 gate of ~1% is thirteen orders of margin.
  It lives in tools/data_pipeline/tests/ulp.py with the argument in its
  docstring, and tools/data_pipeline/tests/test_ulp.py drives the boundary from
  both sides in both regions: +4 ulp passes and +5 fails where an ulp of the log
  is the larger term, and the exact floor figure passes with 1e-15 failing where
  it is not.
  WHERE IT STAYS EXACT, deliberately, both sides recorded so neither looks like
  an oversight. tests/test_binfmt.py writes a table and reads it back in ONE
  process, so its np.array_equal is a real claim about xs_table - that the log
  columns are the logs of the value columns and not something else - and it is
  the only place that claim is pinned at all. tests/test_neutron_roundtrip.py
  compares a fresh extraction against stored arrays and stays exact too, because
  no neutron array is derived from a transcendental: neutron extraction never
  calls xs_table, and extract_neutron.py's one power site ((awr/(awr+1))**2) is
  a correctly-rounded multiplication used only to validate stored LevelInelastic
  parameters, never stored itself.
  AND WHAT IS NOT FIXED BY THIS. The determinism tests
  (test_determinism.py, test_neutron_roundtrip.py's rebuild case) compare a
  fresh payload SHA-256 against the committed manifest's. A hash admits no
  tolerance, so on a platform whose np.log differs they will fail, and they
  SHOULD - they are the honest statement that a regeneration anywhere must
  reproduce the committed bytes, which today can only be true on the platform
  the binaries were built on. At P1 they did not even get that far: their
  module-scope import chain reached openmc.data, so on a machine without openmc
  they failed at COLLECTION rather than skipping for want of raw data, and a
  collection error aborts the whole pytest run rather than one file. FIXED AT
  P2 (2026-09-22, see the entry below): readers.py's openmc imports are
  function-local now, all nineteen files collect without openmc, and these
  cases skip with their declared reason like every other. Making the
  stored logs canonical by construction (exact arithmetic in the preprocessor,
  which runs twice a year) is the fix, and it is a deliberate plan-level change
  because it moves every committed byte and the hash embedded in the generated
  atomic_weights.hpp with them. Recorded as plan.txt P4-O1; answered
  2026-09-22 with that option and scheduled as plan.txt P5, before P3, after
  the test failed exactly as described here on a Mac with the raw data.
  FIXED AT P5 (2026-09-23, the entry below): photon.bin and electron.bin were
  regenerated with correctly rounded logs, and the determinism tests - now one
  per EPICS library - reproduce the committed hashes on any platform that can
  run them, by construction rather than by being run where the bytes were
  made.
  A SWEPT CLAIM, so the next reader need not re-sweep it: binfmt.xs_table's two
  np.log calls are the ONLY transcendental in the whole binary writer, and no
  other C++ test compares a committed double against a re-derivation exactly -
  the only exact == against a transcendental left in the suite is over sqrt and
  std::pow inside a Catch::Approx, both of which the rule above exempts or
  covers.

* Phase 10 P2, 2026-09-22 (THE PIPELINE'S SUITE IS A CI JOB NOW, AND THREE OF
  ITS BEHAVIOURS ARE DELIBERATE RATHER THAN OBVIOUS): the suite runs as the
  `pipeline` job on both Linux runners, in ci.yml and in both Linux runners
  (future_work.txt FW-1 Part B). Three things it now does are worth stating,
  because each one looks like a bug from the outside.
  ONE: `import data_pipeline.readers` SUCCEEDS WITHOUT openmc INSTALLED, and
  tells you nothing about whether openmc is there. Every openmc import in that
  file is function-local - all eighteen of them, where fourteen already were and
  two at module scope became four. That is not stylistic: openmc is pinned to a
  git tag pip must compile,
  it does not install on Windows at all, and a module-scope import made three
  test files fail at COLLECTION rather than skip, which aborts the whole pytest
  session and takes the other fifteen files with it. The cost is that the
  dependency is invisible to a reader of the import block; the guard is
  tests/test_openmc_isolation.py, which greps in BOTH directions - no other
  module in the package may import openmc, and readers.py still must. A lazy
  module-level proxy or a __getattr__ shim would satisfy both and is ruled out
  for the same reason: it hides the one dependency this project keeps
  deliberately visible. [AMENDED at P4a, 2026-09-24: "pip must compile" and
  "does not install on Windows" stopped being true with openmc 0.15.3, which
  is pure Python. The function-local imports STAY: the collection argument
  still holds for any machine without the package's dependencies installed,
  and a bare `pytest` there should skip the openmc cases, not abort. The
  isolation test now also refuses `endf` outside readers.py (and inside it).]
  TWO: A NARROWED pytest RUN DOES NOT CHECK THE SUITE'S FLOOR, AND SAYS SO.
  conftest.py fails a whole-suite run in which fewer than PASSED_FLOOR cases
  passed, or in which any case skipped for a reason it does not declare - the
  Python answer to a suite that collapses to "everything skipped" and reports
  green, which is the failure tests/CMakeLists.txt refuses on the C++ side by
  rejecting SUCCEED(). But `pytest tests/test_binfmt.py` must not fail for being
  short of a suite-wide count, so the check STANDS DOWN whenever the collected
  set is not the whole directory, anything was deselected, or nothing was
  EXECUTED at all (`pytest --collect-only` collects everything and reports no
  outcomes, which the floor would otherwise read as "0 passed" - the hardest
  failure it has, on a command that by definition ran nothing). It prints
  "suite floor: NOT CHECKED - <why>". The stand-down is what makes the floor
  undriveable from the failing side by deselection, which is exactly why the
  rule is a named function taking counts (suite_floor_complaints) with
  tests/test_suite_floor.py driving it both ways rather than a block inside the
  hook.
  THE ONE THING THE STAND-DOWN MUST NOT COVER, added at the P2 review on
  2026-09-22 because the first version did cover it: A FILE THAT SKIPS AT
  MODULE LEVEL. `pytest.skip(..., allow_module_level=True)` and a module-scope
  `importorskip` are the commonest spellings of a platform guard, and they
  contribute no items - so on the collected set alone such a file looks exactly
  like one nobody asked for, and standing down for it turned the entire check
  off, green and silent, for the one case it exists to refuse (measured: 158
  passed, 9 skipped, NOT CHECKED, exit 0). A file that produced a SKIP REPORT
  therefore counts as present however few items it contributed, and its reason
  goes through the declared list like any other.
  THREE: AN ABSENT COMMITTED BINARY IS A SKIP AND A GIT LFS POINTER IS AN ERROR.
  They are different states and only one of them is a machine without the data:
  a ~130-byte pointer means the checkout fetched pointers and not objects, and
  the fixtures would sail straight past it (the file EXISTS) into a test that
  reports the container as corrupt. The rule is the root CMakeLists.txt's, down
  to the magic string - size under 4096 AND the "version https://git-lfs" first
  bytes, so a genuinely truncated binary is not mistaken for a missing fetch -
  and the message names the remedy three ways. Driven from both sides in
  test_suite_floor.py, and confirmed once against the real tree by planting a
  pointer over data/processed/photon.bin: 62 errors naming the remedy, where
  before the guard the run got as far as the loader's payload hash.
  WHAT THE JOB DOES NOT COVER, so nobody reads it as more than it is: the TWO
  openmc-dependent files (test_determinism.py and test_neutron_roundtrip.py)
  still skip everywhere, the determinism tests still
  assert a byte-for-byte rebuild only the binaries' own platform can satisfy
  (P4-O1 above; scheduled as plan.txt P5), and macOS and Windows are still
  verified by hand until P3. [AMENDED at P5, 2026-09-23: the determinism
  tests now assert a rebuild ANY platform satisfies - see the next entry. They
  still skip wherever the raw data or openmc is absent, which in CI is
  everywhere.] [AMENDED at P3, 2026-09-24: macOS and Windows x86-64 now have
  the job in both halves - ci.yml's macos-latest and windows-latest, ci-mac.sh
  and ci-windows.bat. Windows on ARM still has no hosted arm, for a wheel
  reason stated at the job, and runs locally only under an emulated x64
  Python. What remains "by hand" is that a session cannot run the Mac and
  Windows halves; see plan.txt P3 for which arms were observed.] [AMENDED at
  P4a, 2026-09-24: the job installs the package's whole dependency set,
  openmc included, on every label, so openmc is no longer a reason anything
  skips in CI. The two rebuild files still skip there, for the raw evaluated
  data alone, which CI never fetches (plan.txt D3).]

* Phase 10 P4 follow-up, 2026-09-25 (THE PIPELINE RUNNERS PREFER THE ACTIVE
  CONDA ENV'S PYTHON TO THE `python3` ON PATH): with PYTHON unset and
  CONDA_PREFIX set, ci-mac.sh and ci-linux.sh run `$CONDA_PREFIX/bin/python`
  and ci-windows.bat `%CONDA_PREFIX%\python.exe`. WHY: on Lucas's Mac, with
  `(nse)` active, `python3` on PATH was Homebrew's 3.14 - a start-up file can
  re-add another Python ahead of the env's - so the job ran an interpreter the
  user had not chosen and refused it. ACCEPTABLE because it only changes the
  DEFAULT: PYTHON= still wins, no env active means the old `python3`, and the
  wrapper still refuses whatever it is handed if it does not match the pins,
  so a wrong env is a refusal with a remedy, never a quiet run. An env with no
  python in it gives the runner's "not found" message. Pinned by nothing but
  this entry and the runners' comments - it is shell in three copies, and the
  one-line report names the interpreter that ran. [AMENDED, P4 review,
  2026-09-25: an ACTIVATED venv (VIRTUAL_ENV) now comes before CONDA_PREFIX.
  conda activates `base` in every shell by default, so CONDA_PREFIX is set
  whether or not the user chose a conda env, and with CONDA_PREFIX first a
  venv activated on top of base ran base's Python instead - reproduced on
  Linux with a 3.13 "base" and a ready .venv: refused, where before this
  follow-up the venv's python3 ran. The order is PYTHON=, then VIRTUAL_ENV,
  then CONDA_PREFIX, then `python3` / `python`.] [AMENDED, second review,
  2026-09-26: with BOTH set, the one activated LAST wins, not the venv. A
  fixed "venv first" broke the mirror case: an editor that auto-activates a
  repo .venv in every terminal (VS Code does; the P3 instructions made one)
  followed by the recipe's `conda activate nse` ran the stale .venv and was
  refused with the recipe just followed. Activating either prepends its
  directory to PATH, so "last" is readable: ci-mac.sh and ci-linux.sh take
  whichever of $VIRTUAL_ENV/bin and $CONDA_PREFIX/bin comes first on PATH
  (the venv if neither is on it); ci-windows.bat runs plain `python`, which
  PATH resolves to the same one. Checked on Linux (ci-mac.sh through a uname
  shim) with a fake 3.11 conda env and the ready .venv in both PATH orders,
  each alone, and under PYTHON=; ci-windows.bat NOT run (no cmd here).]

* Phase 10 P3, 2026-09-24 (A UTF-8 FILE READ UNDER WINDOWS' CODE PAGE DECODES
  SILENTLY INTO THE WRONG TEXT, SO EVERY TEXT READ AND WRITE IN THE PIPELINE
  NAMES ITS ENCODING): Python's text I/O with no `encoding=` uses the LOCALE's
  codec - UTF-8 on Linux and macOS, cp1252 on a stock en-GB/en-US Windows host.
  cp1252 maps almost every byte, so a UTF-8 file does not fail to decode there:
  it decodes into different characters. The committed header
  engine/include/nse/data/atomic_weights.hpp carries a "—" (three UTF-8 bytes)
  on line 3, so under cp1252 test_emit_header read three wrong characters,
  compared unequal, and reported the header STALE with "regenerate" as the
  remedy - a platform difference presented as a data defect, Phase 10 P1's trap
  exactly. The producers had the same accident: `emit-header` on Windows would
  have written that dash as the single byte 0x97 into a header the C++ build
  compiles, and every text write there translates "\n" to CRLF. Found and
  reproduced on Linux before anything ran on Windows, by emulating the code
  page (a glibc CP1252 locale via localedef): 1 failed, then green after the
  fix.
  WHY THE FIX IS AT THE CONTRACT AND NOT IN THE RUNNER: docs/data_format.md
  section 6 already says the manifests are UTF-8, and the code honoured that
  only by accident of locale. So every text READ in tools/data_pipeline - the
  package and its tests - names `encoding="utf-8"`, every text WRITE also names
  `newline="\n"` (generated artefacts are UTF-8 and LF on every platform), and
  the one text-mode subprocess names its encoding. `PYTHONUTF8=1` in the runner
  was ruled out: it would turn the Windows runner green while a Windows
  developer's bare `pytest` stayed red and their `emit-header` still wrote
  cp1252 - the runner masking the defect it exists to find. The wrapper does set
  PYTHONIOENCODING=utf-8, and that is a different thing: it changes how the LOG
  is written to a pipe, not how any data is read.
  NO COMMITTED BYTE MOVED: on Linux the explicit arguments name what the locale
  already supplied; `emit-header` was re-run under both a UTF-8 and the CP1252
  locale and `git diff --exit-code` was clean both times. A Windows checkout with
  core.autocrlf=true still holds the manifests and the header as CRLF in its
  working tree (.gitattributes has no eol rule for *.json/*.hpp/*.txt), which
  is harmless: every reader is text-mode universal newlines, and git normalises
  an LF rewrite back to the same blob (documented behaviour, not yet observed on
  a Windows host).
  PINNED BY tools/data_pipeline/tests/test_text_encoding.py, a STATIC scan,
  because no runtime check can see this on Linux or macOS - both have UTF-8
  locales - and ruff's PLW1514 is preview-only under the pinned 0.16.1. It walks
  every .py under data_pipeline/ and tests/ and names, by file:line, a text
  open/read_text/write_text without `encoding=`, a text write without
  `newline=`, and a text-mode subprocess without `encoding=`. A mode it cannot
  read counts as text (a false positive costs one exemption); the one real
  exemption is cli.py's tarfile.open(..., "r:xz"), keyed by its exact source
  text, and an exemption that stops matching fails. Driven both ways by its own
  cases, and once for real by reverting one site: it named
  tests/test_emit_header.py:33.
  [AMENDED at the P3 review, 2026-09-24: `newline=None` on a write now counts
  as absent, as `encoding=None` already did - it is the os.linesep default,
  i.e. CRLF on Windows, and the scan had accepted it. And the wrapper now
  removes an inherited PYTHONUTF8 from pytest's environment: its docstring
  refused to SET it for the masking reason above, but passed one through from
  the caller's environment, which masks the same way.]

* Phase 10 P5, 2026-09-23 (THE STORED LOGS AND STOPPING VALUES ARE CORRECTLY
  ROUNDED BY CONSTRUCTION, SO A REBUILD ANYWHERE REPRODUCES THE COMMITTED
  BYTES): before P5, photon.bin's and electron.bin's ln columns were np.log's
  answer on the Linux x86-64 box that built them, and electron.bin's derived
  stopping VALUES went through np.log, np.exp, np.interp and np.trapz as well.
  A rebuild on macOS arm64 therefore produced different bytes (P1-D6 above,
  confirmed on Lucas's Mac), and "a pipeline that runs everywhere but produces
  different bytes per platform" is the outcome FW-1 names as worse than the
  problem it solves. Measured on the pre-P5 bytes: 668,905 of photon.bin's
  2,982,944 stored logs, and 53,619 of electron.bin's 256,726, were not the
  correctly rounded log of the value beside them - numpy 1.26.4's SIMD log on
  x86-64 was one ulp out on 83 of the 350 distinct values in lead's incoherent
  table alone, where glibc's scalar log was right on all of them.
  WHAT HAPPENS NOW. Every number a writer stores is defined by a standard
  (tools/data_pipeline/data_pipeline/canonical.py): logs are correctly rounded,
  exps too, lin-lin interpolation is separate IEEE operations in np.interp's
  own form (no FMA can form), and the recoil-spectrum integrals are summed
  EXACTLY in Python integers and rounded once (canonical.exact_sum). That last
  one was math.fsum until the PR #206 review pointed at Python's own caveat:
  on some non-Windows builds fsum's extended-precision additions can
  double-round and change the last bit, so its answer is ultimately the
  host's. It gave identical sums on x86-64, and the electron rebuild still
  reproduces the committed hash, so no byte moved with the fix. The module now
  also STATES its one host assumption - binary64 arithmetic without
  extended-precision intermediates, true of SSE2 and AArch64, the only
  architectures this project builds for, and not of 32-bit x87. Regenerated on 2026-09-23: photon's LINEAR values did not move a
  bit, only 668,905 of its logs (by at most 2 ulp); electron's stopping values
  moved by at most 32 ulp (5.2e-15 relative), from the exp/interp/trapz
  changes, and its logs with them; relaxation.bin, which stores no computed
  value, came out byte-identical; the neutron files were not rebuilt. No
  validation counter moved (XCOM 19607 compared / 0 failed, ESTAR 1749 / 0).
  WHY `decimal` AND NOT A PINNED libm (a correctly-rounded libm such as CORE-MATH
  or CRlibm would give the same bytes): the pipeline must run from a plain
  numpy + stdlib install on three OSes, and `decimal`'s ln/exp are documented
  correctly rounded and implemented in CPython's bundled libmpdec, never the
  host's. A C dependency would reintroduce a build step on exactly the
  platform (Windows) FW-1 Part A is already about.
  WHY THERE IS A FAST PATH, AND WHY IT CANNOT CHANGE A BYTE. `decimal` alone
  costs ~55 us per log (measured on a 20,000-value sample), so ~103 s projected
  over the 1,885,080 distinct values the exact check reads - past the 60 s at
  which P5-O1 said to stop rather than sample. So
  canonical.log is Ziv's two-step: a double-double evaluation built only from
  IEEE +, -, *, / (about 100 bits; worst error measured 2**-103.4 against a
  bound of 2**-80), returned only where a rigorous test proves its bound cannot
  straddle a rounding boundary, and `decimal` for anything it cannot decide.
  Correct rounding has one answer, so the fast path can only decline, never
  disagree: over all 1,885,080 values it matched the decimal path bit for bit
  and never needed it. The decimal path itself escalates 40 -> 80 -> 160 -> 320
  digits under the same exact test and raises rather than guesses, so it does
  not rest on the published worst cases for double-precision log.
  WHAT IT COSTS. Build time: build-epics takes ~64 s here, most of it
  electron's 1,230,852 correctly rounded exps (counted), which have no fast path
  because nothing reads them in the exact check - minutes, twice a year. The
  exact check: ~6 s of an 11.5 s CI suite. And one ongoing obligation, which is
  the point of the guards below: a writer edit that reaches for np.log again
  would quietly make the bytes a property of the machine once more.
  WHERE IT IS PINNED. (a) test_committed_binaries.py asserts every stored log
  in photon.bin and electron.bin EQUALS canonical.log of its linear value, bit
  for bit - exact across hosts, because neither side is a host log; it needs
  no raw data, so it runs in the `pipeline` job, and it was observed RED
  against the pre-P5 bytes naming its first offender. (b)
  test_canonical_arithmetic.py scans every module on the path to a binary
  (every package module not named off it, so a new writer is scanned by
  default) and refuses a host transcendental, np.interp, np.trapz, a floating
  reduction, `**` or `@` outside canonical.py; three flagged sites are exempt by
  exact source text with the reason, and a stale exemption fails. (c)
  test_determinism.py rebuilds photon, electron and relaxation and compares
  payload hashes; it needs raw data and openmc, so it runs on a developer's
  machine, not in CI. P1's tolerant comparisons against the HOST's np.log stay
  exactly as they were: they still hold (worst 2 ulp on macOS arm64 against a
  budget of 4) and they are the ones that say what a host log may be compared
  with.

* Phase 10 P4 design check, 2026-09-24 (EVERY STORED CROSS SECTION IS THE
  HOST C RUNTIME'S strtod OF AN 11-CHARACTER ENDF FIELD - A SECOND HOST
  ASSUMPTION BESIDE canonical.py's, FOUND WHILE DESIGNING P4, NOT YET PINNED BY
  A TEST): the pinned openmc 0.13.3 parses an ENDF-6 float in its compiled
  `openmc/data/endf.c`, which drops the blanks, inserts the missing `e`
  and calls `atof`; the `endf`
  package that openmc 0.15.1 onwards uses does the same in `_records.cpp`
  with `std::atof`. So the linear values in photon.bin, electron.bin and
  relaxation.bin are whatever the building host's `strtod` returns for each
  field, and "a rebuild anywhere reproduces the committed bytes" (the P5
  entry above) quietly assumes every host's strtod is correctly rounded.
  WHY IT IS ACCEPTABLE TODAY: glibc's is, and on this project's data that was
  measured - all 8,976,680 numeric fields of the three EPICS2017 files,
  compiled parser against Python's correctly rounded `float()`, zero bitwise
  differences on Linux x86-64 - and the macOS arm64 rebuild at P5 reproduced
  every EPICS hash, so Apple's libc agreed on every field that reaches a byte.
  The one host not yet seen is Windows' UCRT, and nothing rebuilds there until
  openmc installs there (future_work.txt FW-1 Part A). The neutron libraries
  are unaffected: they are read from HDF5 as binary doubles, never parsed
  from text.
  WHERE IT WILL BE PINNED: plan.txt Phase 10 P4-D4 - an offline corpus test of
  the compiled parser against its own correctly rounded reference, which runs
  wherever openmc is installed, and the Windows rebuild arm V-P10d(d). Until
  P4a lands this entry records an assumption, not a guarded behaviour.
  [PINNED at P4a, 2026-09-24: tools/data_pipeline/tests/test_endf_float_parse.py
  feeds endf's compiled `float_endf` and its reference `py_float_endf` 44
  eleven-column fields - every spelling EPICS2017 uses, the three ENDF
  spellings of one number, both signs and signed zero, EPICS's smallest and
  largest stored magnitudes, values outside Clinger's fast path, eight exact
  halfway cases (1e23 among them) and four near-halfway ones, and the edges of
  binary64 - and requires bit equality. It runs in the `pipeline` job on every
  label, which installs openmc since P4a, and it also asserts that openmc's
  parser IS that compiled function. A Windows install now exists, so the
  Windows rebuild arm is possible; it is Lucas's (V-P10d(d)).
  ONE MORE BEHAVIOUR FOUND WHILE BUILDING THE CORPUS, and stated so nobody
  trips on it: the compiled parser reads EXACTLY 11 characters. Handed a
  12-character string (" 1.234567E+6", or " 2.22507-308") it parses the first
  eleven and returns a different number, where the reference parses the whole
  string. That is the ENDF-6 field contract, and openmc only ever calls it on
  `line[11*j:11*(j+1)]` slices, so no stored value is affected; the corpus test
  asserts every entry is 11 columns so it cannot quietly test the truncation
  instead of the parse.]

* Phase 9 G1 review (validate() must state the ENGINE's preconditions, not an
  approximation of them): the R11/R12/R21 family exists so a run that cannot
  work is refused up front, in the user's terms, rather than throwing out of a
  constructor or a transport step. Three of them were stated inexactly and each
  one let a scenario validate clean and then die at run time.
  (1) electron_f_max was checked against (0, 1] while the ElectronLoop
  constructor demands (0, 1) - f_max = 1 threw std::invalid_argument, and the
  rule's own test bracketed the interval with 0 and 1.5 without ever touching
  the endpoint that was wrong. A boundary is exactly where a mirrored
  precondition drifts, so it now has its own case, together with 0.999 to prove
  the fix moved a boundary rather than tightening the rule.
  (2) The ElectronLoop states the E4 mixed-elastic precondition as a
  CONJUNCTION of three - electron_ms on, the Goudsmit-Saunderson model, and a
  wired ElectronProcessManager - and R21 said only the first. mu_cut above -1
  under the full-sphere Highland model therefore bound a mixed material,
  compiled, and threw std::logic_error out of the first electron step (Highland
  knows nothing of mu_cut, so the hard tail the soft cone leaves behind can
  never be fired). The second arm is now a rule; the THIRD needs none, because
  compile() builds an ElectronProcessManager whenever the run transports
  charged particles - satisfied by construction, which is worth saying in the
  code so the next reader does not add a rule for it.
  THE RULE this leaves behind: when validate() mirrors a precondition stated
  elsewhere, it must mirror the WHOLE of it, comparison operators included, and
  the test must probe the boundary rather than bracket it.

* Phase 9 G1 review (implicit capture without a weight floor never terminates):
  survival biasing multiplies a particle's weight by Sigma_s/Sigma_t at every
  collision and never absorbs it, so the deterministic weight floor is what
  ends the history - "it guarantees termination of the shrinking-weight swarm
  even with roulette off" (WeightControl, transport_loop.hpp). validate()
  accepted weight_cutoff >= 0, and at exactly 0 the comparison `weight <
  weight_cutoff` is never true - not even once the weight has underflowed to
  exactly zero, since 0 < 0 is false. A photon in a medium with a channel that
  does not lower its energy (coherent scattering in lead, which implicit
  capture reaches because absorption no longer kills) then walks FOREVER:
  measured, a SINGLE history of a two-shell cask did not finish in 120 s, where
  the same scenario at 1e-12 finishes instantly. Not a slow run - nse_cli or
  the GUI simply never comes back, which is the worst failure mode in the
  phase. R22 now requires weight_cutoff > 0 whenever implicit_capture is on.
  Low-weight roulette is deliberately NOT accepted as a substitute: it is a
  second switch that may be off, and roulette_survival = 1 - which R16 permits
  - never kills, so "roulette is on" is not the guarantee the floor is. Analog
  runs keep weight 1, the floor never fires, and 0 stays a legitimate "no
  floor" there. G1 is what made this reachable from a text file: before it,
  weight_cutoff was a LoopConfig field only code could set.

* Phase 9 G1 review (a neutron source above the bound data window, and why the
  check is compile()'s and not validate()'s): the NeutronLoop hard-errors on a
  neutron above a material's union-grid ceiling ("source out of window", N2-D6),
  and G1 exposed both energies that can reach it - energy_MeV and
  watt_e_max_MeV - as scenario fields checked only for `> 0`, where the
  pre-G1 harness hard-coded the ceiling at 20 MeV. A mono source above the
  window dies on the first history; a WATT ceiling above it is far worse, because
  the tail above the window is rare - measured, 200 histories at
  watt_e_max_MeV = 40 completed perfectly happily, so a smoke test passes and
  the overnight run dies. compile() now refuses both, naming the energy, the
  ceiling and the material. It is NOT a validate() rule and cannot become one:
  the ceiling is the intersection of the BOUND nuclides' evaluations, so it
  exists only after a bind, and validate() consults the DataSet for
  availability and never for physics. That puts it in the same bucket as a bind
  failure - an exception every caller of compile() already wraps - which is the
  honest place for it rather than a fourth rule set. Equality is fine and is
  what the committed cask relies on: the Watt sampler returns a draw in
  (0, e_max), so e_max itself is never emitted.

* Phase 9 G1 review (electron_s_max = +inf is an engine MODE, and the format
  had quietly removed it): transport_loop.hpp documents "+inf with MS on still
  deflects (unbounded step, not off)". R1 found that an inf s_max validated and
  then failed to read back, and closed it by forbidding the value - diagnosis
  right, half wrong. The reader now admits `inf` for electron_s_max as well as
  the two Class II cuts, so the file carries what the engine has always
  accepted; the round-trip guarantee is unaffected, because the writer emits
  `inf` and the reader takes it for that key, symmetrically. THE RULE: the set
  of keys a file may spell as `inf` is fixed by what the ENGINE accepts, not by
  what is convenient to parse - a knob whose +inf is a real mode and cannot be
  spelled is a capability the format has silently deleted. Stays
  format_version = 1 under section 6's additive rule (an older build reading
  the new spelling fails loudly on S8, quoting the key and the line).

* Phase 9 G1 review (DataSet::bind was all-or-nothing about the CALL, not the
  ARGUMENT): the header promised "a request either binds everything it asked
  for or throws", and bind() asked each availability question immediately
  before the binding it guarded. A photon+neutron request against a DataSet
  with no neutron.bin therefore threw only AFTER the photon binding had been
  written into the caller's Material - a partly bound object handed back
  through an exception. Both callers happened to discard it, which is exactly
  why the discipline had to stop being theirs to remember. Every availability
  question (including the two INDIRECT ones - a declared thermal law, and
  restricted electron thresholds - which name a second library through an
  option rather than by asking for it) is now settled before the first binding
  is applied. The one case that can still leave a partly bound Material is a
  FormatError from a bind that was attempted: the library was there and the
  material is what it could not serve. The header says so now instead of
  claiming more than it delivers.

* Phase 9 G1 review (watt_b_per_MeV = 0 is the pure Maxwellian, and validate()
  used to refuse it): WattSpectrumSource states its preconditions as a > 0,
  e_max > 0 and b >= 0, and that asymmetry is deliberate - at b = 0 the
  closed-form draw loses its shift term and returns the Maxwellian energy w
  directly, which is a standard fission source model. Measured over 100k draws
  at a = 1.025: mean 1.5406 MeV against the analytic Maxwellian 1.5a = 1.5375,
  terminating like any other draw. R8 mirrored the precondition as `> 0`, so a
  Maxwellian scenario validated as invalid and `nse_cli validate` exited 3.
  This is the electron_f_max defect (a mirrored precondition one comparison
  operator out) in the other direction: failing CLOSED, so no sweep for
  "validates and then throws" could find it, and the boundary test bracketed
  the interval from the rejecting side only. THE RULE: mirror the whole
  precondition, and probe the boundary from BOTH sides - the accepting one is
  where a too-tight rule hides. The format spells 0 as an ordinary finite
  double, so nothing about the round trip changes.

* Phase 9 G1 review P3 (a scenario field can be finite, positive, writable and
  still destroy the run, because something downstream DIVIDES by it): three of
  R1-R10 checked their fields one at a time and left the derived quantity
  unchecked, and two of the three failed SILENTLY - no exception, no NaN in the
  report, just wrong numbers with error bars.
  (1) Inline material fractions "need not normalise" only because Material
  normalises them, and both factories divide every entry by the SUM. Two
  entries of 1e308 - each finite, positive and legal per-entry - overflow it,
  and the division that follows yields NaN for every mass fraction and number
  density (atom form) or 0 (weight form). Measured: the shell then behaves as
  VACUUM - a 1 MeV photon run deposited 0 in the inner shell and 1.0 in the
  outer one, energy balance residual 0, so even the per-history audit agrees
  with itself. validate() now requires the sum to be finite; the per-entry
  message still fires alone when an entry is itself bad, so the user gets one
  sentence, not two.
  (2) A pencil beam's direction is NORMALISED by PencilBeam's constructor, so
  the precondition is on the length. The rule tested norm2() > 0, which
  (1e200, 0, 0) passes with norm2() = +inf - and normalised() then divides
  every component by inf and hands the run a ZERO direction. Measured against
  the same scenario with (0, 0, 1): 0.617/0.383 of the source energy in the two
  shells against 0.315/0.685, with no diagnostic anywhere. The rule now tests
  the length at both ends, which also gives the underflow case
  ((1e-200, 0, 0), where normalised() is (inf, nan, nan)) the right sentence
  instead of "must be non-zero" about a direction that is not zero.
  (3) The containment test computed rho as sqrt(x*x + y*y), whose squares
  overflow above |x| ~ 1.3e154, so a FINITE position was reported as "source
  position is not finite" - a false statement always, and inside a large enough
  geometry a false rejection. std::hypot states the same rule without the
  intermediate, finiteness is now asked of the components (which is what
  representability means), and a rho that genuinely overflows is still larger
  than any finite radius, so it is reported as "not strictly inside" - which is
  true. The widened acceptance was checked against the round-trip guarantee:
  position (1e200, -3.25e154, 7) inside a 1e300 cm shell writes and reads back
  bit-identically.
  THE RULE this leaves behind: a per-field range check is not a precondition
  check when the engine consumes a DERIVED quantity - a sum, a length, a
  normalised component. Find the division and check what it divides by.

* Phase 9 G1 review P3 (strict increase does not guarantee a volume, so
  validate() checks the volumes themselves - R23): R3 requires radii and half
  heights to increase strictly outward "so every shell has a positive volume"
  (docs/scenario_format.md 3.2), and in binary64 that clause was not true at
  either end of the range.
  OVERFLOW: pi*r^2*2h overflows to +inf just above r = 1e102 - the product
  goes long before r^2 does - so the innermost cell volume was inf and every
  shell outside it was inf - inf = -nan. TrackLengthTally's "volume must be
  > 0" was the ONLY volume check in the seam, so a run with the flux tallies
  off compiled CLEAN and carried NaN volumes into the report (measured at
  r = 1e150 with deposition only; the same scenario with the photon flux tally
  on threw).
  UNDERFLOW: pi*r^2*2h underflows to 0 just below r = 1e-108, and so does the
  DIFFERENCE between two shells whose volumes are denormal and one ULP apart -
  measured, r = 5e-108 with the next representable radius and half height
  outside it gives an outer shell of volume exactly 0, with R3 perfectly
  satisfied. That arm threw out of TrackLengthTally, naming no shell.
  Both are now one validate() rule: every shell volume must be finite and
  greater than 0, checked against shell_volumes() - the same function compile()
  fills RunSetup::cell_volumes() from, so the rule and the run cannot disagree
  about a shell's volume, and the formula has exactly one home. The rule fires
  only when R3 has already passed, so a NaN radius still earns one message
  rather than a derived second one. A denormal-but-positive volume (r = 1e-108,
  v = 4.9e-324 cm^3) is ACCEPTED: the rule is "greater than 0", not "large
  enough to be comfortable". The bounds are far outside any shielding geometry
  - a 1e102 cm cylinder dwarfs the observable universe - so this guards
  arithmetic rather than restricting modelling.
  CORRECTION IN PLACE (the R4/R6 precedent): the P3 entry above says the
  position rule's hypot fix WIDENED what validate() accepts, and that the
  widening was checked against the round-trip guarantee. Both were true when
  written, and the widening is now unreachable: x*x and r*r overflow at the
  same 1.34e154, so any geometry large enough to contain a position whose rho
  overflows has an infinite volume and R23 refuses it. What survives of that
  fix is the sentence the user is shown - a position outside an ordinary
  geometry now reports "not strictly inside" instead of the false "not finite"
  - which is what its test pins.

* Phase 9 G1 review P4 (relaxation data is a THRESHOLD question, and validate()
  used to make it a COUPLING one): R15 said `coupling = coupled` needs
  electron.bin AND relaxation.bin. The second half refused an engine mode.
  Relaxation data has exactly two consumers - the photoelectric cascade, which
  has its own rule, and the Class II hard-ionisation channel, which exists only
  under RESTRICTED thresholds. At the default w_cut = k_cut = +inf,
  Material::bind_electron ignores the relaxation pointer entirely ("thresholds
  = +inf ignores relaxation and reproduces the E1 tables exactly") and
  electron_sigma_hard_ionisation is 0 everywhere, so HardIonisationProcess is
  never sampled and its null pointer never dereferenced. DataSet::bind states
  the real precondition itself (thresholds.restricted() && !relaxation_), and
  validate() already mirrored that one rule above. Measured: a coupled run with
  the cascade off and unrestricted thresholds is BIT-IDENTICAL against a
  DataSet with relaxation.bin and one without it, and docs/scenario_format.md's
  key table never asked for the file either - it names relaxation.bin on
  photon_cascade and nowhere else, so the SPEC was right and the code was the
  suspect (C1's rule). The first half was merely redundant: coupled implies
  transports_electrons(), so a coupled run with no electron.bin earned two
  sentences about one missing file - as did an electron or positron SOURCE,
  which reached the same predicate through R9. Both extra arms are gone; the
  electron-transport rule that covers every case that reaches it is what says
  it now. THE RULE this leaves behind: a rule keyed on a MODE ("coupled") when
  the engine's precondition is keyed on a VALUE ("a finite threshold") is a
  guess, and it can be too tight as easily as too loose - fails CLOSED, which
  no "validates and then throws" sweep can find.

* Phase 9 G1 review P4 (a scenario energy against the window of the data
  actually bound - one question per end, answered by the tightest library):
  compile() step 2b refused a neutron source above the bound neutron ceiling
  and nothing else, and the other three arms of the same question were
  reachable, silent about which knob to change, or both.
  THE FLOOR. The transport loops terminate a particle at or below
  energy_cutoff_MeV and look its cross sections up otherwise, so a cutoff
  below a bound grid's floor leaves a band in which a particle is alive and
  has nothing to look up. For ELECTRONS it is immediate and deterministic -
  the ElectronLoop evaluates electron_restricted_range(energy_cutoff) on its
  first step, so `energy_cutoff_MeV = 1e-5` with coupling = coupled dies on
  history 1 with "Material 'Water': electron energy 0.000010 MeV outside
  stopping-table coverage", naming neither the knob nor the value to use. For
  PHOTONS it is rare and therefore worse: a 20-history probe at a cutoff of
  5e-324 never entered the band, because absorption dominates long before
  100 eV, so a short run passes and a long one dies on an unlucky fluorescence
  photon. The committed libraries floor at 1e-4 MeV against a default cutoff
  of 1e-3 - one decade of headroom, and "be more accurate" is exactly the edit
  that spends it.
  THE CEILING. Measured per element and per process table over all eight
  presets: the photon window tops out around 100.1-101.2 MeV (the
  photoelectric table is the binding one), the electron window at 106-125, the
  neutron window at 20-150. The photon ceiling is asked of EVERY source, not
  of photon sources, because a photon can be born carrying as much energy as
  its parent - and the gap that proves it is real: water's electron window
  reaches 106.4 MeV and its photon window 101.2, so a 105 MeV electron source
  passes the electron check and then dies, measured, on "xs table (z=1,
  table=1): energy 104.321903 MeV outside table coverage [0.000098,
  103.216709]" - a hard bremsstrahlung photon just below its parent's energy.
  That arm needs a finite electron_k_cut (the Class II mode, where radiative
  loss becomes a discrete photon); at the default +inf no photon is created
  and the same run completes, which is why the rule is on the SOURCE energy
  rather than on a switch.
  THE SHAPE OF THE FIX matters as much as its content. Three checks in source
  order would RACE: the photon window is tighter than the electron one at both
  ends for the committed libraries, so an electron check running second could
  never fire and a test for it would pass on the photon message - a rule that
  cannot fire and a test that pins the wrong thing, both invisible. 2b
  therefore asks each question ONCE over every library the run binds and
  answers with the tightest bound, naming the library and material that set
  it. The electron arms are kept although they are currently shadowed, because
  a window is a property of the DATA and a regenerated library can move either
  end; test_run_setup.cpp pins WHICH window is tighter, so the shadowing
  cannot change unnoticed.
  WHICH LIBRARY APPLIES WHERE: photon at both ends, always (every run
  photon-binds, since secondary photons ride the shared stack from every
  species); electron at the floor when charged particles are transported and
  at the ceiling for an electron/positron source; neutron at the ceiling only,
  for a neutron source - the NeutronLoop has no E_cut, because thermal
  neutrons ARE the signal, so it floors on the data window itself.
  Equality is inside the window at both ends, which the committed cask relies
  on. None of this can be a validate() rule, for the reason the neutron arm
  already carried: a window exists only once a Material is bound, and
  validate() consults the DataSet for availability and never for physics.
  Material::photon_e_min/photon_e_max are new and their asymmetry is this
  register's business too: the FLOOR excludes the threshold tables (pair
  production starts at 2.09 MeV and is 0 below, not an error - the
  threshold-below-coverage policy), or the window would claim water is
  unusable below 2 MeV; the CEILING includes them, because above a table's top
  there is no such exemption.

* Phase 9 G1 review P4 (electron_f_max and electron_s_max are COST knobs with
  no lower bound, and the bottom of the range does not terminate): both are
  accuracy/performance knobs whose step count scales as 1/knob, and validate()
  mirrors the ElectronLoop's precondition on f_max exactly - (0, 1) - which
  admits values that cannot finish. Measured on a 0.5 MeV electron in a 1 cm
  water cylinder, 3 histories: f_max = 0.05 (the default) is instant, 1e-6
  takes 8.2 s, 1e-16 does not finish in 40 s. Below 2^-54 it cannot advance AT
  ALL: 1 - f_max rounds to exactly 1, so the step length is exactly 0 and the
  loop makes no progress on any hardware. The same continuum holds for
  electron_s_max with MS on (denormal s_max: no history in 40 s). NOT refused,
  and the reasoning is worth keeping: there is no non-arbitrary threshold to
  refuse at. The provable one (1 - f_max < 1) still admits 1e-16, which needs
  ~1e16 steps per history, so a rule there would give false comfort rather than
  protection; and asking for 1e16 steps is the same kind of request as asking
  for 1e19 histories, which nothing refuses either. Contrast R22, which IS
  refused: weight_cutoff = 0 does not terminate at ANY value of the knob, so
  there the boundary is a property of the arithmetic and not of the user's
  patience.

* Phase 9 G1 review P4 (electron_mu_cut has a data-dependent ceiling that
  validate() cannot state): R21 admits mu_cut anywhere in [-1, 1) once
  electron_ms and the Goudsmit-Saunderson model are on, and the soft cone
  [mu_cut, 1] is built from the bound elements' angular pdfs. Above about
  1 - 1e-6 that cone has no mass on the committed EEDL grids and bind_electron
  refuses the material: "Material 'Water': elastic angular pdf of Z=1 has no
  soft-cone mass above mu_cut". Measured over all eight presets, the boundary
  is identical: 0.99999 binds, 0.999999 does not. This is the data-window
  bucket, not the rule-set one - the threshold is a property of the bound
  angular data, so validate() (which consults the DataSet for availability and
  never for physics) cannot ask it, and the refusal is a compile()-time
  exception every caller already wraps. The threshold is not arbitrary: EEDL
  cuts every id 11 angular row at mu = 0.999999, which the E4 review already
  pinned from the data side ("Material MS: mu_cut at or above the angular
  support cut is a FormatError", test_material_scattering.cpp) - P4 only
  measured where a SCENARIO meets it. The message names the material, the
  element and the knob, and mu_cut that close to 1 is a split cosine of
  0.0008 degrees, so nothing is done about it beyond writing it down.

* Phase 9 G1 review P5 (a compiled RunSetup is re-runnable, and a second run
  REPLAYS rather than continues): the tally objects live in the RunSetup's
  TallySet, so calling make_simulation(setup).run(n) twice scores into the
  SAME accumulators. Two things are true at once and only their combination
  surprises. run(n) is deterministic from history 0 by construction (the
  project's per-history substream rule, CLAUDE.md), so the second call
  transports the identical n histories; and a tally accumulates, so its
  MomentAccumulator count grows. The means therefore do not move - the flux
  and the folded dose are bit-identical pass to pass - but the relative error
  falls as 1/sqrt(passes) on no new information at all. Measured on a
  200-history two-shell photon run: R = 0.0856, 0.0605, 0.0493 over three
  passes (exactly sqrt(2) and sqrt(3)), with the flux unmoved at
  2.3270707187554e-4 and the dose at 2.67755604303582e-3. The RunResult is
  per-CALL, so after a second pass a report pairs a cumulative flux with a
  last-call energy audit.
  NOTHING TODAY DOES THIS. nse_cli runs a setup exactly once and exits; the
  app compiles a RunSetup and never runs it; the one test that runs a setup
  twice (test_run_setup.cpp, "two setups stay alive and independent") asserts
  only that both scored. So this is written down rather than changed: fixing
  it means either advancing the history offset per call (which moves every
  RNG stream, and G1 is allowed exactly one physics change, C4) or giving
  TallySet a reset/clone_empty - and clone_empty is already G2's, where the
  chunked reduction has to answer "what is one run" properly anyway. G2 and
  G5 are the two that will meet it: a GUI Run button wired to one long-lived
  RunSetup is precisely the shape that manufactures the error bar above.
  Pinned by test ("a second run on the same RunSetup replays and accumulates")
  so that whichever way G2 resolves it, it is resolved deliberately.

* Phase 9 G1 review P6 (what a `double` in a .nse file is, decided by the
  format rather than by the host's standard library): the reader checks a real
  against the format's own grammar (docs/scenario_format.md 1.1) and makes its
  own range decision, instead of forwarding whatever `istringstream >> double`
  accepts. Both halves of that delegation were measured to differ between
  standard libraries, with the same source, on the same machine.
  (1) GRAMMAR: libc++'s num_get accepts a C99 hex float, so `energy_MeV = 0x10`
  read as 16 MeV there and was refused under libstdc++ - a silent misread on
  one platform, from a file that is legal on neither. (2) RANGE: POSIX leaves it to
  the C library whether a SUBNORMAL strtod result sets ERANGE ("may"), glibc
  does, and libc++ forwards every ERANGE as a stream failure where libstdc++
  forwards only overflow, so `weight_cutoff = 1e-320` - finite, accepted by
  validate(), written verbatim by the writer at 17 digits - was a hard
  "expected a number" under libc++ and a subnormal under libstdc++ (measured
  with libc++ 18 on glibc; whether Darwin's own libc sets ERANGE for subnormals
  was NOT measured, so the macOS half of this one is inferred where the hex
  half above is not - that one is libc++'s grammar and needs no libc at all).
  The second is worse than it looks: it breaks section 5's reverse round-trip
  guarantee on that platform for a scenario the guarantee covers. The decided behaviour, now identical on both: the documented decimal
  grammar and nothing else; a magnitude above about 1.8e308 is a hard error
  naming the range (not "expected a number" - it IS a number, and the integer
  path already says "does not fit in 64 bits"), and a magnitude that rounds all
  the way to zero (below about 4.9e-324) is a hard error for the symmetric
  reason: it is not the number that was written, it is the total loss of it,
  and a file that means zero spells it `0`. There is no chosen threshold at
  either end - both are the point where the value stops existing - and
  ordinary rounding is untouched in between, subnormals included: 1e-320 loads
  as the tiny real value it is, exactly as 0.1 loads as the nearest double to
  0.1. The boundary is exact and was driven at the ulp: half the smallest
  subnormal rounds UP to it and loads, one ulp less rounds to zero and is
  refused, identically under both standard libraries.
    CORRECTED HERE FROM THIS ENTRY'S FIRST VERSION, which had the reader accept
    an underflow as 0 and documented where those zeros went (13 keys refuse a
    0, and the four that accept it - watt_b_per_MeV = 0 the pure Maxwellian,
    electron_mu_cut = 0 an ordinary split cosine, a vec3 component, and
    weight_cutoff = 0 meaning "no floor" - accept it as a documented mode).
    That survey stands and is why the old behaviour was defensible; it is not
    why it was right. The owner's call, and the better rule: if zero is what is
    meant, zero is what is written, so the reader no longer substitutes one.
    Refusing costs nothing elsewhere - a nonzero double always prints as at
    least 4.9e-324, so the writer can never emit a token this rule rejects and
    section 5's round trip is untouched.
  Pinned by three TEST_CASEs in tests/engine/sim/test_scenario_io.cpp (the
  grammar, the large end, the small end); note that on a libstdc++ host the hex
  and subnormal cases pass with or without the fix, so the mac CI leg is what
  actually enforces those two - the range cases at both ends fail everywhere if
  the rule is wrong, because the reader reads the magnitude off the token.

* Phase 9 G1 review P7 (a canonical file has no trailing whitespace, because
  the tools that touch a file are part of its round trip): a key whose value is
  empty is written `key =`, not `key = `. The reader trims a value either way,
  so this changes nothing about what a file MEANS - it is about everything else
  that edits one. `git apply --whitespace=fix` is what `git am` does by
  default, `git diff --check` reports a trailing space as an error, and editors
  strip them on save; any of those silently rewrites a canonical file, and
  section 5's byte-exact guarantee then fails through an edit nobody made.
  examples/cask.nse carried exactly two such lines - the disabled electron
  tally's empty `edges_MeV` and `dose_table` - and CI compares that file to
  `nse_cli print` byte for byte, so the repo's own gate was one whitespace-
  stripping tool away from red for a reason that has nothing to do with the
  engine. The committed file was regenerated; no number in it moved (only the
  two trailing spaces are gone, which `git diff` shows in full).
  A file written by an older build, or one padded by hand, still LOADS - the
  reader trims - so this is a change to what the writer emits, not to what the
  format accepts. What it costs is that such a file is no longer a byte fixed
  point of the writer: it satisfies only the weaker
  read(write(read(f))) == write(read(f)) that section 5 already grants
  hand-written files, and running `print` over it makes it canonical again.

* Phase 9 G1 review P8 (an out-of-range cell is answered, not diagnosed):
  sim::fold_cell_dose takes a raw `std::size_t cell` and feeds it straight to
  TrackLengthTally::region_flux, which indexes unchecked vectors - so a cell at
  or past cell_volumes().size() read past the tally's storage and reported
  `available = true` with a dose folded from whatever followed it in memory
  (measured: available = 1 with value = 0 in a Release build, and value = NaN
  in a Debug one - the two shapes a garbage read takes, neither of them a
  refusal). It now returns `available = false`, joining the two things the
  function already declines rather than throws on. Declining is the right shape
  here rather than an exception because `cell` is the CALLER's index, not a
  scenario problem - a stale selection in a panel, a loop bound off by one -
  and report.hpp promises the function cannot throw for a scenario that
  compiled. Reachable today only by asking for a cell that does not exist; the
  reach that matters is G5, where a Results panel folds the dose for the cell
  the user has selected and a scenario reload can shorten the list under it.

* Phase 9 G1 review P8 (a run of no histories has no per-history rate): the
  text summary's "N ms/history" annotation divided the wall clock by
  `histories == 0 ? 1 : histories`. That avoids the 0/0 but prints the whole
  wall clock as a per-history figure - a number the run did not measure,
  formatted exactly like one it did. The annotation is now omitted entirely
  when `histories` is zero, and the substitution is gone. A RunResult with zero
  histories cannot come from a scenario (R1 requires at least one history), so
  this is reachable only through a hand-built RunResult - which is what G2's
  chunked reduction and G5's Run button both assemble.

* Phase 9 G1 review P8 (a CSV field is quoted for every byte the format
  reserves, not just the ones reachable today): report.cpp's csv_field quoted
  on `,` and `"`. RFC 4180 also reserves CR and LF, and the reason neither can
  arrive is R2 - labels and inline material names must be printable ASCII -
  which is three seams away from the writer. Were that relaxed, a label with a
  newline would not throw; it would split one CSV row into two and a consumer
  would read a broken file as a good one. The quoting set is now the format's
  full set, so the property holds by construction (the P2-2 precedent), and the
  pairing is pinned from the reachable side by test_report.cpp's refusal
  section, which requires validate() to reject a label and an inline material
  name containing CR, LF, a tab or a non-ASCII byte.
  Correcting a claim in the same file while widening it: the comment said the
  material column was engine-controlled and only the label could need quoting.
  A shell with an INLINE composition names its own material, so both columns
  are user text. The code was already right - both go through csv_field - and
  only the comment was wrong, but it was the comment a reader would have
  trusted when adding a third column.

* Phase 9 G1 review P8 (a locale test proves nothing about a writer whose
  numbers are too small to group): the fix recorded above - "report.cpp now
  shares that guard and every public writer opens with it" - was true, and its
  test pinned two of the six writers. Under the realistic "\3" grouping the
  smallest integer that groups is 1000, and only write_summary_csv and
  write_run_summary print one that large (the history count); the other four
  print cell and bin indices, which in examples/cask.nse run to 5 and 19.
  MEASURED: with the ImbueClassic deleted from write_cell_table,
  write_spectrum, write_spectrum_csv AND write_deposition_csv at once, the full
  suite was 422/422 green. The guards were correct; the coverage was not, which
  is the more dangerous half - a later edit could have removed any of the four
  and CI would have agreed. The new case drives all six writers under a locale
  that groups EVERY digit, over a scenario with eleven cells and a twenty-bin
  grid, so an index of 11 comes out "1.1" and splits a field exactly as
  "1.234.567" did. Deleting any one of the six guards now makes it red, checked
  one at a time.

* Phase 9 G1 review P9 (a flag needs a value that LOOKS like one): nse_cli
  refuses `--csv`, `--data-dir`, `--histories` and `--seed` when the next
  argument is empty or begins with `-`, and names the token it refused. Both
  arms used to be taken as the value: `--csv ""` ran the scenario, wrote no CSV
  and said nothing, `--data-dir ""` fell through to the compile-time default,
  and `--csv --quiet` created a directory named "--quiet" while silently
  dropping --quiet. The refusal is the same call the tool makes on --data-dir
  for `print` - accepted-and-refused beats ignored. (It was --threads that this
  cited when it was written; G2c turned that one into a flag that does
  something, so the example moved and the rule did not. --threads and --chunk
  are in the list of flags this entry is about, both of them refusing an empty
  value and a following option the same way.) The cost is that a path genuinely
  beginning with `-` needs the `./-name` spelling, which is the universal
  convention and is documented in README. An empty NSE_DATA_DIR still means the
  empty path (relative to the working directory), because an environment
  variable set to "" is a deliberate setting rather than a typo at the prompt;
  the app resolves its own `--data-dir` by pointer and so still accepts an
  empty one - that divergence is app-side and left to P10.

* Phase 9 G1 review P9 (a scenario the reader rejects exits 1, not 3): nse_cli
  returns 1 for a file it cannot read OR cannot parse, and 3 only for one that
  parses and then fails validate(). It reads as a split down the middle of "the
  scenario is unusable", and it is deliberate: syntax and semantics are one
  rule set each with no overlap (scenario_io.hpp), ScenarioSyntaxError carries
  no flag distinguishing "cannot open" from "malformed" - line 0 is used for
  both - and manufacturing one in the CLI would put the reader's I/O rule in
  two places, which is the defect the no-overlap rule exists to prevent. Only
  the semantic arm has a LIST of problems to print, which is what exit 3
  announces. The exit-code table in main.cpp, the usage text and README now say
  this in the user's terms instead of calling a malformed file an "I/O
  failure".

* Phase 9 G1 review P9 (committed scenarios are LF on every platform, by
  attribute): .gitattributes pins `*.nse text eol=lf`, the mirror of the
  `*.bat text eol=crlf` rule cmd.exe needs. Canonical form is LF
  (docs/scenario_format.md 5), `nse_cli print` writes LF through a binary-mode
  stdout on Windows (G1-O5), and both CI and a committed test compare those
  bytes against the checked-out file - so the checkout has to be LF too. Git
  for Windows defaults to core.autocrlf=true, as does the GitHub
  windows-latest runner; MEASURED, a clone of this repo with that setting gave
  examples/cask.nse 101 CR bytes, which made `nse_cli print | diff` differ at
  byte 19 and turned the "byte-exact fixed point of the writer" test red. The
  committed BINARIES need no rule: git's own heuristic classifies
  data/processed/*.bin as binary on the NUL bytes and leaves them alone
  (checked - the SHA256 of photon.bin and neutron.bin is identical either way).

* Phase 9 G1 review P10 (--frames refuses a number it cannot represent):
  nse_app's --frames now rejects a value that overflows a long, one it cannot
  read at all, and one with a trailing tail, instead of taking strtol's
  substituted LONG_MAX or its 0. It reads as strict for a display flag, and it
  is deliberate: --frames is the headless smoke hook - the ONE thing that makes
  the app terminate in CI - so an accepted-but-wrong count is not a red job but
  a job that runs until GitHub's six-hour limit. MEASURED: before the fix,
  `nse_app --frames 99999999999999999999` was still rendering when a 60 s cap
  killed it. The rule is the scenario reader's, applied to argv: a number the
  type cannot hold is an error, not a silent substitution. `--frames 0` still
  renders nothing and exits 0, which is a legitimate "does it start" check.

* Phase 9 G1 review P10 (the app's empty flag values are accepted, unlike the
  CLI's): `nse_app --data-dir ""` and `--scenario ""` are taken as the empty
  path, where `nse_cli --data-dir ""` is refused (P9-3). The divergence is
  deliberate and is one of spelling, not of silence: the app is non-fatal by
  contract, so an unusable path becomes a reported error the user reads -
  "processed/photon.bin: open: No such file or directory" on stderr and in the
  Attenuation panel - whereas the CLI's `--csv ""` produced no message at all,
  which is what made it a defect there. A flag given with NO value at all is
  refused by both (the app falls through its `i + 1 < argc` guard to usage,
  exit 2).

* Phase 9 G1 review P10, updated in GUI Overhaul Part 4 (`D-006`): previously
  the app built no font and relied on ImGui's default atlas
  (`GetGlyphRangesDefault()`, `0x20-0xFF`), so any character above Latin-1
  rendered as the fallback glyph and `app/src/` strings were kept strictly
  ASCII (`grep -rnP '"[^"]*[^\x00-\x7F]' app/src/`). Since `D-006`,
  `app/src/ui/theme.{hpp,cpp}` bundles `Inter-Regular.ttf`,
  `Inter-SemiBold.ttf`, and `JetBrainsMono-Regular.ttf` (OFL-1.1, copied beside
  `nse_app` under `assets/fonts/`, with `NSE_ASSETS_DIR` and `app/assets/fonts`
  fallbacks). Because ImGui `v1.92.8-docking` + `imgui_impl_opengl3` sets
  `ImGuiBackendFlags_RendererHasTextures`, `AddFontFromFileTTF` loads glyphs
  dynamically on demand (covering Latin and scientific/typographic Unicode
  characters present in Inter / JetBrains Mono without static `GlyphRanges`
  tables) and rasterises crisply at Retina/HiDPI density via
  `io.DisplayFramebufferScale` (macOS/Wayland) or `style.FontScaleDpi` +
  `ScaleAllSizes` (Windows/X11) while keeping logical ImGui coordinates intact
  for `ViewportPanel` FBO sizing and click picking. Font loading uses
  `ImFontFlags_NoLoadError` and falls back to `io.Fonts->AddFontDefault()` if
  any font file is missing or unreadable (for example in bare test contexts such
  as `nse_viewport_checks` that do not load assets); in that fallback mode,
  glyph coverage drops back to ImGui's built-in font range, so critical
  diagnostics (`Nuclear data unavailable`, etc.) remain ASCII-safe.

* Phase 9 G1 review P10 (xvfb-run merges the app's stderr into stdout): a
  headless run of nse_app under `xvfb-run` shows the non-fatal "scenario: ..."
  line on STDOUT, which looks like a stream-split defect and is not -
  /usr/bin/xvfb-run's last line runs the command as `"$@" 2>&1`. Verified by
  running with no DISPLAY and no wrapper, where the line is on stderr and
  stdout is empty. Recorded because every headless probe of this app hits it.

* Phase 9 G1 review P10 (the Attenuation panel's clamp is inside every window,
  with 0.12% to spare): the panel clamps its energy control to 1 keV..100 MeV
  so a slider drag can never ask for an out-of-window cross-section, and a
  lookup outside the window throws - from inside the frame loop, into main()'s
  catch, exiting the app. MEASURED over all eight bound presets: every photon
  window is [1e-4, X] MeV with X in {100.122 (Concrete), 100.140 (Iron,
  Steel), 100.576 (Air, Borated resin), 100.627 (Lead), 100.649 (Aluminium),
  101.158 (Water)}, and mu_rho_total at both clamp endpoints throws for none.
  So the guard is correct - but the smallest margin is 122 keV, and a preset
  whose evaluated data stopped at or below 100 MeV would silently put the
  clamp's upper endpoint outside the window. Recorded as a standing constraint
  on the catalogue rather than fixed: any composition added to
  nse::data::presets must reach at least 100 MeV, or the panel's clamp has to
  come down with it.

* Phase 9 G1 review P9 addendum (one spelling of the CLI checks per runner,
  called twice): every CI definition now runs validate / byte-exact print /
  a 20-history run in BOTH build-test and engine-headless, matching ci.yml.
  build-test is the only job that exists on macOS and Windows, and the byte
  comparison is there for those platforms; engine-headless is the
  NSE_BUILD_APP=OFF proof. The duplication on a Linux box is deliberate - the
  contract is that each runner reproduces the ci.yml job of the same name, so
  `scripts\ci-windows.bat build-test` has to reproduce what windows-latest
  build-test does. Each runner holds ONE definition of the three checks
  (run_cli_checks in the three shell scripts, a :cli_checks subroutine taking
  the build tree in the batch file) and calls it from both jobs, because the
  divergence this replaces was created by editing one copy of five.

* CI-mac triage (the stdout-write-failure path is uncovered where /dev/full is
  absent): the two `nse_cli ... > /dev/full` process cases that pin "a failed
  write to stdout is exit 1, not success" were registered under `if(UNIX)`,
  on the belief that /dev/full is POSIX. It is not - it is a Linux device.
  macOS has none, and its /dev is a devfs that will not accept a created file
  either, so the two cases did not skip there: execute_process could not open
  the OUTPUT_FILE, nse_cli never ran, and RESULT_VARIABLE came back as "No such
  file or directory" instead of an exit code, which the case read as the wrong
  exit status. They are now gated on `EXISTS "/dev/full"`. What remains
  platform-bound is only the DEVICE, not the rule: the policy those cases were
  really about moved into cli/src/cli_io.cpp, where a streambuf that refuses to
  sync exercises it on every platform with no device at all (tests/cli/
  test_cli_io.cpp). The /dev/full cases stay for the other half - that main()
  routes each command's exit through that function - so on macOS and Windows
  what is uncovered is the WIRING, not the verdict. Reaching the wiring needs a
  descriptor that accepts the open and fails every write, and neither platform
  offers one a test may rely on. What still catches a truncated stdout there is
  ci-windows.bat's `fc /b` on the redirected `print` (and the `diff -` in the
  mac/linux runners' run_cli_checks): those compare bytes, so a short write
  fails the job even though the exit code is the thing that went unchecked.

* CI-mac triage (an empty argument never needed a shell): the three `<EMPTY>`
  process cases - `--csv ""`, `--data-dir ""`, `--frames ""` - were routed
  through `/bin/sh -c` and registered `if(UNIX)`, on the reading that "CMake
  cannot hand an EMPTY argument to a child process at all". What actually drops
  an empty argument is unquoted LIST EXPANSION; execute_process passes a
  literal empty argument through perfectly well. run_process_case.cmake now
  spells every argument as its own bracket literal in a generated script and
  include()s it, so the results land in the same scope with no second process,
  and all three cases run on Windows too. Recorded because the misreading is an
  easy one to repeat: the constraint is real, it is just a constraint on lists.

* Windows first-run triage (a configure warning that is cheaper to keep than to
  silence): every `cmake -B ... -DCMAKE_BUILD_TYPE=<cfg>` on Windows prints
  "Manually-specified variables were not used by the project:
  CMAKE_BUILD_TYPE". Visual Studio is a MULTI-CONFIG generator, so the
  configuration is chosen at build and test time (`--build --config`,
  `ctest -C`) and the configure-time variable genuinely does nothing there.
  It is not dead, though: the same command line is what Linux and macOS use,
  where their single-config generators need exactly that variable, and ci.yml
  runs one configure step across all three OSes for each job. Removing the flag
  breaks two platforms; making it conditional turns one command line into
  three, in ci.yml AND in each runner that has to reproduce it, to remove a
  cosmetic line of output. So it stays and is written down here instead.
  Pinned by nothing, deliberately - there is no behaviour to pin, only a
  message - which is why the reason lives in this file.

* Windows first-run triage (MSVC sees a warning class the other two legs
  cannot): the first real run of `scripts\ci-windows.bat` failed build-test in
  the compile, on 27 C4244 narrowing warnings plus one C4996 on std::getenv,
  all under /W4 and all promoted by the /WX the job applies. None was a defect:
  the C4244s were test-only, from NsdbBuilder taking table ids as `uint16_t`
  while every id helper and DataLibrary's own query API hand out `int` (ids are
  1-11, 101, 201 - nothing was ever truncated), and the C4996 is MSVC
  deprecating a standard function. Both are FIXED rather than suppressed
  (tests/engine/data/nsdb_builder.hpp takes `int` and narrows once, checked;
  the getenv site now uses the same local pragma as app/ and cli/). Recorded
  because of what it says about coverage: the GCC/Clang equivalent of C4244 is
  -Wconversion, which is not in `nse_warnings`, so no Linux or macOS leg can
  report this class at all. The Windows leg is the only place it can surface,
  which is the argument for having one - and it surfaced 28 of them the first
  time it ran.

* Windows first-run triage (a line-ending pin protects the next checkout, not
  the current one): .gitattributes pins *.sh to LF so a Windows checkout cannot
  hand the Linux container a script bash refuses to parse. That is correct and
  is staying, but it is weaker than it looks and the weakness is inherent to
  git: an attribute is applied when a file is CHECKED OUT, so a clone that
  predates the pin keeps its CRLF copies of every file no later commit happened
  to rewrite. The first container run from Windows demonstrated it exactly -
  ci-linux-docker.sh had just been rewritten on that branch and was LF, so four
  jobs ran green; format.sh had not, so `lint` died on
  `/usr/bin/env: 'bash\r': No such file or directory` after eight minutes. The
  residue is handled rather than pinned away, because there is nothing to pin:
  the container entry greps scripts/*.sh for CR before starting any job and
  prints the one-time refresh (`Remove-Item scripts\*.sh; git checkout --
  scripts`, which commits nothing - the files are already LF in git). Deleting
  first is load-bearing: an intact CRLF copy looks UNMODIFIED to git, its own
  copy already matching once the CRLF is stripped on read, so a plain
  `git checkout --` finds nothing to restore. Recorded because
  the general shape recurs: a .gitattributes change is not retroactive, and
  anything relying on one needs either a guard or a documented refresh.
  IT RECURRED, one file type over, and the same three answers were applied:
  the `lint` job starts scripts/lint/*.py BY PATH, so a CR rides the shebang and
  `env: 'python3\r'` is as unstartable as `bash\r` (CPython itself reads CRLF
  source quite happily - nothing gets that far). *.py is now pinned to LF, the
  container's grep covers scripts/lint/*.py as well as scripts/*.sh, and the two
  scripts/thread-safety-docker front ends - which do not go through that grep,
  being the route a Mac or Windows host takes straight into the image - start
  the checker as `python3 <path>` instead, which is also what
  check_thread_safety_all.py already did for its own three drivers.

* Third-party deprecation warnings in the GUI dependencies are expected and are
  not suppressed. ImGui and ImPlot are compiled as our own wrapper targets
  (cmake/imgui.cmake, cmake/implot.cmake) but deliberately WITHOUT
  nse_warnings, which carries -Wall -Wextra and CI's -Werror and is for our
  code only. They therefore build with the toolchain's defaults, and GCC's
  C++20 -Wdeprecated-enum-enum-conversion reports upstream's
  `ImGuiButtonFlags_ | ImGuiButtonFlagsPrivate_` and
  `ImPlotItemFlags_ | ImPlotLineFlags_` on every Linux build. Not errors, not
  ours to fix, and they clear whenever the pinned pair is next bumped. The
  alternative - adding -Wno-deprecated-enum-enum-conversion to those targets -
  is rejected deliberately: it would be a project-side suppression of an
  upstream diagnostic, so a REAL problem appearing in the same class later
  would be silent, and the pins move rarely enough that the log noise is the
  cheaper of the two.

* Windows on ARM has no OpenGL, so the GUI does not open there (the engine and
  CLI are unaffected, by construction). Observed on Windows-on-ARM running in a
  VM on an Apple-Silicon Mac:

      [glfw] error 65542: WGL: The driver does not appear to support OpenGL
      fatal: glfwCreateWindow failed (OpenGL 3.3 core)

  65542 is 0x10006, GLFW_API_UNAVAILABLE - "no usable OpenGL found", which is a
  DIFFERENT failure from a driver whose OpenGL is merely older than we ask for
  (that is GLFW_VERSION_UNAVAILABLE). The distinction matters because it says
  the cause is a missing driver rather than a version negotiation we could
  loosen: dropping the request to 3.0 would fail identically. Two independent
  reasons stack here and neither is ours - Windows on ARM ships no vendor
  OpenGL ICD, and a virtualised GPU exposes Direct3D rather than OpenGL - so
  the observation does not separate "ARM Windows" from "a VM", and does not
  need to.
  ACCEPTABLE, and already a recorded decision rather than a new one: ci.yml
  declares app-smoke a non-Windows job for exactly this reason, and the split
  that makes it survivable is the Dependency-Inversion rule the engine-headless
  job enforces on every push - nse_cli, the tests and both acceptance drivers
  need no display and no GL, so a machine that cannot run the GUI can still
  build, test and run everything the physics lives in. The supported remedy
  where it IS wanted is Microsoft's OpenCL and OpenGL Compatibility Pack, which
  maps OpenGL 3.3 onto Direct3D 12; it needs the (virtual) GPU to expose D3D 12,
  which is the part a VM may not - and on the machine that reported this it
  does: installing the pack ran the GUI on Windows on ARM inside a VM on an
  Apple-Silicon Mac. nse_app now names the pack in the failure itself, gated on
  the GLFW code so that a window which failed for some OTHER reason does not
  collect a driver hint that has nothing to do with it.
  BUILDING the GUI there is a different question from RUNNING it, and the
  answer is yes: `windows-11-arm` is a build-test / engine-headless /
  debug-build runner in ci.yml, and the first hosted run of it configured,
  compiled the app included under MSVC /WX, passed all 453 tests and passed the
  three CLI checks (07:30-07:43, 2026-08-07). Linking against opengl32 needs the
  import library, not a driver. So the Windows-on-ARM gap is exactly one job
  wide - app-smoke, which ci.yml already runs on Linux alone - and the rest of
  the platform is ordinary CI coverage rather than a hole.

* THE SANITISER LEG DEPENDS ON A HOST KERNEL SETTING NOTHING IN THIS REPO CAN
  SET. AddressSanitizer maps a large fixed shadow region at startup, and a
  kernel configured with more than 28 bits of mmap randomisation can already
  have something there. Every sanitised binary then dies before main():

      ==N==ERROR: AddressSanitizer: failed to allocate 0x... bytes
      Shadow memory range interleaves with an existing memory mapping

  which names no file, no test and no remedy, and looks exactly like a broken
  build. vm.mmap_rnd_bits is a boot-time sysctl, so it is the HOST's - a
  container inherits it, and rebuilding the image changes nothing. Ubuntu 24.04
  shipped 32 for a period, which is why this is worth writing down rather than
  treating as exotic; the box the leg was first run on had 28 and did not hit
  it.
  ACCEPTABLE, and handled by NAMING it rather than gating on it:
  scripts/sanitiser/sanitise-linux.sh reads /proc/sys/vm/mmap_rnd_bits before
  configuring and WARNS, with `sudo sysctl -w vm.mmap_rnd_bits=28`, so the
  tens-of-minutes job does not first fail inscrutably. A warning and not a
  refusal because newer sanitiser runtimes cope with 32 bits - refusing would
  block hosts on which the leg runs fine, to prevent a failure that already
  prints something once you know what it means. The same text is in
  scripts/sanitiser/README.md, which is where someone who did not run the
  script will look.

* GCC's ADDRESSSANITIZER RUNTIME IS PATHOLOGICAL ON AARCH64 FOR
  ALLOCATION-HEAVY CODE, which a Monte Carlo transport suite entirely is. Found
  by running the sanitiser leg from an Apple-Silicon Mac in the local-CI
  container, where it was still 300 tests short after four hours against ~50
  minutes on a slower 4-core x86-64 box. Individual tests, same container image
  and same flags, were 37-60x slower:

      V5: repeating a run reproduces results       10.5 s  ->   388 s
      V5 with splitting: bit-identical in any order 46.2 s  ->  2784 s
      V-N4c: bound water hardens the spectrum       93.4 s  ->  3437 s

  Localised by bisecting on WORKLOAD SHAPE rather than by guessing, after three
  wrong hypotheses (emulation, memory pressure, the bind mount) had each been
  measured and cleared. One allocation-churn benchmark on that machine settled
  it - the same box being FASTER than the x86-64 reference at everything else:

      no sanitiser                        0.21 s   (x86-64 reference 0.51 s)
      gcc   -fsanitize=address,undefined 39.98 s   189x
      clang -fsanitize=address,undefined  0.65 s     3.0x

  The cause is the ASan RUNTIME, not the machine: pure compute under ASan was
  6x FASTER than the reference box, mmap random reads 3x faster, memory never
  above 1.4 of 7.75 GiB with zero swap, and the container native arm64 with no
  emulation. It is not the ASan options either - detect_leaks and
  malloc_context_size change nothing - and UBSan alone is free (0.53 s against a
  0.51 s baseline). On x86-64 gcc costs a normal 4.1x, so this is one runtime on
  one architecture rather than a verdict on gcc.
  ACCEPTABLE, because it is designed around rather than lived with: the
  sanitiser leg builds with CLANG on every host (both halves of the leg say so),
  which costs ~8% over gcc on x86-64 - 3038 s against 2816 s for the full suite
  on one box - and builds the tree clean under -Werror with 453/453 passing and
  no sanitiser findings. The root CMakeLists WARNS on the gcc + aarch64 +
  NSE_SANITIZE combination, so a hand-run configure is told rather than left to
  discover it over an afternoon. No upstream bug report was found for this, so
  it rests on the measurements above rather than on a known defect.
  THE FINAL COMPARISON NEEDS NO EXTRAPOLATION, both halves having been run on
  the same M5: under gcc the leg was still 150 tests short after FOUR HOURS;
  under clang it completes in ~1000 s, about 17 minutes. That 17 is now the
  reference figure quoted throughout the repository, with the 4-core ~50
  minutes kept as the floor - a leg whose advertised cost is measured on the
  slowest machine anyone used is a leg people over-estimate and skip.


CI DISPATCH AND PLATFORM COVERAGE (.github/workflows/ci.yml)
-------------------------------------------------------------

* A NARROWED DISPATCH CAN NAME A JOB/PLATFORM PAIR THAT DOES NOT EXIST, and the
  run then has nothing to do. ci.yml's two workflow_dispatch dropdowns are
  independent - any of six jobs against any of seven platform selectors - but
  the jobs are not all on all platforms: app-smoke is Linux-only (it needs a
  window server, and the reason is written out at the job), lint is x86-64
  Linux only (its three tools read committed text and give the same verdict
  everywhere, so a second architecture buys nothing). `app-smoke` +
  `windows-x64` or `lint` + `linux-arm64` therefore select nothing at all.
  [AMENDED at Phase 10 P4b, 2026-09-24: this listed a third pair, `pipeline` +
  `windows-arm64`, while numpy 1.26.4 had no win_arm64 wheel (P3-D1). P4b moved
  the pin and added the label, so that pair now runs.]
  GitHub's answer to a job whose `if:` is false is to mark it SKIPPED, and a
  run every one of whose jobs skipped reports SUCCESS.
  ACCEPTABLE, because it is refused rather than lived with: the `verdict` job
  fails when every job was skipped, and says which jobs are narrower than the
  dropdown so the next attempt is an informed one. This is the suite's ban on
  SUCCEED("not supported here") applied one level up - a check that did not run
  must not be indistinguishable from one that passed - and it is the reason
  `verdict` exists at all, since GitHub offers no way to say "this dispatch
  must have run something". The neighbouring case, a platform word that matches
  no runner label (one added to the dropdown but not to the table beside it),
  is refused earlier and separately, in `plan`.

* THE SAME OS ON TWO ARCHITECTURES SHARES A CACHE KEY UNLESS THE KEY SAYS
  OTHERWISE. `actions/cache` keys here were `deps-${{ runner.os }}-...`, which
  was exact while each OS had one runner; adding `ubuntu-24.04-arm` and
  `windows-11-arm` made `runner.os` ambiguous, and the arm64 job would have
  restored - and then the x86-64 job re-restored - the same `build/_deps` tree
  of the other architecture's configured, partly built dependencies. Not a
  hypothetical class of failure: FetchContent caches configured CMake trees
  with absolute paths and compiled objects in them, so the second job to run
  either rebuilds everything anyway or fails confusingly.
  ACCEPTABLE because it never happens: every key in ci.yml now carries
  `runner.arch` beside `runner.os`. Worth recording rather than fixing
  silently, because the failure would have looked like a flaky arm64 job rather
  than a cache-key bug, and the next new runner label is the next chance to
  make it.

* `cmake --build --parallel` WITH NO NUMBER IS UNBOUNDED, AND THE ARM64 LINUX
  RUNNER DIES OF IT. The flag reads like "use the sensible default"; for the
  Makefile generator it hands make a bare `-j`, which starts every compile the
  dependency graph allows at once. For this tree that is dozens - the engine,
  the Catch2 suite, and (in the jobs that build the app) ImGui/ImPlot/GLFW.
  ctest's identically spelled `--parallel` is NOT the same: with no number it
  means one test per processor, which is bounded, which is why the test steps
  never showed this and the build steps did.
  Found by adding `ubuntu-24.04-arm` to ci.yml. The x86-64 Linux runner absorbs
  the unbounded build; the arm64 one does not. TWO independent runs of
  `app-smoke` there ended the same way, mid-build:

      gmake[2]: *** [.../implot_items.cpp.o] Terminated
      gmake[2]: *** [.../presets.cpp.o] Terminated
      ##[error]The runner has received a shutdown signal.
      ##[error]Process completed with exit code 143.

  Nothing failed to COMPILE - there is no diagnostic anywhere in either log.
  Every job is signalled at once and the runner itself goes away, which is what
  running out of memory looks like from inside a hosted job. The same build on
  `ubuntu-latest` passed both times, so it is the machine and not the source.
  ACCEPTABLE because it is bounded rather than hoped about: ci.yml sets
  NSE_BUILD_JOBS once at the top and every `cmake --build` names it. 4 costs
  nothing on runners that are 4-core anyway (macos-latest is 3) - the bare `-j`
  was never buying parallelism those machines could use, only memory they could
  not. The number is one line, deliberately, so a bigger runner is a one-line
  change and not a hunt through six job bodies.
  NOT diagnosed to a byte count: no runner-side memory figure was captured, so
  "out of memory" rests on the signal pattern and on the x86-64/arm64
  difference rather than on a measured peak RSS. If it recurs at 4, that is the
  measurement to take before lowering the number again.

* LIBCLANG DOES NOT MODEL ALL OF C++, AND THE THREAD-SAFETY CHECK REFUSES WHAT
  IT CANNOT READ (Phase 9 G2b). Two declaration shapes come back from libclang
  18 as a bare "unexposed" cursor carrying a name and NO TYPE: a variable
  template (`template <typename T> std::vector<T> g_pool;`) and a structured
  binding (`auto [a, b] = f();`). The const test the checker leans on everywhere
  else is a question about the type, so it cannot be put to either of them.
  They are therefore REFUSED at any scope the workers share, the same way an
  unclassifiable scope is, and allowlisted with a reason if they are in fact
  safe. Two things soften it and both are exact rather than guessed: `constexpr`
  is read off the declaration's own tokens (the machinery that already answers
  that question, macro guard included), so a `constexpr` variable template is
  accepted as the compile-time constant it is; and clang DOES report storage
  duration for a structured binding's decomposition, so a per-call `auto [a, b]`
  is an ordinary local and only a `static` one is refused. That second point is
  not hypothetical - the engine uses per-call structured bindings in six places
  today, and a checker that refused the shape outright would have turned all six
  red. ACCEPTABLE because the direction of the refusal is the safe one: a
  `const` (but not `constexpr`) variable template needs an allowlist entry it
  arguably should not, which costs one line and a reason, where the alternative
  cost was the one actually paid before this - a namespace-scope
  `template <typename T> std::vector<T>` reported the tree CLEAN.

* AND A STRUCTURED BINDING IS EXPOSED THREE TIMES, SO IT IS REPORTED ONCE. At
  namespace scope libclang hands over `[a, b]`, the decomposition, plus `a` and
  `b` again as SIBLINGS of it as well as its children - one declaration, five
  cursors. The sibling copies carry the same name at the same line and column as
  the children, which is what makes them exactly identifiable, so they are
  dropped and the decomposition is reported as the whole declaration. Same rule
  as the static data member declared in a header and defined in a .cpp: one
  object, one finding, one allowlist entry - a reader who is told twice fixes it
  twice.

* THE THREAD-SAFETY CHECK ASKS ABOUT MEMBERS, NOT THROUGH THEM (Phase 9 G2b).
  It looks at every variable with static or thread storage duration and at every
  `mutable` data member, and at no other member - and the reason is NOT that
  ordinary members are unshared. There is one Navigator, so all of its members
  are shared; what makes them safe is that a const method cannot write them, and
  every transport call is a const method. That holds for the member itself and
  NOT through it: inside a const method a `double *scratch_` is `double *const`,
  so `*scratch_ = x;` compiles and writes state every worker shares, and a
  reference member is the same. A checker that reported those would have to ask
  which const methods write through which members, which is a whole-call-graph
  question rather than a question about a declaration. ACCEPTABLE because the
  alternative is worse in the specific way this checker was written to escape: a
  partial version - flag every non-const pointer member, say - would fire on
  every legitimately-borrowed pointer in the engine and be suppressed into
  uselessness within a phase, which is what "best-effort tripwire" means. So it
  is a STATED limit, written at the top of check_thread_safety.py where the
  false claim used to be, rather than a gap the file's own prose denied. The
  hazard it leaves uncovered is real, and the thing that catches it is TSan
  (plan_finished.txt D15 and its stage G2 record) plus review, not this check.

* A DEFEATED INCLUDE GUARD READS AS A PREPROCESSOR-SKIPPED REGION (Phase 9 G2b).
  clang's multiple-include optimisation only recognises a guard that is the
  FIRST thing in a header. Put anything before it - a declaration, not a comment
  - and a second `#include` of that header in one translation unit re-lexes the
  file and skips the guarded body, which clang_getAllSkippedRanges reports like
  any other skipped region. The thread-safety check therefore refuses it and
  asks for an [unscanned] declaration, over a region the FIRST inclusion
  compiled and the checker scanned. NOT FIXED BY SUPPRESSION, and that was
  considered: the tempting rule is "ignore skipped regions in a file this unit
  included more than once", but a properly-guarded header included twice records
  its genuine inactive `#if` exactly once and would be silenced by the same
  rule - trading a confusing message for a wrong answer, in the direction this
  check never goes. ACCEPTABLE because the message now names both causes and
  says which to check first, and because the engine's 70 headers are `#pragma
  once` to a file, so the shape cannot arise without somebody first writing a
  header unlike every other one.

* AND THE THREAD-SAFETY CHECK REFUSES AN ANONYMOUS UNION INSIDE A FUNCTION
  (Phase 9 G2b). An anonymous union injects its members into the scope around
  it, so `static union { int slot; };` at namespace scope declares `slot` as a
  shared variable - libclang models it as a FIELD_DECL, which is how it went
  unseen until G2b-C0a. Three scopes, three answers: at namespace scope the
  language requires the `static`, so the storage duration is settled and the
  ordinary const question is asked; inside a named class the members really are
  members and only `mutable` matters; inside a FUNCTION it is refused outright,
  because the `static` that separates a per-call union from a shared one sits on
  the UNION and libclang reports no storage class for the field. That last one
  is a refusal of a construct that may well be innocent. ACCEPTABLE because it
  is the safe direction and the escape is one word - name the union, or declare
  a plain variable - where the alternative is a coin flip between "per-call
  local" and "shared mutable state at every worker". The engine contains no
  anonymous unions at all today.

* A REFUSAL GOES TO STDERR IN TEXT AND TO STDOUT IN JSON (Phase 9 G2b-C0d).
  The thread-safety checker prints its human report to stdout and everything
  that means "the checker could not run" to stderr, which is what lets a shell
  pipeline read a verdict without catching an environment failure in it. Under
  `--format json` there is only one stream: the document goes to STDOUT
  whatever it says, refusals included. ACCEPTABLE, and deliberate rather than
  an oversight, because the two renderings answer to different readers - a
  person reading a terminal wants the failure out of the way of the answer,
  where a program asked for JSON has no way to guess which stream this run
  chose, and a refusal it cannot find is a refusal it will report as a clean
  scan. The exit code is the same either way (2), and the self-test asserts
  both splits, which is where the asymmetry would otherwise go unnoticed.

* TWO OF THE CHECKER'S CODES ARE DRIVEN FROM OUTSIDE THE LANGUAGE THEY GUARD
  (Phase 9 G2b-C0e; this entry replaces C0d's, which declared both undrivable).
  Every code check_thread_safety can emit is named in a table saying which test
  driver provokes it, and both drivers assert their halves in both directions.
  NOTHING IS EXEMPT NOW, and what took the place of the two exemptions is odder
  than a gap:
    - `unclassifiable-scope`, the refusal for a declaration context libclang
      models as none of namespace, class or function, is reached by a `static`
      inside an OBJECTIVE-C METHOD BODY, parsed as objective-c++ by the unit
      driver. The old reason - no C++20 spelling reaches it - is still true and
      stays true; what was wrong was the conclusion that the code could not
      therefore be driven. So the row asserts a refusal for a construct the
      engine cannot contain, which is exactly what the branch is for: a context
      libclang models and this checker does not.
    - `libclang-missing` is provoked by shadowing clang.cindex on a
      subprocess's PYTHONPATH, and the string is still never emitted anywhere -
      the refusal is prose and SystemExit(2), raised at import before argparse
      has read the command line, so there is no Result to carry a code and
      `--format json` gets the text message too. The scenario pins the exit
      code and the stream split, and the driver records the code by hand.
  ACCEPTABLE, and worth writing down rather than glossing, because both are
  claims a reader would otherwise have to re-derive: the first row can never
  fire over engine code, and the second is a roster member its own test cannot
  read. The alternative for the first - deleting the branch, since no C++
  reaches it - is the one this whole file refuses: the day a construct does,
  refusing beats guessing.

* TWO CAPS IN THE CLASSIFIER TURN AN ACCEPTANCE INTO A REFUSAL (Phase 9
  G2b-C0e). Both are bounds on a walk whose length the SOURCE decides, and both
  were arbitrary numbers with nothing written about them until their boundaries
  were measured:
    - THE 32-TOKEN CAP on a declaration's leading tokens. The classifier reads
      those tokens for one question, `constexpr`, which libclang does not
      expose for a variable, and stops when it meets the declaration's own name
      - a name that never arrives means the tokens came out of a macro and do
      not describe this declaration, which is refused rather than believed.
      Nine template parameters fit; TEN DO NOT, so
      `template <10 params> constexpr int kTen = 1;` is refused as
      `unclassifiable-decl` where the nine-parameter version is a constant.
    - THE 16-RECORD CAP on the climb out of nested anonymous records, which
      answers which scope a field's name is really injected into. Fifteen
      levels are answered normally; SIXTEEN come back `anonymous-union-member`
      - so at namespace scope a writable object is refused under the cap's code
      instead of the ordinary one, and inside a named class an ORDINARY MEMBER,
      which is accepted at fifteen, is refused at sixteen.
  ACCEPTABLE, and the decision is to keep them with the behaviour written down
  here and pinned by rows AT THE BOUNDARY (nine accepted, ten refused; fifteen
  answered, sixteen not). The measurement is what argues for keeping them:
  neither cap can turn a refusal into an acceptance, so what they cost is a
  false positive on code no engine has - ten template parameters on one
  variable, or sixteen nested anonymous unions - and what they buy is a bound
  on work driven by the input. THE ALTERNATIVE WAS CONSIDERED AND REFUSED:
  giving "the cap bit" a code of its own is the most honest reading, and it
  would grow the checker's interface to describe a construct nobody writes.
  Both numbers are named constants in classify.py, next to that reasoning.
  (One spelling could not be pinned as measured: a const member at namespace
  scope, which would show the same acceptance-to-refusal step there, does not
  compile at all - a union with a const member has a deleted default
  constructor - so the accepted side of the pair is pinned inside a named
  class, where it compiles.)

* TWO TESTS IN THE SCAN'S WALK GUARD ONE PROPERTY, AND NEITHER CAN BE MISSED
  ALONE (Phase 9 G2b-C0e). A cursor outside the scan roots is stepped over with
  its whole subtree, and separately, a cursor is only classified when the walk
  could name its file. Turn either off and nothing changes: the first prunes
  before the second is reached, and the second refuses what the first would
  have let through. Turn BOTH off and the checker classifies declarations
  inside <vector> - the self-test reports 23 failures. So the mutation harness
  carries all three rows: two declared uncaught with this reason, and one that
  disables the pair together and is caught. ACCEPTABLE, and the same shape as
  the rules parser's line-range twin below, with one difference worth naming:
  this redundancy is not free, because the FIRST test is also what makes a scan
  affordable - one synthetic translation unit costs 0.4 s pruned and 1.5 s not,
  for the same 34 findings, and a translation unit's AST is mostly standard
  library. The pair is kept for that reason rather than in spite of it: one is
  a cost guard that happens to be sufficient, the other a correctness guard
  that happens to be redundant, and the day the walk is rearranged the
  surviving one is the one that must not be dropped.

* AND ONE GUARD IN THE RULES PARSER CANNOT BE MADE TO FAIL (Phase 9 G2b-C0d).
  An [unscanned] entry's line range is refused twice: once for having no `-` in
  it, and once for either half not being a number. Both refusals carry the same
  code, `rules-line-range`, and every input that reaches the first also fails
  the second - `3to9` partitions to `("3to9", "", "")`, and `int("3to9")`
  raises. So disabling the first guard changes the SENTENCE a reader gets and
  nothing a test can see, and the mutation run that drives every other guard
  reports this one as uncaught. ACCEPTABLE, and recorded rather than fixed:
  the two messages say different things to a human ("want <first>-<last> line
  numbers" versus "line numbers are not numbers"), which is worth keeping, and
  the alternative - giving the first guard a code of its own so a test can pin
  it - would split one failure into two interface members to serve a test
  rather than a reader. The code IS driven; it is the redundancy inside it that
  is not.


PHASE 9 G2b — THE CHUNKED REDUCTION AND THE WORKERS (2026-08-20;
engine/src/sim/simulation.cpp, engine/include/nse/sim/run_options.hpp)
----------------------------------------------------------------------

* EVERY ERROR BAR MOVED IN ITS LAST ULPS A SECOND TIME, and this time a RUN
  PARAMETER moves them. G2a's shift (recorded under TALLIES above) happened
  once, to every run at once, when the accumulator changed form. G2b's is
  different in kind: a run is now a left fold of per-chunk partials in
  ascending chunk index, so `RunOptions::chunk` SELECTS THE SUMMATION ORDER,
  and two runs of the same scenario at the same seed with different chunk
  sizes differ in the last digits of every mean and second moment. The physics
  is untouched - identical per-history scores drawn from identical substreams,
  added up by a different route - and the counts and the per-history maxima
  cannot move at all, because they are not sums.
  MEASURED AT C4, BEFORE THAT COMMIT, AND NOT RE-RUN SINCE:
  `nse_cask_convergence 2000 20 0x4E35CA5B`, the arm that actually regroups
  (two chunks, 1024 + 976), was digit-for-digit identical to the pre-change
  build at the six significant figures it prints, R included, with only the
  wall clock and the FOM derived from it moving. The 400-history arm is NOT
  the stronger result it looks like - at the default chunk it is one chunk,
  and one chunk folded into an empty master is a copy.
  ACCEPTABLE, and the reason it is affordable is the same one G2a's shift
  was: no committed test pins an error bar to a frozen constant at bit
  precision. What IS pinned is the property rather than the digits - "the
  chunk size selects the summation order and nothing else" (test_reduction.cpp)
  requires the counts and maxima to be IDENTICAL across chunk 1 and chunk 128
  and the means and M2 to agree to 1e-12, which is deliberately a tolerance
  and not an equality.
  THE OTHER HALF, and the one worth carrying to a user: `threads` is NOT such
  a knob. Execution order is free, merge order is fixed, so the same
  (seed, N, chunk) gives bit-identical moments at one thread and at sixty-four
  (V-P9a). A result carries both numbers (RunResult::chunk / ::threads, and
  four new rows in the summary CSV) precisely so that a report can be
  reproduced from its own contents.

* A FIGURE OF MERIT IS NOT COMPARABLE ACROSS THREAD COUNTS, and it is the
  only headline number that is not. FOM = 1/(R^2 T) uses WALL CLOCK by
  decision (G2-D11), because what it is for is comparing variance-reduction
  settings at fixed cost TO THE USER. R is unchanged by construction across
  thread counts, so an 8-thread run of the identical sample reports roughly 8x
  the FOM of a 1-thread one while being exactly as good an estimate.
  (How close to 8x is a scaling question nobody here has measured - that is
  G2c-C9's - and it does not change the shape of the problem.)
  ACCEPTABLE, and the alternative (summed CPU time) was refused rather than
  overlooked: it would make the FOM comparable across thread counts and
  incomparable with the thing the user actually waits for. The guard is that
  the number never travels alone - `threads` sits beside the FOM in the text
  report and in the summary CSV, and the report says in as many words to
  compare only at equal thread counts.

* THE PROGRESS CALLBACK'S CADENCE IS A RACE, AND ONLY THE LAST ONE IS PINNED
  (G2-O7). How many times a run calls RunOptions::observer, and what each call
  carries, depends on timing twice over: the throttle is a wall clock, and
  above one thread which worker reaches the merge lock when is not
  reproducible. Two consequences are worth naming because a reader will meet
  them before the rule:
    - a callback can REPEAT the previous numbers. The observer is called at
      every PARK rather than at every merge, so a worker that parks a chunk
      the front is not waiting for calls it having merged nothing. With
      `observer_interval_seconds = 0` that is visible immediately;
    - `RunProgress::cancelled` mid-run means "a cancel has been seen and
      claiming has stopped", which is NOT RunResult::cancelled ("stopped
      short"). They disagree for a cancel raised after the last chunk was
      already claimed: every history runs and the run is complete.
  ACCEPTABLE, because what a progress bar needs is exactly what IS guaranteed:
  `histories_done` and `chunks_done` never decrease and count merged chunks
  only, never one in flight, so the numbers drawn are numbers the master
  actually holds. And the FINAL callback is pinned all the way - it is made
  once the run is over, unthrottled, and EVERY one of its numbers equals the
  RunResult's, `seconds` (the result's own wall clock, not a later reading of
  the same clock) and `cancelled` (the result's stopped-short sense) included.
  That last sentence is a fix rather than a design note: both halves of it
  were false when C4 landed and were caught at the first G2b review pass,
  which measured the `seconds` disagreement at 0.00299354 against a result's
  0.002993466 - the last number a progress bar was given disagreeing with the
  wall clock printed beside it in the same report.
  WHAT IT IS WRONG FOR: reconstructing a run from its callbacks. Nothing in
  the stream is a record.

* A RUN THAT DID NOT FINISH LEAVES THE MASTER TALLIES HOLDING A PREFIX, and
  how long a prefix is not always reproducible. Two ways to not finish, and
  they differ:
    - CANCELLED. The flag is polled before each claim and never inside a
      chunk, and claims ascend from one counter, so the claimed set is always
      a prefix {0..m-1} and every claimed chunk runs and merges. The result is
      therefore a REAL result - bit-identical to an uncancelled run of exactly
      the history count it reports - and it says both counts. WHICH m it lands
      on above one thread is a race and is not supposed to be otherwise;
    - FAILED. An exception anywhere in a worker stops the run, and run()
      rethrows the one belonging to the LOWEST CHUNK INDEX, so a run that
      throws throws the same thing at 1 thread and at 8. But it throws, so
      there is no RunResult, and the master is left holding however many
      chunks had merged by then - a count that DOES depend on the thread
      count.
  ACCEPTABLE for the cancel (it is what "stop between two chunks" means) and
  inherent for the failure (stopping at the first failure is the decision;
  unwinding a merged prefix would mean keeping a copy of the master). The trap
  is a GUI that catches the exception and then draws: half a run looks exactly
  like a run. Said out loud at Simulation::run's declaration for that reason,
  and pinned by "a throwing run has no results and leaves the master half a
  run" at one thread, where the prefix is deterministic.

* THE DEFAULT CHUNK IS A COMPATIBILITY CONSTANT NOW, not a tuning knob with a
  reasonable starting value (Phase 9 G2c C7). `--chunk` reaches the command
  line here, and "EVERY ERROR BAR MOVED IN ITS LAST ULPS A SECOND TIME" above
  says what it does to the arithmetic: it selects the summation order, so two
  runs of one scenario at one seed with different chunk sizes differ in the
  last digits of every mean and second moment. What that makes of the DEFAULT,
  1024, is the part worth writing down: a scenario file does not carry a chunk
  size, and every committed expectation in the suite runs at the default, so
  CHANGING 1024 WOULD BE A THIRD PROJECT-WIDE LAST-ULP SHIFT - in a commit that
  would look like tuning.
  Said at the field in run_options.hpp for the same reason it is said here.
  ACCEPTABLE, because the alternative is worse in both directions: hiding the
  knob would leave an input that moves the output off the command line where
  nothing records it, and pinning the default in a test would pin a number
  whose only job is to be arbitrary. What CI does check is the half that must
  never move - that `--threads` does NOT change the bytes - by running the
  reference scenario at `--threads 1` and `--threads 4` with an identical
  explicit `--chunk` and comparing the exported CSVs
  (scripts/check_cross_thread_csv.cmake, in the engine-headless job on every
  leg). MEASURED WHEN THAT CHECK WAS WRITTEN, both arms 400 histories of
  examples/cask.nse at chunk 50 on a 4-core x86-64 Linux box (g++ 13.3.0,
  Release): deposition.csv and the photon and neutron spectra byte-identical
  at 1 and 4 threads, and the same three files DIFFERENT at chunk 50 against
  chunk 64 - which is the negative control that says the instrument can see a
  regrouping at all.
  TWO TRAPS IN THAT CHECK, both real and both closed in the script rather
  than in a comment: workers are capped at the CHUNK COUNT, so at the default
  chunk a few-hundred-history run is one chunk and BOTH arms would run
  sequentially - two sequential runs compared, passing, testing nothing; and
  two identical files of zeros diff clean, so a scenario that scored nothing
  would pass just as quietly. The script refuses a chunk count that does not
  exceed the thread count, and requires every compared file to carry a
  non-zero score. The second of those found something on its first run:
  examples/cask.nse has `[tally.flux.electron] enabled = false`, so
  electron_spectrum.csv is one header line and no data in both arms. It is
  excluded by name, with the reason, rather than left in as a fourth green
  tick over nothing.

* `ctest -L threads` IS AN UNANCHORED REGEX, so the sanitiser leg's TSan job
  and the floor that guards it select every label CONTAINING "threads", not
  the label spelled `threads` (Phase 9 G2c C8, found in the G2c review by
  spelling a tag `[threads_REMOVED_MARKER]` and watching `-L threads` count it
  anyway). Three files say `-L threads` and they agree: sanitisers.yml's tsan
  job, sanitise-linux.sh's, and tests/process/check_inventory.cmake, which is
  what makes the floor assert exactly the set the job runs.
  ACCEPTABLE, and left unanchored deliberately: no other label in the suite
  contains the word, and the looseness is the reason the count survives
  Catch2 handing the label over as `threads` or as `[threads]` - which is a
  real tolerance today against a hazard that needs a future label to exist.
  WHAT WOULD GO WRONG if one did: a new `[threads-slow]` or `[no-threads]` tag
  would be pulled into the TSan job (wasteful, not unsafe) AND would inflate
  the floor's count, which could mask a genuine case losing its `[threads]`
  tag in the same change - the one thing the floor is there to catch. The fix
  if that day comes is to anchor all three spellings together
  (`-L "^\[?threads\]?$"`), never one of them.


PHASE 9 G3a — THE MESH ESTIMATOR, STANDALONE
--------------------------------------------

* A SEGMENT WHOLLY OUTSIDE THE MESH COSTS ONE SLAB TEST AND SCORES NOTHING,
  and a segment that merely GRAZES the box — touching it at a single point,
  entering exactly at a corner or running along the outside of a face —
  scores nothing either. The clip returns an interval of zero width and the
  walk returns before emitting. ACCEPTABLE and deliberate: a graze carries no
  path length, so the alternative would be marking a voxel "touched" with a
  zero it is going to be given at settle() anyway. Pinned by "MeshGrid scores
  nothing for a segment entirely outside" and the on-face cases in
  test_mesh_grid.cpp.

* A SEGMENT CROSSING AN EXACT VOXEL CORNER EMITS A ZERO-LENGTH VISIT to the
  voxel between the two it really passes through. Two boundary crossings
  coincide, and the DDA still steps ONE axis per iteration, so the diagonal
  neighbour is reached by way of a face neighbour that the segment spends no
  distance in. KEPT rather than suppressed, for two reasons: it is what makes
  the emitted sequence face-adjacent (each step changes exactly one of i, j, k
  by exactly 1), which is the property the walk is tested on and the property
  a future consumer of the visit order would rely on; and it costs nothing
  numerically, because a voxel scored 0.0 during a history is exactly the zero
  sample the per-chunk settle() would have folded in for it. Pinned by
  "MeshGrid steps one axis at a time through an exact corner".

* THE WALK'S TOTAL LENGTH TELESCOPES, SO IT IS EXACT ONLY WHEN IT EMITS ONCE.
  Each emission is `t_next - t` and the sum is the clipped length in exact
  arithmetic, but the intermediate differences round: a segment crossing k
  boundaries agrees with the clip to a few ulps per crossing, not bit for bit.
  A segment that stays inside ONE voxel emits `length` itself, unmodified,
  which is the case G3-D2's (origin, direction, length) signature exists to
  keep exact. ACCEPTABLE: the tolerance is ~1e-12 relative over a mesh with
  tens of voxels per axis, nowhere near loose enough to hide a lost voxel, and
  the identity G3b asserts against the flux tally is a sum over a whole run
  rather than a per-segment bit comparison. Pinned by "MeshGrid conserves path
  length over random segments" (tolerance) and "MeshGrid emits one exact
  length for a segment inside one voxel" (exactness).

* THE PER-VOXEL ZEROS ARE FOLDED IN IN CLOSED FORM, ONCE PER CHUNK, AND THAT
  IS NOT BIT-IDENTICAL TO ADDING THEM ONE AT A TIME (plan G3-D3(b), the one
  piece of stage G3 that is load-bearing rather than plumbing). A voxel that
  missed n0 histories owes n0 genuine samples of zero — dropping them would
  inflate its mean and destroy its error bar — and paying that as n0 calls to
  add(0.0) per history is what makes an unconditional sweep cost more than the
  transport it measures at 5.2 million accumulators (plan O2). So
  MomentAccumulator::add_zeros(n0) folds the whole batch in with Chan's
  combination against a partial of (count n0, mean 0, M2 0):
    M2 += mean^2 * na*n0/(na+n0);  mean *= na/(na+n0);  count += n0
  ONE ROUNDING INSTEAD OF n0, so the answer differs from the interleaved route
  in its last ulps. ACCEPTABLE, and it is the better of the two arithmetics
  rather than a concession: the closed form does no repeated division and
  accumulates no per-sample rounding. It is also a difference from a reference
  NOTHING IN THE PROJECT COMPUTES — no committed number is affected, because
  the sparse accumulator is the only caller and it is new. ASSERTED rather
  than assumed: "add_zeros matches adding the zeros one at a time" drives a
  range of (sample, n0) against the dense route with counts compared exactly
  and mean/M2 to 1e-14 relative, and "A sparse accumulator matches a dense one
  bin for bin" drives the whole buffer against BinnedHistoryAccumulator.
  max_score is deliberately not touched by add_zeros, and that is EXACT rather
  than an approximation, WHATEVER THE SAMPLES WERE - there is no non-negativity
  condition on it: max_score_ starts at 0.0 and only ever rises (add() only
  raises it, merge() takes the larger of two, and both start there), so it is
  >= 0 always, and max(max, 0) is max. Pinned by "add_zeros leaves max_score
  alone, which is exact not approximate", which drives it with all-negative
  samples.
  [CORRECTED AT G3a REVIEW, 2026-08-23. This entry said "exact rather than an
  approximation FOR NON-NEGATIVE SCORES", contradicting its own next clause and
  the pin it names. That is the same wrong claim the G3a review found in
  MeshResponse's constructor comment, which tied its refusal of a negative
  coefficient to add_zeros; that half was corrected in the review commit and
  this half was not. The review commit's own reason for the correction applies
  here verbatim: it would leave the next reader believing add_zeros needs a
  guarantee it does not.]

* AN UNSETTLED READ IS A REFUSAL, NOT A GUESS (G3-D4). Between a commit and
  the next settle() a mesh tally's per-voxel counts legitimately disagree with
  the number of histories committed. That state is fine mid-flight and a wrong
  number at every door it could leave by, so it gets the G2-D5 dirty-flag
  treatment: results() throws, merge() throws on an UNSETTLED SOURCE (it
  cannot settle a const one, and settling silently is how a partial that was
  never finished gets folded in as though it had been), and merge() settles
  ITSELF because it may. A hand-wired caller that scores and commits directly
  must call settle() before reading — a deliberate one-line requirement, and
  the exception message says so.
  THE FLAG IS COARSER THAN THE QUESTION, deliberately. settled() reports
  "settle() has run since the last commit", which is O(1), rather than "every
  bin's count equals the history count", which is O(bins) and would report
  true for a history that happened to touch every bin. The cost is that a
  caller whose histories touch everything still has to call settle(); settle()
  is idempotent, so that costs one O(bins) sweep and nothing else. Pinned by
  "A sparse accumulator refuses an unsettled read", "... an unsettled merge
  source", and "settle is idempotent".

* A NaN ENERGY IS OUT OF RANGE IN EVERY TALLY, and the range tests are
  written negated to make that so: `!(E >= front) || !(E <= back)`, never
  `E < front || E > back`. The natural spelling is the trap. Every
  comparison against a NaN is false, so both halves of the natural test are
  false and the energy passes as "in range"; std::upper_bound compares the
  same way, walks off the end, and the top-edge clamp - which exists so that
  an energy sitting exactly ON the last edge scores in the last bin - then
  deposits the NaN in the LAST BIN. A garbage energy would arrive as the
  hardest photon in the spectrum, which is the end a shielding answer is
  most sensitive to, and nothing anywhere would say so.
  This is a fix rather than an accepted behaviour, and it is recorded here
  because of WHAT IT COST TO FIND. G3a's own MeshResponse::coefficient_for
  was written negated and correct, while MeshTally::bin_of was written the
  natural way, so a mode-A mesh scored NOTHING for a NaN segment where a
  mode-B mesh scored the top of its spectrum - a silent violation of the one
  identity (V-P9c) the step-function response exists to make exact, sitting
  between two functions added in the same stage. TrackLengthTally::bin_of,
  which MeshTally::bin_of was copied from, had the same hole and is fixed in
  the same change. NO COMMITTED NUMBER MOVED, and that is measured rather
  than argued: the full suite is green in Release either side of the change
  (558/558 before, 560/560 after) and in Debug after it (560/560),
  validation ladder included. The fix can only ever narrow -
  it takes energies that WERE being binned and stops binning them - so a run
  whose numbers it moved would be a run already carrying a NaN energy, and
  none of the pinned ones is.
  The three spellings agreeing is the property, not any one of them. Pinned
  by "A NaN energy is outside the spectrum in BOTH modes" (which drives the
  two modes against each other, not the private helper) and by
  "TrackLengthTally puts a NaN energy out of range, not in the top bin".
  An out-of-range segment still OPENS the history in both, per G2-D5.

* THE CAP'S MEMORY FIGURES ARE MiB AND SAY MiB. MeshTally::checked_size
  divides by 1024^2, which is the unit a reader compares against (`free`,
  RSS, a task manager); it previously labelled that "MB", and the comment
  explaining the cap quoted a different set of numbers again - 10^6-based
  per-tally figures, and a pool figure multiplied by the 8 threads rather
  than by the 11 copies the code actually counts (threads + 2 slack + the
  master), understating the 64^3 x 20-bin case as 1.7 GB where the refusal
  itself prints 2.2 GiB. Worth an entry rather than a silent correction
  because that comment block exists ONLY to explain that refusal, and it was
  introduced to correct exactly this defect one level up (plan D6's "16M
  accumulators, ~256 MB", which is 626 MiB). A comment that disagrees with
  the message it documents is the same failure wearing the fixer's clothes.
  The per-accumulator size is taken from the types (sizeof(MomentAccumulator)
  + sizeof(double) + 1 = 41 bytes) and every figure in the comment is now one
  checked_size prints.

* A LEGACY-MODE HINGE CAN LAY A SUB-MOVE OUTSIDE ITS CELL, AND THE MESH
  SCORES IT WHERE IT ACTUALLY WENT. With multiple scattering on and
  electron_exact_boundaries OFF, the step length is capped by the
  distance-to-boundary along the INCOMING direction; after the hinge rotates
  the direction, the remaining sub-move can cross a face and land the
  electron outside the cell it was stepping in (the documented E3
  hinge-straddle imperfection E5 exists to fix, which the loop handles by
  re-resolving the cell from the landed position). The mesh is spatial, so it
  scores that sub-move THROUGH THE VOXELS IT PASSES, cell boundaries being
  none of its business - which is the honest answer and the one a heatmap
  wants, and is also why a mesh laid flush with the geometry's own bounding
  box can CLIP a little of an electron run's path where the same mesh would
  clip none of a photon run's (a photon segment always ends on the boundary
  by construction). Accepted rather than fixed: the placement error is E3's,
  not the mesh's, and exact mode already removes it. Pinned by the M7
  total-length identity cases, which pad the mesh box beyond the geometry
  deliberately and say why - a mesh flush with the box would be measuring the
  clip rather than the walk.

* THE MESH'S TOTAL LENGTH IS BIT-EXACT AGAINST THE FLUX TALLY ONLY WHERE THE
  STEP IS ONE STRAIGHT MOVE. The loops hand the mesh (origin, direction, d) -
  the same `d` the flux tally is handed, never a recovered |p1 - p0| (G3-D2) -
  so a one-voxel mesh containing the geometry buffers exactly the same number
  in the same order and the two accumulators agree in every stored moment.
  That holds for every photon and neutron flight step and for an electron
  step with MS off. With a hinge it CANNOT: the mesh is handed tau and
  (ds - tau) where the flux tally is handed ds, and a + b == c is not a
  floating-point identity even when it is an arithmetic one. The quantity is
  the same; the last ulps are not, and the M7 cases assert the exact form and
  the rounded form separately rather than weakening both to one tolerance.

* A FLIGHT ACROSS UNCLAIMED SPACE IS INVISIBLE TO THE MESH, WHICH IS THE ONE
  PLACE A PARTICLE MOVES AND NO TALLY SEES IT. Both flight loops cross
  unclaimed space with traverse_void(), which assigns the landed position
  outright: vacuum has no cell, so there is nothing to score into and nothing
  is scored. For every tally the project had before G3b that is not even a
  question - a per-cell estimator has no bin for a region nobody named. For a
  MESH it is one: the voxels over the gap DO have bins, the particles
  demonstrably fly through them, and the heatmap reads exactly zero there.
  Measured, over 20 000 monodirectional 5 MeV histories: two 2 cm water slabs
  with a 2 cm vacuum gap and a six-voxel mesh over the pair read 1.0065,
  0.9927, 0.0000, 0.0000, 0.9576, 0.9429 cm per history along the beam - a
  hole in the picture where a third of the flight happened.
  ACCEPTED FOR THIS STAGE, and the reason is an identity rather than a
  judgement: the length spent in vacuum is missing from the GEOMETRY'S OWN
  accounting too, so the mesh total and the per-cell total still agree to
  rounding (3.89968 both ways in that run) - the mesh has not lost anything
  the transport booked. Scoring the void hop would be a NEW number rather
  than a redistributed one, and it would break the length identity against the
  flux tally that G3-D2 exists to make exact, so it is a decision for the
  stage that lets a scenario ask for a mesh at all (G3c) and not a wiring
  change inside G3b. [DECIDED AT G3c: DECLINED, and the box is INSCRIBED in the
  geometry instead so that no voxel lies in unclaimed space at all - see the
  G3c section below.] Pinned by "M6: a flight across unclaimed space is
  invisible to the mesh" in tests/engine/transport/test_mesh_transport.cpp,
  which asserts the zeros, asserts that both slabs really were reached, and
  asserts the mesh-against-cells total that makes it acceptable.


PHASE 9 G3c — THE SCENARIO SEAM AND THE SURFACE
-----------------------------------------------

* MODE A WITH A CONTINUOUS RESPONSE DOES NOT EQUAL MODE B, and this is the
  rejected arrangement written down so nobody re-derives it as a bug. A mode-A
  mesh scores w*l*R(E) into one accumulator per voxel; a mode-B mesh tallies
  the spectrum and folds it afterwards with fold_flux_to_dose, which evaluates
  the dose coefficient ONCE PER BIN at the bin's geometric midpoint
  sqrt(lo*hi). Handing mode A the continuous log-log FluxToDoseTable instead
  would evaluate it at each segment's ACTUAL energy, and the two then differ by
  the curvature of h(E) across a bin - a real physical difference, not a
  rounding one. That is why MeshResponse is a step function over the SAME bins
  the fold uses (G3-D5), and it is what makes the cross-mode identity exact
  rather than a tolerance loose enough to prove nothing.
  MEASURED, not argued: over the same 63-segment stream into a 4^3 mesh, the
  step-function response reproduces the fold to 3.5e-16 worst case over the
  voxels that scored, while the continuous table misses it by 0.155 - FIFTEEN
  PER CENT, not the parts-per-thousand the plan guessed at, because the ICRU
  photon coefficient's curvature across these bins is steep at the soft end.
  Worth the correction rather than the round number: a bias that large is
  still invisible on a heatmap, which is exactly why the identity is worth
  making exact rather than toleranced. Driven by "V-P9c
  negative control: a CONTINUOUS response does NOT equal mode B" in
  tests/engine/tally/test_mesh_tally.cpp, which scores the rejected
  arrangement by hand (the estimator has no continuous mode to ask for, which
  is the point) and REQUIRES it to fail beside the arrangement that holds.
  This is the negative control the stage gate asks for and G3a did not write;
  the old case argued the 1e-3 figure in a comment, and an argument in a
  comment is not a check.

* THE VOID HOP STAYS INVISIBLE TO THE MESH, and G3c is the stage the G3b entry
  above deferred that decision to. It is DECLINED, for the reason G3b gave and
  one G3c can now add. The reason G3b gave: scoring a flight through unclaimed
  space would be a NEW number rather than a redistributed one, and it would
  break the length identity against the flux tally that G3-D2 exists to make
  exact. The reason G3c adds: a scenario can now ask for a mesh, so the
  behaviour has a user-facing answer that costs nothing - INSCRIBE the box in
  the geometry rather than circumscribing it. The committed cask does exactly
  that (lo = -70,-70,-145 against an outermost cylinder of r = 100, half
  height 150; 70*sqrt(2) = 99.0 < 100), and then no voxel of any slice lies in
  unclaimed space at all. docs/scenario_format.md 3.9 says so at the worked
  example rather than leaving it to be discovered, which is the difference
  between a documented shape and a surprise.

* A DISABLED [tally.mesh] IS STILL HELD TO WHAT A FILE CAN CARRY. The
  canonical form writes every key of every section, so a mesh nobody switched
  on still writes its corners, its edge grid and its table name - and a
  non-finite corner goes out as a token the reader rejects. R25/R28/R29's
  representability halves therefore run enabled or not, exactly as R17/R18's
  do for a switched-off flux tally, and only the SEMANTIC rules (an ordered
  box, counts >= 1, an edge grid where one is needed, a known covering table,
  the accumulator budget) are scoped by `enabled`. Pinned by the `for(bool
  enabled : {true, false})` arms of the R25, R27, R28 and R29 cases, each of
  which also requires the written file to fail to read back.

* A BOX CAN BE POSITIVE AND STILL TOO SMALL TO DIVIDE, which is the mesh rule
  nobody would think to write down. MeshGrid computes each voxel edge as
  extent/count and refuses one that underflowed to zero, because a zero-volume
  voxel is the division by zero the positive-extent check exists to stop. A
  box one denormal wide has a positive extent, so the ordering rule passes it
  and only the division catches it. Without a matching rule in validate() that
  is a scenario validate() accepted throwing out of compile() - which is
  precisely the contract between those two functions. Recorded because it is
  the shape of the whole R25-R30 block: every throw site in MeshGrid,
  MeshTally and MeshResponse::from_flux_to_dose has a rule stated through the
  SAME arithmetic rather than a paraphrase of it, overflow tests included.
  Pinned by "validate R25: a box too small to divide is refused, not rounded"
  and by "compile: a mesh validate() accepts never throws out of compile()".

* AND IT CAN BE FINITE AT BOTH CORNERS AND STILL TOO LARGE TO DIVIDE - the
  mirror of the entry above, and the half G3c shipped without. Found by the
  G3c review, driven, and fixed there. lo = -DBL_MAX against hi = +DBL_MAX has
  two FINITE corners, so the representability rule passes it; hi > lo on every
  axis, so the ordering rule passes it; and the extent overflows to +inf, so
  every voxel edge is infinite. Nothing threw and nothing was right: the
  committed cask with that box ran to completion and exit 0, its 8x8x8 slice
  reading `inf,inf,inf,0,0.2388...` in every row - a value of exactly zero
  however much was scored (voxel_volume() is +inf, so voxel_flux() divides by
  it) carrying a real 24% error bar, at voxel centres no reader could place.
  That is worse than the underflow it mirrors, which at least throws, because
  it is SILENT. Now refused at both ends by the one expression, in MeshGrid
  and in R25's third clause. Recorded rather than only fixed because of what it
  says about the shape of the block above: "every throw site has a rule" is a
  check on validate(), and it cannot find a case the CONSTRUCTOR does not
  refuse either. Pinned by "validate R25: a box too large to divide is refused,
  not scored" and by the MeshGrid refusal case.
  [AMENDED BY THE FOLLOWING REVIEW: "refused at both ends" was true of the
  voxel EDGE and not of the quantity voxel_flux() actually divides by. See the
  next entry - the same two symptoms were still reachable through the volume.]

* AND THE SAME TWO SYMPTOMS AGAIN, THROUGH THE VOXEL'S VOLUME RATHER THAN ITS
  EDGE. The entry above refuses an infinite voxel edge; voxel_flux() divides by
  cell.x * cell.y * cell.z, and a PRODUCT of three edges that are each finite
  and strictly positive reaches both ends by itself. Two shapes, both accepted
  by validate(), both compiled, both run to exit 0 through the shipped CLI:
    * a box 1e150 cm across overflows the volume to +inf, so every voxel reads
      exactly 0.0 however much was scored into it, beside a real error bar
      (measured: the one voxel the cask actually sits in read
      `0,0.17184542580972131`) - and here the voxel CENTRES are finite and
      plausible, so the row looks placeable in a way the DBL_MAX case's `inf`
      coordinates did not;
    * a box 1e-120 cm across underflows it to 0, so every voxel reads `-nan`,
      which is worse than the zeros because it propagates into whatever reads
      the CSV.
  Refused now in MeshGrid and in R25 through the same product, in the same
  order, so the rule and the constructor cannot disagree. It is a THIRD clause
  and not the edge rule restated, which the tests pin from the legal side:
  stretching ONE axis to 1e150 or to 1e-120 stays legal, because the other two
  keep the product in range.
  WHAT IT SAYS ABOUT THE BLOCK, which is the same lesson the entry above drew
  and did not finish drawing: the block's standard is "every throw site in the
  constructors has a rule in validate()", and a symptom with NO throw site is
  invisible to it from either side. Both of these are silent returns from a
  division, not refusals - so the question that finds them is not "which throws
  are covered" but "which arithmetic in the read path can go non-finite", and
  that has now been asked of the whole of MeshGrid: voxel_volume() was the only
  remaining answer (voxel_centre() is bounded by the box's own corners and
  cannot exceed them). Pinned by "validate R25: a voxel whose VOLUME is not
  finite is refused too", by the MeshGrid refusal case, and from the other side
  by the two legal boxes in "compile: a mesh validate() accepts never throws out
  of compile()".

* A FOLDED MESH ROW HAS NO SINGLE ERROR BAR, and the CSV writes the worst
  CONTRIBUTING bin's rather than inventing one. In mode B the slice's `value`
  is the voxel's spectrum folded with the named dose table, and the bins are
  CORRELATED - the same histories score into several of them - so combining
  their relative errors properly needs covariances the tally does not keep.
  Every cheap combination (the largest, a weighted mean) is a number with a
  plausible magnitude and no meaning. ACCEPTABLE: the column carries the worst
  relative error among the bins that actually contributed, which is a real
  error bar of a real quantity and is stated as such at the writer rather than
  presented as the folded value's own. A mode-A row has no such question - one
  accumulator, one error bar - which is a second reason the committed cask's
  mesh is mode A.


PHASE 9 G4b — THE TRACK RECORDER'S PUSH SITES
----------------------------------------------

* AN IN-FLIGHT ANNIHILATION IS FILED AS `absorbed`, AND THAT IS THE CLOSEST
  WORD THE ENUM HAS. `TrackEnd` names the ways a track ends for a VIEWER
  (G4-D7): escaped, absorbed, cutoff, rouletted, weight_floor,
  terminal_collision. A positron that annihilates in flight (E5, D-E5-3) dies
  inside `ElectronProcess::sample()` - the two Heitler photons carry its
  kinetic energy AND the 2 m_e c^2 budget away - which is a collision the
  primary did not survive, so the electron loop closes the track with the same
  reason the flight loop gives an absorbing collision. ACCEPTABLE: a viewer
  that wants to tell the two apart already has the SPECIES on the track (only
  a positron can reach this exit) plus the two photons that leave from its last
  vertex, and a seventh enumerator would be a value nothing reads until G6 and
  a second thing every future exit has to choose between. Pinned by "G4 T5
  review - a hard event that destroys the primary names its exit"
  (test_track_electron.cpp), which drives the channel and asserts the reason by
  name.
  THE EXIT ITSELF WAS THE DEFECT, and it is recorded here because the SHAPE is
  what generalises: the loop left through the `while(p.alive)` condition rather
  than through a `break`, so G4-D7's "one local named immediately before each
  exit" mechanism never named it and the track closed as `unknown`. TWO WAYS
  OF MISSING AN EXIT ARE NOW ON RECORD AND THEY ARE NOT THE SAME MISTAKE:
  G4-D7 MIScounted the flight loop's `break`s (eight where there are nine),
  which counting again fixes; this one is not a `break` at all, so no count of
  `break`s however careful could have found it. What finds it is asking of
  every call in the body whether it can kill the primary. The
  `!p.alive` test that closes it is species-blind on purpose, so a later
  process that kills its primary cannot re-open the hole.

* THE RECORDED POLYLINE CROSSES A VOID THE MESH READS ZERO IN, and the two
  pictures are MEANT to disagree there. Vertices are the endpoints of SCORED
  moves (G4-D4), and unclaimed space has no cell to score into, so
  `traverse_void()`'s hops assign `p.position` without booking anything and
  without pushing a vertex. The two vertices bracketing a gap are therefore
  joined by one straight segment drawn THROUGH it, which is where the particle
  actually was - every skipped assignment moves it along its current direction
  with no rotation before the next scored move. ACCEPTABLE, and it is the one
  place the record is deliberately richer than the estimator: a track is a
  record and not a sample, so it owes the truth about where the particle went
  rather than agreement with a tally that has nothing to say about vacuum.
  Pinned positively rather than by absence in "G4 T4 - a flight across
  unclaimed space is one straight segment" (test_track_flight.cpp): the witness
  mesh must show length in the very voxels the loop's own mesh reads exactly
  zero in, which a recorder that simply LOST the crossing would fail.


PHASE 9 G4c — THE RECORDER THROUGH THE REDUCTION
-------------------------------------------------

* A PARTIAL THAT ABANDONED A TRACK CAN NEVER BE FOLDED OR CLEARED AGAIN - it
  is a dead object, deliberately. `TrackRecorder::open()` is sticky until
  `clear()` (a track begun and then left behind by the next `begin_track()`
  rather than closed by an `end_track()` sets `unfinished_`, which the state
  machine cannot un-set), and at G4c T6 `ChunkPartial::clear()` joined
  `merge_into()` in refusing an open track - before it clears anything, on the
  all-or-nothing rule the dirty-tally refusal already follows. So the one
  operation that could reset the flag is the one the flag refuses.
  ACCEPTABLE, and the alternative is worse: a `clear()` that swallowed it would
  return a partial to the pool as though its chunk had finished, and the loop
  exit that skipped its `end_track()` would never be heard from again - which
  is exactly the "half-drawn path filed beside whole ones" G4-D8 exists to
  stop. The state is also unreachable in a real run: the fold is what fails the
  run, and `Simulation::run`'s catch block does NOT return a throwing worker's
  partial to the pool. Pinned by "G4 T6 - a track begun and abandoned closes
  the partial for good" (test_chunk_partial.cpp), which asserts both refusals.

* THE FOLD REFUSES A RECORDER PRESENT ON ONE SIDE AND NOT THE OTHER, IN BOTH
  DIRECTIONS, and that refusal is what makes `merge_into`'s trailing defaulted
  `instr` safe rather than a trap. The argument is defaulted so that all 29
  pre-G4 call sites compile unchanged (G4-D14, T3's precedent); the failure
  mode a default brings is a caller that simply forgot it, and for a recorder
  that failure is SILENT - a partial holding a chunk's tracks folded into a
  master with no recorder drops them with no number moving anywhere, leaving a
  picture short by exactly one chunk and nothing to say so. ACCEPTABLE because
  it is refused rather than absorbed: `require_same_instrument` throws
  `std::invalid_argument` with `require_same_slot`'s message and for its
  reason. THAT is the direction that would otherwise dereference a null - the
  fold is `instr.tracks->merge(*tracks_)`, so a recording partial and a master
  with no recorder is a null call, which is what the mutation drive saw when
  the check was removed. The mirrored direction (a master recording, a partial
  cloned from a wiring without one) is refused too, and its failure is the
  quiet one: the fold is guarded on the PARTIAL's recorder, so it would simply
  do nothing and leave the master a chunk short. Pinned by "G4 T6 - a recorder
  on one side of the fold and not the other is refused"
  (test_chunk_partial.cpp).

* AND THE SAME DOOR REFUSES TWO RECORDERS THAT ARE PICTURES OF DIFFERENT
  HISTORY SETS, which `TrackRecorder::merge` already refuses on its own. Both
  refusals stand, and the duplication is the point: the recorder's throw comes
  from INSIDE `ChunkPartial::merge_into`'s fold, by which time every tally has
  been merged, so on its own it breaks the all-or-nothing rule the whole check
  block exists for - the master ends up holding a chunk's tallies without its
  tracks, which no caller can unwind and no later result looks wrong from.
  `require_same_history_gate` therefore stands with the other checks. The
  reduction's pool cannot produce a mismatch (`clone_empty()` carries the
  caps); a hand-wired caller can, and `ChunkPartial` is public engine API. The
  VERTEX caps are deliberately not checked - they are a budget the recorder's
  merge absorbs (G4-D6), and an unequal one degrades the picture rather than
  corrupting it. Pinned by "G4 T6 - a fold whose two recorders are different
  pictures is refused before anything is merged" (test_chunk_partial.cpp),
  which asserts the master untouched down to the audit.

* A `Simulation` RUN TWICE WITH THE SAME RECORDER RECORDS THE SAME HISTORIES
  TWICE. Since G4c T6 the driver folds each chunk's tracks into the master
  wiring it was constructed with, exactly as it folds the tallies - and for a
  tally a second run is more statistics, while for a recorder it is the SAME
  history index appearing twice in a list whose whole claim is that it is
  ascending and a function of the caps alone. A second run whose master is
  already full records nothing at all and inflates the drop counters instead.
  ACCEPTABLE AT THIS STAGE, and named rather than left to be found: a
  hand-wired caller owns the recorder it built and can clear() it between
  runs, which is the same freedom it has over its tallies. The seam that takes
  the choice away from the caller arrived at G4d T11 - see the entry below,
  which is where the decision itself is recorded.

* A COMPILED SETUP RUN TWICE APPENDS ITS TRACKS A SECOND TIME (G4d T11). The
  entry above is the same behaviour one layer down, where a hand-wired caller
  owns the recorder and can clear() it; here the recorder belongs to the
  `RunSetup`, so the choice is the seam's and this is the choice it made.
  `make_simulation(setup).run(n)` twice leaves the master holding two copies of
  the same tracks, in history order within each pass, truncated by the total
  cap wherever the second pass runs into it.
  IT IS THE TALLIES' OWN RULE, NOT A NEW ONE. "ONE SETUP, ONE RUN"
  (tally_set.hpp) already says a second run re-scores the identical sample into
  the same accumulators - the means hold still and the error bars shrink - and
  a recorder has no accumulator to fold into, so the only thing "again" can
  mean for it is "again in the list". Nothing refuses it and nothing should:
  the master's tracks are all closed, so the merge door has nothing to object
  to, and refusing here would be the seam inventing a rule the tallies beside
  it do not have.
  WHO CAN SEE IT: not `nse_cli`, which compiles once and runs once; a GUI
  pressing Run twice over one setup can, which is why it is written down now
  rather than met in G5. Pinned by "ONE SETUP, ONE RUN: a second run appends
  the same tracks again" (test_run_setup.cpp), which asserts the doubled track
  and vertex counts and that the second half repeats the first history for
  history.

* A TRACK THAT NEVER FITS IS DROPPED WHOLE; ONE THAT RUNS OUT PART-WAY IS
  MARKED TRUNCATED. The two vertex caps produce two different visible
  outcomes and only the second sets `Track::truncated`:
    - `begin_track` on a full recorder (`vertices_.size() >= max_vertices`)
      pushes no `Track` at all - there is no object to mark - and counts one
      dropped track plus the entry vertex it never got, then every later vertex
      of that track as it arrives;
    - `vertex()` hitting either cap mid-track keeps what it has, sets
      `truncated`, and counts the rest;
    - `merge()` does both: an arriving track with no room at all is refused
      whole and counted as a dropped track, one that is cut short is copied
      with `truncated` set.
  So "how much is missing" is the two DROP COUNTERS, and "which tracks are
  incomplete" is the flag - a consumer needs both, and a consumer that read
  only the flag would report a whole picture for a run whose tracks never
  started. Kept + dropped is the same number of ATTEMPTED vertices however the
  caps and the chunk size split the work, which is what makes the counters
  comparable across runs. Nothing outside the engine reads either yet; the
  CLI's three summary rows are G4e T12.


PHASE 9 G4e — THE TRACK EXPORT AND THE STAGE'S CLOSE-OUT
---------------------------------------------------------

* AN OUT-OF-SCOPE HISTORY IS COUNTED NOWHERE, so `tracks_recorded +
  tracks_dropped` is NOT the number of tracks a run produced - it is the number
  the picture was ASKED for. `begin_track()` on a particle whose history index
  is at or above `max_histories` returns having pushed nothing and touched no
  counter: that particle is out of scope, which is not the same thing as
  dropped. A 400-history cask run at the default `max_histories = 8` therefore
  reports whatever the first eight histories produced, and says nothing at all
  about the other 392.
  ACCEPTABLE, and it is the only reading that makes the two drop counters mean
  anything. Counting an out-of-scope history as a drop would make them a
  function of the RUN'S SIZE rather than of the picture's completeness - the
  same eight tracks would report 0 drops at 8 histories and 392 at 400, so
  "is this picture whole?" could no longer be answered from the numbers that
  exist to answer it. What the counters mean is "of what this recorder was asked
  to keep, how much did not fit", and that is stable across run lengths.
  WHO CAN SEE IT: anyone reading summary.csv beside `histories`. The two are
  about different populations on purpose, and this is the note that says so.
  Pinned by the recorder's own scope cases (test_track_recorder.cpp) and by
  tracks_recorded/tracks_dropped reaching the summary unchanged
  (test_report.cpp).

* A TRACK CARRIES THE WEIGHT IT STARTED WITH AND NOTHING ABOUT WHERE THAT WENT.
  `start_weight` is on the TRACK, not on the vertex (G4-D5), and tracks.csv
  exports it in that shape: one number per track, repeated down its rows. Under
  implicit capture the weight decays at every collision, and roulette and the
  per-cell importance split move it in jumps - so a long track's later segments
  can carry a small fraction of the weight the column names, and a viewer that
  scaled a polyline's opacity by `start_weight` along its whole length would
  over-draw the tail.
  ACCEPTABLE, and the alternative was measured against a consumer rather than
  against tidiness: a per-vertex weight grows `TrackVertex` by a quarter - 32
  bytes to 40, MEASURED rather than eyeballed, and the total cap is a memory
  bound multiplied by the reduction pool - for a reader nobody has. The reader
  that does exist is a FILTER ("show me the tracks that mattered"), which needs
  the weight a track entered with and not its history. If a consumer ever needs
  the decay, the vertex is where it goes and the cap arithmetic in
  `track_reserved_bytes()` moves with it, which is the one place that has to.
  The energy column has no such caveat and the difference is worth stating:
  energy IS per vertex, because a segment's energy is what the flux tally booked
  for it and that is the number a coloured polyline needs.

* tracks.csv IS WRITTEN BY BOTH ARMS OF THE CROSS-THREAD CSV CHECK AND COMPARED
  BY NEITHER, deliberately, and it is the second file in that directory the
  check skips. Two reasons, and only the first is electron_spectrum.csv's:
  examples/cask.nse records nothing, so the file is one header line in both arms
  and byte-comparing it would add a green tick over no data. The second is the
  one that survives someone enabling `[tracks]` in the committed scenario -
  check_cross_thread_csv.cmake's rule 3 reads a data row's SECOND-TO-LAST column
  as "the score" and requires it non-zero somewhere, and on a track row that
  column is `z_cm`. A z of exactly 0 is an ordinary place for a particle to be,
  so the scan would be asserting something untrue about a file it had misread.
  ACCEPTABLE because the claim is asserted properly elsewhere and more strongly:
  the recorded set's invariance is pinned across TWO axes - thread count and
  chunk size - against the whole recorded state rather than against bytes, in
  the test binary (test_reduction.cpp, G4c T8). A process-level pin was costed
  at G4e and declined: four more cask runs in the ordinary suite on every
  platform, for "and the CLI wrote out what the engine held", which the two
  process arms and the golden-header case already say.

* THE PRE-RUN MEMORY LINES ARE STDERR AND ARE THEREFORE ABSENT UNDER --quiet.
  Both the mesh's and, since G4e, the recorder's sit inside `if(!options.quiet)`
  with the rest of the progress block, so a `--quiet` run reserves exactly the
  same memory and says nothing about it. ACCEPTABLE and not worth an exception:
  --quiet's whole contract is that stderr stays empty (a process case asserts
  it), and a memory figure is progress information rather than a result - the
  caps that produced it are in the scenario file the run was given. Worth
  writing down only because it is the obvious place to look for the line and not
  finding it looks like a defect: a scripted run in a CI arm is exactly the one
  that will be --quiet.

* THE RECORDER'S RESERVE IS AN ADDRESS-SPACE BOUND AND ITS RESIDENT FOOTPRINT
  IS WHAT IT ACTUALLY RECORDED - which is NOT how a mesh behaves, and the CLI
  prints the same shape of line for both. A recording run reserves both arrays
  from `max_vertices` at construction and never grows them, so
  `track_reserved_bytes()` x `reduction_pool_slots()` is what the run
  COMMITS; but `reserve()` touches no page, so only the prefix a run fills is
  ever resident. MEASURED at G4e T13, 400 cask histories at chunk 25 with the
  recorder's cap raised to 1000.0 MiB per slot: peak RSS rose by 83.4 MiB at
  one thread and 112.0 MiB at four, against reserves of 4000 and 7000 MiB - the
  83.4 being almost exactly the ~80 MiB the run's 1.79M vertices and 484k tracks
  occupy, and the extra 28.6 MiB at four threads being what the partials had
  touched before they merged.
  ACCEPTABLE, and the CLI's line is right as it stands: it is labelled as what
  is reserved, and a bound that a run happens not to reach is still the bound
  the caps promise. Recorded because a MESH's line predicts RSS almost exactly
  (the settle sweep touches every accumulator, measured to within 1% at G3c
  M13) and this one does not, so a reader who has learned to trust the first
  would mis-read the second. Where the difference bites is a machine with
  overcommit off, where the reserve has to be satisfiable whether or not it is
  ever touched - which is the case the caps exist to let a user control.


PHASE 9 G5a — THE APP'S GUI-FREE CORE, THE SNAPSHOT AND THE PUBLISHER
----------------------------------------------------------------------

* NSE_BUILD_APP=OFF NO LONGER MEANS "NO APP CODE IS COMPILED" — it means no GUI
  code is compiled (G5-D1, G5-O6). `nse_app_core` holds the app's logic and is
  added OUTSIDE that branch, which is nse_cli's own argument one seam over: it
  is the part of a front end that can be exercised with no window. It is built
  whenever something LINKS it - the GUI, or the tests - so the engine-headless
  and sanitiser configurations compile it (their test binary links it) and a
  CLI-only build does not. What that buys is not tidiness - it is the only way the sanitiser
  leg, which configures the app OFF for a good reason (the GUI's driver stack
  is not ours to sanitise), can ever see the stage's threaded code.
  ACCEPTABLE, and the guarantee people actually rely on is untouched: the
  engine has no GUI dependency, and NSE_BUILD_APP=OFF still never downloads
  GLFW/ImGui/ImPlot. Recorded because the option's NAME now says slightly less
  than it used to, and a future reader will assume the old meaning: the option's
  help text and the root CMakeLists' comment both say so at the line.

* THE APP'S THREADED CODE IS OUTSIDE THE THREAD-SAFETY CHECKER'S SCAN ROOTS,
  and that is a decision rather than an omission. `scripts/lint/
  check_thread_safety.py` asks whether the ENGINE declares anything writable
  that two workers would share; its roots are engine/include and engine/src.
  `SnapshotPublisher` EXISTS to hold shared mutable state behind a mutex, so
  extending the checker over app/core would ask it a question whose right
  answer is "yes, on purpose".
  ACCEPTABLE because the instrument that fits is the one this stage arranged
  for: the publisher's cases carry `[threads]`, which is the tsan job's entire
  selection, and the [threads] floor at the foot of tests/CMakeLists.txt is what
  stops a case quietly losing the tag.

* A TRACK BUDGET COUNTS TRACKS, SO IT CAN CUT A HISTORY IN HALF. A history is a
  set of tracks (the primary plus every secondary), and `decimate_tracks` keeps
  the first N in the recorder's own ascending-history order - so a budget that
  lands mid-history draws some of that history's tracks and not the rest.
  ACCEPTABLE, and the alternative is worse: keeping whole histories would make
  the picture's size depend on how many secondaries the physics happened to
  produce, and a budget of 1 could then draw nothing at all. What makes it
  honest is the rule the recorder already set (G4-D7, "never silently truncate
  the picture without saying so"): the snapshot carries `total_tracks` and
  `total_vertices` beside what it kept, plus the recorder's own two drop
  counters, so a panel can say "200 of 4812". Pinned in tests/app/
  test_run_snapshot.cpp at every budget including 0 and one larger than the set.

* THE SNAPSHOT REQUEST TRAVELS AS ONE VALUE (Phase 9 G6c C-D1, REPLACING THE
  G5a ENTRY THAT SAID IT WAS TWO ATOMICS READ HALF CHANGED). Until G6c the UI
  wrote the axis, the plane and the track budget as three independent relaxed
  atomics, and a callback landing between two of those writes read the older
  axis with the newer index for at most one callback - which answered with a
  valid slice of a plane nobody asked for, or an out-of-range request answered
  as an unavailable slice, both of which a panel already handled. G6c adds a
  DISPLAY BUDGET and a VOXEL SELECTION to the same request, and those cannot
  join that: `row` and `col` index (y, z) on x and (x, y) on z, so a voxel read
  against the other request's axis is a voxel belonging to neither plane, which
  is the combination G6-D3 says the UI must never be able to see.
  So there are no atomics left to read half changed. The publisher guards ONE
  `SnapshotRequest` with its own small mutex, written by the UI's named request
  calls and copied once at the top of `on_progress`. The cost G5-O3 warned
  about is not incurred: the window is a struct copy, the lock is never held
  across a fill, a mesh walk, a track copy or any GL work, it is a DIFFERENT
  lock from the publish mutex and the two are never nested - so a frame still
  never waits on a fill and a merge still never waits on a frame. Pinned by a
  `[threads]` case that alternates between two coherent requests while a
  threaded run publishes and requires every snapshot taken to be an answer to
  one of them whole.

* A CANCELLED RUN CAN COPY THE TRACK SET MORE THAN ONCE, and an ordinary run
  never does. The copy-once rule keys on G4-D15's frozen-set formula - the set
  is complete once chunk `(min(max_histories, n_histories) - 1) / chunk` has
  merged - and a run cancelled BEFORE that chunk never reaches it. Rather than
  leave the picture blank because the user pressed Stop, the publisher re-takes
  the set on each callback that reports a cancel.
  ACCEPTABLE and bounded: a cancel stops CLAIMING, so what is left to merge is
  what was already claimed - a handful of chunks - and the last copy is the
  final picture. The count is reported rather than argued
  (`SnapshotPublisher::track_copies()`) and the ordinary path is pinned at
  exactly 1 by a `[threads]` case that was driven: made to copy per callback,
  it fails. The OTHER thing that costs a second copy is the UI moving its track
  budget, which is deliberate and is the entry below.

* A TRACK BUDGET CHANGED WHILE A RUN IS LIVE IS ANSWERED BY THE PUBLISHER, AND
  ONE CHANGED AFTER IT HAS ENDED BY THE CONTROLLER (Phase 9 G6c C-D2, extending
  the G5a entry that said the second changed nothing). The publisher re-takes
  the track set on the next CALLBACK when the number has moved since the
  standing copy, which is what stops a frozen set turning
  `request_track_budget` into a request in name only; a finished run makes no
  further callbacks, so until G6c a slider moved then left the last picture
  standing.
  THE OBJECTION THAT ENTRY RAISED WAS THE RIGHT ONE and it is what the answer
  is built on: honouring it after the run means reading the recorder from the
  UI thread, and the recorder is the engine's object, lent to an OBSERVER for
  the duration of one call (run_options.hpp). The controller's refresh is not
  that read: it happens only once `collect()` has joined the worker, which is
  the same precondition the CSV export has read the master tallies under since
  G5c-D6, and the recorder of a collected run cannot change - so the copy is of
  the WHOLE of what that recorder holds, at whatever budget was asked for.
  WHAT THAT DOES NOT MAKE IT IS `complete`, and the distinction cost a defect
  (corrected at the G6d review; the sentence here used to run the two together).
  The flag answers "did the RECORDER reach its freeze", which is a fact about
  the run and not about the copy: a re-decimation cannot change it, so the
  refresh CARRIES it. Stamping it true relabelled a cancelled run's track
  picture "the recorded set is complete" the moment any control moved. "Short
  of the history gate" does remain a question for the progress and the
  invariants; "cancelled" is this flag's, and G6d's Tracks panel reads it.
  WHAT HAS NOT CHANGED is the honesty rule: the snapshot carries `total_tracks`
  and `total_vertices` beside what it kept, plus the recorder's own two drop
  counters, so a picture that shows 200 of 4812 says so rather than showing a
  stale fraction in silence. Pinned in tests/app/test_snapshot_publisher.cpp,
  which drives the callbacks by hand for exactly this reason - above one thread
  the cadence is a race (G2-O7), so a claim about WHICH callback answers a
  request cannot be written against a threaded run - and in
  tests/app/test_run_controller.cpp for the post-run half - which that file did
  NOT carry when G6c landed, and the G6c review added: the committed cask
  records no tracks, so every controller case ran with a null recorder and the
  refresh's track path was never entered while this entry said it was pinned.
  THE POST-RUN COPY IS ALSO ONCE-ONLY, on the publisher's rule rather than
  beside it. A refresh is asked for by whatever control moved, so re-taking the
  vertices for a PLANE change would be the per-call cost G4-O4 warns about,
  arriving on the UI thread instead of the worker's. The standing copy is kept
  when it already holds the prefix this budget asks for - a comparison against
  `total_tracks` and the kept count, not a remembered number - and the case
  asserts it by the IDENTITY of the shared payload. That comparison asked
  `complete` too until the G6d review, which made a CANCELLED run re-copy its
  tracks on every unrelated refresh: the copy a cancel triggers is of the final
  recorder like any other, and `can_refresh()` has joined the worker, so the
  flag says nothing about whether the standing copy is current.

* A MESH SLICE IS UNAVAILABLE, NOT AN EXCEPTION, WHEN THE MASTER TALLY HAS NOT
  SETTLED. Every MeshTally reader refuses an unsettled accumulator, and the
  publisher reads the master mid-fold - inside the merge critical section,
  where a throwing observer is a RUN failure (G2-D9). A merge settles the
  master, so this is true on every ordinary callback; where it is not, the
  snapshot reports the slice as unavailable, which is exactly what an
  out-of-range request already gets.
  ACCEPTABLE because a panel has to draw the unavailable case anyway (a run
  with no mesh, a stale index), and the alternative - a run killed by its own
  progress bar - is not a trade worth making for one frame of a heatmap.

* STOP TAKES A CHUNK TO LAND, AND THE PANEL SAYS "stopping" RATHER THAN
  "stopped" (Phase 9 G5b A4). A cancel is polled BEFORE EACH CHUNK CLAIM
  (G2-D8), so a run ends on a chunk boundary: on the committed cask at ~25 ms
  a history, a 1024-history chunk is ~26 s. `RunController::request_stop()`
  therefore raises the flag and returns - it does NOT call `wait()` - and
  `cancelling` is a STATE the panel draws for as long as the chunk in flight
  takes to merge, with `poll()` collecting the run once `AsyncRun::running()`
  goes false.
  ACCEPTABLE, and the alternative is not: a Stop that waited would freeze the
  window for the rest of the chunk and be indistinguishable from the hang the
  smoke run exists to catch. Pinned in tests/app/test_run_controller.cpp, which
  presses Stop mid-run at a chunk of 32 (~0.8 s of transport) and requires the
  call itself to return in under 0.4 s.

* A SECOND RUN COMPILES A SECOND TIME, AND THAT IS THE FIX RATHER THAN THE COST
  (Phase 9 G5b A4). A TallySet accumulates and is never cleared, so a second
  run over one compiled setup replays the identical histories into the same
  accumulators: the means hold still, the relative error falls by
  1/sqrt(passes) on no new information, and a recording run appends the same
  tracks a second time. Three places in the tree had already written that down
  and named a GUI Run button as the consumer that would meet it
  (tally_set.hpp, run_setup.hpp's "ONE SETUP, ONE RUN", and two entries above).
  The controller marks a setup SPENT the moment a run can have folded into it
  and compiles a fresh one on the next Run.
  ACCEPTABLE: a compile is milliseconds against a run's seconds-to-hours, and
  the old setup is RELEASED BEFORE the new one is built, so the peak stays at
  one compiled run rather than two. The visible consequence is that a second
  Run over an unchanged scenario reproduces the first exactly, which is what
  the case asserts - flux and error bars bit for bit.

* THE SCRIPTED PASS'S RUN USUALLY DOES NOT FINISH, AND THE EXIT CODE IS STILL 0
  (Phase 9 G5b A6). `--frames` is the app's HARD BOUND and `--autorun` never
  extends it: the loop ends on the frame budget whether the run is over or not,
  and the RunController's destructor cancels and joins on the way out. On the
  committed cask a 200-history run is ~5 s of transport against a 200-frame
  budget a headless llvmpipe loop spends in about one, so the smoke's run is
  still going when the window closes.
  ACCEPTABLE, and deliberately so: a check whose greenness depended on which of
  the transport and the frame budget won on a shared runner would be a flake,
  and a GUI job that hangs costs a whole runner. What the pass asserts instead
  is the WIRING - a run starts, every panel draws it, the app exits 0 - and the
  exit line names the run's TERMINAL STATE so a run that did not finish says so
  rather than passing in silence. The live publish path stays where it already
  is: tests/app's `[threads]` cases.

* AT THE DEFAULT CHUNK THE SCRIPTED PASS SEES ONE CALLBACK, THE FINAL ONE
  (Phase 9 G5b A6). 1024 is a compatibility constant (run_options.hpp - it
  selects the summation order), so a 200-history autorun is ONE chunk and the
  progress line reads 0 / 200 for the whole pass.
  ACCEPTABLE because the two ways out are both worse: lowering the app's
  default chunk to buy a livelier smoke would make the app disagree with
  `nse_cli` at exactly the settings G5c's byte-identity case compares, and
  raising the history count to reach a second chunk costs ~26 s of runner per
  arm. The CLI's cross-thread check learned the same arithmetic one seam over
  (scripts/check_cross_thread_csv.cmake: "at the default chunk of 1024 a few
  hundred histories is ONE chunk").

* THE APP'S CSV EXPORT IS BYTE-IDENTICAL TO `nse_cli run --csv`'s IN EVERY FILE
  BUT ONE ROW, AND THAT ROW IS A WALL CLOCK (Phase 9 G5c A8). The gate for this
  part is that the two directories match for the same scenario, seed, chunk,
  thread count and `--mesh-slice`, and RUN by hand at the part's close they do:
  six of the seven files compare equal byte for byte, and `summary.csv` differs
  in exactly one line, `seconds`. That figure is `RunResult::seconds`, a
  measured elapsed time, so two processes cannot produce the same one - and a
  summary that did not carry it could not report the run's own duration at all
  (it is also what the FOM is computed against, which is why the report warns
  that a FOM is comparable only at equal thread counts).
  ACCEPTABLE, and the alternative is worse: rounding, quantising or dropping
  the field to make a diff clean would either lose the number or make two
  genuinely different runs compare equal. What the identity is ABOUT - every
  physics number, every error bar, every folded dose, the audit, and the
  parameters that make a run reproducible from its own contents - is exact, and
  that is what tests/app/test_results_export.cpp asserts file by file against
  the engine's own writers. A consumer diffing two exports should expect the
  `seconds` row to differ and nothing else.

* AN EXPORT IS REFUSED WHILE A RUN IS IN FLIGHT, AND THAT IS A RACE AND NOT A
  TIDINESS RULE (Phase 9 G5c-D6). `nse::sim::report`'s writers read the MASTER
  tallies directly (`setup.tallies().flux(...)`, `mesh->voxel_flux(...)`), and
  a worker folds into those same objects under the engine's merge lock, which a
  UI-thread writer does not hold. `RunController::export_results` therefore
  refuses while `busy()`, with a message rather than an exception, and the
  Export button is greyed on the same query.
  ACCEPTABLE: the numbers a mid-run export would write are a snapshot nobody
  asked for, and the panel is already showing the live ones. The visible
  consequence is that Export is unavailable until the run has been collected -
  a cancelled run counts as collected, and its export carries `cancelled,1`.
  Pinned by a `[threads]` case that starts a real run, has the export turned
  down, stops the run, and takes the same export.

* A RUN THAT THREW CANNOT BE EXPORTED, THOUGH ITS NUMBERS ARE STILL SHOWN
  (Phase 9 G5c-D1). A run that throws makes no final callback and the
  controller clears its result, so the master tallies hold however many chunks
  had merged. The Results panel still draws that last frame - it is the only
  account of how far the run got - and LABELS it as not a result; the export
  refuses, because the files it writes are a finished run's numbers and a
  consumer has no way to tell a fragment from a run.
  ACCEPTABLE, and the asymmetry is the point: a picture a user is looking at
  can be labelled, and a CSV written into a directory cannot.

* A RESULTS PANEL DRAWS A DASH FOR A RUN THAT MEASURED NOTHING (Phase 9
  G5c-D8). An accumulator with no scores in it reports a mean of 0 and a
  relative error of 0, which is indistinguishable from a real all-zero tally.
  So the view-model marks every value UNMEASURED while `histories_done == 0`
  and the panel draws "-" rather than a column of zeros. Three neighbouring
  states read differently on purpose: a tally switched off says "off", a dose
  with no table named says "not folded", and a relative error of +inf - which
  `MomentAccumulator::relative_error` returns deliberately for a zero mean with
  a real spread - is printed as "inf", because it is a REAL answer ("this
  estimate is untrustworthy") rather than a missing one.
  ACCEPTABLE and intended: the one thing a results panel must never do is show
  a number no history produced. An infinite R never reaches an error bar
  either - the view-model's `flux_error` is zero wherever R is not finite,
  because a bar of infinite length is a plot that draws nothing at all.

* APPLY WHILE A RUN IS GOING DISCARDS THE HISTORIES ALREADY RUN, AND ASKS FIRST
  (Phase 9 G5d, D11 / G5-D5). The edit model owns THE scenario the app is
  editing and `RunController::start()` takes a COPY of it, so an edit made
  during a run reaches nothing the worker is holding - it is the pending
  scenario D11 asks for, and what makes it pending is that nothing has copied
  it yet. Pressing "Apply & restart" therefore cancels the run in flight and
  starts the edited scenario once that cancel has landed: the partial run's
  histories are thrown away rather than mixed into a result belonging to a
  different scenario.
  ACCEPTABLE and the alternative is not: a TallySet accumulates and is never
  cleared, so folding a second scenario's histories into the first's tallies
  would produce a mean of two different runs under one confident error bar,
  which is the defect the spent-setup rule exists to prevent one seam over. The
  confirm dialogue is what makes the cost visible; the cancel is polled before
  each chunk claim, so the restart happens on the next chunk boundary rather
  than at once.
  THE WAIT IS SPREAD OVER FRAMES rather than taken inside the frame the button
  was pressed in, which is Stop's own argument (a wait() there would freeze the
  window for a chunk and be indistinguishable from a hang). The ORDER G5-D5
  asks for is unchanged - cancel, wait, replace, restart - and no scenario is
  ever replaced under a live worker.
  AND STOP TAKES AN APPLY BACK. Because the wait is spread over frames, an Apply
  that has raised the cancel flag has one thing of it left - the restart - and
  Stop clears it, so a user who changes their mind while the panel says
  "Restarting" gets the run stopped rather than the edited one started. Found in
  the G5d review pass, where the flag was raised and the restart went ahead
  anyway.

* A NUMERIC BOX THAT DOES NOT READ KEEPS THE TEXT AND CHANGES NOTHING (Phase 9
  G5d-D3). Every numeric box in the app is a TEXT box over one reader in
  `nse_app_core`, because `ImGui::InputScalar` cannot be made to refuse - it
  parses a U64 box with `sscanf("%llu")`, so a typed "-1" arrived as
  18446744073709551615, and the threads box CLAMPED one to 0, which means
  "every core". A refused entry now leaves the model exactly as it was, keeps
  the characters the user typed, and shows the reader's reason under the box.
  ACCEPTABLE and deliberate in three visible ways: nothing is filtered as it is
  typed (a filter that swallowed the minus sign would be the same substitution
  one layer earlier); the box keeps a refused entry until it reads, so it does
  not silently snap back to the model's value; and a leading minus is
  legitimate in a MEASUREMENT box (a corner at -50 cm) and refused in a COUNT
  box, which is why the reader has two entry points rather than one with a
  flag. The non-finite spellings ("inf", "nan") are refused everywhere, because
  no scenario file can carry one.

* THE VALIDATOR'S MESSAGES ARE SPLIT IN TWO BY THE SENTENCE THEY CARRY (Phase 9
  G5d-D4). `sim::validate()` consults the DataSet "only for availability
  questions ... never for physics", and the app shows those separately: a rule
  about the SCENARIO greys the Run button, a rule about this INSTALLATION
  ("neutron.bin ... did not load") does not, because a user cannot fix it by
  typing and the refusal for it comes from compile(). The split is read out of
  the messages - every availability rule says "did not load", and no scenario
  rule can, since a scenario cannot fail to load.
  ACCEPTABLE, with the exposure named: on a COMPLETE DataSet the question does
  not arise at all (no availability rule can fire, so the split is exact by
  construction), and that is every ordinary installation and every CI job but
  the app-smoke run's second arm. Where a library really is missing, a reworded
  engine message would move a message from one list to the other rather than
  lose it - so a case validates the committed cask against a data directory
  that does not exist and requires the two lists together to be exactly what
  validate() returned, with every "did not load" message in the second.

* A RUN OVER THE MEMORY CEILING IS REFUSED, NOT WARNED ABOUT (Phase 9 G5-D6,
  G5d-D6; the discharge of G3-O4). The reduction allocates one copy of every
  mesh and every recorder per pool slot as well as the master, so what a
  scenario costs is a function of the THREAD COUNT and not of the scenario
  alone: a mesh at the 2M default cap is 313 MiB across 4 copies at one thread
  and 10.0 GiB across 131 at a hundred and twenty-eight, and every one of those
  is validate-clean, because `max_accumulators` bounds ONE copy. The app
  therefore refuses to START a run whose whole-run footprint exceeds a fixed 4
  GiB ceiling, and says the figure, the copies and the thread count that
  produced it.
  ACCEPTABLE, and the alternatives are worse in writing: a warning a user
  clicks through is the same dialogue box with an extra step; a fraction of
  physical memory is right in spirit and needs three platform paths inside a
  library that depends on the engine and the standard library and nothing else;
  and the cap-based ceiling the plan assumed cannot fire at all, because the
  footprint is under it by construction. 4 GiB sits above a default-capped mesh
  on an ordinary desktop (860 MiB at eight threads, 1.45 GiB at sixteen) and
  refuses it at sixty-four - a workstation whose owner can raise the ceiling
  with NSE_MEMORY_BUDGET_MIB. The CLI is unchanged and unpoliced: it prints the
  same figure and runs anyway, which is right for a tool whose user typed the
  thread count on the command line they are watching.

* THE FOOTPRINT IS HOST-DEPENDENT AT `threads = 0`, SO THE SAME SCENARIO CAN BE
  REFUSED ON ONE MACHINE AND RUN ON ANOTHER (Phase 9 G5d-D7). "Every core"
  means this machine's, and the pool multiple is computed from the worker count
  it resolves to, so `run_footprint` is not a pure function of its arguments
  there - which is correct, and is why the refusal names the copies and the
  resolved thread count rather than only the bytes.
  ACCEPTABLE: the number a user needs is what this run will cost HERE. The
  sentence they get is one they can act on ("6.7 GiB across 17 copies at 16
  threads (every core)"), and typing a thread count makes the figure
  reproducible.

* A MESH THIS MACHINE CANNOT INDEX COSTS +INF BYTES RATHER THAN A BRANCH (Phase
  9 G5d-D5, G5d-D7). `mesh_footprint` is total over a spec nothing has
  validated - the GUI asks while the user is still typing - so a voxel product
  that overflows `std::size_t` comes back marked unrepresentable, and
  `run_footprint` turns that into an infinite byte count. The budget's `>`
  answers it exactly as it answers 82 GiB, and `format_bytes` renders it as
  "more memory than this machine can address" rather than "inf GiB".
  ACCEPTABLE: R27 refuses the same mesh in the user's own terms the moment
  validate() runs, so the infinite figure is a belt-and-braces answer for the
  frame in between rather than the only report of the problem.

* THE TRACK CAPS ARE COUNTED IN DOUBLE, BECAUSE THE ENGINE'S OWN FIGURE WRAPS
  (Phase 9 G5d-D6). `transport::track_reserved_bytes` multiplies in
  `std::size_t`, and R31 declines to bound `max_vertices` on purpose ("a
  resource failure rather than a defect in the scenario"), so a large enough
  cap comes back as a SMALL number - which is precisely the case a budget fed
  from that result would wave through. The footprint computes the recorder's
  reservation in double from the caps, using `track_reserved_bytes` itself for
  the per-slot cost so there is still one definition of it.
  ACCEPTABLE and asserted both ways: below the wrap the two agree exactly, and
  above it the double figure is the one that gets the run refused.

* MOVING A LAYER MOVES WHAT IT IS MADE OF, NOT ITS RADII AND NOT ITS IMPORTANCE
  (Phase 9 G5d A11; the importance half corrected in the second review pass).
  The Geometry panel's up/down buttons swap two shells' label and material and
  leave their outer radius, their half height and their importance where they
  are. Swapping the whole ShellSpec would carry the radii along and produce a
  stack that no longer increases outward, which R3 refuses - so the obvious
  reading of "reorder" is one that always yields an invalid scenario.
  ACCEPTABLE and it is what a user means: "put the lead inside the concrete" is
  a statement about the materials, not a request to turn the geometry inside
  out. The radii stay editable in their own boxes, so a genuine change of
  dimensions is two numbers rather than a hidden consequence of a button.
  AND THE IMPORTANCE IS PART OF THE NESTING, which A11 did not see: it is the
  cell's GEOMETRY-SPLITTING importance, a schedule over DEPTH with one rung per
  layer (the committed cask reads 1, 1, 2, 4, 8, 16 outward). Carried along with
  its material it leaves a ladder that steps DOWN somewhere on the way out, so
  particles are rouletted at the interface where the shield begins. That is not
  a wrong ANSWER - splitting and roulette are weight-preserving, so the run
  stays unbiased - and it is worse than one that is refused: R4 asks only that
  an importance be finite and positive, so nothing complains and the run is
  simply much noisier for the same seconds. The rung belongs to the position;
  what a layer is made of moves without it.

* A SLICE MOVED AFTER A RUN HAS ENDED NOW MOVES THE PICTURE TOO, ON THE NEXT
  FRAME (Phase 9 G6c C-D2, REWRITING THE G5d-D8 ENTRY THAT SAID IT CHANGED THE
  LABEL AND THE EXPORT AND NOTHING ELSE). That entry was right about the code
  it described: the slice was a REQUEST the next observer callback honoured, a
  finished run makes no further callback, and the drawn frame therefore kept the
  plane it was filled at while the export followed the box. Its stated
  alternative - "re-slicing a finished run's mesh from the UI thread is a read
  of the MASTER tallies with no lock" - is exactly the read the export has been
  making since G5c-D6, under exactly one precondition: NOT `busy()`, so the
  worker is joined. G6c applies that established rule to a COPY instead of a
  file. `RunController::poll()` services at most ONE refresh per frame, through
  the same pure fill functions the publisher uses, for a run that is collected,
  readable and finished.
  WHAT DOES NOT MOVE is the run: the refresh re-fills the frame with the
  RETAINED progress, so the histories, the seconds, the rates, the figure of
  merit and every spectrum come back bit-identical to the final callback's
  (asserted field by field). It reads - it starts nothing, re-runs nothing,
  folds nothing and touches no engine state.
  A FAILED RUN REFRESHES NOTHING and stays labelled failed: its master tallies
  hold however many chunks had merged, which is the fragment `export_results`
  already refuses to write, and a fragment is not a picture either. Neither does
  a run that has not published, nor one that was discarded - and a request made
  while a run is still going is answered by the publisher AND leaves the flag
  standing, so a run whose selection moved gets exactly one refresh when it
  ends. That is also the answer to "the run completed between the request and
  the callback". A selection never crosses a scenario: `start()` and
  `drop_run()` spend the flag, and `drop_run()` spends the voxel with the plane.
  AND A SELECTION NEVER CROSSES AN AXIS, at either door. `request_mesh_axis`
  spends the voxel when the mesh is turned a different way up;
  `request_mesh_slice` carries an axis too, and until the G6c review it did not
  - so a caller moving both at once (which the picking seam G6e adds is exactly
  the caller to do) carried a selection into a plane whose `row` and `col` index
  different grid axes. The rule belongs to the AXIS, so it lives at both - as
  ONE definition (`RunController::set_mesh_axis`) rather than one spelling per
  door, because a rule written at each door is a rule free to hold at one of
  them, which is how this defect arrived in the first place.
  AND IT IS A CHANGE THAT SPENDS IT, NOT A CALL. `request_mesh_axis` spent the
  voxel on every call until the pass after that review, which is a THIRD rule
  again: restating the axis the request already carries states nothing new, and
  a caller that names its current axis beside a pick - the picking seam again -
  lost the pick it had just been handed. Both doors now spend it only when the
  axis actually moves, and a case drives each.
  The PLANE moving along one axis does not spend it either: every plane of one
  stack indexes the same two grid axes, which is what lets a crosshair hold
  still while a user steps through them.

* THE APP'S DEFAULT MESH PLANE IS THE MIDDLE ONE, RESOLVED AT `start()` (Phase
  9 G5d-D8). `nse_cli --csv` with no `--mesh-slice` writes the middle plane
  along z; the app's request struct starts at z:0, because the middle plane is
  a function of a grid that does not exist until something is compiled. The
  controller therefore fills the default in when it reads the invariants off a
  compiled run, and only when the user has not chosen a plane - an explicit
  choice is never overridden by a recompile.
  AN AXIS IS NOT A PLANE, and the second review pass had to say so in code: the
  Tallies panel's two slice controls both went through `request_mesh_slice`, so
  turning the mesh a different way up recorded a choice the user had not made
  and froze the index at whatever the z default had left there. On the committed
  8x8x8 cask that is invisible (every axis has the same middle plane); on a mesh
  that is not a cube it is a picture of plane 0, or of a plane past the end of
  the axis being looked at, and an export to match. The axis has its own entry
  point now and it spends no default.
  AND THE DEFAULT IS RESOLVED WHEN THE AXIS MOVES, NOT ONLY AT THE NEXT
  `start()`, which is the third review pass's finding and the half the second
  pass left standing. Resolving it at start() alone fixed the axis chosen BEFORE
  a run and nothing else: on a finished 4x8x16 run the request sits at the z
  default of 8, and choosing x leaves x:8 - a plane x does not have. A run that
  has ended publishes no further callback, so nothing corrects it; the panel
  says the export will write x:8 and `write_mesh_slice_csv` answers that with a
  header and no rows, which is a CSV a consumer reads as a mesh with nothing in
  it. The controller resolves the middle plane of the NEW axis in the same
  press now, from the compiled run's own plane counts, and still records no
  choice.
  WHAT IS STILL ANSWERED RATHER THAN REFUSED is an index the USER typed that the
  mesh does not have (a plane chosen on z, carried onto x by a later axis
  change, or a mesh spec edited under it): that is the caller's index, and both
  the snapshot and the writer answer it - an unavailable slice, and a header
  with no rows - exactly as they do for `nse_cli`. A case pins each. The
  difference is who chose: a default this app resolved must name a plane that
  exists.
  ACCEPTABLE: two exports of one run at each side's own default now differ in
  `seconds` and in nothing else, which is what the byte-identity gate says. The
  equality with the CLI is ASSERTED by a case rather than shared as a function,
  because `nse_cli` does not link `nse_app_core` and the two sides do not take
  the same input (a compiled `MeshGrid` there, the snapshot's plane counts
  here); the reason is written at both.

* SWITCHING A RESTRICTED ELECTRON CUT OFF FORGETS ITS VALUE (Phase 9 G5d A11).
  `w_cut`, `k_cut` and `electron_s_max` are the only three scenario fields that
  may carry +inf, which means "no restriction" rather than a magnitude, so the
  panel gives each a checkbox and a box. Unticking the box writes +inf, and
  ticking it again starts from a fixed value rather than from whatever was
  there before - the recommended 0.01 MeV for the two cuts, and the ENGINE's own
  default for the step cap, which is 0.3 TRANSPORT MEAN FREE PATHS and not a
  length (the box says so since the second review pass, where the label read
  "cm").
  ACCEPTABLE: a scenario file has nowhere to keep the value of a switch that is
  off, so remembering it would be app state that a save-and-reopen would lose -
  a control that behaves differently in a fresh session is worse than one that
  always starts from the same place.

* A NAME TOO LONG FOR THE BOX IS SHOWN RATHER THAN OFFERED (Phase 9 G5d, found
  in the review pass). The app's text boxes share the numeric boxes' fixed
  64-byte buffer, which nothing this app FORMATS can reach - a double at 17
  significant digits and its exponent fit twice over - and which a scenario
  NAME or a shell LABEL read from a file can. So a field of 64 characters or
  more is drawn as a disabled line saying how long it is, and the panel offers
  no box for it.
  ACCEPTABLE, and it is the material combo's rule one file over (a shell
  carrying an inline composition is shown rather than offered a preset list):
  the alternative is a box seeded with the truncation, whose first keystroke
  writes that truncation back and deletes the rest of the name silently. What
  the format allows is unchanged - R1 and R3 bound a name's CHARACTERS and not
  its length, the writer and the reader carry any length, and editing one of
  these in the file still works.

* THE macOS LINKER WARNS THAT THE ENGINE IS NAMED TWICE, AND BOTH NAMES ARE
  CORRECT (Phase 9 G5d, after the second review pass merged). Linking
  `nse_tests` and `nse_app` on macOS prints, once per binary:
      ld: warning: ignoring duplicate libraries: '../engine/libnse_engine.a'
  Both targets name `nse::engine` themselves, because both use it directly, and
  both also link `nse_app_core`, whose own engine link is PUBLIC - it has to be:
  `edit_model.hpp` includes `nse/sim/scenario.hpp`, so an `EditModel` puts
  engine types into the translation unit of anyone who includes it. Two paths to
  one archive, so CMake emits it twice: once where the target asked for it, and
  again after `nse_app_core`, because a dependency must follow everything that
  depends on it for a linker that scans each archive once and never looks back.
  Measured on the Linux tree rather than inferred: `nse_tests`' link line lists
  libnse_engine.a first and fifth of six archives, and `nse_cli` - whose only
  path to the engine is the direct one, since `nse_cli_io` links no engine -
  lists it once and warns nowhere.
  ACCEPTABLE, and the binaries are identical either way: the second encounter
  with an archive resolves nothing, because every member the link needs was
  pulled on the first pass. GNU ld rescans in silence; Apple's newer linker
  de-duplicates up front and says that it did.
  THE DECLARATIONS STAY AS THEY ARE. Dropping the direct `nse::engine` from
  either target would silence the warning by making the build say something
  untrue - `nse_tests` is mostly ENGINE tests, and would then be getting the
  engine only because an app library happens to re-export it. The build files
  are the seam map in executable form; a quieter link line is not worth a false
  entry in it.
  THE LEVER EXISTS AND IS NOT PULLED YET. CMake's CMP0156 (3.29) generates the
  link line from the linker's capabilities, and the 3.31 modules say what that
  means here: `Platform/Linker/Apple-AppleClang.cmake` sets `ORDER=REVERSE
  DEDUPLICATION=ALL`, so on macOS the policy would drop the repeat and the
  warning with it, while `Platform/Linker/GNU.cmake` sets no profile at all, so
  the default SHARED_ONLY de-duplication stands and static archives keep their
  repeats. Measured with CMake 3.31.6 on this container: configured with
  `-DCMAKE_POLICY_DEFAULT_CMP0156=NEW` the Linux link line does not move - two
  entries before and two after, with CMP0179 NEW as well - which is the point.
  The change would act ONLY on macOS and Windows, the two platforms no part of
  G5 has ever been compiled on, and blind changes to those are what the first
  review pass's macOS build failure was. So it waits for a hosted CI run to be
  checked against. The floor stays at 3.24: ubuntu-24.04 ships CMake 3.28, where
  the policy does not exist, so a guarded `if(POLICY CMP0156)` would be inert on
  the hosted Linux jobs anyway.

* A HEADLESS RUN LEAVES A FILE BEHIND, AND IT IS NOT THE ONE ANYBODY WAS ASKING
  AFTER (Phase 9 G5e). The rule the stage ships is that a scripted pass
  (`--frames`) never writes the app's RECENT-FILE list, and it is kept by
  handing the file model no recent-file path at all rather than by a branch
  inside a write - a model with no path writes nothing, whatever is done to it,
  which is what lets a case assert it with no window. But the app does write a
  file of its own in that pass: nothing sets `io.IniFilename`, so ImGui writes
  its default `imgui.ini` into the working directory whenever the dock layout
  has changed and its save timer has elapsed, which is why `.gitignore` carries
  it.
  ACCEPTABLE, and the distinction is the point rather than an evasion: that file
  is the DOCK LAYOUT and it is wanted - an app that forgot where the user put
  the panels every time would be worse - while the recent list is a record of
  what a person opened, which a CI job has no business creating on a shared
  runner. A gate that said "a headless run leaves no file behind" would be false
  about the one file the app really does write and true only about the one
  nobody was asking after, so the claim NAMES the recent file.

* A RECENT-FILE WRITE THAT FAILS IS SILENT (Phase 9 G5e). The recent list is one
  small text file of the app's own under the platform's config directory. An
  unreadable one is an empty list rather than an error, and a WRITE that fails -
  a read-only config directory, a full disk, a path that is a directory - is not
  reported anywhere.
  ACCEPTABLE, and it is the one place in this project where a failure is
  deliberately swallowed, so the reason is written down rather than assumed. It
  is the app's own bookkeeping and not the user's data (G1-D2's non-fatal
  contract applied to the one file the app owns), there is nothing a user would
  do about it, and the alternative is worse in a specific way: the write happens
  at the END of a save that SUCCEEDED, so reporting it would replace "saved
  /path/to/cask.nse" with a failure message about a file the user has never
  heard of, about work that is safely on disk. The user's data is on the other
  side of that line and is never silent: a scenario save reports every failure,
  including one that only surfaces at the close of the stream.

* A PATH WITH A NEWLINE IN IT IS NOT REMEMBERED (Phase 9 G5e). POSIX permits a
  newline inside a filename, and the recent file is one path per line, so such a
  path cannot be held in it. It is DROPPED rather than escaped or split: the
  scenario itself opens, saves and runs exactly as any other, and the only
  consequence is that it does not appear in the recent list.
  ACCEPTABLE: a line-per-entry file that silently split such a path would offer
  a recent entry that opens something ELSE, which is the one outcome worth
  refusing here, and an escaping grammar is a format to get wrong in a file
  whose whole value is that it is trivial. The rule is one predicate
  (`is_one_line_path`) that both the remembering side and the writer go through,
  so the list in memory and the file on disk cannot disagree about which paths
  are holdable.

* A PATH THIS SYSTEM CANNOT SPELL IS SHOWN AS A PHRASE (Phase 9 G5e, review
  pass). `std::filesystem::path::string()` converts a native path to the host's
  NARROW encoding and, on Windows, throws for one it cannot represent - a path a
  user can genuinely reach a file with. Every message the file model composes
  carries a path, and the Files panel and the close guard draw one every frame,
  so the conversion goes through `path_text`, which answers in the path's own
  UTF-8, then tries the host's narrow spelling, and finally returns "(a path
  this system cannot show)". A path that reaches the last of those three is
  named less exactly than it might be, in a message, on a button and in that
  button's tooltip. (THE ORDER WAS THE OTHER WAY ROUND AS G5e SHIPPED IT, and
  the G5f close-out's hosted dispatch - CI run #57, the first hosted run over
  any of G5 - found it on `windows-11-arm`: `string()` on Windows does not
  throw for "réacteur.nse", it converts it to the process's ANSI code page, so
  the é came back as one byte 0xE9 and the case pinning "a non-ASCII name comes
  back as its own bytes" failed. Every reader of the text draws UTF-8, so UTF-8
  is now first. The Linux jobs could not see it: on POSIX the two spellings are
  the same bytes.)
  ACCEPTABLE, and the alternative is what makes it so. The last message a save
  composes is written AFTER the file is on disk, so a throw there would be
  caught by the save's own fence and report a completed save as a failure -
  leaving the model dirty and the close guard insisting the work is unsaved
  about work that is safely written. In the panel it would leave the frame loop
  altogether (G5-D4). Both trade a working operation for the SPELLING of a name,
  which is the wrong way round: the file is what matters and it is untouched by
  how well it can be printed. The path itself is never degraded - only its
  rendering - so opening, saving and remembering such a file all behave
  normally, and the recent list holds it in UTF-8, which is the encoding that
  cannot fail for this reason. A recent entry's press carries the
  `std::filesystem::path` the model holds (`FileRequest`), rather than reading
  back its display text. Open, Save As and the unsaved-file close guard do read
  the editable field, so that direction goes through `path_from_text`, the
  UTF-8 inverse of `path_text`; constructing a path directly from the field's
  narrow string would reinterpret its bytes through the Windows ANSI code page
  and silently name a different accented file. The round trip is pinned in the
  GUI-free file-model tests.

PHASE 9 G5f — THE GATE AND CLOSE-OUT
------------------------------------

* THE SCRIPTED PASS DOES NOT COUNT ITS FIRST FRAME, AND A BUDGET UNDER 46
  FRAMES FAILS NAMING THE PANELS IT NEVER REACHED (Phase 9 G5f A14, G5f-D1).
  ImGui's first frame runs EVERY window's body before the dock layout has
  placed any of them; only from the second frame on does a docked tab that is
  not selected skip its body. DRIVEN rather than reasoned, on this container:
  `nse_app --frames 1` at the source G5f started from reported `bodies 1` for
  all ten panels, with and without an `imgui.ini` in the working directory, so
  the assertion A14 was written for ("every panel drew at least once") would
  have been satisfied by frame 0 alone and would have passed a focus cycle that
  skipped a panel altogether. `Ui::count()` therefore ignores frame 0 for both
  numbers, so `calls` and `bodies` count frames IN THE DOCKED LAYOUT and the
  report header says so ("the first not counted"); `calls` reads one short of
  the frame budget as a consequence. And `cycle_focus` names its panel on EVERY
  frame of a dwell rather than the first: the first call of all names a window
  that does not yet exist and is a no-op, which cost the Viewport its first
  turn and reached it only in the second cycle (a 100-frame probe showed it).
  With both, one full cycle is kFocusDwellFrames x kPanelCount = 50 frames
  after the first and the jobs' 200 walks it almost four times. The LAST panel
  is first named on frame 45, so 46 frames is the smallest budget that passes
  with no `imgui.ini` in the working directory - driven: `--frames 45` exits 1
  naming Files and `--frames 46` exits 0 - and a shorter one exits 1 naming
  each panel it never reached. (With an `imgui.ini` from an earlier pass a
  shorter budget can pass, because the restored layout already has a tab
  selected in each node; see the entry below.)
  ACCEPTABLE, and the two alternatives were both refused. Counting frame 0 makes
  the assertion vacuous, which was driven. Refusing a short `--frames` at the
  flag would put a third copy of two private constants of `Ui` in `main()`, for
  the sake of a pass nobody runs short on purpose - the assertion already says
  which panels a short budget missed, in as many words. Pinned by the pass
  itself: a temporary probe that skipped one panel in `cycle_focus` made
  `--frames 200` exit 1 naming that panel, and `--frames 1` exits 1 naming all
  ten; both were driven at A14 and the probe reverted.

* THE TWO ARMS OF THE SMOKE REPORT DIFFERENT PER-PANEL COUNTS, AND BOTH ARE
  RIGHT (Phase 9 G5f A14, readiness item 8). The two arms share a working
  directory, so the second reads the `imgui.ini` the first wrote (the entry "A
  HEADLESS RUN LEAVES A FILE BEHIND" above says the file is written), and the
  restored layout has a tab SELECTED in each node - so the frames between one
  dwell and the next go to whichever tab the file remembered, and the per-panel
  counts differ between arms by exactly that (Viewport 60 against 46, Results
  141 against 155 on one pair of runs at the readiness pass).
  ACCEPTABLE, because the assertion is "reached" and not a count: every panel is
  still reached in both arms, and a count that depended on the layout file
  would be asserting the file rather than the cycle. Recorded so a reader
  comparing two arms' tables knows why they differ and does not go looking for
  a panel that lost frames.

* THE FRAME TIME ON A HOSTED SMOKE LOG IS llvmpipe's, NOT THE APP'S (Phase 9
  G5f A15, G5f-D2). Every scripted pass prints one line at exit - "frame time:
  mean X ms, max Y ms, last-100 mean Z ms over N frames" - from a core
  accumulator with a case, so every hosted app-smoke run leaves the figure in
  its log. On the hosted Linux runners and in any container the pass runs
  under xvfb with LIBGL_ALWAYS_SOFTWARE=1, so the ABSOLUTE figure is the cost
  of a software rasteriser drawing the frame and says nothing about the app on
  a machine with a GPU. What the line is FOR is the difference between two
  passes on one machine - `--frames 200 --autorun 200` against `--frames 200`
  alone. That difference includes the running-state UI work AND contention
  between transport and software rendering; it does not isolate the cost of
  `poll()`, snapshot exchange, validation or drawing. A native buffer swap can
  still be paced by the platform's compositor even though the app no longer
  asks to sync with the display (FW-10 turned that off on 2026-09-17, and the
  native figures recorded before that date are the refresh interval as much as
  the frame's cost), so a mean near a refresh interval is not a CPU-time
  measurement. The absolute figure on a native GL context is taken on a Mac by
  hand, in the same sitting as the macOS arm of app-smoke, and goes in the
  record with the machine named. The numbers actually measured are in
  plan_finished.txt's "G5f - CLOSE-OUT" record beside the machine they were
  measured on.
  ACCEPTABLE, and the two alternatives were rejected at G5f-D2: reading the
  Stats panel's figure by eye during an interactive run (not reproducible, in
  no log, and the panel's own arithmetic is the one inline computation in
  app/src that predates G5-D2), and timing the whole process (on this container
  almost all of the wall-clock difference between the two passes was the
  controller's destructor joining the one ~5 s chunk in flight after the last
  frame, which says nothing about the frames). Nothing gates on the line, and
  deliberately: a threshold on a software rasteriser's frame time on a shared
  runner would be a flake wearing a number.

* THE MEASUREMENTS ARE HIDDEN CASES, AND HIDDEN MEANS UNCOUNTED (Phase 9 G5f
  A15, G5f-D3). tests/app/test_measurements.cpp holds two cases tagged
  `[.][measure]` - the publisher's cost per callback and validate()'s cost per
  frame - run as `nse_tests "[measure]"` and by nothing else. Catch2's hidden
  tag keeps them out of a bare `--list-tests`, and therefore out of
  `catch_discover_tests`, the Catch floor and the inventory case: CHECKED on the
  pinned 3.9.1 rather than assumed, with the file compiled in - the bare
  listing names neither and `ctest -N` registers neither, while the filtered
  listing reports both. So the suite's own size guard cannot see them come or
  go, which is the point (a measurement that turned red on a slower box would
  be an assertion about the box) and is also a gap: a hidden case that stopped
  compiling would be caught by the build, and one that stopped RUNNING
  correctly would be caught by nobody until the next time somebody ran it by
  name. ACCEPTABLE because the numbers they print are re-taken at each stage's
  close and recorded with the machine and the command, which is when a broken
  one would be found, and because the alternative - a gating case with a
  threshold - is the flake the entry above refuses.

* FRAME TIMING INCLUDES THE WHOLE FRAME (Phase 9 G5f completion). The exit
  report samples from before event polling through the buffer swap, once per
  rendered frame. The animation delta remains the interval between its own
  clock reads. Previously the report reused that interval, counting a partial
  startup sample and omitting the last render and swap. A one-frame pass now
  measures its actual frame even though its coverage correctly fails because
  the initial undocked layout is excluded. FrameStats' empty, single-frame and
  rolling-window cases pin the arithmetic; native short-frame and 200-frame
  smoke passes exercise its placement. Window-system and swap waits are
  included deliberately: this measures elapsed frame time, not CPU usage.

* THE FULL-CAP PUBLISHER MEASUREMENT USES A FLAT MESH (Phase 9 G5f completion).
  A15's original measurement retained the example's 8x8x8 mesh while labelling
  it as the stressing case at the default cap. Its historical timing therefore
  describes only a 64-value slice. The corrected hidden case uses a
  1000x2000x1 response-weighted photon mesh: exactly 2M accumulators, all in
  the requested z slice. It asserts the footprint, published slice size and
  non-empty tracks copied exactly once before reporting its timing. This flat
  mesh is permitted by the existing rules and deliberately tests the largest
  slice under the cap; its cost is not typical of a near-cubic mesh. The
  measurement stays opt-in, with no timing threshold and no production clock
  inside the publisher. The loaded M5 run found that an every-drain callback
  for this slice can cost more than its small photon chunk; the existing
  quarter-second observer throttle therefore still matters. This is a bounded
  performance cost, not a promise that all legal slices publish cheaply.
  plan_finished.txt records the figures, the load caveat and - since the phase
  closed and plan.txt was retired - what G6 did with the responsibility.

* WATT FAILURE IS BOUNDED (post-G5 complex-code corrections). Active parameters
  whose a*a or a*a*b overflows are refused by the source and scenario validator.
  Even finite derived scales can overflow a draw; this now fails the run rather
  than rejecting NaN forever. A tiny acceptance window fails after 65536 rejected
  draws per emission. These are deliberate numerical/resource limits, not a
  replacement distribution; supported draws keep their arithmetic and RNG order.
  test_particle_source.cpp pins all three refusals and the b=0 accepting arm;
  test_scenario.cpp pins preflight overflow refusal. Cancellation is still
  chunk-granular, but it no longer waits on an unbounded Watt rejection loop.

* IMPORTANCE JUMPS ARE LOCALLY BOUNDED (post-G5 complex-code corrections).
  Importances are finite and positive and may differ by at most a factor of
  1024 across a boundary, in either direction. Unsupported ratios throw before
  integer conversion, weight mutation or copy allocation. The validator checks
  neighbouring nested shells; the flight loop checks actual crossings for any
  Navigator. Global extrema are deliberately not compared, so a graded chain
  remains legal. This bounds one split, not a history's total work. No ratio is
  silently clamped. test_importance_splitting.cpp pins boundary acceptance,
  oversized/overflowing/underflowing ratios and unchanged weight/stack on failure;
  test_scenario.cpp pins preflight refusal and accepting a wider graded span.


G6a - Working previews and graphics range (2026-09-13)
---------------------------------------------------
The viewport defaults to copied compiled-run geometry. Pending shell edits do
not move that picture. Explicit working preview suppresses result overlays;
before a run and without nuclear data it is the available view. New/Open hide
the old scene immediately, including during cancellation, and Apply selects
the replacement run after collection. Failed Open preserves the existing run;
failed compilation clears the run scene. Generation IDs are controller-local,
not saved scenario identifiers, and are not reused by New/Open.

Wireframe conversion currently accepts strictly nested radii and half heights
in [float min normal, sqrt(float max)/64] cm. G6b retains this display policy;
its original motivation was the old float camera's near/far product. Camera
and tessellation now normalise in double before checked float conversion.
Non-finite, non-positive, non-nested or unrepresentable extents clear the whole
wireframe and show a graphics message, retaining editable values. This is a
display restriction only: no physics or scenario validation limit changes, and
no valid inner subset is drawn as though it were the complete shield. Float
rounding remains visual only; copied cell volumes and bounds stay doubles.
Mapped non-zero coordinates below float min normal are also refused, including
very small inner shells relative to an outer shell. This clears the complete
buffer. Widening the graphics interval is outside G6b. Pinned by
tests/app/test_run_scene.cpp, test_camera.cpp and the windowed camera fixture.
Tracks and heatmap drawing remain later G6 parts; the compiled view is ordered postfix text,
not a reconstruction of the original builder tree.

G6b - Camera and viewport display limits (2026-09-14)
---------------------------------------------------
The camera is right-handed and z-up, with a 45-degree vertical field of view.
Reset fits the enclosing half-diagonal sphere with a 10% margin to the smaller
view angle. Missing bounds use a finite unit default without visible geometry;
a point uses a 1 cm radius, while flat boxes use their actual non-zero radius.
Invalid bounds/arithmetic produce an unavailable frame and preserve finite pose.
Pitch stops 0.001 radians short of either pole. Orbit uses 0.005 radians per
logical pixel; wheel distance uses exp(-0.15 * notches), including fractions.
Zoom is bounded between 0.001 scene radii and max(10000 radii, twice reset
distance); target pan is bounded to 10000 radii. Pan follows target-depth cm
per logical pixel. Deliberate close zoom or off-scene pan can clip geometry;
Reset restores the full bounds. There is no spin, inertia or elapsed-time input.

Only visible shell bounds are framed in G6b. Run identity, preview replacement
generation and selected bounds control reset; material/label/colour edits and
progress preserve the pose. While fitted, resize refits for the new logical
aspect; after a gesture it preserves pose. Scene replacement/reset discards that
frame's motion. A cancelled drag requires a fresh press, including after popup,
focus loss, hidden tab or invalid viewport recovery. This prevents stale deltas
from moving a newly selected scene. Modifier choice is latched at the press.
Window focus is the platform's persistent state; ImGui's one-frame loss event
also cancels input in its frame. Input stays blocked until focus returns.
Deferred unavailable-view messages retain the intersection of image and window
clips even after the panel ends. Images with at most 24 logical units of width
or height show only the unavailable background because text would have no room
inside its padding. Resize restores text when space returns. These adapter
behaviours are pinned by tests/app/viewport_panel_checks.cpp, without a window
or GL context.

Targets use rounded logical size times framebuffer scale, checked against all
three GL size limits before integer conversion or allocation. Hidden/zero views
do no repeated allocation. Unsupported targets show an unavailable picture and
recover on a supported resize. Projection uses logical aspect even with unequal
DPI scales. Image-relative picking rays use a top-left origin and the exact
float MVP inverse; the FBO UV flip is applied once. CPU/GPU rounding is visual
only. Tests: test_camera.cpp, test_viewport_input.cpp and --camera-smoke.

G6c - The bounded picture and the finished-run refresh (2026-09-15)
------------------------------------------------------------------
A SAMPLED PICTURE IS A PART OF THE PLANE AND SAYS SO. The display budget is a
number of voxels the drawn plane may show; its default is an explicit no-cap
value, because 0 is a legitimate request for an empty picture and a sentinel
meaning both would be an input accepted and ignored. Indices are chosen BEFORE
any value is read, so the work is bounded by what is shown rather than by the
plane. Each shown entry is an actual voxel's value and relative error - no
averaging of moments, no invented error bar, and no claim that a sampled plane
preserves an integral. The snapshot carries the original in-plane indices, the
full extents and the shown counts, so a picture can name the voxel the CSV names
and can say what fraction of the plane it is.
THE EXTREMA OF A SAMPLED PICTURE ARE THE SHOWN VOXELS' AND NOT THE PLANE'S, and
a narrow feature lying between two sampled rows is not in the picture at all.
That is a display limit, stated rather than smoothed away: the full-resolution
CSV export is unchanged and still goes through the engine's own writer, the
display budget never reaches it, and one selected voxel is copied exactly
whether or not the sampler showed it. The spread rule puts the first and last
voxels of each axis in the picture and never duplicates an index; a single
sampled position is the first voxel. Neither extent falls to zero while the
other has room, so a 1 x 4,000,000 plane is one row of sampled columns.
THE CEILING IS ONE CONSTANT AND NO PANEL SETS IT YET. 65,536 displayed voxels
per plane is a planning choice a heatmap panel will ask for, spelled once in the
app's core (`kDisplayVoxelCeiling`) so that the panel and the hidden measurement
cannot be talking about two different numbers. It is not a scenario-format
constant and no engine reader knows about it.
A ZERO BUDGET IS AN EMPTY PICTURE, not a refusal and not an unavailable slice:
the plane is available, the shown counts are zero, and the selected voxel is
still copied.
MODE A HOLDS NO SPECTRUM AND SAYS SO IN WORDS. The engine's `voxel_spectrum`
throws for a response-weighted tally by design; the selected-voxel payload
answers that refusal rather than provoking it - it is never called there - and
carries a sentence a panel can draw instead of an empty vector that could be
read as a measurement of nothing. In mode B the payload carries every bin's
flux and its own relative error, the same fold the CSV writes, and the worst
contributing bin's error LABELLED as the diagnostic it is rather than as the
folded value's own uncertainty.
A CONTROL IS SERVICED ON THE NEXT FRAME, NOT IN THE FRAME IT MOVED IN. Requests
are made inside `ui.draw()` and serviced in `poll()`, which is where every other
collect-and-swap happens and the one point at which no panel can be holding the
frame - so a moved control is one frame of latency, and at most one refresh is
taken however many controls moved in that frame.
MEASURED, NOT ASSUMED (the ceiling is a planning choice). On this container, at
one thread and chunk 8 over the photon-only cask with tracks on, publishing a
flat 1000x2000x1 mode-A mesh - 2,000,000 voxels in the requested plane, the
largest picture the default accumulator cap permits - costs a mean 37.7 ms per
callback and retains 32.0 MB of CPU staging; the same run capped at the initial
65,536-voxel GUI ceiling costs a mean 3.53 ms and 1.05 MB, about a tenth. Mode B
is the dimension a voxel cap alone does not bound: a 128x128x1 mesh over the
committed 14 bins costs 7.02 ms per callback at full resolution (16,384 voxels)
and 1.85 ms capped at 4,096 with a selected spectrum, which is about eight times
mode A's cost per voxel. Measured with the hidden `[measure]` instrument in
tests/app/test_measurements.cpp, which gates nothing. GPU storage is a later
part's and is not claimed here; `run_footprint` is the engine's figure and does
not include any of this staging.

G6d - The track picture: what it draws and what it does not (2026-09-16)
------------------------------------------------------------------------
A SEGMENT'S ENERGY IS ITS END VERTEX'S, SO THE PICTURE IS FLAT LINE PAIRS AND
NOT A LINE STRIP. The recorder pushes the vertex beside the flux score that
booked it, and that vertex is the segment's ENDPOINT - so the segment ARRIVING
at a vertex carries that vertex's energy (track_recorder.hpp, pinned against a
binned flux tally in test_track_flight.cpp). A strip with per-vertex colour
interpolates between two vertices, so after a Compton scatter it would paint the
outgoing segment partly at the energy the incoming one was booked at. Both ends
of a drawn segment therefore carry the same number, and the buffer is flat
GL_LINES pairs: two tracks cannot be joined by accident, because there is no
edge between them to draw.
A ONE-VERTEX TRACK CONTRIBUTES NO SEGMENT AND IS STILL COUNTED AND STILL
INSPECTABLE. Every kept track has at least its entry vertex, so this is a track
the picture lists and draws no line for, and the buffer reports how many of them
there are rather than quietly showing fewer paths than the panel names. A
zero-length segment - two successive vertices landing on the same point once
converted to float, which a short scored move is enough for - is kept as it is:
it is what the recorder recorded.
AN UNREPRESENTABLE VERTEX CLEARS THE WHOLE PICTURE, prefix included, with a
message. The rule the shell wireframe already keeps: a representable subset
shown as the whole picture is a viewer telling a lie about where a particle
went. The two GL size conversions are checked at the same door and refuse the
same way.
THE INTENSITY RANGE IS THE RUN'S AND IS A PER-RUN CONSTANT. The top is the
largest energy the scenario's source can emit (its energy, or a Watt spectrum's
maximum) and the bottom is the scenario's transport cutoff, read once off the
compiled run. A range derived from the payload would repaint every track the
moment the display budget moved. A segment outside the range is CLAMPED - a
secondary above the source's top and a neutron carried below the cutoff by its
data window are both real - and the mapping is logarithmic, because the range
really does span decades. INTENSITY IS PRESENTATION: no unit, no error bar, and
no colour standing in for a number the panel should print.
A DEGENERATE RANGE DRAWS EVERY SEGMENT AT FULL INTENSITY AND SAYS SO. Equal
endpoints, a cutoff at or below zero (the scale is logarithmic, so zero has no
place on it), a top below the bottom and a non-finite either are all scenarios a
user can type. Every one of them is a picture of the PATHS with no claim about
their energies, never a non-finite attribute handed to GL; the panel prints the
reason. A non-finite segment energy over a usable range reads as the bottom.
THE CAMERA IS NEVER MOVED BY A PAYLOAD. `ViewportState::resolve` treats any
bounds change as a presentation change - it refits, cancels the drag in flight
and drops the user's pose - so the bounds it is handed are a PER-RUN CONSTANT,
built with the run's other spatial invariants as the union of the shell bounds
and the mesh box. A track vertex outside that union is DRAWN and is simply not
framed by Reset; a source born in unclaimed space is what produces one. That is
a display limit, stated rather than worked around, because the alternative -
framing on the payload - snatches the camera the moment the first tracks arrive,
again when a cancelled run re-copies the set, and again on every budget change.
THE TRACK BUFFER IS REBUILT ONLY WHEN THE PICTURE CHANGES, and its key is the
RETAINED payload handle plus the run identity plus the render mapping. A raw
pointer comparison would not be identity - a released payload's address can be
handed straight back by the allocator - so the key holds the payload alive.
Fade, intensity and camera gestures are shader uniforms over attributes already
in the buffer, so a progress-only callback, a slider and a drag all leave the
upload count where it was. A New, an Open or a dropped run uploads an EMPTY
buffer, which is what stops old tracks outliving the scenario they belong to.
FADE IS OFF BY DEFAULT AND ITS CLOCK IS PRESENTATION TIME. The recorder stores
no physical time and none is invented: the sweep runs over TRACK ORDER, with a
pause and a reset, and a frozen set stays fully lit through a long run unless
the user asks otherwise. A frame duration that is not a finite positive number
is ignored rather than allowed to poison the clock.
THE PANEL'S QUANTITIES ARE DISTINCT AND NONE IS DERIVED FROM ANOTHER: the
history gate, the two vertex caps, the recorder's own track and vertex totals,
its two drop counters, and what the display budget omitted. A cap that cost the
picture vertices and a budget that showed fewer tracks are two different
sentences. A track's START energy is its ENTRY VERTEX's, read from the payload
rather than stored a second time on the track.
TWO STATES THE PAYLOAD ALONE CANNOT ANSWER, and the panel reads the RUN STATE
for both. `TracksSnapshot::complete` is false on a collected run that was
cancelled before the freeze, so a panel reading it raw would say "arriving"
about a run nothing is going to add to; and `RunController::refresh_pending()`
never clears after a run that THREW, so an "updating" label hung on it would be
permanent. The derived state takes the run state as well, and a failed run is
labelled failed with no picture claimed for it.
AND `complete` IS THE RECORDER'S FACT, SO NOTHING DOWNSTREAM RESTATES IT (found
reviewing G6d). It answers "did the recorder reach its freeze", which is what
separates a cancelled run's picture from a finished one's; the finished-run
refresh re-decimates that same recorder at a new budget and cannot change the
answer, so it CARRIES the flag rather than stamping it. It used to stamp it
true, which relabelled a stopped run's picture "the recorded set is complete"
the moment any control moved - the track budget, a plane, a voxel - a claim
about the data changed by a slider. With no standing copy at all there is
nothing to carry, and the only way a recording run reaches the refresh without
one is a cancel that landed before the publisher's first copy, which the
retained progress answers.
[THE ENTRY THAT STOOD HERE - "THE TRACKS PANEL IS INVISIBLE TO AN EXISTING
imgui.ini" - IS SUPERSEDED BY G6f's LAYOUT VERSION BELOW, not merely joined by
it. It described the behaviour as it was: the default dock layout was built only
when the dock root was empty, so a user with a layout from a previous session
did not get a new panel until they deleted the file. G6f's `kLayoutVersion` and
`layout_decision` answer it, and the Tracks panel is reachable to such a user
from that part on.]
MEASURED, NOT ASSUMED (on this container, with the hidden `[measure]`
instrument, which gates nothing). Building the segment buffer at the recorder's
DEFAULT caps - 8 tracks of 2,500 vertices, i.e. the 20,000-vertex total cap a
scenario gets by flipping `[tracks] enabled` on - costs 0.74 ms and stages
1.28 MB (and the same again on the GPU). A payload a hundred times larger - 800
tracks, 2,000,000 vertices - costs 127 ms and stages 128 MB. It is a per-EVENT
cost and not a per-frame one: the buffer is rebuilt only when the upload key
moves, which a camera gesture, a fade and a progress-only callback do not.

G6e - Where a voxel is, and what colour it is (2026-09-17)
---------------------------------------------------------
A SAMPLED PICTURE IS DRAWN AT ITS VOXELS' TRUE POSITIONS, WHICH IS WHY IT IS A
GRID OF CELLS AND NOT ONE STRETCHED QUAD. The display sampler spreads the shown
indices as `at * (total - 1) / (shown - 1)`, so a hundred rows shown as three
are rows 0, 49 and 99 - the plane's two EDGE voxels and its middle, not the
centres of three equal bands. A single quad with uniformly spaced texels would
therefore paint row 0's value across the first third of the plane, misplacing
the picture by up to half a sampled step. Each cell instead covers the block
between the MIDPOINTS of neighbouring shown indices, clipped to the plane's box,
so the value drawn over a point is a value measured near that point at every
budget. The common unsampled case falls out of the same arithmetic as exactly
one cell per voxel, with no special path; one shown index stands for the whole
plane, and none at all is an empty picture rather than a refusal.
A CLICK NAMES AN ORIGINAL VOXEL, NEVER A DRAWN CELL. The ray meets the plane's
mid-plane and the grid's own uniform arithmetic decides which voxel that is, so
a sampled display cannot silently turn a picked voxel into its nearest shown
neighbour. THE DRAWN COLOUR AND THE PICKED VALUE MAY THEREFORE LEGITIMATELY
DIFFER: on a sampled picture the cell shows a nearby voxel and the selection is
exact, and both facts travel so a panel can say so. That is a labelled property
of a reduced picture, not a defect to hide. A ray parallel to the plane, a plane
behind the eye, a click outside the rectangle, a degenerate box, a plane that
does not exist and a scenario with no mesh are all ANSWERED with no selection
and never thrown - this runs in a frame.
THE PLANE'S GEOMETRY IS READ FROM ONE COPY OF THE COUNTS. The mesh's world box
and its voxel counts exist twice on the invariants, filled from one grid by two
functions; the plane geometry names the scene's copy and a case requires the
other to equal it, so the duplication is pinned rather than tolerated. The
plane-to-grid mapping and its in-plane extent half were three spellings in this
app and are now one definition with the callers unchanged; which WORLD axis a
row, a column and the slice normal run along is stated for the first time here,
because nothing anywhere said it and it is exactly what a transposed picture
gets wrong. A voxel centre is `MeshGrid::voxel_centre`'s own number, bit for
bit, rather than a second arithmetic that agrees today.
UNDER A LOG SCALE, ZERO IS A LABELLED UNDER-RANGE VALUE AND NEVER AN INVENTED
POSITIVE DOSE. Zero flux in an unvisited voxel is a real measurement, and it has
no place on a logarithmic axis; a plane with no positive value at all leaves the
range unavailable with a note instead of a fabricated floor. Four other
degenerate pictures have explicit answers rather than guards downstream: a run
of no histories makes every voxel a dash (a mean of zero with a spread of zero
is a pair of numbers no history produced), a non-finite value has no position on
any ramp and is drawn as "no value", a constant plane is drawn at the MIDDLE of
the ramp and says so - an endpoint would read as "all maximum" - and a relative
error of +inf is kept as the real answer it is rather than being given a colour
that implies precision.
THE RANGE IS THE SHOWN VOXELS' AND THE SELECTED VOXEL NEED NOT BE IN IT. A
sampled picture takes its extrema from what it shows, so a selected voxel the
sampler skipped can be the hottest thing in the plane and still sit off the top
of the legend. The view model carries whether it is inside the range rather than
assuming containment, which is what stops a legend drawing it at an endpoint and
implying it is the extreme.
THE COLOUR TABLE IS ONE TABLE AND MONOTONICITY IS STATED IN LUMINANCE. Monotone
in normalised position and in Rec.709 luminance, never per RGB channel, which no
usable colormap satisfies; because luminance is a fixed linear combination of the
channels, interpolating between two anchors interpolates their luminances, so
the table is monotone by construction rather than by luck. Its two ends are
exact, the lookup is clamped, and the two off-ramp colours - "no value" and
"under range" - are kept off the ramp by a measured distance (0.175 and 0.337 on
this tree, against a floor of 0.15) so that neither can be read as a
measurement.
THE LEGEND NAMES WHAT THE ENGINE NAMES AND INVENTS NO UNIT. `mesh_quantity` is a
MACHINE string and travels verbatim; the human sentence beside it is built from
the invariants' own fields - the mesh's species, its mode and the dose table's
NAME - the way the Results panel names a fold. The table's name is copied onto
the invariants because `FluxToDoseTable` exposes its grid and its coefficient
and no name at all, and the alternative was parsing the machine string.
AND THE NUMBER BESIDE A VOXEL CARRIES WHICH NUMBER IT IS. In mode A it is that
voxel's own relative error; in mode B it is the worst relative error among the
BINS THAT CONTRIBUTED to the fold - a real error bar of a real quantity, and not
a bound on the folded value's own error, because a spectrum's bins are
correlated and the tally keeps no covariances. Which of the two a panel is
holding travels as data, not as a tooltip the panel writes.

G6e review - A frame can be one plane behind the controls (2026-09-17)
----------------------------------------------------------------------
THE HEATMAP VIEW NAMES THE PLANE ITS NUMBERS ARE OF, NOT THE ONE THE UI HAS
ASKED FOR. The publisher fills a frame for the request standing at its last
callback, and a plane control moves on the UI thread, so for a frame or two the
slice in hand is the PREVIOUS plane's - the "valid slice of the wrong plane"
`SnapshotRequest` already records as a state a panel lives with. That picture is
worth keeping on screen rather than blanking, so the view keeps it and names it:
the axis, the plane index, the plane count, the world rectangle and the cell
grid are all read off the SLICE, the plane still on its way is carried beside
them as `pending` with its own axis and index, and the note says both in the
user's words. The alternative, taken at first, put one plane's values inside
another plane's rectangle and labelled one plane's selected voxel with the
other's index - which is the picture of nowhere `mesh_picture_geometry` refuses
the pairing over, except that the refusal arrived as a `cells` value with
nothing to draw while the picture still reported itself `shown`. A panel is not
asked to notice the difference; it prints what it is handed.
A TYPED RANGE WHOSE TWO ENDS ARE THE SAME NUMBER IS ACCEPTED, NOT REFUSED. It is
marked `constant` and drawn at the MIDDLE of the ramp with a note, which is the
same answer a constant picture gets from the automatic range - a degenerate
range rather than an unusable one. Only a non-finite endpoint, a top BELOW the
bottom, and a logarithmic scale's bottom at or below zero are refused.

G6f - The heatmap a user can see, aim at and read (2026-09-18)
--------------------------------------------------------------
THE DRAWN SLICE IS VERTEX DATA AND THE ONLY TEXTURE IS THE COLOUR TABLE, and
that is a decision about `GL_MAX_TEXTURE_SIZE` rather than about taste. The
display sampler documents and implements a 1 x 4,000,000 plane coming back as
ONE ROW of sampled columns, so `shown_cols` can be 65,536 with `shown_rows` 1 -
and a `shown_cols` x `shown_rows` texture would then exceed the limit on every
driver this project runs on, the GL 3.3 core specification guaranteeing only a
value in the low thousands. That is a failure exactly where the display budget
has just done its job. A vertex ARRAY has no such limit: its only bound is the
pair of GL size conversions the renderer already states for its other two
buffers, and it refuses the same way - the whole picture cleared, with its own
message, never a representable prefix shown as the whole answer.
THE PICTURE IS TWO STREAMS WITH TWO KEYS, AND THAT IS WHAT MAKES "A SCALE
CHANGE RE-READS NO ENGINE OBJECT" A COUNTED FACT. Cell corners move with the
plane, the cell grid and the render mapping; the normalised positions and their
sample kinds move with the values and the scale. A camera gesture, a fade, an
opacity change and a progress-only callback move NEITHER, and a live run
re-uploads the scalars alone. Both keys are value comparisons, because a frame
carries no generation that answers "the numbers moved": the refresh counter
counts the finished-run re-fills and not the publisher's takes, `poll()`'s
`take()` swaps a pointer while a refresh re-fills the same object in place. The
per-frame cost of comparing them is bounded by the very ceiling the Heatmap
panel now asks for.
NEITHER OFF-RAMP KIND TRAVELS AS A POSITION ON THE RAMP. "No value" and "under
range" are their own vertex attribute and their own uniforms; a sentinel
position would be two meanings in one float, which is how a broken number
acquires a plausible colour. The shader looks a position up in the core's own
256-entry table by the SAME nearest-entry rule the legend reads it with, so a
swatch beside the picture is the colour the picture draws rather than a colour
next to it.
THE SLICE IS THE ONE TRANSPARENT SURFACE, DRAWN LAST WITH DEPTH WRITES OFF.
Shells, then tracks, then the slice, all into one depth buffer with one MVP. It
is order-independent because there is exactly ONE transparent surface and its
cells are coplanar; a second would need sorting, and this rule would have to be
REWRITTEN rather than extended - which is why it is stated as a property and not
as a draw order. AND ONE ARTEFACT IS NAMED RATHER THAN FIXED: a faded track
writes depth at alpha 0.15, so a nearly invisible line can hairline the slice
behind it. A fix is a depth-mask change to the TRACK pass, which is a decision
about the track picture and not about this one.
THE RENDERER NOW SAVES EVERY PIECE OF STATE IT TOUCHES, and the hole it closes
was its own. The track pass set `glBlendFunc` and left it, which was recorded as
safe only because ImGui's backend sets its own each frame and it happens to be
the same function; the slice pass adds a depth write mask and a texture binding
with the same shape. So the blend function, the depth mask and the active
texture unit's binding join the framebuffer, the viewport, the program, the
vertex array and the three enables. The texture binding is read and restored
under unit 0 EXPLICITLY, because a binding is a property of a unit and saving it
under whichever unit happened to be active is how a save like that puts the
wrong thing back.
A CLICK IS A PRESS THAT ENDED ON THE IMAGE WITHOUT MOTION, AND IT IS ANSWERED
AGAINST THE POSE IT WAS AIMED AT. Only the object that latches the drag can tell
a click from the end of an orbit, so `ViewportState` reports it; and main draws
the UI first and resolves the camera afterwards, so the pose the clicked image
was rendered with is the PREVIOUS frame's resolved viewport - the exact value
the resolve call overwrites. Main keeps it and picks against that one. The ray
is answered against the FRAME's plane and not the standing request's, which is
the G6e review's own rule, and all six ways a pick can miss are answered rather
than thrown: a click that hits nothing changes nothing.
THE DISPLAY CEILING IS ASKED FOR BY THE PANEL, AND UNTIL G6f NOTHING ASKED.
`kDisplayVoxelCeiling` was measured at G6c and named in one place with no caller
outside the tests, so the running app published whole planes - 37.7 ms and
32.0 MB of staging per callback for a 2,000,000-voxel plane, against 3.53 ms and
1.05 MB at the ceiling. The Heatmap panel is the caller it was waiting for, and
it asks IDEMPOTENTLY - whenever the standing request is not the ceiling - so the
request is self-correcting rather than a one-shot nothing re-asserts.
THE SLICE CONTROLS MOVED AND THE TALLY SPEC DID NOT. The Tallies panel keeps the
mesh SPECIFICATION, which is what a run is compiled from and is edited before a
run; the plane, the sampled counts and the selected voxel are properties of the
PICTURE and are reported by the panel that draws it. The two controller calls
went with them unchanged - an axis and a plane are still two calls, because they
are still two statements. The full-resolution CSV export is untouched and stays
full resolution: it reads the standing request and no frame at all, so the
display budget cannot reach it.
A SAVED LAYOUT OLDER THAN THIS BUILD'S PANEL SET IS REBUILT ONCE, WHICH CLOSES
O7. The default dock layout used to be built only when the dock root was empty -
true on a first run and false ever after - so every panel added since a user's
`imgui.ini` was written was invisible to that user, and it had happened twice
(the Files panel, then the Tracks panel). A `Version=` line now travels in the
ini through ImGui's own settings seam, `kLayoutVersion` is bumped whenever the
panel set changes, and an older stored version rebuilds the default layout once.
A version from a LATER build is left alone: rebuilding it would throw that
build's arrangement away every time the two were used in turn, a loop neither
could win. A View menu's Reset layout forces the same rebuild whatever the
version says.
AND THE REBUILD COSTS THE USER THEIR ARRANGEMENT. That is the accepted cost
rather than an oversight: a panel that cannot be reached at all is worse than a
column that has to be dragged back, and the alternative - merging a new panel
into a saved layout - is a docking-tree edit ImGui offers no seam for.
THE SMOKE'S TWO LAYOUT ARMS ARE DECLARED RATHER THAN INHERITED. The three
app-smoke arms share a working directory, so which of them meets a fresh layout
is a fact about the order they run in; the job bodies now delete any stale
`imgui.ini` before the FIRST arm, which makes that arm the fresh-layout one by
construction and the two after it the existing-layout ones. Without the delete
the first arm's answer depended on whatever the developer's tree happened to
hold, which is a check that passes for a reason nobody stated.
MEASURED, NOT ASSUMED (on this container, with the hidden `[measure]`
instrument, which gates nothing). Building both streams for the committed cask's
8 x 8 plane costs 0.011 ms and 0.008 MB staged; at the 65,536-voxel GUI ceiling,
11.4 ms for the positions and 0.84 ms for the scalars, staging 7.9 MB (and the
same again on the GPU); at a hundred times the ceiling, 1.39 s and 0.29 s,
staging 786 MB. Like the track buffer's, it is a per-EVENT cost and not a
per-frame one - the streams are rebuilt only when their own keys move.


G6f review - what a click may select, and what an ini carries (2026-09-18)
--------------------------------------------------------------------------
A CLICK COUNTS ONLY WHERE ITS ANSWER CAN BE RECORDED, and until this review it
did not. A pick is ANSWERED against the plane on screen - the frame's, which is
the G6e review's own rule - and RECORDED against the plane the REQUEST names,
because `fill_selected_voxel` reads `row` and `col` with the axis of the slice it
is FILLING. Those two index different grid axes ((y, z) on x, (x, y) on z), so
for as long as the frame's axis is behind the requested one a click recorded a
voxel the user never pointed at, in a plane they were not looking at - the one
combination C-D1 exists to make unreachable, and the defect G6c's review closed
one seam earlier for `request_mesh_slice`. The window is not a frame: a live run
refreshes nothing until the next publisher callback, which on the committed cask
is tens of seconds. `heatmap_pickable` is now the rule, in the app core with its
own case, and a click it declines is a MISS - the same answer the six geometric
misses already get, because a click that cannot be recorded where it was aimed
must change nothing. THE INDEX MAY STILL DIFFER FREELY: every plane of one stack
indexes the same two grid axes, which is what lets a crosshair hold still while a
user steps through them.
AND A HIDDEN SLICE IS NOT PICKABLE EITHER. Visibility stays a draw decision that
rebuilds no buffer (F-D3); what it ALSO decides is whether there is anything on
screen to aim at. A click through a slice the user had hidden replaced the
selection they hid it to look around - a wrong answer with no visible cause.
A WHEEL NOTCH IS THE CAMERA MOVING, AND THE CLICK RULE NOW SAYS SO. The rule is
stated as "a left press that ended on the image without moving the camera", but
only `pan` and `orbit` set the latch; a press with a zoom inside it was reported
as a click on a picture the user had just re-aimed. The zoom clause sets it too,
and `nse_viewport_checks click` drives that gesture as its fifth.
THE VERSION WRITTEN BACK INTO AN INI IS NEVER BEHIND THE ONE READ OUT OF IT,
which is the half "a stored version from a LATER build is left alone" needs in
order to hold. ImGui rewrites the whole ini whenever settings are dirty and again
on shutdown, so a handler that always wrote THIS build's number left the later
build's layout in place with its version lowered - and that build then met a
stored version behind its own, rebuilt, and threw the user's arrangement away
every time the two were used in turn. That is precisely the loop
`layout_decision` refuses to enter, re-entered through the plumbing.
`layout_version_to_store` is the rule and it is in the core beside the decision,
for the reason the decision is there. A REBUILD is still where the number
legitimately comes back to this build's, and `ui.cpp` sets it there.
ONE ASYMMETRY IS NAMED RATHER THAN FIXED, because it cannot be reached. The
slice's two buffers share one message: the position stream sets it on every
upload (clearing it when the picture is fine) and the scalar stream only on a
refusal of its own. A refused SCALAR buffer beside an accepted POSITION one would
therefore clear the message that explains it - but the position stream carries
three floats per vertex against the scalar stream's two and both refuse an
incoherent picture together, so no vertex count can refuse one and not the other.
It is an ordering to keep in mind if a third stream is ever added, not a state
the app can be in.


G6f review of the review - the picture a click was aimed at (2026-09-19)
------------------------------------------------------------------------
THE PLANE A CLICK IS ANSWERED AGAINST IS THE ONE THAT WAS ON SCREEN, and until
this pass it was whichever plane main happened to be holding when the click
arrived. Those are not the same value, for exactly the reason the CAMERA POSE is
not: the image a user clicks on was rendered at the END of the previous frame,
while `controller.poll()` swaps the newest published snapshot in at the START of
this one. A callback landing in that gap replaces the plane - and its AXIS -
before the click made against the previous picture is answered, so the click was
recorded as a voxel of a plane that had never been drawn. The pose half of this
was already right (`aimed` is the previous frame's resolved viewport, and
main.cpp says why); the plane half was not, which left the wrong-plane defect
the G6f review closed reachable through a one-frame window at every axis change
instead of a tens-of-seconds one. `heatmap_aim` is now taken beside the draw it
describes and held across the frame boundary next to the pose, and
`heatmap_pickable` reads the DRAWN plane's own axis.
AND A PICTURE WITH NO CELLS IS NOT AIMABLE EITHER. A frame whose mesh slice has
not been read into it yet - an unsettled master, which the fill answers with a
slice that is not available rather than a throw - still names a plane, because
`heatmap_view` gives that state the REQUEST's rectangle so the panel can say
where the numbers will be. The rectangle is a real place in space and
`pick_mesh_voxel` hits it happily, but the picture draws no cells at all, so a
click through an empty viewport moved the selection with nothing on screen to
point at: the hidden slice's defect one clause over. A live run holds that state
until its next callback, so the window is the callback interval and not a frame.
The test is `picture_shape().drawable` - the same definition both buffer
builders and the display cost use, so "there is a picture" cannot come to mean
two things.
ONE REFUSAL IS STILL NOT COVERED, and it is named rather than claimed: a picture
whose corners cannot be represented under the scene's coordinate mapping is
refused WHOLE by `build_heatmap_positions` and draws nothing, while the view it
was built from is perfectly drawable - so the aim says drawn and a click would
be recorded. It posts its own message into the viewport, which is the visible
cause the two defects above lacked, and the mapping would have to be handed to
the core rule to close it. Pinned as a limit here rather than fixed.


G6g - the arm that draws a real result (2026-09-21)
---------------------------------------------------
UNTIL THIS PART NO CHECK ANYWHERE HAD DRAWN A RUN'S OWN RESULT, and both halves
of the reason were already written down here as accepted. Every app-smoke arm
runs `--frames 200`; the two data arms add `--autorun 200`, which on the
committed cask is ~5 s of transport against a budget a headless llvmpipe loop
spends in about one ("THE SCRIPTED PASS'S RUN USUALLY DOES NOT FINISH"), and at
the default chunk of 1024 that run is ONE chunk, so the publisher is called
exactly once, at the end ("AT THE DEFAULT CHUNK THE SCRIPTED PASS SEES ONE
CALLBACK, THE FINAL ONE"). The two together mean the callback cannot land before
the window closes: `controller.frame()` was never populated in any arm, so every
result-fed panel body ran its no-data path and both overlay buffers were built
empty or not at all. The third arm, `--camera-smoke`, does check drawn content,
but main replaces the controller's three values with the instrument's for the
whole pass and it runs with no data directory at all - its payload is synthetic
because a pixel assertion needs known geometry. So the wiring, the no-data path
and the layout were asserted, and the glue from a real recorder to a real GL
buffer was not. `scripts/check_app_draws_result.cmake` is the arm that is, and
it asserts DRAWN VERTEX COUNTS rather than uploads or pixels: an upload counter
counts a cleared buffer as an upload (that is what it is for), so an assertion
over one would pass over a refused picture.

THE FIXTURE IS DERIVED AT CHECK TIME AND NEVER COMMITTED, and that is a decision
rather than a convenience. examples/cask.nse declares `[tracks] enabled = false`
and is THE one cask - the app, nse_cli and the unit tests all open it (G1-D11) -
so a second committed `.nse` would change what all three see. The copy is made
into a work directory, the edit is section-aware because `enabled` is a key in
six sections of this format and a blind replace meets `[tally.flux.electron]`
first, and the result is put through `nse_cli print` so it is canonical by
construction and its round trip is proved rather than assumed. That it differs
from the cask in exactly the `[tracks] enabled` line is asserted, not hoped: a
fixture silently identical to the cask is a tracks arm with no tracks, green
over nothing. Each of those rules is driven to failure on every ordinary run by
tests/process/check_app_draws_result_rules.cmake, for the reason the
cross-thread CSV check now has the same file - that one shipped three rules
nobody had watched go red and one was inoperative for two of the three files it
compared.

THIS ARM CAN GO RED BECAUSE A MACHINE WAS SLOW, WHICH NO OTHER SMOKE ARM CAN,
and it is the deliberate opposite of their contract. The three existing arms
exit 0 whether the transport or the budget won, because a check whose greenness
depends on that race is a flake; this one DECLARES that a result must arrive and
`--require-drawn` fails when it did not. The margin is what keeps that honest
and it is measured rather than assumed. On a 4-core x86-64 Linux box (g++ 13.3.0,
Release, xvfb + llvmpipe) the 8-history run's tracks and slice were drawn within
the first 10 frames of the 400-frame budget - the same peak counts (1076 track
vertices, 384 slice vertices) at every budget from 10 frames upward - and the
whole arm cost ~8 s wall clock. The binding constraint is therefore NOT the run
at all: it is the panel-coverage assertion, which needs 56 frames to reach the
twelfth panel from a fresh layout, and the arm is refused below that outright.
If the margin ever does turn thin, the fix is FEWER HISTORIES and never more
frames: 8 is already the committed `[tracks] max_histories`, which is the gate
the script refuses to exceed, and more frames only buy more waiting.

WHAT THE EXIT REPORT SAYS IS NOW TRUE OF EVERY ARM, ASKED FOR OR NOT. The two
peak vertex counts are printed by every `--frames` pass, so the three arms that
draw no result print two zeros and say so, rather than leaving "nothing was
drawn" visible only as the absence of a complaint. The assertion over them is
opt-in; the number is not.

AND THE THREE OLD ARMS SAY SO THEMSELVES NOW, in the same log. The new report
line prints in every scripted pass, so the native Linux app-smoke job's four
arms read, in order: 0 and 0 vertices (data present, 200 histories), 0 and 0
(data absent, 200 histories), 12 and 96 (the camera smoke's synthetic fixture),
1076 and 384 (the new arm's real run). The two arms that open the committed cask
with real data had never drawn one vertex of its result, which is the claim
above turned from an argument into a number anyone can read off a job log.


G6g review - the meaning of drawn counts (2026-09-21)
----------------------------------------------------
The report counts vertices submitted to GL, not visible pixels. Clipping,
occlusion and shader opacity can still hide submitted geometry; the camera
smoke's pixel checks remain the separate check of the resulting picture.
This is appropriate for the real-run integration arm, whose subject is the
path from a recorded result into drawing rather than a pixel golden.

The counts are now owned by render(), cleared before every refusal path, and
set beside the draw calls. A hidden slice, invalid camera or target, refused
geometry, mismatched slice streams or empty overlay reports zero for the
omitted draw, regardless of retained uploads. The camera smoke checks these
cases and recovery using an isolated renderer in its existing GL context.
The readers describe the last render; main samples them only after rendering.

Whether an ordinary timed smoke arm reaches a result depends on the host.
The review's Docker data-present arm reported 0 track and 384 heatmap vertices,
while the native Mac arm reported 0 and 0. Earlier zero-count measurements in
this file describe their sessions, not a guarantee about every later run.


Phase 10 P5 review - singleton interpolation and exact nodes (2026-09-23)
-----------------------------------------------------------------------
Canonical interpolation accepts a one-point table as a constant, matching
np.interp. This matters when threshold-zero stripping leaves one positive
cross-section point: the stopping-channel coverage mask still limits that
channel to its endpoint, and the other channels supply the rest of the curve.
An empty table remains an error. The singleton shape/clamping test in
test_canonical.py and the endpoint-channel test in test_stopping.py pin this.

Queries at nodes and outside the grid copy the selected ordinate without
evaluating a neighbouring slope. Even a finite, ascending grid can have a
slope that overflows, but that slope is irrelevant to those queries. Duplicate
edge pairs still choose the last equal node; actual interval interpolation
still uses the same separate IEEE operations. test_canonical.py checks narrow
intervals, extreme ordinates, duplicated endpoints and mixed queries with
floating-point errors set to raise. These are fixed behaviours, not accepted
NaNs or a relaxation of the binary's finite-value requirements.


Phase 10 P4 follow-up - np.interp is fused on arm64 wheels (2026-09-25)
-----------------------------------------------------------------------
numpy's np.interp computes `slope*(x - xp) + fp` as one C expression, and
whether the compiler contracts that into a fused multiply-add is the build's
choice. numpy 2.5.3's x86-64 wheels round the product and the sum separately,
and agree with canonical.interp bit for bit; its macOS arm64 and Windows-on-ARM
wheels round once. Where the sum nearly cancels, the product's rounding error
is many ulps of the result - up to 241 on test_canonical.py's grid - so
test_canonical.py's old "within one ulp of np.interp" went red on Lucas's Mac
and Windows ARM VM. The observed differences match a single-rounding
evaluation computed in exact rationals, element for element where the output
showed them (inferred from that match; no arm64 host was run here).

Acceptable because it is the host's arithmetic, not ours: no writer calls
np.interp (test_canonical_arithmetic.py's scan forbids it), canonical.interp
rounds every step separately, and the committed-binary checks passed on both
machines. The comparison now asserts that canonical.interp equals the
separately rounded form bit for bit, against an exact-rational reference no
host can reach, and that np.interp gives, element by element, one of the two
roundings C permits - fused or not. A third answer would be a finding. Pinned
by test_interp_is_the_separately_rounded_form_bit_for_bit and
test_interp_matches_np_interp_fused_or_not in test_canonical.py.


ENDF/B-VIII.0 subset extraction - one forward pass (2026-09-25)
---------------------------------------------------------------
`build-neutron` extracts its 41 HDF5 files from the 3.4 GB endfb80.tar.xz in
ONE forward pass (tarfile stream mode, cli._extract_members). An xz stream can
only be decompressed forwards; the old random-access read asked for members in
(Z, A) order rather than archive order, and every backward step restarted
decompression from the start of the archive. So it could not be sped up with
threads, which would each re-read the same prefix; it needed not rewinding.

Each member is written as `<name>.part` and renamed when complete, so a run
stopped mid-file (Ctrl-C) leaves no truncated .h5. That matters because the
next run decides what to extract by whether the file EXISTS. The old code
wrote in place: stopped at 330 points over a small test archive, it left a
truncated .h5 at 48 of them. A truncated .h5 from an interrupted run under the
OLD code is still accepted by exists() - delete data/raw/endfb-viii.0-hdf5 if
an old extraction was ever stopped part-way.

A CUT archive (the file itself short) is an error either way: mid-member,
tarfile's "unexpected end of data"; at a member boundary tarfile reads it as a
SHORTER archive, and only the missing-member check says so. The fetch hash
check means neither reaches a build in practice. Pinned by
tests/test_neutron_extract.py.


Build outputs are written whole; a .bin and its manifest together (2026-09-25)
------------------------------------------------------------------------------
Every file `data_pipeline` writes into the tree - the five .bin libraries,
their .json manifests, the generated C++ header and the three validation
reports - goes through data_pipeline/atomic.py: written as `<name>.tmp`,
renamed over the target when complete, and the .tmp removed on any exit,
Ctrl-C included. Before, only the .bin went through a temporary file (and
left it behind when interrupted); the manifests, header and reports were
written in place, so an interrupt could leave any of them cut short.

What remains, and why it is acceptable: a .bin and the manifest recording its
hash are two files, and two renames cannot be one atomic step. Both are
staged first and renamed back to back (.bin first), so the window is two
system calls. An interrupt landing inside it leaves a new .bin beside the old
manifest, each whole; test_committed_binaries.py compares the manifest's
payload_sha256 with the file's and goes red on it, and `git status` shows it.
A hard kill (SIGKILL, power loss) skips the clean-up and can leave a stray
`.tmp`, never a torn target. Pinned by tests/test_atomic.py. [AMENDED, P4
review, 2026-09-25: the power-loss half of that sentence was not true as
written - the .tmp was renamed without being synced, and a filesystem may
persist the rename before the data, leaving an empty or short target. Each
.tmp is now fsync'd before any rename, and
test_every_file_is_synced_before_any_rename pins the order. The directory
itself is not synced, so after a power loss the rename may be lost; that
leaves the OLD file, whole.]


V-N5c FOM charges each arm its CPU time, not its wall clock (2026-09-26)
------------------------------------------------------------------------
test_neutron_n5.cpp's "the importance map improves the neutron FOM" compares
two cask runs, with and without the importance map, by FOM = 1/(R^2 T). Both
R values are fixed by the seed, so T is the only thing in the comparison that
varies, and the margin is finite: the map cuts R^2 about 5.2x and costs about
2x the time (measured on Linux x86-64, Release: 23 s vs 12 s). With T as wall
clock, a run that waited for a core was charged for the wait. Under ctest
--parallel on Lucas's Mac (the Linux arm64 container) the map arm took ~44 s
against its ~8 s partner, and the check failed on an unchanged sample; the
re-run passed. Reproduced here with the test pinned to one core and five busy
processes on that core for the map arm only: wall clock 70.1 s vs 12.2 s,
FOM 0.28 vs 0.31, red; CPU time 23.6 s vs 12.1 s, FOM 0.83 vs 0.31, green.

So the test takes the calling thread's CPU time over the run
(tests/engine/transport/thread_cpu_time.cpp; CLOCK_THREAD_CPUTIME_ID, or
GetThreadTimes on Windows) and requires both runs to be single-threaded, which
is what makes that clock the run's whole cost. ACCEPTABLE because it measures
what the check is about - the work the map costs - and removes only the
machine's load. RunResult::seconds, the reports' FOM and rough_plan.txt's
recorded numbers stay wall clock (G2-D11). What load can still move is CPU
time itself (cache and memory contention, a shared SMT core), by a factor far
smaller than the ~2.7x margin; not measured on a Mac or on Windows.
The sibling in test_importance_splitting.cpp keeps wall clock: it requires
1.5x and measured ~27x here, so load cannot plausibly close that gap.


NUCLEAR DATA GUARD AND RELEASE-ASSET FETCHER (scripts/fetch_data.py, CMakeLists.txt)
-----------------------------------------------------------------------------------

* E-001: Missing nuclear-data binaries or leftover Git LFS pointers at configure or
  fetch time (2026-12-03).
  - Situation: A fresh public clone lacks `data/processed/*.bin` (which are no
    longer tracked in Git LFS), or a stale worktree contains ~130-byte Git LFS
    pointer files, while validation reports (`*_validation_report.json`) sit in
    the same directory alongside the library manifests.
  - Expected behaviour: Root `CMakeLists.txt` inspects `data/processed/*.json`
    for manifests carrying string `"library"` and `"payload_sha256"` keys
    (ignoring validation reports) and refuses missing `<library>.bin` files or
    leftover `< 4096`-byte Git LFS pointers at configure time with exact
    `scripts/fetch_data.py` and `python -m data_pipeline all` remedies.
    `scripts/fetch_data.py` verifies NSDB v1 headers and streamed payload
    SHA-256 digests in a staging directory inside `data/processed/` before
    atomically replacing any target `.bin`, rejects symlinks/hardlinks/path
    traversal/unexpected files, and strips `Authorization` headers across
    cross-origin HTTP redirects.
  - Status: `handled` (covered by `tests/process/check_nuclear_data_guard.cmake`
    and `tools/data_pipeline/tests/test_fetch_data.py`).


ENGINE LIVE PROGRESS AND FAST ABORT (`nse/sim/`)
------------------------------------------------

* E-002: Cooperative fast-abort (`RunOptions::abort` / `AsyncRun::request_abort()`)
  versus chunk-boundary cancellation (`RunOptions::cancel`) and completed/zero-history
  runs (2026-12-04).
  - Situation: A caller discards an in-flight run (window close, Discard, Apply)
    mid-chunk while other workers may already have parked higher-indexed
    `ChunkPartial` instances in `shared.pending`, or raises `abort` on a
    zero-history / already-completed run.
  - Expected behaviour: Workers poll `opts.abort` at each history boundary inside
    `transport_chunk`, discard incomplete partials back to `free_list`, and post-join
    any unmerged `shared.pending` partials are discarded cleanly without throwing.
    `RunResult::cancelled` and final `RunProgress::cancelled` still report
    `shared.histories_done < n_histories`, so a zero-history or already-completed
    run reports `cancelled == false`. Normal `cancel` remains strictly chunk-boundary
    only (`V-P9d` prefix-exactness). `LiveCounters::snapshot()` loads
    `histories_merged` / `chunks_merged` with `memory_order_acquire` before
    `histories_simulated` / `chunks_claimed` so `histories_simulated >= histories_merged`
    and `chunks_claimed >= chunks_merged` hold under concurrent polling.
  - Status: `handled` (covered by `tests/engine/sim/test_reduction.cpp` and
    `tests/engine/sim/test_async_run.cpp`).


GUI NUMERIC ROUND-TRIP AND NON-BLOCKING RUN CONTROLLER (`app/core/`)
--------------------------------------------------------------------

* E-003: Subnormal doubles in `read_double()` under libc++ and shortest
  round-trip `number_text(double)` formatting (2026-12-04).
  - Situation: Switching `number_text(double)` to `std::to_chars` shortest
    round-trip (while keeping `-0.0` formatted as `"-0"`) surfaced `libc++`'s
    `std::num_get` behaviour where a non-zero finite subnormal (such as
    `1e-315` or `std::numeric_limits<double>::denorm_min()`) sets `ERANGE` in
    `strtod` and causes `istringstream >> double` to fail.
  - Expected behaviour: `read_double()` clears `failbit` when `parsed != 0.0`,
    `std::isfinite(parsed)`, and `std::abs(parsed) < DBL_MIN` while keeping
    trailing-character and overflow/underflow-to-zero refusals intact, so every
    representable double round-trips bit-exactly across libstdc++ and libc++.
  - Status: `handled` (covered by `tests/app/test_edit_model.cpp`).

* E-004: Synchronous validation vs asynchronous compilation and Stop/Apply/Discard
  transitions during `RunState::compiling` (2026-12-04).
  - Situation: `RunController::start()` moves `sim::compile()` onto a background
    worker thread while keeping `data_ == nullptr`, `refuse_parameters()`,
    `refuse_footprint()`, and `sim::validate()` synchronous at `start()` entry.
  - Expected behaviour: Invalid or over-budget scenarios fail synchronously in
    `start()` without launching a compile thread (leaving prior results intact on
    parameter/budget refusal and clearing on validation failure). Calling
    `request_stop()` during `compiling` cancels the compile cleanly back to
    `idle`; `request_stop()`, `request_apply()`, and `discard_run()` all cancel
    compilation or call `async_.request_abort()` during transport, stopping
    workers at the next history boundary while keeping already-merged chunks as a
    `V-P9d` prefix-exact result (`D-008`).
  - Status: `handled` (covered by `tests/app/test_run_controller.cpp` and
    `tests/app/test_results_export.cpp`).


APP SETTINGS, STARTUP LOADING, AND ADAPTIVE FRAME PACING (`app/core/`, `app/src/`)
----------------------------------------------------------------------------------

* E-005: Scripted `--frames` isolation, environment-variable precedence, and
  adaptive frame-pacing fallbacks (2026-12-04).
  - Situation: Interactive sessions persist `settings.cfg` alongside `recent`,
    query the current monitor's refresh rate, wait on OS events when idle, and
    load nuclear data asynchronously after opening the window, whereas scripted
    `--frames` passes and headless/Wayland displays may lack monitors or user
    config directories.
  - Expected behaviour: Under `--frames >= 0`, `settings_file` and
    `recent_file` resolve empty so neither reads nor writes disk (even when
    `NSE_RECENT_FILE` is set), and `resolve_frame_pacing(..., scripted = true)`
    disables vsync, event-wait timeouts, and cap sleeps. Environment variables
    (`NSE_MEMORY_BUDGET_MIB`, `NSE_RECENT_FILE`) override persisted settings for
    the session with an informational note without overwriting `settings.cfg`.
    When `current_monitor_refresh_hz()` cannot determine a monitor or refresh
    rate (`<= 0`), `resolve_frame_pacing()` falls back to `60 Hz`; on platforms
    without `glfwGetWindowPos` (such as native Wayland), it falls back to
    `glfwGetPrimaryMonitor()`. When `--autorun > 0` is active, `main()` waits
    for `AsyncDataLoader::wait()` before entering the `--frames` countdown so
    `--require-drawn` passes stay deterministic.
  - Status: `handled` (covered by `tests/app/test_settings.cpp`,
    `tests/app/test_data_loader.cpp`, and `app-smoke`).


WORKSTATION LAYOUT, DIALOG FALLBACK, AND CHROME (`app/core/layout`, `app/src/ui/`)
----------------------------------------------------------------------------------

* E-006: `kLayoutVersion = 3` upgrade, 9-panel focus cycle, and headless
  `FileDialog` fallback (2026-12-07).
  - Situation: Retiring `FilesPanel` into the `File` menu and moving
    `Attenuation` and `Performance Stats` to toggleable tool windows changes
    the primary docked panel set from 12 to 9 (`MIN_FRAMES` reduced from `56`
    to `41`), while headless Xvfb sessions lack a desktop portal for native
    file dialogs.
  - Expected behaviour: `kLayoutVersion == 3` rebuilds saved v2 `imgui.ini`
    layouts once into the 3-zone workstation layout while leaving newer builds'
    versions intact (`layout_version_to_store`). `cycle_focus()` visits all 9
    primary panels (`5 * 8 + 1 = 41 <= 70` frames for `--camera-smoke`), while
    `HeatmapPanel` runs `request_display_budget()` and `heatmap_view()`
    unconditionally before checking panel visibility so hidden tabs never blank
    the 3D slice. When `FileDialog` returns `unavailable`, `Ui` opens its
    compact `"Choose Path"` fallback modal for Open, Save As, and Export CSV.
  - Status: `handled` (covered by `tests/app/test_heatmap_buffer.cpp`,
    `tests/process/check_app_draws_result_rules.cmake`, and `app-smoke`).


PANEL OVERHAUL, CURVE CACHING, AND TRACK VISIBILITY (`app/core/`, `app/src/`)
-----------------------------------------------------------------------------

* E-007: `AttenuationCacheKey` invalidation across async data readiness and
  draw-only `TrackDisplay::visible` toggling (2026-12-07).
  - Situation: `AttenuationPanel` caches `3 x 256` curve points to avoid
    recomputing physics curves every frame when the tool window is open, while
    `ViewportPanel` exposes quick `Tracks` and `Heatmap` visibility toggles.
  - Expected behaviour: `AttenuationCacheKey` includes `data_ready` alongside
    `(material_index, energy_MeV, max_thickness_cm, show_coherent)` so curves
    recompute cleanly as soon as `AsyncDataLoader` finishes, and when `materials`
    is `nullptr` or has no photon data the panel displays a loading/unavailable
    message without caching stale curves. Toggling `TrackDisplay::visible`
    (from `ViewportPanel` or `TracksPanel`) controls drawing via
    `SceneView::set_track_visible` without rebuilding or re-uploading track
    vertex buffers.
    `app/core/` and `app/src/` UX contracts.
  - Status: `handled` (covered by `tests/app/test_attenuation_cache.cpp`,
    `tests/app/test_results_view.cpp`, `tests/app/viewport_panel_checks.cpp`,
    and `app-smoke`).


GUI UX POLISH, INPUT SAFETY, AND 3D GUIDES (`app/core/`, `app/src/`)
--------------------------------------------------------------------

* E-008: `read_double()` float-syntax classification, `NumberBox` focus/Esc
  behaviour, and split-truth blocking (2026-12-07).
  - Situation: Non-numeric strings containing digits (`"abc1"`, `"--5"`,
    `"+-1"`, `"1e1e1"`) previously hit `"is larger than a double can hold."`
    because `looks_numeric` only checked `find_first_of("0123456789")`. During
    interactive typing (`"-"`, `"1e"`, empty), inserting wrapped error text
    beneath a focused input shifted form rows on every keystroke, while unparsed
    red inputs left `Run` and `Save` operating on stale model fields.
  - Expected behaviour: `read_double()` checks `is_decimal_float_syntax()` so
    only genuine overflow/underflow syntax reports `"is larger than a double can
    hold."`, while malformed syntax reports `"is not a number."` (preserving
    `E-003` subnormals). While a numeric box is active, errors highlight the
    frame border and appear in a tooltip rather than growing form height, `Esc`
    reverts the active box to the model value, `string_box` supports arbitrary
    lengths via `StringBox` (trimming whitespace only on blur/Enter), and
    `any_box_error` across toolbar and panels blocks `Run`/`Re-run`/`Restart`
    and `Save`/`Save As` until resolved.
  - Status: `handled` (covered by `tests/app/test_edit_model.cpp`).

* E-009: Scenario metadata staleness exemption and `PhysicsPanel` /
  `AttenuationPanel` state consistency (2026-12-07).
  - Situation: Renaming `scenario.name` previously marked physics tallies
    stale (`results_stale()`), disabling `Multiple scattering` left
    `exact_boundaries = true` / `mu_cut >= 0` in a hidden validation deadlock,
    and toggling coherent scattering in `AttenuationPanel` updated transmission
    curves without updating numeric readouts or clearing stale `mu vs energy`
    caches across material changes.
  - Expected behaviour: `RunController::results_stale()` ignores
    `scenario.name` when comparing against `compiled_scenario_` while tracking
    all physics, geometry, source, tally, track, VR, history, and seed edits.
    Disabling `Multiple scattering` clears `exact_boundaries = false` and
    `mu_cut = -1.0` (and switching to `Highland` clears `Mixed elastic split`).
    `AttenuationPanel` clears both coherent/non-coherent `mu vs energy` curves
    on material or data changes and respects coherent selection in both numeric
    readouts and plots.
  - Status: `handled` (covered by `tests/app/test_run_controller.cpp`).

* E-010: Persisted `LayoutPreset`, 1-based UI cell numbering, and `Cmd+.` vs
  `Esc` separation (2026-12-07).
  - Situation: Switching `View -> Layout Preset` was lost across restarts,
    `Results` showed 0-based cell indices (`0..N-1`) beside `Geometry`'s
    1-based rows (`1..N`), and bare `Esc` could accidentally abort an active
    simulation.
  - Expected behaviour: `[NseLayout][Data]` persists `Preset=<key>` alongside
    `Version=3` (`kLayoutVersion == 3` unchanged, falling back to `standard` on
    unknown input). `ResultsPanel` displays 1-based cell numbers (`1..N`) in
    the UI while `results_export.cpp` / `sim::report` CSV `cell` columns stay
    0-based and byte-identical to `nse_cli`. Simulation Stop uses
    `Cmd+.` / `Ctrl+.` (`D-011`), while `Esc` reverts active inputs, closes
    popups, or clears the selected mesh voxel.
  - Status: `handled` (covered by `tests/app/test_heatmap_buffer.cpp` and
    `tests/app/test_results_export.cpp`).

* E-011: Opt-in 3D `ViewportGuides`, `CameraPreset` persistence, and
  `CameraSmoke` pixel neutrality (2026-12-07).
  - Situation: `SceneView` renders selected-voxel outlines, source marker /
    pencil-beam direction arrow, mesh bounds wireframe, and XYZ axes triad from
    `ViewportGuides`, while `--camera-smoke` asserts exact lit pixel regions
    and `--require-drawn` checks `drawn_track_vertices()` /
    `drawn_heatmap_vertices()`. Meanwhile `ViewportState` refits `Camera` on
    `fit_` frames and could overwrite a chosen `CameraPreset`.
  - Expected behaviour: `build_viewport_guides()` drops unrepresentable or
    invalid segments cleanly without failing; `SceneView::set_guides()` defaults
    empty, skips unchanged re-uploads, excludes guide draws from
    `drawn_track_vertices()` / `drawn_heatmap_vertices()`, and restores all GL
    state before ImGui draws. `main()` passes empty `ViewportGuides{}` whenever
    `--camera-smoke` is active so pixel checks are unaffected. `ViewportState`
    retains the active `CameraPreset` (`Iso`, `XY`, `XZ`, `YZ`) across startup
    and resizes until orbit/pan/zoom or `Reset view`.
  - Status: `handled` (covered by `tests/app/test_viewport_guides.cpp`,
    `tests/app/test_camera.cpp`, `tests/app/viewport_panel_checks.cpp`, and
    `app-smoke`).
