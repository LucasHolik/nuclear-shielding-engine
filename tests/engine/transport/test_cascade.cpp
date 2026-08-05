// Phase 6 (full photon cascade) validation battery — D3/D4/D5 unit checks
// and the D8 physics anchors:
//   * per-collision energy closure of the cascade-enabled photoelectric
//     and pair-production processes (the Liskov identity, exact);
//   * exactly two back-to-back 511 keV photons per analog pair event;
//   * the 511 keV annihilation line in the lead flux spectrum;
//   * the Pb K X-ray cluster (72-88 keV) from ~100 keV photons;
//   * select_absorber frequencies (D5) and expected-value secondaries
//     under implicit capture: strict V4 audit + unbiasedness A/B;
//   * cascade-off A/B: a thin low-Z slab is unchanged within statistics;
//   * V5 same-seed determinism with cascades enabled.

#include "nse/core/constants.hpp"
#include "nse/data/data_library.hpp"
#include "nse/data/material.hpp"
#include "nse/data/relaxation_data.hpp"
#include "nse/geometry/slab_geometry.hpp"
#include "nse/physics/process.hpp"
#include "nse/physics/process_manager.hpp"
#include "nse/sim/simulation.hpp"
#include "nse/tally/surface_tally.hpp"
#include "nse/tally/track_length_tally.hpp"
#include "nse/transport/source.hpp"
#include "nse/transport/transport_loop.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <filesystem>
#include <vector>

using namespace nse;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using data::DataLibrary;
using data::Material;
using data::RelaxationData;
using physics::PairProductionProcess;
using physics::PhotoelectricProcess;
using physics::SampleResult;
using random::Rng;
using transport::Particle;
using transport::ParticleStack;

#ifdef NSE_TEST_DATA_DIR
namespace
{
constexpr std::uint64_t kSeed = 0xCA5CADE2026ull;
constexpr double kMe = core::kElectronMassMeV;

DataLibrary open_processed(const char *name)
{
  return DataLibrary::open(std::filesystem::path(NSE_TEST_DATA_DIR) /
                           "processed" / name);
}

Particle photon(double E)
{
  Particle p;
  p.energy = E;
  p.direction = {1, 0, 0};
  p.weight = 0.75; // non-trivial, so inheritance is actually exercised
  p.history = 7;
  return p;
}
} // namespace

TEST_CASE("D3: photoelectric cascade conserves energy exactly per collision",
          "[physics][cascade][committed]")
{
  const DataLibrary photon_lib = open_processed("photon.bin");
  const DataLibrary relax_lib = open_processed("relaxation.bin");
  const RelaxationData relax(relax_lib);
  Material pb = Material::from_atom_fractions("Pb", {{82, 1.0}}, 11.35);
  pb.bind(photon_lib);

  const double cutoff = 1e-3;
  PhotoelectricProcess pe(&relax, cutoff);
  ParticleStack sec;
  Rng rng(kSeed, 1);

  int with_secondaries = 0, k_xrays = 0;
  constexpr int kN = 20000;
  for(int i = 0; i < kN; ++i)
  {
    const double E = 0.2; // above the Pb K edge: K ionisation dominates
    Particle p = photon(E);
    const SampleResult r = pe.sample(p, pb, rng, sec);
    REQUIRE_FALSE(r.survived);
    REQUIRE(p.energy == 0.0);

    double emitted = 0.0;
    while(!sec.empty())
    {
      const Particle s = sec.pop();
      REQUIRE(s.type == transport::ParticleType::photon);
      REQUIRE(s.alive);
      REQUIRE(s.collided); // fluorescence never counts as uncollided
      REQUIRE(s.weight == p.weight);
      REQUIRE(s.history == p.history);
      REQUIRE(s.energy >= cutoff);
      REQUIRE_THAT(s.direction.norm(), WithinAbs(1.0, 1e-12));
      if(s.energy > 0.070 && s.energy < 0.090)
        ++k_xrays;
      emitted += s.energy;
    }
    if(emitted > 0.0)
      ++with_secondaries;
    // The Liskov identity, exact: deposited + emitted == incident.
    REQUIRE_THAT(r.energy_deposited + emitted, WithinRel(E, 1e-12));
  }
  // Above the K edge most vacancies are K and ~96% relax radiatively.
  REQUIRE(with_secondaries > kN / 2);
  REQUIRE(k_xrays > kN / 2);
}

