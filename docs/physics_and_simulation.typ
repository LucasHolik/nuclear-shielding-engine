// ============================================================
// Nuclear Shielding Engine — Physics & Simulation Methods
// Compile with: typst compile physics_and_simulation.typ
// (Written for Typst 0.15)
// ============================================================

#set document(
  title: "Nuclear Shielding Engine: Physics and Simulation Methods",
  author: "Lucas Holik",
)

#set page(
  paper: "a4",
  margin: (x: 2.4cm, y: 2.6cm),
  numbering: "1",
)

#set text(size: 10.5pt)
#set par(justify: true)
#set heading(numbering: "1.1")
#set math.equation(numbering: "(1)")

#show heading.where(level: 1): it => {
  pagebreak(weak: true)
  v(0.5em)
  it
  v(0.5em)
}

#show heading.where(level: 2): it => {
  v(0.4em)
  it
  v(0.2em)
}

// A callout box for implementation notes
#let impl(body) = block(
  fill: luma(245),
  stroke: (left: 2.5pt + luma(120)),
  inset: (x: 12pt, y: 10pt),
  radius: 2pt,
  width: 100%,
)[
  #text(weight: "bold", size: 9.5pt)[Implementation note] \
  #text(size: 9.5pt)[#body]
]

// ------------------------------------------------------------
// Title page
// ------------------------------------------------------------

#align(center)[
  #v(4cm)
  #text(size: 24pt, weight: "bold")[Nuclear Shielding Engine]
  #v(0.4cm)
  #text(size: 15pt)[Physics and Simulation Methods]
  #v(0.8cm)
  #text(size: 11pt, style: "italic")[
    How we computationally model the transport of photons, electrons,
    positrons and neutrons through matter with the Monte Carlo method
  ]
  #v(2cm)
  #text(size: 11pt)[July 2026]
]

#pagebreak()

#outline(depth: 2)

// ============================================================
= Introduction
// ============================================================

Radiation shielding answers a deceptively simple question: given a source of
radiation (a spent-fuel cask, an X-ray tube, a reactor) and some arrangement of
material between it and a point of interest, *how much radiation gets
through, and what dose does it deliver?*

The naive answer is exponential attenuation: a beam of intensity $I_0$
passing through a slab of thickness $x$ with attenuation coefficient $mu$
emerges with intensity

$ I(x) = I_0 e^(-mu x). $ <eq:beer>

This is exact only for a narrow, collimated beam where every particle that
interacts is counted as "removed". Real shielding problems violate that
assumption badly: a photon that Compton-scatters in the shield is not gone —
it continues in a new direction with lower energy, may scatter again, and may
still reach the detector. Scattered radiation typically *dominates* behind
thick shields; the ratio of the true dose to the naive uncollided prediction
is called the *buildup factor* $B$, and for thick shields it can reach
factors of 10--100:

$ I_"true" = B(mu x, E, Z) dot I_0 e^(-mu x). $

Worse still, particles change species as they go. A neutron absorbed in
steel emits capture gamma rays; those gammas scatter off electrons; the
recoil electrons emit bremsstrahlung photons. A shield that stops the
primary particle perfectly may still leak dose through these secondaries.

There is no closed-form solution for this coupled, three-dimensional,
energy-dependent problem. The two practical approaches are:

+ *Deterministic methods* — discretise the Boltzmann transport equation in
  space, angle and energy, and solve the resulting linear system. Fast, but
  struggles with complex 3D geometry and introduces discretisation
  artifacts (ray effects).
+ *Monte Carlo (MC)* — simulate individual particles one at a time,
  sampling each physical interaction from its actual probability
  distribution, and average over many histories. Geometry and physics are
  handled essentially exactly; the price is statistical noise that falls
  off only as $1\/sqrt(N)$.

We use Monte Carlo, the same choice made by the reference codes in the
field (MCNP, Geant4, PENELOPE, FLUKA, OpenMC). This document explains the
physics being modelled, how each piece is turned into an algorithm, and why
the engine is designed the way it is.

== The shape of the whole simulation

Every Monte Carlo shielding run has the same skeleton:

+ *Source*: sample an initial particle — type, energy, position,
  direction — from the source definition.
+ *Transport*: repeatedly sample how far the particle travels before its
  next interaction, move it there (crossing material boundaries along the
  way), and sample *which* interaction occurs and its outcome. Interactions
  deposit energy and may create secondary particles, which are pushed onto
  a stack and transported in turn.
+ *Scoring (tallies)*: while all this happens, accumulate the quantities we
  actually care about — flux through a region, energy deposited, dose,
  energy spectra, spatial dose maps.
+ *Statistics*: repeat for $N$ independent histories and report tally means
  with their statistical uncertainties.

Each of these stages gets its own chapter below. Two cross-cutting chapters
cover the interaction data that feeds the physics (@sec:data) and the
variance-reduction techniques that make deep-penetration shielding problems
tractable at all (@sec:vr).

// ============================================================
= Quantities, units and vocabulary
// ============================================================

The engine works internally in *MeV* for energy and *cm* for length — the
universal convention of nuclear transport codes.

/ Cross section ($sigma$): the effective target area a single atom (or
  nucleus, or electron) presents for a given interaction. Unit: the *barn*,
  $1 "b" = 10^(-24) "cm"^2$. A cross section is a probability in disguise:
  bigger $sigma$ means the interaction is more likely.

/ Microscopic vs. macroscopic: $sigma$ (microscopic) belongs to one atom.
  Multiplying by the atom number density $N$ $["atoms/cm"^3]$ gives the
  *macroscopic* cross section
  $ Sigma = N sigma = (rho N_A)/A sigma quad ["cm"^(-1)], $ <eq:macro>
  where $rho$ is mass density, $N_A$ Avogadro's number and $A$ the molar
  mass. $Sigma$ is the interaction probability *per unit path length*. For
  photons the same quantity is conventionally written $mu$ and called the
  attenuation coefficient.

/ Mean free path ($lambda$): the average distance between interactions,
  $lambda = 1\/Sigma_t$, where $Sigma_t$ is the *total* macroscopic cross
  section (all interaction types summed). Shield thicknesses are usefully
  measured in mean free paths: each $lambda$ of shield attenuates the
  uncollided beam by a factor $e approx 2.72$.

/ Flux / fluence ($phi$): the total path length travelled by particles per
  unit volume per unit time $["cm"^(-2) "s"^(-1)]$. This slightly odd
  definition (rather than "particles crossing an area") is exactly what
  makes reaction rates simple: the rate of interaction $i$ per unit volume
  is $R_i = Sigma_i phi$. Time-integrated flux is fluence.

/ Absorbed dose ($D$): energy deposited per unit mass, in gray
  ($1 "Gy" = 1 "J/kg"$). Biological dose (sievert) applies
  radiation-weighting factors on top. In practice we either score energy
  deposition directly in a region, or convert a flux spectrum to dose with
  published flux-to-dose conversion factors.

/ Kerma: *k*inetic *e*nergy *r*eleased per unit *ma*ss — the energy
  transferred from uncharged particles (photons, neutrons) to charged
  particles at the interaction site. Kerma equals absorbed dose when the
  charged secondaries deposit their energy locally; the difference matters
  only near boundaries and at high energies. This equivalence is what lets
  us defer full electron transport without producing wrong doses
  (@sec:kerma).

/ History: one source particle *and all of its secondaries*, tracked to
  completion. The fundamental repeat unit of the simulation; tallies are
  averaged per history.

/ Statistical weight ($w$): a multiplier attached to every particle, so a
  particle with $w = 0.5$ contributes half as much to every tally. Weights
  are the machinery that makes variance reduction possible (@sec:vr). In a
  purely "analog" simulation every particle has $w = 1$.

// ============================================================
= Interaction data: cross sections <sec:data>
// ============================================================

Everything the engine does is driven by cross sections: they decide how far
particles fly, which interactions occur, and (through differential cross
sections) the energies and angles of the products.

== Why we use evaluated libraries, not first-principles theory

It is tempting to think the cross sections could be *derived* — QED for
photons and electrons, nuclear theory for neutrons. The reality:

- *Photons.* Compton scattering off a *free* electron is exactly solvable
  in QED (the Klein--Nishina formula, @sec:compton) — and we do use it for
  scattering angles. But total photoelectric and Rayleigh cross sections
  depend on the bound atomic electron wavefunctions of every shell of every
  element: absorption edges, shell structure, screening. There is no closed
  form; these are computed numerically with relativistic atomic-structure
  codes and then *tabulated*. The tables are the deliverable.
- *Neutrons.* Nuclear cross sections are governed by the strong force, and
  QCD is not solvable at nuclear energies. The rich resonance structure of,
  say, $""^238"U"$ capture is *measured* and evaluated, not computed.
