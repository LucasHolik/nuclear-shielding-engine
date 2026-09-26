// V-N5 validation (Phase 8 N5): integral validation + cask close-out.
// Committed-binary CI regressions (data absence FAILS, never skips); ASCII
// test names only (CLAUDE.md).
//
//   V-N5b the Watt sampler: analytic moments + pdf shape at the committed
//         (a, b), the pinned draw order, the ceiling-resample count
//   V-N5c the cask acceptance: R < 10% on detector-shell neutron + capture-
//         gamma flux and folded TOTAL dose; strict Debug V4 over the full
//         cascade; recorded numbers present and sane (both O4 arms, the
//         residual-lump fraction, the FOM A/B)
//   V-N5e the flux partition identity (photon + neutron + electron == the
//         species-blind flux) plus the all-null bit-for-bit
//   V-N5f same-seed determinism over the full cask configuration
//
// V-N5a (the neutron dose table) lives in tests/engine/tally/test_dose.cpp;
// V-N5d (the external benchmark) in test_neutron_benchmark.cpp.

// The dose fold is no longer done here: run_cask() folds through
// sim::fold_cell_dose with the tables the SCENARIO names, so this file needs
// neither tally/dose.hpp nor the two flux-to-dose fixtures it used to include.
// Nothing in the tree holds a second copy of the fold or of the coefficients.
#include "nse/data/material.hpp"
#include "nse/data/neutron_tables.hpp"
#include "nse/geometry/slab_geometry.hpp"
#include "nse/physics/electron_process_manager.hpp"
#include "nse/physics/neutron_process_manager.hpp"
#include "nse/physics/process_manager.hpp"
#include "nse/random/rng.hpp"
#include "nse/sim/simulation.hpp"
#include "nse/tally/track_length_tally.hpp"
#include "nse/transport/source.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <numbers>
#include <vector>

using namespace nse;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using data::Material;
using transport::ParticleType;
namespace neutron = nse::data::neutron;

// The cask acceptance harness (geometry, materials, run_cask) + the shared
// data-library accessors and kSeed now live in cask_harness.hpp, so the
// standalone convergence driver (tests/standalone/cask_convergence.cpp) builds
// the cask from the SAME single definition (the plan pins its dimensions once).
#include "cask_harness.hpp"
#include "nse/data/presets.hpp"
using namespace nse::cask_test;

// ===========================================================================
// The harness's own preconditions on the committed file
// ===========================================================================

TEST_CASE("the cask harness assumptions hold for examples/cask.nse",
          "[neutron][cask][validation][committed][harness]")
{
  // Every acceptance number below is read out of the committed scenario at a
  // hard-coded cell index, through a tally pointer that is null when that
  // tally is off. Those are assumptions about a FILE, not scenario rules -
  // validate() accepts a four-shell cask and a cask with its tallies switched
  // off, and should. Unchecked they fail as a null dereference, an
  // out-of-bounds read, or (a reordered shell list) a silently different
  // answer, so cask_scenario() checks them once where it parses. This case
  // states them by name, so a break here reads as "the reference scenario
  // moved" rather than as a segfault in an acceptance run.
  const sim::Scenario &s = cask_scenario();
  REQUIRE_NOTHROW(check_cask_assumptions(s));

  REQUIRE(s.shells.size() == kDetector + 1);
  REQUIRE(sim::resolve_material(s.shells[kDetector].material) != nullptr);
  REQUIRE(sim::resolve_material(s.shells[kDetector].material)->name == "Air");
  REQUIRE(sim::resolve_material(s.shells[kResin].material) != nullptr);
  REQUIRE(sim::resolve_material(s.shells[kResin].material)->name ==
          "Borated resin");
  REQUIRE(s.tallies.neutron.enabled);
  REQUIRE(s.tallies.photon.enabled);
  REQUIRE(s.tallies.deposition);
  REQUIRE(s.seed == kSeed);

  // And each assumption is one the check would actually catch, probed from the
  // failing side: a mutated copy of the committed scenario per arm, every one
  // of which validate() still accepts. Without that last requirement these
  // would be testing validate(), not the harness.
  const auto refused = [&](sim::Scenario mutated) {
    REQUIRE(sim::validate(mutated, cask_data()).empty());
    REQUIRE_THROWS_AS(check_cask_assumptions(mutated), std::runtime_error);
  };
  sim::Scenario shorter = s;
  shorter.shells.resize(4);
  refused(shorter);
  sim::Scenario reordered = s;
  std::swap(reordered.shells[2].material, reordered.shells[kResin].material);
  refused(reordered);
  sim::Scenario no_neutron_flux = s;
  no_neutron_flux.tallies.neutron.enabled = false;
  refused(no_neutron_flux);
  sim::Scenario no_photon_flux = s;
  no_photon_flux.tallies.photon.enabled = false;
  refused(no_photon_flux);
  sim::Scenario no_deposition = s;
  no_deposition.tallies.deposition = false;
  refused(no_deposition);
  sim::Scenario other_seed = s;
  other_seed.seed = kSeed + 1;
  refused(other_seed);
}

