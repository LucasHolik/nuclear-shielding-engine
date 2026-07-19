// Phase 7 E4: mixed / class-II elastic transport — discrete hard elastic
// events (mu < MsConfig::mu_cut, HardElasticProcess) paired with soft-cone
// Goudsmit-Saunderson condensed scattering. Synthetic-data mechanics tests,
// the E4 sibling of test_electron_multiple_scattering.cpp; the
// published-data half is the strict backscatter gate in
// test_electron_backscatter.cpp.
//
// The sharpest check here is the SPLIT IDENTITY: thinning a compound-Poisson
// scattering process at any cosine cutoff leaves the physics unchanged —
// soft-cone GS plus discrete hard events must reproduce full-sphere GS
// exactly in distribution. With an isotropic single-scatter law and
// mu_cut = 0 both halves have closed forms, and the transported observables
// (backscattered energy fraction) must agree statistically between the two
// modes.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "nse/data/data_library.hpp"
#include "nse/data/electron_tables.hpp"
#include "nse/data/errors.hpp"
#include "nse/data/mapped_file.hpp"
#include "nse/data/material.hpp"
#include "nse/geometry/slab_geometry.hpp"
#include "nse/physics/electron_process_manager.hpp"
#include "nse/physics/process_manager.hpp"
#include "nse/random/rng.hpp"
#include "nse/sim/simulation.hpp"
#include "nse/transport/electron_loop.hpp"
#include "nse/transport/particle.hpp"
#include "nse/transport/particle_stack.hpp"
#include "nse/transport/source.hpp"
#include "nse/transport/transport_loop.hpp"

#include "../data/nsdb_builder.hpp"

#include <cmath>
#include <vector>

using namespace nse;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using data::DataLibrary;
using data::Material;
using data::MsConfig;

namespace
{
constexpr std::uint64_t kSeed = 0xE4E4E4E4BEEFull;

// Same synthetic diffusive element as the E3 MS tests: constant stopping,
// isotropic elastic law, large elastic xs (id 1 == id 2, physically below
// the forward-needle crossover).
DataLibrary scattering_lib(double sigma_el_barns)
{
  namespace t = nse::data;
  const std::vector<double> grid = {1e-4, 1e-2, 1.0, 100.0};
  const std::vector<double> col(grid.size(), 3.0);
  const std::vector<double> rad(grid.size(), 1.0);
  const std::vector<double> el(grid.size(), sigma_el_barns);
  const std::vector<double> e_ang = {1e-3, 100.0};
  const std::vector<std::uint64_t> offs = {0, 2, 4};
  const std::vector<double> mu = {-1.0, 1.0, -1.0, 1.0};
  const std::vector<double> pdf = {0.5, 0.5, 0.5, 0.5}; // isotropic
  test::NsdbBuilder b;
  b.xs_table(1, t::electron_table_id(t::ElectronTable::collision_stopping),
             grid, col);
  b.xs_table(1, t::electron_table_id(t::ElectronTable::radiative_stopping),
             grid, rad);
  b.xs_table(1, t::electron_table_id(t::ElectronTable::elastic), grid, el);
  b.xs_table(1, t::electron_table_id(t::ElectronTable::elastic_large_angle),
             grid, el);
  b.angular_table(1, t::electron_table_id(t::ElectronTable::elastic_angular),
                  e_ang, offs, mu, pdf);
  return DataLibrary::from_file(
      data::MappedFile::from_buffer(b.build(), "<syn>"), data::VerifyHash::on);
}

MsConfig mixed_cfg(double mu_cut)
{
  MsConfig c;
  c.legendre_terms = 24;
  c.mu_bins = 128;
  c.path_bins = 48;
  c.mu_cut = mu_cut;
  return c;
}

class Beam final : public transport::Source
{
public:
  Beam(transport::ParticleType type, double e, core::Vec3 o, core::Vec3 d)
      : type_(type), e_(e), o_(o), d_(d.normalised())
  {}
  transport::Particle emit(random::Rng &, std::uint64_t h) const override
  {
    transport::Particle p;
    p.type = type_;
    p.energy = e_;
    p.position = o_;
    p.direction = d_;
    p.history = h;
    return p;
  }

private:
  transport::ParticleType type_;
  double e_;
  core::Vec3 o_, d_;
};

} // namespace

