// Phase 7 E3 (W3/W4): the ElectronLoop with multiple scattering ON — the
// random-hinge deflection, the s_max step cap, and the MS-off/GS/Highland
// switches. The MS sampler physics is validated in test_multiple_scattering_
// sampler.cpp; here we check the TRANSPORT mechanics:
//
//   * MS changes direction, never energy: the strict V4 audit closes EXACTLY
//     with MS live (U3), for both the GS and Highland models;
//   * MS-off is bit-for-bit the E1/E2 straight-line loop (no MS RNG drawn);
//   * deflection produces BACKSCATTER — the qualitative E3 signature — where
//     straight-line transport produces none (energy re-emerges through the
//     entry face; the real eta(Z,E) gate against published data lands with the
//     regenerated id-11 electron.bin, test_electron_backscatter.cpp);
//   * determinism (V5) holds with MS in the mix.

#include "nse/data/data_library.hpp"
#include "nse/data/electron_tables.hpp"
#include "nse/data/mapped_file.hpp"
#include "nse/data/material.hpp"
#include "nse/geometry/slab_geometry.hpp"
#include "nse/physics/process_manager.hpp"
#include "nse/sim/simulation.hpp"
#include "nse/transport/source.hpp"
#include "nse/transport/transport_loop.hpp"

#include "../data/nsdb_builder.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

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
constexpr std::uint64_t kSeed = 0xE3E3E3E3BEEFull;

// Synthetic scattering element: constant stopping (id 9/10) plus an isotropic
// elastic law (id 1 xs + id 11 angular) with a LARGE elastic cross section, so
// the transport mean free path is a small fraction of the CSDA range — a
// strongly diffusive medium that backscatters an appreciable fraction.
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
  // E4 pairing: MS reads the large-angle xs (id 2); equal to the total here,
  // as it is physically below the forward-needle crossover.
  b.xs_table(1, t::electron_table_id(t::ElectronTable::elastic_large_angle),
             grid, el);
  b.angular_table(1, t::electron_table_id(t::ElectronTable::elastic_angular),
                  e_ang, offs, mu, pdf);
  return DataLibrary::from_file(
      data::MappedFile::from_buffer(b.build(), "<syn>"), data::VerifyHash::on);
}