- *Electrons.* A mixture: analytic QED formulas (Møller scattering,
  Bethe--Heitler bremsstrahlung) combined with semi-empirical stopping
  powers and tabulated shell corrections.

Consequently every serious transport code samples from *evaluated nuclear
and atomic data libraries* — expert-curated syntheses of experiment and
theory — and uses analytic formulas only where physics provides them
cleanly (kinematics, free-particle scattering angles). We do the same.

== Our data ecosystem

We use one coherent family of libraries, the same family behind Geant4's
"Livermore" physics models:

#table(
  columns: (auto, auto, 1fr),
  inset: 7pt,
  stroke: 0.5pt + luma(180),
  table.header([*Library*], [*Particles*], [*Contents*]),
  [EPDL (EPICS2017)], [photons],
  [Photoelectric, Compton, Rayleigh, pair-production cross sections;
   atomic form factors $F(q,Z)$ and incoherent scattering functions
   $S(q,Z)$ for all $Z = 1$--100],
  [EEDL (EPICS2017)], [electrons],
  [Ionisation, bremsstrahlung, elastic scattering and excitation cross
   sections and spectra],
  [EADL (EPICS2017)], [atomic relaxation],
  [Shell binding energies, fluorescence yields, X-ray and Auger transition
   probabilities — shared by the photon and electron physics],
  [ENDF/B-VIII], [neutrons],
  [Evaluated neutron cross sections, resonance parameters, angular and
   energy distributions, thermal scattering laws $S(alpha, beta)$],
  [NIST XCOM], [photons],
  [Photon mass attenuation coefficients — retained purely as an independent
   *validation reference* (regression tests), not a runtime source],
)

#impl[
  Raw evaluated files (ENDF-6 format in particular) are hostile to parse: a
  fixed-column format from the 1960s, with cross sections sometimes stored
  as resonance *parameters* that must be reconstructed into pointwise data
  and Doppler-broadened to temperature. We never parse them at runtime.
  An *offline preprocessor* converts everything once into a simple binary
  tabular format the engine memory-maps at startup. For neutrons we consume
  already-processed pointwise data (ACE files or OpenMC's HDF5 library)
  rather than re-implementing resonance reconstruction — that is NJOY's
  job, not ours.
]

== Interpolating tables correctly

Cross sections are tabulated at discrete energies but needed at arbitrary
energies. Two facts shape the interpolation scheme:

+ Away from thresholds, photon and neutron cross sections are smooth power
  laws over decades of energy: straight lines on a log-log plot. So the
  engine interpolates *log-log*:
  $ ln sigma = ln sigma_1 + (ln sigma_2 - ln sigma_1)
    (ln E - ln E_1)/(ln E_2 - ln E_1). $
+ Photoelectric cross sections are *discontinuous* at absorption edges
  (@sec:photoelectric): the instant the photon energy crosses a shell
  binding energy, a new shell becomes ionisable and $sigma$ jumps upward by
  a large factor. Interpolating across an edge smears a physical
  discontinuity into a wrong slope. The tables therefore store *duplicate
  energy points* at each edge (value just below, value just above), and the
  lookup must respect them.

== Materials and the mixture rule

Shields are compounds and mixtures, not elements. Because a photon or
neutron interacts with one atom at a time, macroscopic cross sections
simply add:

$ Sigma_t^"mat" (E) = sum_i N_i sigma_(t,i)(E),
  quad "equivalently" quad
  (mu/rho)_"mat" = sum_i w_i (mu/rho)_i, $ <eq:mixture>

where $N_i$ is the number density of element $i$ and $w_i$ its mass
fraction. A `Material` is therefore just: a list of (element, fraction)
pairs plus a density, and it builds its macroscopic tables from the
elemental library via @eq:mixture. (The notable exception where atoms do
*not* act independently is thermal neutron scattering in molecules —
@sec:thermal.)

// ============================================================
= Monte Carlo fundamentals <sec:mc>
// ============================================================

== What we are actually solving

The particle population in a shield obeys the linear Boltzmann transport
equation — a balance statement that in any small volume of phase space
(position $bold(r)$, direction $bold(Omega)$, energy $E$), losses from
streaming and collisions equal gains from scattering-in and sources:

$ bold(Omega) dot nabla phi + Sigma_t phi
  = integral integral Sigma_s (E' -> E, bold(Omega)' -> bold(Omega))
    phi(E', bold(Omega)') dif E' dif bold(Omega)' + Q. $ <eq:boltzmann>

We never discretise this equation. The Monte Carlo insight is that
@eq:boltzmann is exactly the equation obeyed by the *average* behaviour of
particles performing the natural random walk: fly an exponentially
distributed distance, collide, change energy and direction with
probabilities given by the cross sections, repeat. Simulate that walk
faithfully and every tally converges to the corresponding functional of the
true solution $phi$ — with geometry and energy dependence handled exactly,
which is precisely what deterministic methods find hard.

== Sampling random variables

The whole method reduces to one primitive: given a uniform random number
$u in [0,1)$, produce a sample of some physical distribution $p(x)$. Three
techniques cover everything in this engine.

*Inverse-transform sampling.* If the cumulative distribution
$P(x) = integral_(-oo)^x p(x') dif x'$ can be inverted, then
$x = P^(-1)(u)$ has exactly the distribution $p$. The most important case
in the whole code is the free-path distribution: the probability of flying
distance $s$ without interaction and then interacting in $dif s$ is

$ p(s) dif s = Sigma_t e^(-Sigma_t s) dif s
  quad ==> quad
  s = -ln(1 - u)/Sigma_t = -ln(u)/Sigma_t, $ <eq:freepath>

(the last step because $1-u$ and $u$ are identically distributed). One
logarithm per flight.

*Discrete selection.* To choose which interaction occurs at a collision:
the probability of process $i$ is $Sigma_i \/ Sigma_t$. Draw $u$, walk down
the cumulative sum of the partial cross sections, pick the bin it lands in.

*Rejection sampling.* When $P^(-1)$ has no closed form (e.g. the
Klein--Nishina angular distribution), sample a candidate $x$ from a simpler
enveloping distribution $g(x) >= p(x)$, accept it with probability
$p(x)\/g(x)$, and retry on rejection. Costs more random numbers but is
exact.

== Random number generation

Everything above consumes a stream of uniform $u in [0,1)$. Requirements
beyond basic statistical quality:

- *Reproducibility independent of thread count.* We use a counter-based
  generator (e.g. Philox) or per-history seeding so that history $k$ always
  consumes its own deterministic substream. Then a run with 1 thread and a
  run with 32 threads produce *identical* physics, and any anomaly in
  history 8,412,007 can be replayed in isolation under a debugger. This is
  worth designing in from day one; it makes Monte Carlo debugging
  tractable. The substream is only half of that promise: identical scores
  must also be *added up* in a fixed order, which is what the chunk fold
  under @eq:chan below supplies.
- *Long period and cheap skip-ahead*, both of which counter-based
  generators give for free.

== Convergence and error

Each history $k$ contributes a score $x_k$ to a tally. After $N$ histories
the estimate and its statistical uncertainty are

$ hat(x) = 1/N sum_k x_k, quad
  s_(hat(x))^2 = 1/(N(N-1)) sum_k (x_k - hat(x))^2, quad
  R = s_(hat(x))/hat(x) prop 1/sqrt(N). $ <eq:stats>

The $1\/sqrt(N)$ law is the central economic fact of Monte Carlo: halving
the error costs four times the histories. It is also why @sec:vr exists —
for deep-penetration problems, reducing the *variance per history* beats
brute force by many orders of magnitude. Efficiency is compared with the
*figure of merit*

$ "FOM" = 1/(R^2 T), $ <eq:fom>

($T$ = run time), which is constant for a given method as $N$ grows — so a
variance-reduction technique is worthwhile exactly when it raises the FOM.

#impl[
  Every tally in the engine carries first and second moments from day one, so
  every result ships with an error bar. A Monte Carlo number without an
  uncertainty is not a result, and validation against XCOM or Geant4 is
  meaningless without it. Tallies are per-thread and reduced at the end of
  a run.

  *The stored state is $(N, hat(x), M_2)$, not $(sum x_k, sum x_k^2)$.* The
  two routes compute the same $M_2 = sum_k (x_k - hat(x))^2$ and differ only
  in how they get there. Expanding the square first obtains an answer of size
  $N sigma^2$ by subtracting two quantities of size $N hat(x)^2$, so its
  accuracy carries a conditioning penalty of $(hat(x)\/sigma)^2$ — a factor
  the *shape of the tally* decides, not the algorithm. Welford's recurrence

  $ N <- N + 1, quad
    d = x - hat(x), quad
    hat(x) <- hat(x) + d/N, quad
    M_2 <- M_2 + d (x - hat(x)) $ <eq:welford>

  works on the scale of the deviations throughout and never subtracts one
  large quantity from another, so the relative error of the variance sits at
  the $epsilon sqrt(N)$ floor whatever that ratio is. Measured over ten orders
  of magnitude of $sigma\/hat(x)$ before it was adopted: the expanded form
  tracks $(hat(x)\/sigma)^2$ exactly as the algebra predicts and has no
  correct digits left at $sigma\/hat(x) tilde 10^(-6)$, while Welford is flat.
  On this engine's own tallies both forms are fine — a deep-penetration tally
  has $sigma > hat(x)$, which puts the factor below one — and that is the
  point of the choice rather than an argument against it: the accuracy of one
  form depends on the tally you happen to write, and the other's does not.

  Two accumulators over *disjoint* history sets combine by Chan's
  parallel-axis identity, which is what lets a run be split into chunks and
  folded back together:

  $ N = N_A + N_B, quad d = hat(x)_B - hat(x)_A, quad
    M_2 = M_(2,A) + M_(2,B) + d^2 (N_A N_B)/N, quad
    hat(x) = hat(x)_A + d N_B/N. $ <eq:chan>

  Neither this nor floating-point addition is associative, and the engine
  claims no such thing: the master tally is the *left fold* of the chunk
  partials in ascending chunk index, and results are identical at any thread
  count because that order is fixed — not because of any algebraic property
  of the merge.

  *So a run has two parameters, and only one of them changes the answer.* The
  histories are cut into blocks of a chosen *chunk size*, each transported
  into a private set of accumulators and folded into the master in ascending
  chunk index. The chunk size therefore *selects the summation order*: two
  runs of one scenario at one seed with different chunk sizes agree to
  rounding and differ in their last digits, and nothing else about them says
  so — which is why a run reports its chunk size beside its results, and why
  the engine's default chunk size is a compatibility constant rather than a
  tuning knob. The *thread count* is not such a parameter at all: execution
  order is free, merge order is fixed, so the same (seed, histories, chunk)
  gives bit-identical moments on one thread and on sixty-four. That is
  checked at two levels — the moments themselves in the test suite, and, in
  CI, the exported CSVs of the reference scenario run at one thread and at
  four, compared byte for byte.

  *One consequence for @eq:fom.* $T$ there is *wall clock*, which is what
  makes the FOM mean what it is supposed to mean — comparing methods at fixed
  cost to the user. But $R$ is unchanged by construction across thread counts,
  so an eight-thread run of the identical sample reports roughly eight times
  the FOM of a one-thread run. A FOM comparison is only meaningful at a fixed
  thread count, and the engine prints the thread count beside it for that
  reason.

  *Phase 4 measurement (logged, not assumed).* For the 1-D slab transmission
  and deposition tallies, implicit capture + roulette is unbiased and lowers
  the variance *per history* (~15%), but it lengthens each history several-fold
  (survival biasing never lets an absorption terminate the walk), so the
  wall-clock FOM does *not* rise for these well-sampled estimators. The
  decisive FOM win the @eq:fom framing promises is a deep-penetration effect —
  a small detector behind a thick shield, where the analog estimator is
  starved — and needs weight windows to realise; that is the Phase 5
  variance-reduction workstream.
]

