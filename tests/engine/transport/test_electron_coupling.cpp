// Phase 7 E2 (W5): the Class II coupled-transport validation battery.
//
//   * per-event energy identity of the coupled photon processes (Compton
//     recoil, photoelectron, pair leptons) and the hard electron processes
//     (delta ray + cascade, bremsstrahlung) — the Liskov identity, exact;
//   * V4: the STRICT per-history audit closes with the FULL coupled cascade
//     live (photon -> e-/e+ -> delta/brems/relaxation -> photon -> ...),
//     including transported-positron end-of-path annihilation;
//   * A/B kerma vs coupled: both conserve energy; coupling lets charged
//     secondaries and brems photons carry energy out (escaped rises);
//   * a radiative-yield check: the coupled transport reproduces the
//     bremsstrahlung yield implied by the committed stopping tables;
//   * V5 same-seed determinism with the richer secondary cascade.

#include "nse/core/constants.hpp"
#include "nse/data/cross_section_table.hpp"
#include "nse/data/data_library.hpp"
#include "nse/data/electron_tables.hpp"
#include "nse/data/material.hpp"
#include "nse/data/relaxation_data.hpp"
#include "nse/geometry/slab_geometry.hpp"
#include "nse/physics/electron_process.hpp"
#include "nse/physics/electron_process_manager.hpp"
#include "nse/physics/process.hpp"
#include "nse/physics/process_manager.hpp"
#include "nse/sim/simulation.hpp"
#include "nse/tally/energy_deposition_tally.hpp"
#include "nse/transport/electron_loop.hpp"
#include "nse/transport/particle.hpp"
#include "nse/transport/particle_stack.hpp"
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
using data::ElectronThresholds;
using data::Material;
using data::RelaxationData;
using transport::Particle;
using transport::ParticleStack;
using transport::ParticleType;

#ifdef NSE_TEST_DATA_DIR
namespace
{
constexpr std::uint64_t kSeed = 0xE2C0FFEEull;
constexpr double kMe = core::kElectronMassMeV;
constexpr double kCut = 1e-3;  // energy cutoff, MeV
constexpr double kWcut = 0.01; // delta / brems production threshold, MeV
constexpr double kKcut = 0.01;

DataLibrary open_processed(const char *name)
{
  return DataLibrary::open(std::filesystem::path(NSE_TEST_DATA_DIR) /
                           "processed" / name);
}

Particle photon(double E, double w = 1.0)
{
  Particle p;
  p.type = ParticleType::photon;
  p.energy = E;
  p.direction = {1, 0, 0};
  p.weight = w;
  p.history = 3;
  return p;
}

// Unweighted energy carried by particles on a stack (for the per-event
// Liskov closure, which is stated in unweighted terms — the loop applies the
// weight). `filter` restricts to one particle type. Non-destructive.
double stack_energy(ParticleStack &s, ParticleType only, bool filter)
{
  double e = 0.0;
  std::vector<Particle> keep;
  while(!s.empty())
  {
    Particle p = s.pop();
    if(!filter || p.type == only)
      e += p.energy;
    keep.push_back(p);
  }
  for(const Particle &p : keep)
    s.push(p);
  return e;
}
} // namespace

TEST_CASE("E2 coupled Compton pushes the recoil electron, conserving energy",
          "[e2][coupling][committed]")
{
  const DataLibrary photon_lib = open_processed("photon.bin");
  Material al = Material::from_atom_fractions("Al", {{13, 1.0}}, 2.70);
  al.bind(photon_lib);

  physics::ComptonProcess compton(/*couple=*/true);
  random::Rng rng(kSeed, 1);
  ParticleStack sec;
  Particle p = photon(1.0, 0.6);
  const auto res = compton.sample(p, al, rng, sec);

  REQUIRE(res.survived);              // photon continues
  CHECK(res.energy_deposited == 0.0); // recoil is transported, not kerma
  REQUIRE(sec.size() == 1);
  Particle e = sec.pop();
  CHECK(e.type == ParticleType::electron);
  CHECK_THAT(e.direction.norm(), WithinAbs(1.0, 1e-12));
  // photon' + electron == incident, weight inherited.
  CHECK(e.weight == p.weight);
  CHECK_THAT(p.energy + e.energy, WithinRel(1.0, 1e-12));
}