// ===========================================================================
// V-N5b — the Watt fission-spectrum sampler
// ===========================================================================

TEST_CASE("V-N5b: the Watt sampler matches its analytic moments and shape",
          "[neutron][source][watt][validation]")
{
  using transport::kCf252WattA;
  using transport::kCf252WattB;
  const double a = kCf252WattA, b = kCf252WattB;

  // The inner source only fixes position/direction/species; the decorator
  // overwrites the energy. e_max is the 20 MeV library ceiling.
  transport::PointIsotropic inner(1.0, {0, 0, 0}, ParticleType::neutron);
  const double e_max = 20.0;
  transport::WattSpectrumSource watt(inner, a, b, e_max);

  // Analytic Watt moments W(E) ~ exp(-E/a) sinh(sqrt(bE)):
  //   mean = 3a/2 + a^2 b / 4,   var = 3a^2/2 + a^3 b / 2.
  const double mean_ex = 1.5 * a + 0.25 * a * a * b;
  const double var_ex = 1.5 * a * a + 0.5 * a * a * a * b;

  const std::uint64_t N = 400000;
  random::Rng rng(kSeed, 0);
  double s1 = 0.0, s2 = 0.0, emax_seen = 0.0;
  const int nbins = 40;
  const double hi = e_max;
  std::vector<double> hist(nbins, 0.0);
  for(std::uint64_t i = 0; i < N; ++i)
  {
    const double e = watt.sample_energy(rng);
    REQUIRE(e > 0.0);
    REQUIRE(e < e_max); // the ceiling guard holds for every returned draw
    s1 += e;
    s2 += e * e;
    emax_seen = std::max(emax_seen, e);
    const int bin = std::min(nbins - 1, int(e / hi * nbins));
    hist[bin] += 1.0;
  }
  const double mean = s1 / N;
  const double var = s2 / N - mean * mean;
  INFO("Watt mean=" << mean << " (exact " << mean_ex << ")  var=" << var
                    << " (exact " << var_ex << ")  max=" << emax_seen);
  REQUIRE_THAT(mean, WithinRel(mean_ex, 0.01));
  REQUIRE_THAT(var, WithinRel(var_ex, 0.03));

  // Chi-square shape gate vs the analytic Watt pdf, normalised over the SAME
  // finite [0, e_max) window and binning so the constant cancels. Each bin's
  // model mass is the pdf INTEGRATED over the bin (fine trapezoid — midpoint
  // quadrature bias would dominate the chi-square at this sample count), then
  // scaled so sum(model) = N.
  auto pdf = [&](double e) {
    return std::exp(-e / a) * std::sinh(std::sqrt(b * e));
  };
  std::vector<double> model(nbins, 0.0);
  double msum = 0.0;
  const double w = hi / nbins;
  const int sub = 200;
  for(int i = 0; i < nbins; ++i)
  {
    double acc = 0.0;
    const double lo = i * w;
    for(int k = 0; k <= sub; ++k)
    {
      const double e = lo + w * double(k) / sub;
      const double wt = (k == 0 || k == sub) ? 0.5 : 1.0;
      acc += wt * pdf(e);
    }
    model[i] = acc * (w / sub);
    msum += model[i];
  }
  double chisq = 0.0;
  int dof = 0;
  for(int i = 0; i < nbins; ++i)
  {
    const double exp_i = model[i] / msum * N;
    if(exp_i < 20.0)
      continue; // skip sparse tail bins (chi-square validity)
    chisq += (hist[i] - exp_i) * (hist[i] - exp_i) / exp_i;
    ++dof;
  }
  INFO("Watt chi-square=" << chisq << " dof~" << dof);
  // A loose but real shape gate: reduced chi-square of order 1 (the sampler
  // reproduces the analytic pdf, not merely its first two moments).
  REQUIRE(chisq < 3.0 * dof);

  // The ceiling-resample count: for Cf-252 at a 20 MeV ceiling the clipped
  // fraction is negligible. Estimate it from the RAW (un-clipped) Watt draw.
  auto raw = [&](random::Rng &r) {
    const double u1 = 1.0 - r.next_double(), u2 = 1.0 - r.next_double();
    const double u3 = r.next_double(), u4 = r.next_double();
    const double c = std::cos(0.5 * std::numbers::pi * u3);
    const double ww = -a * (std::log(u1) + std::log(u2) * c * c);
    return ww + 0.25 * a * a * b + (2.0 * u4 - 1.0) * std::sqrt(a * a * b * ww);
  };
  random::Rng rraw(kSeed, 1);
  std::uint64_t clipped = 0;
  const std::uint64_t M = 400000;
  for(std::uint64_t i = 0; i < M; ++i)
    if(raw(rraw) >= e_max)
      ++clipped;
  const double frac = double(clipped) / M;
  INFO("Watt clipped fraction at 20 MeV ~ " << frac);
  REQUIRE(frac < 1e-4); // negligible (order 1e-6 expected)

  // Constructor validation (N5-D3).
  REQUIRE_THROWS_AS(transport::WattSpectrumSource(inner, 0.0, b, e_max),
                    std::invalid_argument);
  REQUIRE_THROWS_AS(transport::WattSpectrumSource(inner, a, -1.0, e_max),
                    std::invalid_argument);
  REQUIRE_THROWS_AS(transport::WattSpectrumSource(inner, a, b, 0.0),
                    std::invalid_argument);

  // A low ceiling forces resampling but never returns an over-ceiling energy.
  transport::WattSpectrumSource clamped(inner, a, b, 3.0);
  random::Rng r2(kSeed, 2);
  for(int i = 0; i < 2000; ++i)
  {
    const double e = clamped.sample_energy(r2);
    REQUIRE(e > 0.0);
    REQUIRE(e < 3.0);
  }
}