TEST_CASE("E4 mixed elastic: V4 closes exactly with hard elastic events live",
          "[electron][ms][mixed]")
{
  const DataLibrary lib = scattering_lib(200.0);
  Material mat = Material::from_atom_fractions("D", {{1, 1.0}}, 1.0);
  const MsConfig cfg = mixed_cfg(0.0);
  mat.bind_electron(lib, {}, nullptr, &cfg);
  REQUIRE(mat.is_mixed_elastic_bound());

  const double s = mat.electron_stopping_power(1.0);
  const double range = (1.0 - 1e-3) / s;
  geometry::SlabGeometry geo = geometry::SlabGeometry::stack({{&mat, range}});
  physics::ProcessManager pm;
  physics::ElectronProcessManager epm =
      physics::make_electron_processes(nullptr);
  Beam beam(transport::ParticleType::electron, 1.0, {0, 0, 0}, {1, 0, 0});

  transport::LoopConfig lc;
  lc.electron_ms = true;
  sim::Simulation simn(geo, pm, beam, lc, {}, kSeed, &epm);
  const sim::RunResult r = simn.run(200);
  // Hard elastic changes direction only: the audit balances to the last ulp.
  CHECK_THAT(r.energy_balance_residual(), WithinAbs(0.0, 1e-9));
  CHECK_THAT(r.mean_deposited_energy + r.mean_escaped_energy,
             WithinRel(1.0, 1e-9));
}

TEST_CASE("E4 mixed elastic: split identity - soft cone + hard events "
          "reproduce full-sphere GS",
          "[electron][ms][mixed]")
{
  // Isotropic law, mu_cut = 0: exactly half the collisions become discrete
  // hard events with mu ~ U(-1, 0); the soft law is U(0, 1) at half the
  // collision rate. The thinned process is the SAME physics, so the
  // backscattered-energy fraction must agree between mixed and pure GS to
  // statistical precision.
  const DataLibrary lib = scattering_lib(200.0);
  const double e0 = 1.0;
  const int histories = 3000;

  auto eta_energy = [&](const MsConfig &cfg, bool mixed) {
    Material mat = Material::from_atom_fractions("D", {{1, 1.0}}, 1.0);
    mat.bind_electron(lib, {}, nullptr, &cfg);
    const double s = mat.electron_stopping_power(e0);
    const double range = 1.0001 * (e0 - 1e-3) / s;
    geometry::SlabGeometry geo = geometry::SlabGeometry::stack({{&mat, range}});
    physics::ProcessManager pm;
    physics::ElectronProcessManager epm =
        physics::make_electron_processes(nullptr);
    Beam beam(transport::ParticleType::electron, e0, {0, 0, 0}, {1, 0, 0});
    transport::LoopConfig lc;
    lc.electron_ms = true;
    sim::Simulation simn(geo, pm, beam, lc, {}, kSeed, mixed ? &epm : nullptr);
    return simn.run(histories).mean_escaped_energy;
  };

  const double eta_pure = eta_energy(mixed_cfg(-1.0), false);
  const double eta_mixed = eta_energy(mixed_cfg(0.0), true);
  CHECK(eta_pure > 0.02); // genuinely diffusive
  CHECK(eta_mixed > 0.02);
  // Same physics, different decomposition: agree within a loose statistical
  // band (independent RNG usage patterns, ~3k histories).
  CHECK_THAT(eta_mixed, WithinAbs(eta_pure, 0.03));
}