TEST_CASE("E2 coupled photoelectric emits the photoelectron + cascade",
          "[e2][coupling][committed]")
{
  const DataLibrary photon_lib = open_processed("photon.bin");
  const DataLibrary relax_lib = open_processed("relaxation.bin");
  const RelaxationData relax(relax_lib);
  Material pb = Material::from_atom_fractions("Pb", {{82, 1.0}}, 11.35);
  pb.bind(photon_lib);

  physics::PhotoelectricProcess pe(&relax, kCut, /*couple=*/true);
  random::Rng rng(kSeed, 2);
  ParticleStack sec;
  Particle p = photon(0.3, 0.5);
  const double e_in = p.energy;
  const auto res = pe.sample(p, pb, rng, sec);

  REQUIRE_FALSE(res.survived);
  REQUIRE(sec.size() >= 1);
  const double total_sec = stack_energy(sec, ParticleType::photon, false);
  const double electron_e = stack_energy(sec, ParticleType::electron, true);
  // Closure (unweighted): local deposit + all pushed secondaries == incident.
  CHECK_THAT(res.energy_deposited + total_sec, WithinRel(e_in, 1e-12));
  CHECK(electron_e > 0.0); // a photoelectron was emitted
}

TEST_CASE("E2 coupled pair production pushes e-/e+ and defers annihilation",
          "[e2][coupling][committed]")
{
  const DataLibrary photon_lib = open_processed("photon.bin");
  Material pb = Material::from_atom_fractions("Pb", {{82, 1.0}}, 11.35);
  pb.bind(photon_lib);

  physics::PairProductionProcess pair(data::PhotonProcess::pair_nuclear,
                                      /*emit_annihilation=*/false,
                                      /*couple=*/true);
  random::Rng rng(kSeed, 4);
  ParticleStack sec;
  Particle p = photon(3.0, 0.8);
  const auto res = pair.sample(p, pb, rng, sec);

  REQUIRE_FALSE(res.survived);
  CHECK(res.energy_deposited == 0.0);
  REQUIRE(sec.size() == 2);
  Particle a = sec.pop(), b = sec.pop();
  const bool have_pair =
      (a.type == ParticleType::electron && b.type == ParticleType::positron) ||
      (a.type == ParticleType::positron && b.type == ParticleType::electron);
  CHECK(have_pair); // NO creation-point 511 keV photons at E2
  // Kinetic energies share E - 2 m_e c^2 (equal split at E2).
  CHECK_THAT((a.energy + b.energy), WithinRel(3.0 - 2 * kMe, 1e-12));
}

TEST_CASE("E2 hard ionisation event conserves energy exactly",
          "[e2][electron][committed]")
{
  const DataLibrary elib = open_processed("electron.bin");
  const DataLibrary relax_lib = open_processed("relaxation.bin");
  const RelaxationData relax(relax_lib);
  Material pb = Material::from_atom_fractions("Pb", {{82, 1.0}}, 11.35);
  pb.bind_electron(elib, ElectronThresholds{kWcut, kKcut}, &relax);

  physics::HardIonisationProcess ion(&relax, kCut);
  random::Rng rng(kSeed, 6);
  ParticleStack sec;
  Particle e;
  e.type = ParticleType::electron;
  e.energy = 5.0;
  e.direction = {1, 0, 0};
  e.weight = 0.5;
  const double e_in = e.energy;
  const double local = ion.sample(e, pb, rng, sec);

  // primary loss == local deposit + pushed secondaries (unweighted).
  const double pushed = stack_energy(sec, ParticleType::photon, false);
  CHECK_THAT((e_in - e.energy), WithinRel(local + pushed, 1e-10));
  // A delta electron above threshold was produced.
  bool delta = false;
  while(!sec.empty())
  {
    Particle s = sec.pop();
    if(s.type == ParticleType::electron)
    {
      delta = true;
      CHECK(s.energy > kWcut);
    }
  }
  CHECK(delta);
}

TEST_CASE("E2 hard bremsstrahlung event conserves energy and emits a photon",
          "[e2][electron][committed]")
{
  const DataLibrary elib = open_processed("electron.bin");
  const DataLibrary relax_lib = open_processed("relaxation.bin");
  const RelaxationData relax(relax_lib);
  Material pb = Material::from_atom_fractions("Pb", {{82, 1.0}}, 11.35);
  pb.bind_electron(elib, ElectronThresholds{kWcut, kKcut}, &relax);

  physics::HardBremsProcess brems;
  random::Rng rng(kSeed, 8);
  ParticleStack sec;
  Particle e;
  e.type = ParticleType::electron;
  e.energy = 10.0;
  e.direction = {1, 0, 0};
  e.weight = 1.0;
  const double e_in = e.energy;
  const double local = brems.sample(e, pb, rng, sec);

  CHECK(local == 0.0); // radiative loss carried away
  REQUIRE(sec.size() == 1);
  Particle ph = sec.pop();
  CHECK(ph.type == ParticleType::photon);
  CHECK(ph.energy > kKcut);
  CHECK_THAT((e_in - e.energy), WithinRel(ph.energy, 1e-12));
  // The photon rides the (undeflected) electron direction (D-E2-5).
  CHECK_THAT(ph.direction.x, WithinAbs(1.0, 1e-12));
}