TEST_CASE("D3: cascade is silent when every line is below the cutoff",
          "[physics][cascade][committed]")
{
  // Water: the deepest edge (O K, ~543 eV) sits below the 1 keV production
  // cutoff, so the cascade collapses into the local deposit — identical to
  // pure kerma, which is what the thin-low-Z A/B relies on.
  const DataLibrary photon_lib = open_processed("photon.bin");
  const DataLibrary relax_lib = open_processed("relaxation.bin");
  const RelaxationData relax(relax_lib);
  Material water =
      Material::from_atom_fractions("H2O", {{1, 2.0}, {8, 1.0}}, 1.0);
  water.bind(photon_lib);

  PhotoelectricProcess pe(&relax, 1e-3);
  ParticleStack sec;
  Rng rng(kSeed, 2);
  for(int i = 0; i < 5000; ++i)
  {
    Particle p = photon(0.06);
    const SampleResult r = pe.sample(p, water, rng, sec);
    REQUIRE(sec.empty());
    REQUIRE_THAT(r.energy_deposited, WithinRel(0.06, 1e-15));
  }
}

TEST_CASE("D3: null relaxation data reproduces pure kerma exactly",
          "[physics][cascade][committed]")
{
  const DataLibrary photon_lib = open_processed("photon.bin");
  Material pb = Material::from_atom_fractions("Pb", {{82, 1.0}}, 11.35);
  pb.bind(photon_lib);

  PhotoelectricProcess pe(nullptr, 1e-3);
  ParticleStack sec;
  Rng rng(kSeed, 3);
  Particle p = photon(0.2);
  const SampleResult r = pe.sample(p, pb, rng, sec);
  REQUIRE(sec.empty());
  REQUIRE(r.energy_deposited == 0.2);
  // And no RNG is consumed — the Phase 4/5 draw sequence is untouched.
  REQUIRE(rng.draw_index() == 0);
}

TEST_CASE("D4: pair production books exactly two back-to-back 511 keV photons",
          "[physics][cascade][committed]")
{
  const DataLibrary photon_lib = open_processed("photon.bin");
  Material pb = Material::from_atom_fractions("Pb", {{82, 1.0}}, 11.35);
  pb.bind(photon_lib);
  ParticleStack sec;
  Rng rng(kSeed, 4);

  PairProductionProcess pair(data::PhotonProcess::pair_nuclear,
                             /*emit_annihilation=*/true);
  for(int i = 0; i < 1000; ++i)
  {
    const double E = 5.0;
    Particle p = photon(E);
    const SampleResult r = pair.sample(p, pb, rng, sec);
    REQUIRE_FALSE(r.survived);
    // The counter check: exactly two per analog pair event.
    REQUIRE(sec.size() == 2);
    const Particle a = sec.pop(), b = sec.pop();
    REQUIRE(a.energy == kMe);
    REQUIRE(b.energy == kMe);
    REQUIRE(a.collided);
    REQUIRE(a.weight == p.weight);
    // Back-to-back: the positron annihilates at rest at its creation
    // point (interim until Phase 7 E4).
    REQUIRE_THAT(a.direction.dot(b.direction), WithinAbs(-1.0, 1e-12));
    REQUIRE_THAT(r.energy_deposited + 2.0 * kMe, WithinRel(E, 1e-12));
  }

  SECTION("sub-threshold guard deposits locally")
  {
    Particle p = photon(0.9); // physically impossible for this process
    const SampleResult r = pair.sample(p, pb, rng, sec);
    REQUIRE(sec.empty());
    REQUIRE(r.energy_deposited == 0.9);
  }

  SECTION("annihilation disabled reproduces pure kerma")
  {
    PairProductionProcess kerma(data::PhotonProcess::pair_nuclear);
    Particle p = photon(5.0);
    const SampleResult r = kerma.sample(p, pb, rng, sec);
    REQUIRE(sec.empty());
    REQUIRE(r.energy_deposited == 5.0);
  }
}