// ============================================================
= The transport loop <sec:transport>
// ============================================================

The transport loop is the heart of the engine; every particle type flows
through the same code path, differing only in which physics processes are
registered for it.

== One history, step by step

```
pop particle from stack                    // or fetch from source
while particle alive:
    Sigma_t  = material.total_xs(type, E)  // current cell's material
    s_coll   = -ln(u) / Sigma_t            // sampled collision distance
    s_bound  = navigator.distance_to_boundary(pos, dir)

    if s_bound < s_coll:                   // reach boundary first
        move to boundary (score track-length tallies)
        enter next cell; resample with its material
    else:                                  // collision happens
        move s_coll (score track-length tallies)
        process = select by partial cross sections    // u * Sigma_t
        (E_dep, secondaries[], new state) = process.sample(particle)
        score E_dep; push secondaries onto stack
        if absorbed or E < E_cut or escaped: kill particle
repeat until stack empty                   // then next history
```

Three points deserve emphasis.

*Boundary crossing.* The sampled flight distance @eq:freepath is only valid
while $Sigma_t$ is constant. When the ray would cross into a different
material first, the particle is moved *to* the boundary and a fresh flight
distance is sampled in the new material. This is statistically exact — the
exponential distribution is memoryless, so "forgetting" the unused portion
of the old flight introduces no bias.

*The particle stack.* Interactions constantly create particles of *other*
species: photoelectric absorption emits a photoelectron plus fluorescence
photons; pair production creates an electron and positron; the positron
annihilates into two photons; neutron capture emits gammas. All secondaries
are pushed onto one shared stack (with their type, energy, position,
direction, weight) and transported by the same loop under their own
process set. This shared stack is the keystone that makes the engine a
*universal* coupled-particle harness rather than a photon code with bolt-ons.

*Termination and energy conservation.* A particle dies when absorbed, when
it escapes the geometry, or when its energy falls below a cutoff
$E_"cut"$ - at which point its remaining energy is deposited locally. For
photons this includes birth below the cutoff: in material, the floor is
checked before any cross-section lookup or flight, as well as after a
collision. Equality with the photon cutoff still permits transport. The
bookkeeping invariant, checked in debug builds, is that for every history
$ E_"source" = E_"deposited" + E_"escaped" $
to within floating-point tolerance. This single assertion catches a
remarkable fraction of physics bugs.

== Sources

The v1 source is a point isotropic monoenergetic emitter — the standard
shielding benchmark configuration. Sampling an isotropic direction:

$ cos theta = 2u_1 - 1, quad phi = 2 pi u_2, $

with $(x,y,z) = (sin theta cos phi, sin theta sin phi, cos theta)$. Line
spectra (e.g. a $""^60"Co"$ source with lines at 1.17 and 1.33 MeV) can be
sampled by discrete selection, and tabulated spectra by inverse-transform.
Surface and volume sources are straightforward generalisations.

The implemented Watt source uses a closed-form Maxwellian draw plus the
Watt shift, rejecting whole draws outside $(0, E_"max")$. Parameters must
keep the intermediate $a^2$ and $a^2 b$ finite. A non-finite draw or 65536
rejections in one emission fails the run explicitly; no clipping or fallback
spectrum is used. This bounds failure time for impractical truncation windows
without changing ordinary accepted draws or their RNG order.

// ============================================================
= Photon physics <sec:photons>
// ============================================================

Photons are the first particle implemented, and shielding's most important:
gamma rays penetrate deeply, and *every* other particle's cascade feeds
photons back in. Four processes matter below 10 MeV; their relative
importance depends on energy $E$ and atomic number $Z$:

#figure(
  table(
    columns: (auto, auto, auto, 1fr),
    inset: 7pt,
    stroke: 0.5pt + luma(180),
    table.header([*Process*], [*Scales as*], [*Dominates*], [*Products*]),
    [Photoelectric], [$~Z^(4-5)\/E^3$], [low $E$, high $Z$ \ (Pb: below 0.5 MeV)],
    [photoelectron + fluorescence X-rays / Auger electrons],
    [Compton (incoherent)], [$~Z$ (per atom)], [0.5--5 MeV, all $Z$],
    [scattered photon + recoil electron],
    [Rayleigh (coherent)], [$~Z^2$--$Z^3$], [never dominant; \ small-angle, low $E$],
    [same photon, deflected — no energy deposit],
    [Pair production], [$~Z^2$, threshold \ $2 m_e c^2 = 1.022$ MeV], [above 5--10 MeV],
    [electron + positron (→ two 511 keV annihilation photons)],
  ),
  caption: [The four photon interactions and where each one matters.],
) <tab:photon>

== Photoelectric absorption <sec:photoelectric>

The photon is absorbed by the atom as a whole and a bound electron is
ejected with kinetic energy $E_e = E - E_b$, where $E_b$ is its shell
binding energy. The cross section rises steeply toward low energy
($prop 1\/E^3$ roughly) and with atomic number ($prop Z^(4-5)$) — this is
*why lead is a good gamma shield*. The tabulated cross section has sawtooth
discontinuities at each shell binding energy (K, L, M edges): just above
the lead K-edge at 88 keV, K-shell electrons become ionisable and $sigma$
jumps by nearly an order of magnitude.

The interaction leaves a vacancy in an inner shell, and the atom *relaxes*:

- *Fluorescence*: an outer electron fills the vacancy, emitting a
  characteristic X-ray (e.g. lead $K_alpha approx 75$ keV). These photons
  are energetic enough in high-$Z$ shields to travel millimetres and must
  be transported, not deposited locally.
- *Auger emission*: alternatively the transition energy ejects another
  outer electron. Dominant for low $Z$.

The branching ratio (fluorescence yield $omega_K$, small for light
elements, approaching 1 for heavy ones) and the full transition tables come
from EADL. The engine samples the vacancy cascade and pushes the resulting
photons (and, once electron transport exists, Auger electrons) onto the
stack.

== Compton scattering <sec:compton>

The workhorse interaction of gamma shielding. The photon scatters off an
electron, transferring part of its energy. Energy–angle kinematics follow
from conservation alone and are exact:

$ E' = E / (1 + (E / (m_e c^2)) (1 - cos theta)), $ <eq:compton-kin>

with the recoil electron taking $E - E'$. The angular distribution for a
*free* electron at rest is the Klein--Nishina formula — a closed-form QED
result:

$ (dif sigma)/(dif Omega) = (r_e^2)/2 ((E')/E)^2
  ((E')/E + E/(E') - sin^2 theta). $ <eq:kn>

We sample $theta$ from @eq:kn with two exact methods split at
$3 m_e c^2 approx 1.533$ MeV: Kahn's rejection method below (highly efficient
at low energy, degrading above), and above it a direct, rejection-free
inversion of the exact Klein--Nishina cumulative (Koblinger's direct method;
our implementation inverts the closed-form antiderivative by bisection). We
then get $E'$ from @eq:compton-kin. The crossover is verified in the Phase 4
unit tests, which measure each method's efficiency and run the angular
chi-square on both sides.

*Binding corrections.* Real electrons are bound and moving. Two
consequences:

+ The cross section is suppressed at small momentum transfer (forward
  angles, low energy) — the atom cannot absorb arbitrarily small recoils.
  This is captured by multiplying Klein--Nishina by the *incoherent
  scattering function* $S(q, Z)$ from EPDL:
  $ (dif sigma)/(dif Omega) = ((dif sigma)/(dif Omega))_"KN" S(q, Z), $
  where $q$ is the momentum transfer. We include $S(q,Z)$ from v1 — it is
  cheap once the data layer exists, and below a few hundred keV in lead the
  suppression is significant.
+ The bound electron's own momentum smears the scattered energy (*Doppler
  broadening*). This matters for spectroscopy-grade detector simulation
  more than for shielding totals; we defer it, documented as a known
  approximation.

== Rayleigh (coherent) scattering

The photon scatters off the atom's electron cloud *as a whole*, coherently:
no energy is transferred (beyond negligible atomic recoil), only the
direction changes, predominantly by small angles. The angular distribution
is the Thomson cross section modulated by the square of the *atomic form
factor* $F(q, Z)$ — the Fourier transform of the atomic charge
distribution:

$ (dif sigma)/(dif Omega) = (r_e^2)/2 (1 + cos^2 theta) [F(q, Z)]^2. $ <eq:rayleigh>

There is no implementing Rayleigh "without the data": the form factor *is*
the angular distribution. $F(q,Z)$ tables ship with EPDL; sampling is by
rejection against the tabulated $F^2$. Rayleigh never dominates attenuation
but noticeably redistributes low-energy photons in high-$Z$ materials, and
it costs little once the data pipeline exists.

== Pair production

Above the threshold $2 m_e c^2 = 1.022$ MeV, a photon in the Coulomb field
of a nucleus can convert into an electron–positron pair (above
$4 m_e c^2$, also in the field of an electron — "triplet production",
folded into the tables). The cross section grows with energy and as $Z^2$,
overtaking Compton in lead above about 5 MeV. The available kinetic energy
$E - 2 m_e c^2$ is shared between the pair (sampled from the
Bethe--Heitler distribution; an even split is a common first
approximation, and the tables provide the real spectrum).

The positron is the interesting product: after slowing down it
*annihilates* with an electron, emitting two back-to-back 511 keV photons.
Thick high-energy shields glow at 511 keV for exactly this reason, and the
annihilation photons must be transported. Until full positron transport
exists, we deposit the pair's kinetic energy locally and emit the two
back-to-back 511 keV photons from the *creation point* (first direction
isotropic, second opposite) — the positron is assumed to annihilate at
rest where it was born, since its range is small against shield
dimensions. Stage E5 moves the annihilation to the end of the transported
positron path and adds in-flight annihilation (@sec:kerma).

== Photonuclear (deferred)

Above the giant dipole resonance (roughly 8--20 MeV depending on nucleus),
photons can eject neutrons from nuclei ($gamma$,n). Cross sections are
small compared to pair production but the *product* — a neutron — is
qualitatively new and matters for accelerator shielding. Deferred; listed
for completeness.

// ============================================================
= Electron and positron transport <sec:electrons>
// ============================================================

== Why electrons are the hard part

A 1 MeV photon in lead undergoes a handful of interactions before it is
absorbed or escapes. A 1 MeV *electron* undergoes on the order of $10^4$ to
$10^5$ Coulomb interactions before it stops: it is charged, so it feels
every atom it passes. Simulating each collision individually ("analog"
transport) is computationally hopeless and also unnecessary — the vast
majority of collisions deflect the electron by tiny angles and shave off
tiny amounts of energy.

Every practical electron code therefore uses *condensed-history* transport
(Berger, 1963): group thousands of small interactions into macroscopic
steps, and apply the *aggregate* effect of each step using multiple-
scattering and stopping-power theory. The physics is organised as follows.

== Stopping power and range

The mean energy loss per unit path length splits into two parts:

$ -(dif E)/(dif x) = S_"col" (E) + S_"rad" (E). $

*Collision stopping power* $S_"col"$ — energy transferred to atomic
electrons (ionisation and excitation) — is given by the Bethe formula,
schematically

$ S_"col" = (2 pi r_e^2 m_e c^2 n_e)/(beta^2)
  [ln (E^2 (E + 2 m_e c^2))/(2 m_e c^2 I^2) + F(E) - delta], $ <eq:bethe>

where $n_e$ is electron density, $beta = v\/c$, $I$ the mean excitation
energy of the material (a tabulated empirical constant, e.g. 823 eV for
lead), $F$ a kinematic correction differing for electrons vs. positrons,
and $delta$ the density-effect correction. We take $S_"col"$ from tables
(EEDL/ESTAR) built on exactly this theory rather than evaluating the
formula at runtime.

*Radiative stopping power* $S_"rad"$ — bremsstrahlung, below. Radiative
losses grow roughly linearly with $E$ and as $Z^2$, overtaking collision
losses above the *critical energy* (about 7 MeV in lead, about 80 MeV in
water). Integrating the total stopping power gives the *CSDA range*
(continuous-slowing-down approximation):