namespace
{
// A water slab bound for BOTH photon and (restricted) electron transport.
Material water_material(const DataLibrary &photon_lib, const DataLibrary &elib,
                        const RelaxationData &relax, bool restricted)
{
  Material w = Material::from_atom_fractions("H2O", {{1, 2.0}, {8, 1.0}}, 1.0);
  w.bind(photon_lib);
  if(restricted)
    w.bind_electron(elib, ElectronThresholds{kWcut, kKcut}, &relax);
  else
    w.bind_electron(elib);
  return w;
}

transport::LoopConfig e2_config()
{
  transport::LoopConfig cfg;
  cfg.energy_cutoff = kCut;
  cfg.electron_w_cut = kWcut;
  cfg.electron_k_cut = kKcut;
  return cfg;
}
} // namespace

TEST_CASE("V4: the strict per-history audit closes with full E2 coupling",
          "[e2][coupling][committed][v4]")
{
  const DataLibrary photon_lib = open_processed("photon.bin");
  const DataLibrary elib = open_processed("electron.bin");
  const DataLibrary relax_lib = open_processed("relaxation.bin");
  const RelaxationData relax(relax_lib);
  const Material water = water_material(photon_lib, elib, relax, true);

  const geometry::SlabGeometry geo =
      geometry::SlabGeometry::stack({{&water, 5.0}});
  // Coupling ON: photons hand real e-/e+ to the ElectronLoop, which fires
  // hard delta/brems events and feeds the relaxation cascade; transported
  // positrons annihilate at end-of-path. The Debug per-history assert in
  // Simulation::run is the strict V4 proof; it fires on any imbalance.
  const physics::ProcessManager pm =
      physics::make_photon_processes(&relax, kCut, /*couple=*/true);
  const physics::ElectronProcessManager epm =
      physics::make_electron_processes(&relax, kCut);
  const transport::PencilBeam src(2.0, {0.01, 0, 0}, {1, 0, 0},
                                  ParticleType::photon);
  transport::Tallies tallies;
  const sim::Simulation simulation(geo, pm, src, e2_config(), tallies, kSeed,
                                   &epm);
  const sim::RunResult r = simulation.run(300);

  // Ensemble balance (exact in analog): source == deposited + escaped.
  CHECK_THAT(r.energy_balance_residual(),
             WithinAbs(0.0, 1e-9 * r.mean_source_energy));
  CHECK(r.mean_source_energy > 0.0);
}

// NOTE the missing semicolon in the name: a ';' in a TEST_CASE name breaks
// catch_discover_tests intermittently (see the CLAUDE.md convention).
TEST_CASE("A/B: kerma vs coupled both conserve - coupling lets energy escape",
          "[e2][coupling][committed]")
{
  const DataLibrary photon_lib = open_processed("photon.bin");
  const DataLibrary elib = open_processed("electron.bin");
  const DataLibrary relax_lib = open_processed("relaxation.bin");
  const RelaxationData relax(relax_lib);
  const Material water = water_material(photon_lib, elib, relax, true);
  const geometry::SlabGeometry geo =
      geometry::SlabGeometry::stack({{&water, 3.0}});
  const transport::PencilBeam src(2.0, {0.01, 0, 0}, {1, 0, 0},
                                  ParticleType::photon);
  transport::Tallies tallies;

  // Kerma (Phase 6): charged secondaries deposit at the interaction site.
  const physics::ProcessManager pm_kerma =
      physics::make_photon_processes(&relax, kCut, /*couple=*/false);
  const sim::RunResult kerma =
      sim::Simulation(geo, pm_kerma, src, e2_config(), tallies, kSeed).run(400);

  // Coupled (E2): charged secondaries and brems photons transport.
  const physics::ProcessManager pm_coupled =
      physics::make_photon_processes(&relax, kCut, /*couple=*/true);
  const physics::ElectronProcessManager epm =
      physics::make_electron_processes(&relax, kCut);
  const sim::RunResult coupled =
      sim::Simulation(geo, pm_coupled, src, e2_config(), tallies, kSeed, &epm)
          .run(400);

  // Both modes conserve energy.
  CHECK_THAT(kerma.energy_balance_residual(),
             WithinAbs(0.0, 1e-9 * kerma.mean_source_energy));
  CHECK_THAT(coupled.energy_balance_residual(),
             WithinAbs(0.0, 1e-9 * coupled.mean_source_energy));
  // The source is identical, but coupling moves energy along tracks so more
  // of it leaves the slab (electrons near the back boundary, brems photons):
  // deposited falls, escaped rises — the docs 7.7 kerma-failure regime.
  CHECK(coupled.mean_escaped_energy > kerma.mean_escaped_energy);
  CHECK(coupled.mean_deposited_energy < kerma.mean_deposited_energy);
}