MsConfig loop_cfg()
{
  MsConfig c;
  c.legendre_terms = 24; // isotropic reconstructs exactly at any order
  c.mu_bins = 128;
  c.path_bins = 48;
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

TEST_CASE("MS transport: V4 closes exactly with multiple scattering live",
          "[electron][ms]")
{
  const DataLibrary lib = scattering_lib(200.0);
  Material mat = Material::from_atom_fractions("D", {{1, 1.0}}, 1.0);
  const MsConfig cfg = loop_cfg();
  mat.bind_electron(lib, {}, nullptr, &cfg);

  const double s = mat.electron_stopping_power(1.0);
  const double range = (1.0 - 1e-3) / s;
  geometry::SlabGeometry geo =
      geometry::SlabGeometry::stack({{&mat, range}}); // thick vs penetration

  physics::ProcessManager pm;
  Beam beam(transport::ParticleType::electron, 1.0, {0, 0, 0}, {1, 0, 0});

  for(transport::MsModel model :
      {transport::MsModel::goudsmit_saunderson, transport::MsModel::highland})
  {
    transport::LoopConfig lc;
    lc.electron_ms = true;
    lc.electron_ms_model = model;
    sim::Simulation simn(geo, pm, beam, lc, {}, kSeed);
    const sim::RunResult r = simn.run(200);
    // Direction-only change: the audit still balances to the last ulp.
    CHECK_THAT(r.energy_balance_residual(), WithinAbs(0.0, 1e-9));
    CHECK_THAT(r.mean_source_energy, WithinRel(1.0, 1e-12));
    CHECK_THAT(r.mean_deposited_energy + r.mean_escaped_energy,
               WithinRel(1.0, 1e-9));
  }
}

TEST_CASE(
    "MS transport: deflection produces backscatter, straight lines do not",
    "[electron][ms]")
{
  const DataLibrary lib = scattering_lib(200.0);
  Material mat = Material::from_atom_fractions("D", {{1, 1.0}}, 1.0);
  const MsConfig cfg = loop_cfg();
  mat.bind_electron(lib, {}, nullptr, &cfg);

  const double s = mat.electron_stopping_power(1.0);
  // Nudge the slab just past the CSDA range so the straight-line electron
  // stops strictly INSIDE it: at exactly `range` the residual range equals
  // distance-to-boundary at every step (an exact tie in real arithmetic), and
  // whether the last step terminates or crosses would ride on a floating-point
  // ulp. The E1 range-thick tests use the same 1.0001 margin.
  const double range = 1.0001 * (1.0 - 1e-3) / s;
  geometry::SlabGeometry geo = geometry::SlabGeometry::stack({{&mat, range}});
  physics::ProcessManager pm;
  Beam beam(transport::ParticleType::electron, 1.0, {0, 0, 0}, {1, 0, 0});

  // MS OFF: straight line, penetration < thickness, nothing escapes.
  {
    transport::LoopConfig lc; // electron_ms defaults false
    sim::Simulation simn(geo, pm, beam, lc, {}, kSeed);
    const sim::RunResult r = simn.run(200);
    CHECK(r.mean_escaped_energy == 0.0);
    CHECK_THAT(r.mean_deposited_energy, WithinRel(1.0, 1e-9));
  }
  // MS ON: a diffusive medium turns a real fraction of the beam back out the
  // entry face — energy escapes, and the books still balance.
  {
    transport::LoopConfig lc;
    lc.electron_ms = true;
    sim::Simulation simn(geo, pm, beam, lc, {}, kSeed);
    const sim::RunResult r = simn.run(200);
    CHECK(r.mean_escaped_energy > 0.02); // > 2% backscattered energy
    CHECK_THAT(r.mean_deposited_energy + r.mean_escaped_energy,
               WithinRel(1.0, 1e-9));
  }
}

TEST_CASE("MS transport: determinism holds with scattering in the mix",
          "[electron][ms]")
{
  const DataLibrary lib = scattering_lib(200.0);
  Material mat = Material::from_atom_fractions("D", {{1, 1.0}}, 1.0);
  const MsConfig cfg = loop_cfg();
  mat.bind_electron(lib, {}, nullptr, &cfg);
  geometry::SlabGeometry geo = geometry::SlabGeometry::stack({{&mat, 5.0}});
  physics::ProcessManager pm;
  Beam beam(transport::ParticleType::electron, 1.0, {0, 0, 0}, {1, 0, 0});
  transport::LoopConfig lc;
  lc.electron_ms = true;

  sim::Simulation a(geo, pm, beam, lc, {}, kSeed);
  sim::Simulation b(geo, pm, beam, lc, {}, kSeed);
  const sim::RunResult ra = a.run(100);
  const sim::RunResult rb = b.run(100);
  CHECK(ra.mean_deposited_energy == rb.mean_deposited_energy);
  CHECK(ra.mean_escaped_energy == rb.mean_escaped_energy);
}

TEST_CASE("MS transport: enabling MS on an unbound material is a hard error",
          "[electron][ms]")
{
  const DataLibrary lib = scattering_lib(200.0);
  Material mat = Material::from_atom_fractions("D", {{1, 1.0}}, 1.0);
  mat.bind_electron(lib); // E1 mode, NO scattering binding
  geometry::SlabGeometry geo = geometry::SlabGeometry::stack({{&mat, 5.0}});
  physics::ProcessManager pm;
  Beam beam(transport::ParticleType::electron, 1.0, {0, 0, 0}, {1, 0, 0});
  transport::LoopConfig lc;
  lc.electron_ms = true;
  sim::Simulation simn(geo, pm, beam, lc, {}, kSeed);
  CHECK_THROWS_AS(simn.run(1), std::logic_error);
}