TEST_CASE("D5: select_absorber picks absorbers with the right frequencies",
          "[physics][cascade][vr][committed]")
{
  const DataLibrary photon_lib = open_processed("photon.bin");
  Material pb = Material::from_atom_fractions("Pb", {{82, 1.0}}, 11.35);
  pb.bind(photon_lib);
  physics::ProcessManager pm = physics::make_photon_processes();
  Rng rng(kSeed, 5);

  // 5 MeV lead: photoelectric and both pair channels are all live.
  const double E = 5.0;
  int pe_count = 0, pair_n = 0, pair_e = 0;
  constexpr int kN = 200000;
  for(int i = 0; i < kN; ++i)
  {
    const physics::Process *sel = pm.select_absorber(pb, E, rng);
    REQUIRE(sel != nullptr);
    REQUIRE(sel->is_absorbing());
    switch(sel->kind())
    {
    case data::PhotonProcess::photoelectric:
      ++pe_count;
      break;
    case data::PhotonProcess::pair_nuclear:
      ++pair_n;
      break;
    case data::PhotonProcess::pair_electron:
      ++pair_e;
      break;
    default:
      FAIL("scattering process selected as absorber");
    }
  }
  const auto sig = pm.sigmas(pb, E);
  const auto share = [&](data::PhotonProcess pr) {
    return pb.sigma_macro(pr, E) / sig.absorption;
  };
  const auto check = [&](int count, double p) {
    const double se = std::sqrt(p * (1.0 - p) * kN);
    REQUIRE_THAT(static_cast<double>(count), WithinAbs(p * kN, 4.0 * se));
  };
  check(pe_count, share(data::PhotonProcess::photoelectric));
  check(pair_n, share(data::PhotonProcess::pair_nuclear));
  check(pair_e, share(data::PhotonProcess::pair_electron));

  // No absorption possible -> nullptr (never a bogus pick).
  REQUIRE(pm.select_absorber(pb, E, 0.0, rng) == nullptr);
}

// ---------------------------------------------------------------------
// Transport-level anchors.

namespace
{
struct CascadeSetup
{
  DataLibrary photon_lib = open_processed("photon.bin");
  DataLibrary relax_lib = open_processed("relaxation.bin");
  RelaxationData relax{relax_lib};
  Material pb = Material::from_atom_fractions("Pb", {{82, 1.0}}, 11.35);
  CascadeSetup() { pb.bind(photon_lib); }
};
} // namespace

TEST_CASE("V4 with cascades: strict per-history audit, analog and implicit "
          "capture",
          "[transport][cascade][vr][validation][committed]")
{
  // 2 MeV into 2 cm of lead: photoelectric cascades AND annihilation
  // photons both active. In analog and implicit-capture (roulette off)
  // modes the per-history books must close exactly — the Debug assert in
  // Simulation::run is live here, and it polices the whole Liskov chain
  // D2-D5 (including the D5 phantom absorber under implicit capture).
  CascadeSetup s;
  geometry::SlabGeometry geo = geometry::SlabGeometry::stack({{&s.pb, 2.0}});
  physics::ProcessManager pm = physics::make_photon_processes(&s.relax);
  transport::PencilBeam beam(2.0, {0, 0, 0}, {1, 0, 0});

  auto run = [&](bool implicit_capture) {
    transport::LoopConfig cfg;
    cfg.vr.implicit_capture = implicit_capture;
    transport::Tallies tallies;
    sim::Simulation simn(geo, pm, beam, cfg, tallies, kSeed);
    return simn.run(20000);
  };

  const sim::RunResult analog = run(false);
  REQUIRE_THAT(analog.energy_balance_residual(), WithinAbs(0.0, 1e-9));
  REQUIRE(analog.mean_deposited_energy > 0.0);
  REQUIRE(analog.mean_escaped_energy > 0.0);

  const sim::RunResult ic = run(true);
  REQUIRE_THAT(ic.energy_balance_residual(), WithinAbs(0.0, 1e-9));

  // D5 unbiasedness: the two estimates of escaped energy agree well
  // within the (few-percent) statistical scatter of 20k histories.
  REQUIRE_THAT(ic.mean_escaped_energy,
               WithinRel(analog.mean_escaped_energy, 0.05));
}

TEST_CASE("511 keV annihilation line in the lead flux spectrum",
          "[transport][cascade][validation][committed]")
{
  // Monoenergetic 2 MeV (above the 1.022 MeV pair threshold) into lead.
  // The energy-binned track-length spectrum must show the annihilation
  // line: the bin containing exactly 511 keV dominates its neighbours,
  // which see only the smooth Compton continuum.
  CascadeSetup s;
  const double x = 2.0;
  geometry::SlabGeometry geo = geometry::SlabGeometry::stack({{&s.pb, x}});
  physics::ProcessManager pm = physics::make_photon_processes(&s.relax);
  transport::PencilBeam beam(2.0, {0, 0, 0}, {1, 0, 0});

  const std::vector<double> edges = {0.485, 0.495, 0.505, 0.515, 0.525, 0.535};
  tally::TrackLengthTally flux(x /* unit-area slab volume */, edges);
  transport::LoopConfig cfg; // analog
  transport::Tallies tallies;
  tallies.flux = &flux;
  sim::Simulation simn(geo, pm, beam, cfg, tallies, kSeed);
  simn.run(40000);

  const double line = flux.flux(2); // [0.505, 0.515) contains 0.511
  const double below = flux.flux(1);
  const double above = flux.flux(3);
  INFO("line=" << line << " below=" << below << " above=" << above);
  REQUIRE(line > 0.0);
  REQUIRE(line > 3.0 * below);
  REQUIRE(line > 3.0 * above);
}