TEST_CASE("V5: same-seed determinism with the E2 coupled cascade",
          "[e2][coupling][committed][determinism]")
{
  const DataLibrary photon_lib = open_processed("photon.bin");
  const DataLibrary elib = open_processed("electron.bin");
  const DataLibrary relax_lib = open_processed("relaxation.bin");
  const RelaxationData relax(relax_lib);
  const Material water = water_material(photon_lib, elib, relax, true);
  const geometry::SlabGeometry geo =
      geometry::SlabGeometry::stack({{&water, 4.0}});
  const physics::ProcessManager pm =
      physics::make_photon_processes(&relax, kCut, /*couple=*/true);
  const physics::ElectronProcessManager epm =
      physics::make_electron_processes(&relax, kCut);
  const transport::PencilBeam src(2.0, {0.01, 0, 0}, {1, 0, 0},
                                  ParticleType::photon);
  transport::Tallies tallies;

  const sim::RunResult a =
      sim::Simulation(geo, pm, src, e2_config(), tallies, kSeed, &epm).run(200);
  const sim::RunResult b =
      sim::Simulation(geo, pm, src, e2_config(), tallies, kSeed, &epm).run(200);
  CHECK(a.mean_deposited_energy == b.mean_deposited_energy);
  CHECK(a.mean_escaped_energy == b.mean_escaped_energy);
}

TEST_CASE("radiative yield: coupled transport matches the stopping tables",
          "[e2][electron][committed][yield]")
{
  const DataLibrary elib = open_processed("electron.bin");
  const DataLibrary relax_lib = open_processed("relaxation.bin");
  const RelaxationData relax(relax_lib);
  Material al = Material::from_atom_fractions("Al", {{13, 1.0}}, 2.70);
  al.bind_electron(elib, ElectronThresholds{kWcut, kKcut}, &relax);

  // Expected CSDA radiative yield of Al at E0: (1/E0) integral of
  // S_rad/(S_col+S_rad) over the slowing-down, straight from the committed
  // stopping cross sections (id 9/10) — combined with the E1 ESTAR gate this
  // IS the NIST comparison, factored (the split is exact by D-E2-1).
  const data::CrossSectionTable col(
      elib, 13,
      data::electron_table_id(data::ElectronTable::collision_stopping));
  const data::CrossSectionTable rad(
      elib, 13,
      data::electron_table_id(data::ElectronTable::radiative_stopping));
  const double E0 = 10.0;
  const int steps = 4000;
  double y_expected = 0.0;
  double e_prev = kCut;
  for(int i = 1; i <= steps; ++i)
  {
    const double e = kCut * std::pow(E0 / kCut, double(i) / steps);
    const double mid = std::sqrt(e * e_prev);
    const double frac = rad.at(mid) / (col.at(mid) + rad.at(mid));
    y_expected += frac * (e - e_prev);
    e_prev = e;
  }
  y_expected /= E0;

  // Simulated yield: transport electrons in a thick Al block; DRAIN photons
  // (count their energy as radiated) instead of transporting them, so the
  // radiated fraction is isolated exactly. Electrons/deltas stop in the block.
  const geometry::SlabGeometry geo =
      geometry::SlabGeometry::stack({{&al, 30.0}});
  const physics::ElectronProcessManager epm =
      physics::make_electron_processes(&relax, kCut);
  transport::Tallies tallies;
  const transport::ElectronLoop loop(geo, e2_config(), tallies, &epm);

  const int n = 300;
  double radiated = 0.0;
  for(int h = 0; h < n; ++h)
  {
    random::Rng rng(kSeed, static_cast<std::uint64_t>(h));
    ParticleStack stack;
    Particle e;
    e.type = ParticleType::electron;
    e.energy = E0;
    e.position = {0.01, 0, 0};
    e.direction = {1, 0, 0};
    e.history = static_cast<std::uint64_t>(h);
    stack.push(e);
    while(!stack.empty())
    {
      Particle p = stack.pop();
      if(p.type == ParticleType::photon)
      {
        radiated += p.weight * p.energy; // brems / fluorescence: count & drop
        continue;
      }
      loop.transport(p, rng, stack);
    }
  }
  const double y_sim = radiated / (n * E0);

  // EEDL-sampled brems (+ a little Al fluorescence) vs the ICRU-based stopping
  // ratio, with cutoffs and straight-line paths: a physics-explained band.
  CHECK(y_expected > 0.0);
  CHECK_THAT(y_sim, WithinRel(y_expected, 0.20));
}
#endif // NSE_TEST_DATA_DIR