// ===========================================================================
// V-N5e — the species-flux partition identity + all-null bit-for-bit
// ===========================================================================

TEST_CASE("V-N5e: species flux slots partition the blind flux",
          "[neutron][tally][validation][committed]")
{
  // A small dual-bound run (neutron source -> capture gammas): the blind flux
  // and all three species slots share ONE binning, so each track scores the
  // blind flux and exactly its own species slot with identical increments.
  // The partition flux_photon + flux_neutron + flux_electron == flux must then
  // hold bin by bin (N5-D2). Coupled ON so all three species appear.
  // The cask's resin, from the one preset catalogue, triple-bound through the
  // one DataSet (Phase 9 G1-D1/D2 - the harness's make_material() and per-file
  // library accessors are gone).
  Material resin = data::make_material(*data::find_preset("Borated resin"));
  data::BindRequest request;
  request.photon = true;
  request.neutron = true;
  request.electron = true;
  request.thresholds = data::ElectronThresholds{0.05, 0.05};
  request.thermal_law = neutron::ThermalLaw::h_in_ch2;
  cask_data().bind(resin, request);

  geometry::SlabGeometry geo = geometry::SlabGeometry::stack({{&resin, 20.0}});

  // One common energy binning spanning neutron + photon + electron energies.
  std::vector<double> edges;
  const double lo = 1.0e-8, hi = 1.0e1;
  const int n = 24;
  for(int i = 0; i <= n; ++i)
    edges.push_back(lo * std::pow(hi / lo, double(i) / n));
  tally::TrackLengthTally blind(20.0, edges), fp(20.0, edges), fn(20.0, edges),
      fe(20.0, edges);
  transport::Tallies tallies;
  tallies.flux = &blind;
  tallies.flux_photon = &fp;
  tallies.flux_neutron = &fn;
  tallies.flux_electron = &fe;

  transport::PencilBeam src(2.0, {0.01, 0, 0}, {1, 0, 0},
                            ParticleType::neutron);
  transport::LoopConfig cfg;
  cfg.electron_w_cut = 0.05;
  cfg.electron_k_cut = 0.05;
  physics::NeutronProcessManager npm = physics::make_neutron_processes();
  physics::ProcessManager pm =
      physics::make_photon_processes(cask_data().relaxation(), 1e-3, true);
  physics::ElectronProcessManager epm =
      physics::make_electron_processes(cask_data().relaxation());
  sim::Simulation(geo, pm, src, cfg, tallies, kSeed, &epm, &npm).run(3000);

  // Every species must actually appear (else the test proves nothing).
  double tot_n = 0.0, tot_p = 0.0, tot_e = 0.0;
  const std::size_t nb = edges.size() - 1;
  for(std::size_t b = 0; b < nb; ++b)
  {
    tot_n += fn.flux(b);
    tot_p += fp.flux(b);
    tot_e += fe.flux(b);
  }
  REQUIRE(tot_n > 0.0);
  REQUIRE(tot_p > 0.0);
  REQUIRE(tot_e > 0.0);

  // The partition identity, bin by bin. Each score adds the same increment to
  // the blind flux and one species slot; summing the species means reproduces
  // the blind mean to floating-point round-off (the sum is only regrouped).
  for(std::size_t b = 0; b < nb; ++b)
  {
    const double part = fp.flux(b) + fn.flux(b) + fe.flux(b);
    const double whole = blind.flux(b);
    if(whole == 0.0)
      REQUIRE(part == 0.0);
    else
      REQUIRE_THAT(part, WithinRel(whole, 1e-12));
  }
}