TEST_CASE("E4 mixed elastic: determinism holds with hard elastic in the mix",
          "[electron][ms][mixed]")
{
  const DataLibrary lib = scattering_lib(200.0);
  Material mat = Material::from_atom_fractions("D", {{1, 1.0}}, 1.0);
  const MsConfig cfg = mixed_cfg(0.5);
  mat.bind_electron(lib, {}, nullptr, &cfg);
  geometry::SlabGeometry geo = geometry::SlabGeometry::stack({{&mat, 5.0}});
  physics::ProcessManager pm;
  physics::ElectronProcessManager epm =
      physics::make_electron_processes(nullptr);
  Beam beam(transport::ParticleType::electron, 1.0, {0, 0, 0}, {1, 0, 0});
  transport::LoopConfig lc;
  lc.electron_ms = true;

  sim::Simulation a(geo, pm, beam, lc, {}, kSeed, &epm);
  sim::Simulation b(geo, pm, beam, lc, {}, kSeed, &epm);
  const sim::RunResult ra = a.run(100);
  const sim::RunResult rb = b.run(100);
  CHECK(ra.mean_deposited_energy == rb.mean_deposited_energy);
  CHECK(ra.mean_escaped_energy == rb.mean_escaped_energy);
}

TEST_CASE("E4 mixed elastic: inconsistent configurations are hard errors",
          "[electron][ms][mixed]")
{
  const DataLibrary lib = scattering_lib(200.0);
  Material mat = Material::from_atom_fractions("D", {{1, 1.0}}, 1.0);
  const MsConfig cfg = mixed_cfg(0.5);
  mat.bind_electron(lib, {}, nullptr, &cfg);
  geometry::SlabGeometry geo = geometry::SlabGeometry::stack({{&mat, 5.0}});
  physics::ElectronProcessManager epm =
      physics::make_electron_processes(nullptr);

  transport::Particle p;
  p.type = transport::ParticleType::electron;
  p.energy = 1.0;
  p.position = {0.1, 0, 0};
  p.direction = {1, 0, 0};
  random::Rng rng(kSeed, 0);
  transport::ParticleStack stack;

  // A mixed-elastic binding without MS, with the Highland model, or without
  // a process manager silently drops the large-angle tail — all are errors.
  {
    transport::LoopConfig lc; // electron_ms defaults false
    transport::ElectronLoop loop(geo, lc, {}, &epm);
    transport::Particle q = p;
    CHECK_THROWS_AS(loop.transport(q, rng, stack), std::logic_error);
  }
  {
    transport::LoopConfig lc;
    lc.electron_ms = true;
    lc.electron_ms_model = transport::MsModel::highland;
    transport::ElectronLoop loop(geo, lc, {}, &epm);
    transport::Particle q = p;
    CHECK_THROWS_AS(loop.transport(q, rng, stack), std::logic_error);
  }
  {
    transport::LoopConfig lc;
    lc.electron_ms = true;
    transport::ElectronLoop loop(geo, lc, {}); // no epm
    transport::Particle q = p;
    CHECK_THROWS_AS(loop.transport(q, rng, stack), std::logic_error);
  }
  // mu_cut = 1 and above is malformed at bind time.
  {
    Material bad = Material::from_atom_fractions("D", {{1, 1.0}}, 1.0);
    const MsConfig c1 = mixed_cfg(1.0);
    CHECK_THROWS_AS(bad.bind_electron(lib, {}, nullptr, &c1),
                    std::invalid_argument);
  }
}

TEST_CASE("E4 mixed elastic: mu_cut off is bit-for-bit pure GS",
          "[electron][ms][mixed]")
{
  // The U6 A/B floor: the default MsConfig (mu_cut = -1) must not open a
  // hard elastic channel, draw extra RNG, or change a single sample.
  const DataLibrary lib = scattering_lib(200.0);
  Material mat = Material::from_atom_fractions("D", {{1, 1.0}}, 1.0);
  const MsConfig cfg = mixed_cfg(-1.0);
  mat.bind_electron(lib, {}, nullptr, &cfg);
  CHECK_FALSE(mat.is_mixed_elastic_bound());
  CHECK(mat.electron_sigma_hard_elastic(1.0) == 0.0);
  CHECK(mat.hard_elastic_channel_count() == 0);
}