$ R_"CSDA" (E) = integral_0^E (dif E')/(S_"col" (E') + S_"rad" (E')), $ <eq:csda>

the average path length to stop. Crucial orders of magnitude for shielding:
a 1 MeV electron has $R_"CSDA" approx 4.4$ mm in water and about 0.7 mm in
lead. *Electron ranges are millimetres.* This is what makes the kerma
approximation below so accurate for cask-scale geometry.

== Bremsstrahlung

A charged particle deflected by a nuclear Coulomb field radiates. The
emitted photon spectrum is broad (roughly $1\/k$ in photon energy $k$, up
to the electron energy), and the process couples the electron cascade
*back into the photon field* — in a thick high-$Z$ shield, an energetic
electron effectively converts a substantial fraction of its energy back
into penetrating photons. This is why electron transport cannot simply be
ignored in high-energy problems and why the harness must be fully coupled.
Cross sections and spectra come from EEDL; sampled photons are pushed onto
the shared stack.

== Elastic multiple scattering

Elastic Coulomb scattering off nuclei changes direction without
significant energy loss. Individual deflections are tiny but there are
thousands per step; their aggregate is described by multiple-scattering
theory (Molière's small-angle theory; Goudsmit--Saunderson's exact
Legendre-expansion treatment, which modern codes prefer). A useful
rule-of-thumb result is the Highland formula for the RMS deflection after
a step of length $x$:

$ theta_0 = (13.6 "MeV")/(beta c p) sqrt(x/X_0)
  [1 + 0.038 ln(x/X_0)], $ <eq:highland>

with $X_0$ the material's radiation length. In condensed-history
transport, each macroscopic step samples a net deflection angle from the
multiple-scattering distribution. Without this process, electrons travel
in straight lines — tolerable as an early staging approximation, but it
distorts where bremsstrahlung photons are born and how dose spreads
laterally, so it is a required (not optional) part of proper electron
transport.

== Energy-loss straggling and δ-rays

@eq:bethe gives the *mean* loss; the actual loss per step fluctuates
(Landau/Vavilov straggling), because occasionally a collision transfers a
large energy to a single atomic electron, ejecting an energetic *delta
ray* that itself deserves transport.

*Class I vs. Class II condensed history.* Class I schemes (historical
ETRAN) fold everything, including large transfers, into sampled
per-step loss distributions. Class II schemes (EGS, PENELOPE, Geant4 —
and ours) split at thresholds: energy transfers above $W_"cut"$ and
bremsstrahlung photons above $k_"cut"$ are simulated as *individual
discrete events* producing explicit secondaries, while everything below
the thresholds is bundled into a *restricted* continuous stopping power.
Class II is more accurate exactly where it matters for coupled transport
(the energetic secondaries are explicit) and fits our
discrete-process architecture naturally: "hard ionisation" and "hard
bremsstrahlung" are just two more `Process` implementations, with the
continuous part applied along each step.

== Positrons

Positrons transport like electrons (slightly different stopping power and
scattering, tabulated separately) with one addition: annihilation. At rest
— or in flight, with small probability — the positron annihilates with an
electron into two 511 keV photons, back-to-back in the centre-of-mass
frame. Every positron history therefore ends by pushing two photons onto
the stack. Omitting this would silently destroy 1.022 MeV per pair event.

== The kerma approximation, and the staged path to full transport <sec:kerma>

Full condensed-history transport is the single hardest subsystem in the
engine — step-size control, transport mechanics of curved paths,
boundary-crossing algorithms, straggling, and multiple-scattering theory
interact in subtle ways, and mature codes have spent decades refining
them. Two design decisions keep this tractable:

*1. A validated interim: local deposition (kerma approximation).* Until
electron transport lands, every charged secondary deposits its kinetic
energy *at its creation point* (positrons additionally emit their two
511 keV annihilation photons there). Because electron ranges are
millimetres while shield dimensions are tens of centimetres, the spatial
error is bounded by the electron range — for photon shielding at cask
scale, dose answers are accurate to within a few per cent everywhere
except within about one electron range of boundaries. Energy is conserved
exactly. The photon-side physics can therefore be finished and *fully
validated* before any electron transport exists. (The exception where
kerma is genuinely insufficient: bremsstrahlung regeneration in
high-$Z$ shields above several MeV, and thin or low-density regions —
which is precisely what full transport is for.)

*2. Full transport built one validated stage at a time.* Rather than one
monolithic "electron phase", each stage below is independently testable
against published data, and each is permanently useful:

+ *Stage E1 — CSDA slowing-down, straight lines.* Continuous energy loss
  along straight paths using tabulated total stopping power; no discrete
  events. _Validate:_ ranges vs. NIST ESTAR $R_"CSDA"$ tables; depth–dose
  in water vs. published curves (shape will be imperfect — expected).
+ *Stage E2 — hard-event skeleton (Class II split).* Restricted stopping
  power below thresholds; discrete hard ionisation (δ-rays) and hard
  bremsstrahlung above, as ordinary `Process` objects producing
  secondaries. _Validate:_ bremsstrahlung yield vs. NIST/ICRU radiative
  yield tables; δ-ray spectra vs. Møller cross section.
+ *Stage E3 — multiple scattering.* Sample per-step angular deflections
  (Goudsmit--Saunderson, or Highland/Molière as a stepping stone); add
  step-size control (energy loss per step capped at a few per cent) and
  the standard path-length correction (curved true path vs. straight
  displacement). _Validate:_ transverse spread and backscatter
  coefficients vs. published benchmarks — backscatter from high-$Z$
  targets is *the* classic acid test of a condensed-history
  implementation. In practice pure Goudsmit--Saunderson condensed history
  reproduces the diffusive (mid/high-$Z$) backscatter but over-predicts
  low-$Z$ / high-energy backscatter, which is dominated by rare _single_
  large-angle events; the strict backscatter gate therefore graduates in
  E4.
+ *Stage E4 — mixed / class-II elastic scattering.* Split elastic
  scattering the way E2 split energy loss: simulate hard (large-angle,
  $mu < mu_c$) elastic events _discretely_ as a `Process`, and group only
  the soft small-angle remainder ($mu > mu_c$) into the Goudsmit--Saunderson
  step, using transport moments restricted to the soft cone. This is the
  standard cure (PENELOPE class II; Geant4 WentzelVI + single Coulomb
  scattering) for the low-$Z$ backscatter that pure condensed history
  misses, and the soft cutoff also removes the small-$s$ Legendre
  reconstruction pathology by construction. Preceded by a cross-check of
  the elastic transport cross section against an independent evaluation
  (NIST SRD 64 / ICRU 77 / ELSEPA). _Validate:_ the backscatter
  coefficients graduate to a strict match vs. published benchmarks across
  the full $Z$ range.
+ *Stage E5 — boundary crossing and straggling (DONE; closes the
  phase).* No multiple-scattering step may straddle two materials —
  implemented as the _interrupted random hinge_ (PENELOPE-style) rather
  than pre-emptive step shortening: each straight sub-move is ray-traced
  and the step truncates at the first face crossed, with the deflection
  drawn lazily at a reached hinge (the E4 mixed mode already resolves
  discretely the large-angle events that matter at an interface).
  Energy-loss fluctuations are added for the _sub-threshold_ (soft)
  channel only, moment-matched to the same evaluated recoil spectra the
  restricted stopping power integrates — the hard δ/bremsstrahlung
  events already fluctuate the above-threshold loss event-by-event, and
  analytic Landau/Vavilov serves as the committed validation reference,
  not the runtime sampler. Positron in-flight annihilation lands on the
  analytic Heitler cross section (evaluated libraries carry none).
  _Validate:_ energy deposition in thin slabs and layered media;
  per-event and per-history energy books stay exact.

After E5 (2026-07-19) the electron model is "done properly" in the plan's
sense — reached by five bounded, individually validated steps rather than
one open-ended phase, and with the kerma approximation as a correct
fallback at every point along the way (kept permanently as the cheap
cask-scale photon mode).

// ============================================================
= Neutron transport <sec:neutrons>
// ============================================================

Neutrons are uncharged, so like photons they fly in straight lines between
discrete collisions and reuse the transport loop unchanged. Everything else
about them is different, because they interact with *nuclei*, and nuclear
cross sections are wild.

== The energy landscape

A shielding calculation spans ten decades of neutron energy, in three
qualitatively different regimes:

- *Fast* (about 0.1--20 MeV, where fission and ($alpha$,n) sources
  emit): cross sections are smooth and barns-scale; elastic and inelastic
  scattering dominate.
- *Resonance region* (about 1 eV--100 keV): cross sections oscillate
  violently — isolated compound-nucleus resonances where $sigma$ can spike
  from barns to *thousands* of barns within an electron-volt. Purely
  empirical; this is the region that makes evaluated data non-negotiable.
- *Thermal* (below about 1 eV): neutrons approach equilibrium with the
  thermal motion of the medium. Absorption cross sections grow as
  $1\/v$ (slower neutron, longer time near each nucleus), which is why
  *slowing neutrons down makes them easier to capture* — the core strategy
  of neutron shielding: *moderate, then absorb*.

== Elastic scattering and moderation

Elastic scattering (n,n) is billiard-ball kinematics. For a nucleus of
mass number $A$, scattering at centre-of-mass angle $theta_c$ gives

$ (E')/E = 1/2 [(1 + alpha) + (1 - alpha) cos theta_c],
  quad alpha = ((A-1)/(A+1))^2, $ <eq:elastic>

so the post-collision energy is uniformly-ish distributed on
$[alpha E, E]$. The consequences drive all of neutron shielding design:

- Hydrogen ($A = 1$, $alpha = 0$): a neutron can lose *all* its energy in
  one collision — hydrogenous materials (water, polyethylene, concrete's
  bound water) are the best moderators.
- Lead ($A approx 207$, $alpha approx 0.981$): a neutron loses at most 2%
  per collision. Lead is a fine gamma shield and a *terrible* neutron
  moderator — which is why real casks layer steel/lead for gammas with
  polyethylene or borated resin for neutrons.

The mean logarithmic energy loss per collision,
$xi = 1 + alpha/(1-alpha) ln alpha$ ($xi = 1$ for H, $approx 0.0096$ for
Pb), gives the expected number of collisions to thermalise:
$n approx ln(E_0\/E_"th")\/xi$ — about 18 collisions in hydrogen from
2 MeV to thermal, versus about 1900 in lead. Angular distributions are
isotropic in the centre-of-mass frame at low energy but forward-peaked at
MeV energies; ENDF provides the tabulated distributions and the engine
samples them in the CM frame, then boosts back to the lab.

== Inelastic scattering, capture, and other reactions

*Inelastic scattering* (n,n′): above a threshold (about 0.8 MeV in iron,
45 keV in $""^238$U), the neutron can leave the nucleus in an excited
state, which promptly de-excites by emitting *gamma rays*. This is both a
much stronger energy-loss mechanism than elastic scattering for heavy
nuclei (important: it is how *steel* actually slows fast neutrons) and a
photon source inside the shield.

*Radiative capture* (n,$gamma$): the nucleus absorbs the neutron and emits
a cascade of capture gammas — often very energetic (hydrogen: a single
2.22 MeV photon; iron: lines up to 7--9 MeV). This is the dominant thermal
absorption process and the classic shielding trap: a pure water shield
happily stops the neutrons and then radiates hard capture gammas that need
their own gamma shield behind it. Boron-10 is prized precisely because its
capture reaction $""^10$B(n,$alpha$) yields only a soft 0.48 MeV photon —
this is why "borated" polyethylene exists. Capture gammas are pushed onto
the shared particle stack and transported as ordinary photons; this
neutron-to-photon coupling is a headline requirement for the engine, not a
nice-to-have.

*Threshold reactions* — (n,p), (n,$alpha$), (n,2n) — matter above a few
MeV; (n,2n) multiplies neutrons. Scheduled after the big three.
*Fission* is deferred: shielding sources are treated as fixed sources, not
self-multiplying systems (no criticality calculations in scope).

== Temperature effects: Doppler broadening and $S(alpha, beta)$ <sec:thermal>

Two places where the target's thermal state changes the physics:

- *Doppler broadening.* Nuclei vibrate thermally, so a resonance that is
  razor-thin for a stationary nucleus is smeared over the relative-velocity
  distribution. Cross sections are therefore temperature-dependent; the
  offline data pipeline provides them pre-broadened to the temperature of
  interest (room temperature for v1).
- *Thermal scattering law $S(alpha, beta)$.* Below a few eV, a neutron's
  wavelength and energy are comparable to interatomic bonds: it no longer
  scatters off a free hydrogen nucleus, but off hydrogen *bound in a water
  molecule* — it can excite molecular rotations/vibrations or even gain
  energy from them. The free-atom kinematics of @eq:elastic simply stop
  applying; ENDF ships measured $S(alpha, beta)$ tables per *material*
  (H in H₂O, H in polyethylene, C in graphite...). Without them, thermal
  flux in any hydrogenous shield is quantitatively wrong. Since moderators
  are central to the storage-cask use case, $S(alpha, beta)$ is scheduled
  as part of making neutron results trustworthy, not as an exotic
  extension.

// ============================================================
= Coupled cascades: why one engine, not three <sec:coupling>
// ============================================================

A single fast neutron entering a steel-and-polyethylene cask wall can
plausibly produce, over its history:

+ inelastic scatters in steel → *de-excitation gammas* (photons);
+ moderation in polyethylene, thermal capture in hydrogen → a *2.22 MeV
  capture gamma*;
+ that photon Compton-scatters → a *recoil electron*;
+ the electron slows in steel, emitting *bremsstrahlung photons*;
+ a bremsstrahlung photon pair-produces → an *electron and positron*;
+ the positron annihilates → two *511 keV photons*.

One source particle, three species, six generations. The dose behind the
shield is often *dominated* by such secondaries — a neutron shield that
ignores capture gammas can be wrong by an order of magnitude in total
dose.

Architecturally this is why:

- there is *one* `Particle` record (type, energy, position, direction,
  weight) and *one* transport loop, with a per-type `ProcessManager`;
- every `Process::sample()` returns generic secondaries that go onto the
  *shared* stack regardless of species;
- tallies are species-aware but live in shared spatial meshes, so "total
  dose" is meaningful.

The alternative — a photon code, an electron code and a neutron code glued
together — recreates the exact coupling problem the field spent the 1990s
escaping (MCNP merging with MCNPX, EGS growing rudimentary neutron
handling). The universal harness costs little up front and is the reason
the phases can be delivered incrementally without rewrites.

// ============================================================
= Geometry: CSG and ray tracing <sec:geometry>
// ============================================================

The engine describes geometry with *constructive solid geometry* (CSG):
primitive solids — boxes, spheres, cylinders — combined with boolean
operations (union, intersection, difference) into a volume tree whose
leaves carry materials. A storage cask is naturally expressed this way:
nested cylinders (fuel cavity, steel liner, lead gamma shield, resin
neutron shield, outer shell) differenced and intersected as needed.

The transport loop asks the geometry exactly two questions:

+ *Where am I?* — which cell contains point $bold(r)$ (set membership down
  the CSG tree).
+ *How far can I go?* — the distance along direction $bold(Omega)$ to the
  first surface where the current cell ends (`distance_to_boundary`). Each
  primitive provides a ray-intersection routine (quadratic equations for
  spheres/cylinders, slab tests for boxes); the CSG tree combines the
  entry/exit intervals of its children.

The genuinely hard part is not the mathematics but *floating-point
robustness*: after moving a particle exactly to a boundary, is it now in
the old cell or the new one? A point computed to lie "on" a surface will
land on a random side of it at machine precision, and naive code either
transports a particle in the wrong material or — the classic failure —
enters an infinite loop of zero-length steps on the boundary. Standard
defences, all of which we adopt: nudge the particle a small epsilon
*along its direction of travel* past each crossed surface; ask "which cell
is ahead of me" using position *and* direction rather than position alone;
and treat `distance_to_boundary` results below a tolerance as zero. These
tolerance rules deserve unit tests as much as the physics does — grazing
rays, shared faces between adjacent cells, and corners are the test cases
that matter.

#impl[
  v1 restricts geometry to *non-overlapping cells* (every point belongs to
  exactly one leaf), which keeps "where am I?" unambiguous and cheap.
  Arbitrary overlapping trees with precedence rules can come later if ever
  needed. A `point_in_cell` fuzzer — random points and directions checked
  for consistency between membership and ray distances — has historically
  found more transport bugs than any physics test.
]

// ============================================================
= Tallies: turning random walks into answers <sec:tallies>
// ============================================================

A tally is an *estimator*: a recipe for extracting a physical quantity
from the particle random walks. Different estimators for the same quantity
have identical expectation but different variance — part of the craft is
choosing the right one.

== The estimators we use

*Track-length flux estimator.* Since flux is path length per unit volume,
every flight segment of length $l$ (weight $w$) through a scoring region
of volume $V$ contributes

$ hat(phi) = 1/(N V) sum_"segments" w l. $ <eq:tracklength>

This is the workhorse: it scores on *every* flight through the region,
whether or not a collision occurs there, giving it low variance even in
optically thin regions.

*Collision estimator.* Each collision in the region contributes
$w \/ Sigma_t V$. Simpler, but scores nothing in regions with few
collisions — inferior for exactly the low-density regions shielding
cares about.

*Surface-crossing estimator.* Counts (weighted) particles crossing a
surface — the natural tally for *transmission*, the headline number of a
slab benchmark.

*Energy deposition / dose.* Two complementary routes: (a) score energy
deposited per collision directly (with the kerma approximation, the
charged-secondary energy deposits at the collision site), divide by the
region mass → absorbed dose in Gy; (b) fold a flux spectrum tally with
published flux-to-dose conversion factors → ambient dose equivalent. Route
(b) is standard for "dose outside the cask" answers and is independent of
electron transport fidelity.

*Binned tallies.* Any estimator can be binned: in energy (spectra — e.g.
watching the Compton-degraded spectrum soften with depth), or on a spatial
mesh laid over the geometry (dose heatmaps for the GUI). A mesh tally is
just the track-length estimator applied per-voxel, with segments split at
voxel boundaries.

== The mesh estimator <sec:mesh-tally>

Every estimator above answers a question about a region named in advance —
a cell, a surface, an energy bin. A *mesh* answers one nobody named: it
lays a regular Cartesian grid of uniform voxels over an axis-aligned box
and reports what happened in each. Each flight segment is clipped against
the box and walked voxel by voxel by 3D-DDA (Amanatides and Woo), so a
voxel $v$ receives the part $l_v$ of the segment that actually lies inside
it, and the estimator is @eq:tracklength applied per voxel:

$ hat(phi)_v = 1/(N V_"vox") sum_"segments" w l_v. $ <eq:meshflux>

*Two modes.* A mesh can carry one accumulator per voxel and score
$w l_v R(E)$ against a *response* $R$ — with $R equiv 1$ that is the flux
of @eq:meshflux, and with $R$ a flux-to-dose coefficient it is a dose map
directly. Or it can carry one accumulator per (voxel, energy bin), giving
a spectrum per voxel that is folded with $h(E)$ afterwards by the same
route as any other spectrum. The second is what makes the first
trustworthy: the two must agree voxel by voxel, and they can only be made
to agree exactly if $R$ is a *step function over the same bins the fold
uses*. A continuous $R$ evaluated at each segment's own energy differs
from a fold evaluated once per bin by the curvature of $h$ across a bin —
a real physical difference, not a rounding one — so the piecewise-constant
response is a design decision rather than a convenience.

*Why the zeros are the hard part.* Per @eq:stats every bin accumulates per
history, which means a voxel a history never entered must record a genuine
sample of *zero* there: dropping it would inflate that voxel's mean and
destroy its error bar. A history walks perhaps forty voxels out of
several million, so paying that as one addition per voxel per history
costs more than the transport being measured. The engine therefore records
only what each history touched, and folds the missing zeros in *in closed
form, once per chunk*: adding $n_0$ samples of zero to an accumulator
holding $n_a$ samples is Chan's parallel-axis combination of two partial
sums — the identity that also makes the chunked multi-thread reduction
possible — with a partial of $(n_0, 0, 0)$ substituted in,

$ M_2 <- M_2 + macron(x)^2 (n_a n_0)/(n_a + n_0), quad
  macron(x) <- macron(x) (n_a)/(n_a + n_0), quad n <- n_a + n_0, $

which is $O(1)$ per voxel however many histories it missed. Between a
commit and that fold the per-voxel counts legitimately disagree with the
number of histories run, so the state is named ("unsettled") and every
read of it is refused rather than answered with a number that is wrong.

*Asking for one, and getting it out.* A scenario file declares at most one
mesh — its box, its voxel counts along each axis, its mode, and which
species scores into it — and that is what the engine builds. One energy
grid serves both modes, because a response-weighted mesh needs the same
bins the step function is defined over; flipping the mode key and changing
nothing else therefore switches between the two arrangements of the same
arithmetic, which is exactly the form the cross-mode check takes.

A three-dimensional array has no natural tabular form, so the export is a
*plane*: an axis and a voxel index select it, and each row carries the two
in-plane indices, the voxel centre in cm, the value and its relative
error. The value is the flux of @eq:meshflux for an un-weighted mesh and
the ambient dose per source particle for a response-weighted one; which of
the two it is depends on the setup rather than on the row, so it is
reported once alongside the run's other headline numbers rather than left
to be inferred from a column whose unit moves. In the binned mode the
slice is folded with the named conversion table on the way out, so one
file means one thing throughout.

== The record, not the sample: track capture <sec:tracks>

Everything above this line *reduces*. A history's whole journey — every
flight, every scatter, every metre of path — collapses into a number in a
bin, and by the time the run is over the journey itself is gone. That is
what an estimator is for, and it is why the numbers converge. But it
leaves a shielding calculation with nothing to look at: the answer is a
column of figures about a geometry the user drew, with no way to see
whether the particles went where the drawing says they should.

A *track recorder* keeps the journey. It is not an estimator and shares
almost nothing with one: it scores into no bin, carries no variance,
needs no normalisation, and its correctness criterion is not statistical
but literal — the polyline either is where the particle went or it is
not. Its output is a debugging and communication instrument, and the
honest way to describe it is that it answers a different question from
every estimator in this chapter: not *how much*, but *where*.

*What counts as a point on the path.* A loop assigns a particle's
position at more places than it scores at — a hop across unclaimed space,
the boundary bump a split copy takes — so "every position the code
touched" would be both larger than needed and, worse, not a curve anyone
should draw. The recorded vertices are instead the *endpoints of the
segments the flux estimator booked*, in order, after the entry point.
That choice is exact rather than approximate, and for a reason worth
stating: every skipped assignment moves the particle along its current
direction with no rotation before the next scored move, so each skipped
point lies *on* the straight segment joining the two recorded vertices
that bracket it. Nothing is lost by not recording it. The one visible
consequence is that a track crossing a void is drawn as a single straight
segment through a region every estimator reads exactly zero in — which is
where the particle was, and is the one place the record is deliberately
richer than the estimator.

Each vertex carries a position and an energy, and the energy is the one
the flux estimator booked for the segment *arriving* at that vertex —
which is what lets a viewer colour segment $i$ by vertex $i$'s energy and
have the colours agree, bin for bin, with @eq:tracklength folded over the
same polyline. After a Compton scatter the outgoing segment is booked at
a lower energy than the one that arrived at the same point, so the
distinction is not a formality. Weight is kept per *track* rather than per
vertex: it changes mid-flight under implicit capture, roulette and
splitting (@sec:vr), and carrying it per vertex would grow the record by a
quarter for a reader nobody has, where the entry weight is what a filter —
"show me the tracks that mattered" — actually needs.

*Bounding it, and saying so when it bites.* A single cask history can
visit thousands of points, and a converged run is millions of histories,
so a recorder that kept everything would exhaust memory long before the
statistics were any good. Three caps bound it: how many histories are in
scope, how many vertices one track may hold, and how many vertices there
are in total. The first is a gate on the history *index*, not a count, and
that is what makes the recorded set reproducible: which tracks exist is a
function of the caps alone, independent of how many workers ran and of how
the histories were divided among them. Truncation keeps a *prefix* of the
merged order, so the same three numbers give the same picture at any
thread count and any chunk size — a stronger guarantee than any estimator
in this chapter can offer, since the chunk size selects a tally's
summation order and moves its last few bits.

Truncation is never silent, and it has two shapes that a consumer has to
be able to tell apart. A track that runs out of budget part-way keeps what
it has and is *marked*; a track that finds no room at all is dropped
whole, and there is no object left to mark. So the export carries both: a
per-track flag saying which paths are incomplete, and two counters — of
dropped tracks and dropped vertices — saying how much went. Neither
answers the other's question, and a picture that reported only one of them
would be a truncated picture that looked whole.

*Getting it out.* The natural tabular form is one row per vertex, grouped
by track, with the track's own fields repeated down its rows: history,
species, how the track ended, whether it was truncated, the weight it
started with, then the vertex's index within the track and its position
and energy. The counters go with the run's other headline numbers, not
into the track file, for the same reason the mesh's unit does: they are
properties of the run rather than of a row.

== Statistics done honestly

Per @eq:stats, every tally accumulates first and second moments *per
history* (not per event — events within one history are correlated, and
treating them as independent underestimates the error). Practical rules
adopted from MCNP lore: a result is trustworthy when the relative error is
below about 5--10%, the error is observed to fall as $1\/sqrt(N)$, and no
single history contributes a dominant share of the score (checked with a
largest-score diagnostic). The last condition fails in exactly the
situations where variance reduction is being pushed too hard — under-
sampled high-weight particles — so the diagnostics and @sec:vr are two
halves of one discipline.

// ============================================================
= Variance reduction <sec:vr>
// ============================================================

== The deep-penetration problem

Consider a modest shield: 30 cm of concrete plus 10 cm of lead, perhaps 15
mean free paths in total. The uncollided transmission is
$e^(-15) approx 3 times 10^(-7)$. In an *analog* simulation — every
particle weight 1, every event sampled with its natural probability —
about one source particle in three million reaches the far side. To get
10,000 scoring particles (a 1% error, roughly), you would simulate about
$3 times 10^(10)$ histories, nearly all of which spend their time being
absorbed in the first half of the shield, contributing nothing. Thicker,
more realistic shields make this exponentially worse. Analog Monte Carlo
is *structurally* incapable of deep-penetration shielding; this is not an
optimisation, it is feasibility.

== The weight trick

All variance reduction rests on one identity. We are free to distort any
sampling probability — play the *wrong* game — provided every particle's
statistical weight is corrected so that expectations are preserved:

$ w_"new" = w_"old" times ("true probability")/("sampled probability"). $ <eq:weight>

Tallies score $w times ("contribution")$, so every tally's *expected value
is exactly unchanged* — the method remains unbiased, rigorously — while
its *variance* can be reshaped dramatically. The art is sampling more
often the events that lead toward the tally, and compensating with
weights.

== The core techniques

*Implicit capture (survival biasing).* Instead of letting a collision
absorb the particle with probability $Sigma_a\/Sigma_t$, the particle
*always* survives, its weight reduced by the survival probability:

$ w' = w (1 - Sigma_a/Sigma_t). $ <eq:implicit>

No particle is ever lost to absorption; each one carries its exponentially
shrinking weight deeper into the shield. Nearly free to implement and the
single biggest win for photon shielding.

One subtlety becomes load-bearing the moment absorption produces
secondaries (fluorescence after photoelectric absorption, annihilation
photons after pair production): the absorbed weight fraction must not be
silently converted to local deposit, or every absorption-born photon is
deleted in the default VR mode — a real bias, invisible while absorbers
produced nothing. The engine therefore treats the absorbed fraction by
*expected-value secondary generation*: at each implicit-capture collision
an absorbing process is selected proportional to its share of $Sigma_a$
and sampled on a phantom copy of the particle carrying weight
$w Sigma_a\/Sigma_t$; its local deposit scores with that weight and its
secondaries ride the stack with it, while the survivor scatters with
weight $w(1 - Sigma_a\/Sigma_t)$ exactly as in @eq:implicit. Per
collision the books close identically —
$w_"abs" (E_"dep" + sum E_"sec") + w_"surv" E = w E$ — so the strict
per-history energy audit stays exact with the cascade on.

*Russian roulette.* Implicit capture creates a new problem: swarms of
particles with tiny weights, each costing full CPU time while contributing
almost nothing. When a weight falls below a cutoff $w_"min"$, play
roulette: kill the particle with probability $1 - p$, otherwise restore
its weight to $w\/p$. Expectation preserved (@eq:weight again), CPU time
reclaimed. Roulette is the garbage collector of weighted Monte Carlo —
implicit capture without it eventually drowns in dust.

*Geometry splitting.* Assign importances $I$ to cells, increasing toward
the detector. A particle crossing from importance $I_1$ into $I_2 > I_1$
is *split* into $I_2\/I_1$ copies, each with weight $w I_1\/I_2$; moving
the other way triggers roulette. The particle population is thus kept
roughly constant with depth instead of decaying exponentially — the
canonical cure for deep penetration. A factor-of-2 importance ratio per
mean free path is the classic starting heuristic.
The implementation accepts at most a factor of 1024 per crossing in either
direction, refusing larger jumps before conversion to a copy count or any
weight change. This is a local resource bound, not a global importance-span
limit; graded geometries can span many such jumps. It does not bound the total
population of an entire history.

*Weight windows.* The industrial-strength unification: per-cell (and
optionally per-energy) bounds $[w_"low", w_"high"]$; particles above the
window are split, below it play roulette. Subsumes the two techniques
above and can be generated automatically from an estimate of the *adjoint*
flux (a particle's importance to the tally). Scheduled after the basic
techniques prove out.

*Others, for later:* the exponential transform (stretch path lengths
toward the detector), forced collisions in thin regions, source biasing
(emit preferentially toward the shield), and DXTRAN spheres. Each is
@eq:weight wearing different clothes.

#impl[
  Weight is a first-class field of `Particle` from day one, and *every*
  tally scores through it — retrofitting weights into an unweighted code
  is a rewrite. v1 transport ships with implicit capture + Russian
  roulette (a few dozen lines); cell importances arrive with the CSG
  geometry phase; weight windows later. The FOM (@eq:fom) is logged for
  every run so the effect of each technique is measured, not assumed.
]

// ============================================================
= Validation strategy <sec:validation>
// ============================================================

Monte Carlo bugs are insidious: the output is statistically noisy by
design, so "looks plausible" is worthless. The defence is a ladder of
checks, each phase validated against something *external* before the next
builds on it.

+ *Unit-level physics.* Sampled distributions are histogrammed and
  compared to their analytic forms: free paths against
  $Sigma e^(-Sigma s)$, Klein--Nishina angles against @eq:kn, elastic
  neutron energies against @eq:elastic. Cheap, automated, run in CI.
+ *Cross-section regression vs. XCOM.* Our EPDL-derived attenuation
  coefficients, evaluated through the full Material + interpolation stack,
  are compared to the independently sourced NIST XCOM tables (already in
  the repository) across energies and elements — this pins the entire data
  pipeline. Agreement to within about 1% is expected (the libraries share
  provenance but not processing).
+ *Analytic transport limits.* With scattering artificially disabled, the
  MC must reproduce @eq:beer exactly (within statistics) — the purest
  end-to-end test of free-path sampling plus geometry. Half-value layers
  (the thickness halving transmission, $"HVL" = ln 2 \/ mu$) are checked
  for standard materials and energies.
+ *Buildup factors.* With full scattering on, slab transmission is
  compared to tabulated gamma-ray buildup factors — the geometric-progression
  (G-P) coefficients compiled in Shultis & Faw (the ANSI/ANS-6.4.3 standard
  that first published them was administratively withdrawn in 2001) — the
  classic test that the *scattered* field, not just attenuation, is right,
  backed by a Geant4/MCNP code-to-code slab check at the exact geometry. This
  is the first validation point that exercises everything at once: data,
  sampling, transport, tallies, statistics.
+ *Energy-conservation audit.* Per-history assertion that source energy
  equals deposited plus escaped energy (@sec:transport) — run continuously
  in debug builds.
+ *Code-to-code benchmarks.* Spot comparisons against Geant4 (or published
  MCNP results) for representative cask-like configurations: layered
  slabs, cylindrical shields, neutron sources with capture-gamma dose.
  Statistical compatibility (overlapping error bars) is the acceptance
  criterion.
+ *Electron-stage benchmarks* as each stage of @sec:kerma lands: ESTAR
  ranges (E1), radiative yields (E2), backscatter coefficients (E3
  emergence, E4 strict via mixed elastic), thin-slab energy deposition
  vs. EGS/PENELOPE (E5).

// ============================================================
= How this maps onto the build plan <sec:roadmap>
// ============================================================

For orientation, the correspondence between this document and the
milestone ladder in `rough_plan.txt`:

#table(
  columns: (auto, 1fr, 1fr),
  inset: 7pt,
  stroke: 0.5pt + luma(180),
  table.header([*Phase*], [*Deliverable*], [*Chapters exercised*]),
  [0], [Data pipeline (project gate): Python preprocessor via `openmc.data`, binary format + manifests, XCOM acceptance test], [@sec:data],
  [1], [Cross-platform skeleton: CMake, GLFW/ImGui/ImPlot, spinning 3D scene], [—],
  [2], [C++ data loading + Material; XCOM regression in CI], [@sec:data],
  [3], [Analytic attenuation baseline, live-plotted], [@sec:validation],
  [4], [Photon MC in a 1D slab + implicit capture/roulette; HVL and buildup validation], [@sec:mc, @sec:transport, @sec:photons, @sec:tallies, @sec:vr],
  [5], [CSG geometry + navigator; photon MC in 3D; cell importances], [@sec:geometry, @sec:vr],
  [6], [Full photon cascade: relaxation, annihilation photons, kerma-approximation dose], [@sec:photons, @sec:coupling],
  [7], [Electron/positron transport, stages E1--E5], [@sec:electrons],
  [8], [Neutron transport; capture gammas feed the photon field], [@sec:neutrons, @sec:coupling],
  [9], [GUI/visualisation polish: live tracks, heatmaps, spectra], [@sec:mesh-tally, @sec:tracks],
)