// ===========================================================================
// V-N5c — the cask acceptance run (both O4 arms, residual, dose, FOM)
// ===========================================================================

// The cask history count is set by two very different budgets. A single Watt
// history in the full cask is ~100x costlier than a thin-slab neutron history
// (deep moderation walks + importance splitting + resonance-grid Sigma_t
// lookups), and the strict PER-HISTORY V4 audit runs only in Debug. So:
//   * Debug  = a small SMOKE that still exercises the strict V4 audit over the
//              full coupled n->gamma->e cascade in the real cask geometry, and
//              asserts every recorded number is SANE (finite/positive/direction
//              - N5.3's "asserted sane, not pinned to magic values");
//   * Release = a larger run that additionally drives the detector neutron flux
//              to the R < 10% acceptance target.
// The FULL-scale acceptance numbers (R, folded dose both O4 arms, resin
// residual fraction, neutron FOM A/B, wall-clock) are RECORDED in the
// rough_plan.txt Phase 8 entry from a dedicated Release run (N5-D4/D7) - CI
// never re-runs a multi-minute integral every build.
// A coupled (electron-transporting) cask history is ~10x a kerma one, so the
// coupled arms carry far fewer histories - they exist to exercise the strict
// V4 audit over the full cascade, not to drive statistics.
// A full-cask Watt history is heavy-tailed and expensive (~50 ms each, with a
// long-random-walk tail), and the strict per-history V4 audit runs only in
// Debug. These counts keep each CI test bounded (Release ~1-3 min per test,
// Debug a smoke). The converged acceptance numbers (detector neutron flux
// R = 0.060 < 10%, folded doses) HAVE now been produced out-of-CI by the
// standalone driver (tests/standalone/cask_convergence.cpp, 20000 kerma
// histories) and are recorded in rough_plan.txt; CI keeps the bounded smoke.
#ifdef NDEBUG
constexpr std::uint64_t kCaskAccept = 2000; // Release: the flux/dose smoke
constexpr std::uint64_t kCaskCoupled =
    150; // Release: the coupled V4 cross-check