TEST_CASE("Pb K X-ray cluster from ~100 keV photons",
          "[transport][cascade][validation][committed]")
{
  // 100 keV photons on lead ionise the K shell (edge 88.0 keV); ~96% of
  // the vacancies fluoresce into the 72-88 keV K lines. The in-slab
  // spectrum with the cascade ON must show the cluster far above the
  // cascade-OFF (pure Compton) continuum in the same window.
  CascadeSetup s;
  const double x = 0.05; // thin: K X-rays are strongly self-absorbed
  geometry::SlabGeometry geo = geometry::SlabGeometry::stack({{&s.pb, x}});
  transport::PencilBeam beam(0.100, {0, 0, 0}, {1, 0, 0});
  const std::vector<double> edges = {0.070, 0.090};

  auto window_flux = [&](physics::ProcessManager pm) {
    tally::TrackLengthTally flux(x, edges);
    transport::LoopConfig cfg;
    transport::Tallies tallies;
    tallies.flux = &flux;
    sim::Simulation simn(geo, pm, beam, cfg, tallies, kSeed);
    simn.run(40000);
    return std::pair{flux.flux(0), flux.results(0).std_error() / x};
  };

  const auto [on, se_on] =
      window_flux(physics::make_photon_processes(&s.relax));
  const auto [off, se_off] = window_flux(physics::make_photon_processes());
  INFO("K-window flux: cascade on=" << on << " off=" << off);
  REQUIRE(on > 0.0);
  // Decisive, not marginal: the fluorescence contribution dwarfs the
  // Compton continuum in this window.
  REQUIRE(on - 4.0 * (se_on + se_off) > 2.0 * off);
}

TEST_CASE("A/B: cascade leaves a thin low-Z slab unchanged",
          "[transport][cascade][validation][committed]")
{
  // 1 MeV through 1 cm of water: below the pair threshold and with every
  // fluorescence line under the production cutoff, cascade-on must equal
  // cascade-off within statistics (the cascade must not change what it
  // shouldn't). Same seed, so the difference is pure cascade machinery.
  CascadeSetup s;
  Material water =
      Material::from_atom_fractions("H2O", {{1, 2.0}, {8, 1.0}}, 1.0);
  water.bind(s.photon_lib);
  geometry::SlabGeometry geo = geometry::SlabGeometry::stack({{&water, 1.0}});
  transport::PencilBeam beam(1.0, {0, 0, 0}, {1, 0, 0});

  auto transmission = [&](physics::ProcessManager pm) {
    tally::SurfaceTally t;
    transport::LoopConfig cfg;
    transport::Tallies tallies;
    tallies.transmission = &t;
    sim::Simulation simn(geo, pm, beam, cfg, tallies, kSeed);
    simn.run(60000);
    return std::pair{t.transmission(), t.results().std_error()};
  };

  const auto [on, se_on] =
      transmission(physics::make_photon_processes(&s.relax));
  const auto [off, se_off] = transmission(physics::make_photon_processes());
  INFO("on=" << on << " off=" << off);
  const double combined = std::sqrt(se_on * se_on + se_off * se_off);
  REQUIRE_THAT(on, WithinAbs(off, 4.0 * combined + 1e-12));
}

TEST_CASE("V5: same-seed determinism with cascades enabled",
          "[transport][cascade][validation][committed]")
{
  CascadeSetup s;
  geometry::SlabGeometry geo = geometry::SlabGeometry::stack({{&s.pb, 1.0}});
  physics::ProcessManager pm = physics::make_photon_processes(&s.relax);
  transport::PencilBeam beam(2.0, {0, 0, 0}, {1, 0, 0});

  auto run = [&] {
    tally::SurfaceTally t;
    transport::LoopConfig cfg;
    cfg.vr.implicit_capture = true;
    cfg.vr.roulette = true;
    cfg.vr.roulette_weight = 1e-3;
    cfg.vr.roulette_survival = 0.5;
    transport::Tallies tallies;
    tallies.transmission = &t;
    sim::Simulation simn(geo, pm, beam, cfg, tallies, kSeed);
    const sim::RunResult r = simn.run(20000);
    return std::pair{r, t.transmission()};
  };

  const auto [r1, t1] = run();
  const auto [r2, t2] = run();
  REQUIRE(t1 == t2);
  REQUIRE(r1.mean_deposited_energy == r2.mean_deposited_energy);
  REQUIRE(r1.mean_escaped_energy == r2.mean_escaped_energy);
}

#endif // NSE_TEST_DATA_DIR