Two emphases this document and the plan agree on: the data pipeline is
Phase 0 — a go/no-go gate, since every later phase consumes its output —
and variance reduction is an explicit workstream from the first Monte
Carlo phase onward. Full electron transport (Phase 7) is decomposed into
the four independently validated stages of @sec:kerma, with the kerma
approximation as the correct interim treatment from Phase 4 onward.

// ============================================================
= Further reading
// ============================================================

The material above compresses several standard references, which are the
right places to go deeper:

- J. K. Shultis & R. E. Faw, *Radiation Shielding* — the shielding
  textbook; buildup factors, dose conversion, practical design.
- G. F. Knoll, *Radiation Detection and Measurement* — the classic on
  interaction physics per particle type.
- F. H. Attix, *Introduction to Radiological Physics and Radiation
  Dosimetry* — kerma, dose, charged-particle equilibrium.
- I. Lux & L. Koblinger, *Monte Carlo Particle Transport Methods* — the
  rigorous treatment of estimators, weights and variance reduction.
- A. F. Bielajew, *Fundamentals of the Monte Carlo Method for Neutral and
  Charged Particle Transport* — free lecture notes; the best introduction
  to condensed-history electron transport.
- F. Salvat, *PENELOPE: A Code System for Monte Carlo Simulation of
  Electron and Photon Transport* (OECD/NEA) — the most readable complete
  description of a production Class II electron/photon code.
- *MCNP User's Manual* (LANL) — pragmatic wisdom on tallies, statistics
  checks and variance reduction.
- Data: EPICS2017 (IAEA), ENDF/B-VIII (NNDC/IAEA), NIST XCOM & ESTAR;
  gamma-ray buildup factors via the G-P coefficients in Shultis & Faw (the
  ANSI/ANS-6.4.3 standard was withdrawn in 2001).