constexpr std::uint64_t kCaskFom = 1000;
constexpr std::uint64_t kCaskDet = 100;
#else
constexpr std::uint64_t kCaskAccept = 120; // Debug: V4 + sanity only
constexpr std::uint64_t kCaskCoupled = 25;
constexpr std::uint64_t kCaskFom = 100;
constexpr std::uint64_t kCaskDet = 20;
#endif

TEST_CASE("V-N5c: storage cask integral run, error-barred total dose",
          "[neutron][cask][validation][committed]")
{
  // The headline: a Cf-252 Watt source in the cavity, neutrons moderating and
  // capturing in the borated resin, capture gammas riding the shared stack
  // into the photon-electron machinery, with an error-barred TOTAL dose at the
  // detector shell.

  // Arm 1 (kerma): electron coupling OFF - the cheap cask-scale path.
  const CaskResult kerma = run_cask(kCaskAccept, /*coupled=*/false,
                                    /*importances_on=*/true, kSeed);
  INFO("KERMA arm: n_flux="
       << kerma.neutron_flux << " R=" << kerma.neutron_re
       << " g_flux=" << kerma.photon_flux << " Rg=" << kerma.photon_re
       << " n_dose=" << kerma.neutron_dose << " g_dose=" << kerma.photon_dose
       << " total=" << kerma.total_dose << " resin_residual="
       << kerma.resin_residual_fraction << " t=" << kerma.seconds << "s");

  // Recorded numbers are SANE (the N5.3 gate): positive detector fluxes, a
  // finite positive folded TOTAL dose with both species contributing.
  REQUIRE(kerma.neutron_flux > 0.0);
  REQUIRE(kerma.photon_flux > 0.0);
  REQUIRE(kerma.neutron_dose > 0.0);
  REQUIRE(kerma.photon_dose > 0.0);
  REQUIRE(std::isfinite(kerma.total_dose));
  REQUIRE(kerma.total_dose > 0.0);
  // A usable error bar always. NOTE on the R < 10% acceptance TARGET: the
  // per-history cost of a full-cask Watt run is heavy-tailed (a few histories
  // start high on the Watt tail and moderate through thousands of collisions),
  // so driving the detector-shell neutron flux to R < 10% needs more histories
  // than either the Debug V4 build or a CI Release smoke can spend. The CI gate
  // therefore asserts a usable-but-loose bound and RECORDS R (INFO above); the
  // converged run (R = 0.060, 20000 histories) is produced out-of-CI by
  // tests/standalone/cask_convergence.cpp and recorded in rough_plan.txt.
  REQUIRE(kerma.neutron_re > 0.0);
  REQUIRE(kerma.neutron_re < 0.9);
#ifdef NDEBUG
  REQUIRE(kerma.neutron_re < 0.35); // the CI Release smoke bound (target: 10%)
#endif

  // The lumped-residual fraction over the resin (N5-D5) is small - the
  // multiplying thresholds live above ~5-8 MeV where the Watt tail is thin.
  INFO("resin residual fraction = " << kerma.resin_residual_fraction);
  REQUIRE(kerma.resin_residual_fraction >= 0.0);
  REQUIRE(kerma.resin_residual_fraction < 0.05);

  // The resin does its job: the detector-shell deposition is finite and the
  // run's ensemble energy balance closes within statistics (the strict
  // per-history V4 audit runs live in Debug - if it did not close, this run
  // would have aborted before here).
  REQUIRE(std::isfinite(kerma.detector_deposit));
  REQUIRE_THAT(kerma.energy_residual, WithinAbs(0.0, 5e-2));

  // Arm 2 (coupled): the full n->gamma->e cascade - the DEEPEST V4 exercise of
  // the phase (the strict Debug per-history audit over the neutron Q ledger +
  // the photon + electron energy books, in the real cask geometry). Its
  // detector dose is the O4 recorded cross-check for the N5-D8 close-out. Far
  // fewer histories: it is the ledger/coupling gate, not a statistics run.
  const CaskResult coupled = run_cask(kCaskCoupled, /*coupled=*/true,
                                      /*importances_on=*/true, kSeed);
  INFO("COUPLED arm: n_dose="
       << coupled.neutron_dose << " g_dose=" << coupled.photon_dose
       << " total=" << coupled.total_dose << " t=" << coupled.seconds << "s");
  REQUIRE(coupled.total_dose > 0.0);
  REQUIRE(std::isfinite(coupled.total_dose));
  REQUIRE(coupled.neutron_dose > 0.0);
  // The run completed, so the strict per-history V4 audit closed for every
  // coupled history (it aborts in Debug otherwise). The ensemble residual is
  // loose here only because the history count is small.
  REQUIRE_THAT(coupled.energy_residual, WithinAbs(0.0, 2e-1));
  // Note: unlike a bare neutron run, the coupled arm's neutron flux is NOT
  // bit-identical to the kerma arm's - with importance splitting the neutron
  // split-copies share the per-history RNG substream (the shared LIFO stack)
  // with the secondary photons/electrons, so enabling coupling shifts the
  // draining order and thus the neutron draws (edge_cases: the O4 delta is not
  // isolated to the photon channel under VR splitting).
}

// ===========================================================================
// V-N5c (FOM) — variance reduction A/B, the D12 publication for neutrons
// ===========================================================================

TEST_CASE("V-N5c FOM: the importance map improves the neutron FOM",
          "[neutron][cask][validation][committed]")
{
  const CaskResult with =
      run_cask(kCaskFom, false, /*importances_on=*/true, kSeed);
  const CaskResult without =
      run_cask(kCaskFom, false, /*importances_on=*/false, kSeed);
  // THE COST IS EACH RUN'S OWN CPU TIME, NOT ITS WALL CLOCK. R is fixed by the
  // seed, so the time is the only thing in this comparison that varies, and
  // the margin is finite: the map cuts R^2 about 5.2x and costs about 2x the
  // time. Under ctest --parallel the wall clock also counts the time a run
  // waited for a core, and one arm can be starved while the other is not - a
  // Linux arm64 container on a Mac measured the map arm at ~44 s against the
  // unloaded ~2x of its ~8 s partner, and the check went red on a sample that
  // had not changed. CPU time charges each arm for its own work only. Both
  // arms must run on the calling thread alone for that clock to be the whole
  // cost, hence the `threads` checks. RunResult::seconds stays wall clock
  // (G2-D11) for reports; this is a test measuring an A/B under load.
  REQUIRE(with.threads == 1);
  REQUIRE(without.threads == 1);
  auto fom = [](const CaskResult &r) {
    return r.neutron_re > 0.0 && r.cpu_seconds > 0.0
               ? 1.0 / (r.neutron_re * r.neutron_re * r.cpu_seconds)
               : 0.0;
  };
  const double fom_with = fom(with), fom_without = fom(without);
  INFO("neutron FOM (CPU): with map="
       << fom_with << " without=" << fom_without
       << " (R with=" << with.neutron_re << " without=" << without.neutron_re
       << "; CPU s with=" << with.cpu_seconds
       << " without=" << without.cpu_seconds << "; wall s with=" << with.seconds
       << " without=" << without.seconds << ")");
  // The importance map pushes histories outward toward the detector, so the
  // detector-flux error bar (hence the FOM) is better with it on - D12's "VR
  // carries over through the shared loop" claim, for neutrons. (Without the
  // map, few histories reach the detector at all, so its R is far worse.)
  REQUIRE(with.neutron_flux > 0.0);
  REQUIRE(with.neutron_re < without.neutron_re);
  REQUIRE(fom_with > fom_without);
}

// ===========================================================================
// V-N5f — same-seed determinism over the full cask configuration
// ===========================================================================

TEST_CASE("V-N5f: the full cask run is same-seed deterministic",
          "[neutron][cask][validation][committed][determinism]")
{
  const CaskResult a = run_cask(kCaskDet, /*coupled=*/true, true, kSeed);
  const CaskResult b = run_cask(kCaskDet, /*coupled=*/true, true, kSeed);
  REQUIRE(a.neutron_flux == b.neutron_flux);
  REQUIRE(a.photon_flux == b.photon_flux);
  REQUIRE(a.total_dose == b.total_dose);
  REQUIRE(a.detector_deposit == b.detector_deposit);
}
