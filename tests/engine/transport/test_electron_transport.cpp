// Phase 7 E1 (W3/W4/W5): the CSDA ElectronLoop, the driver's per-type
// dispatch, and positron end-of-range annihilation.
//
//   * Constant-S synthetic element: stepper range and per-cell depth dose
//     match closed forms exactly (mechanics, no data tolerance).
//   * V4: source + vr_delta = deposited + escaped, exactly, for electron
//     and positron primaries (the Debug assert in Simulation::run is live
//     in these runs too).
//   * W4: every stopped positron emits exactly two back-to-back 511 keV
//     photons; an escaping positron carries its annihilation budget out.
//   * V5: same-seed determinism with electron/positron histories in the
//     mix, order-independent per history.
//   * Committed data: 1 MeV depth dose in water (totals exact, monotone
//     tail, shape recorded in tests/references/e1_depth_dose_water.txt for
//     the E3/E4 A/B comparisons — the SHAPE is the documented straight-line
//     staging error, not published-data truth); the 511 keV line from a
//     positron beam stopping in lead.

#include "nse/data/data_library.hpp"
#include "nse/data/electron_tables.hpp"
#include "nse/data/material.hpp"
#include "nse/geometry/slab_geometry.hpp"
#include "nse/physics/process_manager.hpp"
#include "nse/random/rng.hpp"
#include "nse/sim/simulation.hpp"
#include "nse/tally/energy_deposition_tally.hpp"
#include "nse/tally/track_length_tally.hpp"
#include "nse/transport/electron_loop.hpp"
#include "nse/transport/particle.hpp"
#include "nse/transport/particle_stack.hpp"
#include "nse/transport/source.hpp"
#include "nse/transport/transport_loop.hpp"

#include "../data/nsdb_builder.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <vector>

using namespace nse;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using data::DataLibrary;
using data::Material;

namespace
{

constexpr std::uint64_t kSeed = 0xE1E1E1E1CAFEull;
constexpr double kMec2 = 0.51099895; // core::kElectronMassMeV

// A constant-stopping-power synthetic element: S_xs = 4 MeV*barn total on
// a window-spanning grid, so S [MeV/cm], ranges, and per-cell deposits all
// have exact closed forms.
DataLibrary constant_s_lib()
{
  namespace tables = nse::data;
  const std::vector<double> grid = {1e-4, 1e-2, 1.0, 100.0};
  const std::vector<double> col(grid.size(), 3.0);
  const std::vector<double> rad(grid.size(), 1.0);
  test::NsdbBuilder b;
  b.xs_table(1,
             static_cast<std::uint16_t>(tables::electron_table_id(
                 tables::ElectronTable::collision_stopping)),
             grid, col);
  b.xs_table(1,
             static_cast<std::uint16_t>(tables::electron_table_id(
                 tables::ElectronTable::radiative_stopping)),
             grid, rad);
  return DataLibrary::from_file(
      data::MappedFile::from_buffer(b.build(), "<synthetic>"),
      data::VerifyHash::on);
}

Material constant_s_material(const DataLibrary &lib, double density = 1.0)
{
  Material m = Material::from_atom_fractions("S4", {{1, 1.0}}, density);
  m.bind_electron(lib);
  return m;
}

// A source that emits a fixed particle type; type mix across histories for
// the determinism test.
class TypedBeam final : public transport::Source
{
public:
  TypedBeam(transport::ParticleType type, double energy, core::Vec3 origin,
            core::Vec3 direction)
      : type_(type), energy_(energy), origin_(origin),
        direction_(direction.normalised())
  {}

  transport::Particle emit(random::Rng & /*rng*/,
                           std::uint64_t history) const override
  {
    transport::Particle p;
    p.type = type_;
    p.alive = true;
    p.energy = energy_;
    p.position = origin_;
    p.direction = direction_;
    p.weight = 1.0;
    p.history = history;
    return p;
  }

private:
  transport::ParticleType type_;
  double energy_;
  core::Vec3 origin_;
  core::Vec3 direction_;
};

class MixedTypeSource final : public transport::Source
{
public:
  MixedTypeSource(double energy, core::Vec3 origin)
      : energy_(energy), origin_(origin)
  {}

  transport::Particle emit(random::Rng &rng,
                           std::uint64_t history) const override
  {
    transport::Particle p;
    switch(history % 3)
    {
    case 0:
      p.type = transport::ParticleType::photon;
      break;
    case 1:
      p.type = transport::ParticleType::electron;
      break;
    default:
      p.type = transport::ParticleType::positron;
      break;
    }
    p.alive = true;
    p.energy = energy_;
    p.position = origin_;
    p.direction = rng.isotropic_direction();
    p.weight = 1.0;
    p.history = history;
    return p;
  }

private:
  double energy_;
  core::Vec3 origin_;
};

} // namespace

TEST_CASE("constant-S: depth dose and range match closed forms exactly",
          "[electron][transport]")
{
  const DataLibrary lib = constant_s_lib();
  const Material mat = constant_s_material(lib);
  const double s = mat.electron_stopping_power(1.0); // MeV/cm, constant

  // 1 MeV electron: range to the 1 keV cutoff is (E0 - Ecut)/S; slabs of
  // 1/4 that thickness -> three full cells at S*dx each, the remainder
  // (including the terminal sub-cutoff deposit) in cell 3.
  const double e0 = 1.0, e_cut = 1e-3;
  const double r_cut = (e0 - e_cut) / s;
  const double dx = r_cut / 4.0 * 1.0001; // stopping point inside cell 3
  geometry::SlabGeometry geo = geometry::SlabGeometry::stack(
      {{&mat, dx}, {&mat, dx}, {&mat, dx}, {&mat, dx}, {&mat, dx}});

  physics::ProcessManager pm; // empty: no photons fly in this test
  TypedBeam beam(transport::ParticleType::electron, e0, {0, 0, 0}, {1, 0, 0});
  transport::LoopConfig cfg;
  tally::EnergyDepositionTally dep(5);
  tally::TrackLengthTally flux(std::vector<double>(5, dx));
  transport::Tallies tallies;
  tallies.deposition = &dep;
  tallies.flux = &flux;

  sim::Simulation simn(geo, pm, beam, cfg, tallies, kSeed);
  const sim::RunResult r = simn.run(50);

  // V4: everything deposits, nothing escapes; exact.
  REQUIRE_THAT(r.mean_source_energy, WithinRel(e0, 1e-12));
  REQUIRE_THAT(r.mean_deposited_energy, WithinRel(e0, 1e-12));
  REQUIRE(r.mean_escaped_energy == 0.0);
  REQUIRE(r.energy_balance_residual() == 0.0);

  // Per-cell closed form: S*dx in each fully-crossed cell; the stopping
  // cell gets the rest (its partial slowing-down plus the terminal E_cut).
  for(int i : {0, 1, 2})
    REQUIRE_THAT(dep.deposited(static_cast<std::size_t>(i)),
                 WithinRel(s * dx, 1e-9));
  REQUIRE_THAT(dep.deposited(3), WithinRel(e0 - 3.0 * s * dx, 1e-9));
  REQUIRE(dep.deposited(4) == 0.0);

  // Track-length flux: w * dx / V per fully-crossed cell with V = dx cm^3
  // (unit area): 1.0 per history; the stopping cell gets the partial path.
  for(int i : {0, 1, 2})
    REQUIRE_THAT(flux.region_flux(static_cast<std::size_t>(i)),
                 WithinRel(1.0, 1e-9));
  REQUIRE_THAT(flux.region_flux(3), WithinRel((r_cut - 3.0 * dx) / dx, 1e-6));
  REQUIRE(flux.region_flux(4) == 0.0);
}

TEST_CASE("constant-S: transmission through a thin slab books escape",
          "[electron][transport]")
{
  const DataLibrary lib = constant_s_lib();
  const Material mat = constant_s_material(lib);
  const double s = mat.electron_stopping_power(1.0);

  const double e0 = 1.0;
  const double thickness = 0.3 * (e0 - 1e-3) / s; // 30% of the range
  geometry::SlabGeometry geo =
      geometry::SlabGeometry::stack({{&mat, thickness}});

  physics::ProcessManager pm;
  TypedBeam beam(transport::ParticleType::electron, e0, {0, 0, 0}, {1, 0, 0});
  transport::LoopConfig cfg;
  sim::Simulation simn(geo, pm, beam, cfg, {}, kSeed);
  const sim::RunResult r = simn.run(20);

  // Constant S: E(exit) = E0 - S * thickness, exactly.
  const double e_exit = e0 - s * thickness;
  REQUIRE_THAT(r.mean_deposited_energy, WithinRel(s * thickness, 1e-9));
  REQUIRE_THAT(r.mean_escaped_energy, WithinRel(e_exit, 1e-9));
  REQUIRE_THAT(r.energy_balance_residual(), WithinAbs(0.0, 1e-12));
}

TEST_CASE("electron born outside geometry crosses vacuum with zero loss",
          "[electron][transport]")
{
  const DataLibrary lib = constant_s_lib();
  const Material mat = constant_s_material(lib);
  geometry::SlabGeometry geo = geometry::SlabGeometry::stack({{&mat, 5.0}});

  physics::ProcessManager pm;
  // Born 2 cm before the front face, heading in: free flight to entry,
  // then the full kinetic energy deposits inside (range << 5 cm).
  TypedBeam beam(transport::ParticleType::electron, 1.0, {-2, 0, 0}, {1, 0, 0});
  sim::Simulation simn(geo, pm, beam, {}, {}, kSeed);
  const sim::RunResult r = simn.run(10);
  REQUIRE_THAT(r.mean_deposited_energy, WithinRel(1.0, 1e-12));
  REQUIRE(r.mean_escaped_energy == 0.0);
}

TEST_CASE("W4: a stopped positron emits exactly two 511 keV photons",
          "[electron][positron]")
{
  const DataLibrary lib = constant_s_lib();
  const Material mat = constant_s_material(lib);
  geometry::SlabGeometry geo = geometry::SlabGeometry::stack({{&mat, 10.0}});

  transport::ElectronLoop loop(geo, {}, {});
  random::Rng rng(kSeed, 7);
  transport::Particle p;
  p.type = transport::ParticleType::positron;
  p.energy = 1.0;
  p.position = {0, 0, 0};
  p.direction = {1, 0, 0};
  p.weight = 0.5;
  p.history = 7;

  transport::ParticleStack stack;
  const transport::StepAudit audit = loop.transport(p, rng, stack);

  REQUIRE_THAT(audit.deposited, WithinRel(0.5 * 1.0, 1e-12));
  REQUIRE(audit.escaped == 0.0);
  REQUIRE_FALSE(p.alive);

  REQUIRE(stack.size() == 2);
  const transport::Particle g1 = stack.pop();
  const transport::Particle g2 = stack.pop();
  for(const transport::Particle &g : {g1, g2})
  {
    REQUIRE(g.type == transport::ParticleType::photon);
    REQUIRE(g.energy == kMec2);
    REQUIRE(g.weight == 0.5);
    REQUIRE(g.history == 7);
    REQUIRE(g.collided);
    // Emitted from the stopping point, inside the slab.
    REQUIRE(g.position.x == g1.position.x);
    REQUIRE(g.position.x > 0.0);
  }
  // Back to back.
  REQUIRE_THAT(g1.direction.x + g2.direction.x, WithinAbs(0.0, 1e-15));
  REQUIRE_THAT(g1.direction.y + g2.direction.y, WithinAbs(0.0, 1e-15));
  REQUIRE_THAT(g1.direction.z + g2.direction.z, WithinAbs(0.0, 1e-15));
}

TEST_CASE("W4/U3: positron accounting closes with the 2 m_e c^2 budget",
          "[electron][positron]")
{
  const DataLibrary lib = constant_s_lib();
  const Material mat = constant_s_material(lib);
  const double s = mat.electron_stopping_power(1.0);
  physics::ProcessManager pm; // empty: annihilation photons fly out free

  SECTION("stopped positron: budget spent by the photon pair")
  {
    geometry::SlabGeometry geo = geometry::SlabGeometry::stack({{&mat, 10.0}});
    TypedBeam beam(transport::ParticleType::positron, 1.0, {0, 0, 0},
                   {1, 0, 0});
    sim::Simulation simn(geo, pm, beam, {}, {}, kSeed);
    const sim::RunResult r = simn.run(100);

    // Source books E_kin + 2 m_e c^2; the kinetic energy deposits, the two
    // photons escape the empty-process geometry untouched.
    REQUIRE_THAT(r.mean_source_energy, WithinRel(1.0 + 2.0 * kMec2, 1e-12));
    REQUIRE_THAT(r.mean_deposited_energy, WithinRel(1.0, 1e-12));
    REQUIRE_THAT(r.mean_escaped_energy, WithinRel(2.0 * kMec2, 1e-12));
    REQUIRE_THAT(r.energy_balance_residual(), WithinAbs(0.0, 1e-12));
  }

  SECTION("escaping positron: budget carried out as escaped energy")
  {
    const double thickness = 0.2 * (1.0 - 1e-3) / s;
    geometry::SlabGeometry geo =
        geometry::SlabGeometry::stack({{&mat, thickness}});
    TypedBeam beam(transport::ParticleType::positron, 1.0, {0, 0, 0},
                   {1, 0, 0});
    sim::Simulation simn(geo, pm, beam, {}, {}, kSeed);
    const sim::RunResult r = simn.run(100);

    const double e_exit = 1.0 - s * thickness;
    REQUIRE_THAT(r.mean_deposited_energy, WithinRel(s * thickness, 1e-9));
    REQUIRE_THAT(r.mean_escaped_energy, WithinRel(e_exit + 2.0 * kMec2, 1e-9));
    REQUIRE_THAT(r.energy_balance_residual(), WithinAbs(0.0, 1e-12));
  }
}

TEST_CASE("electron into a material without an electron binding is a hard "
          "error",
          "[electron][transport]")
{
  const DataLibrary lib = constant_s_lib();
  Material unbound = Material::from_atom_fractions("u", {{1, 1.0}}, 1.0);
  geometry::SlabGeometry geo = geometry::SlabGeometry::stack({{&unbound, 1.0}});
  physics::ProcessManager pm;
  TypedBeam beam(transport::ParticleType::electron, 1.0, {0, 0, 0}, {1, 0, 0});
  sim::Simulation simn(geo, pm, beam, {}, {}, kSeed);
  REQUIRE_THROWS_AS(simn.run(1), std::logic_error);
}

TEST_CASE("unknown particle type is a hard error at dispatch",
          "[electron][transport]")
{
  const DataLibrary lib = constant_s_lib();
  const Material mat = constant_s_material(lib);
  geometry::SlabGeometry geo = geometry::SlabGeometry::stack({{&mat, 1.0}});
  physics::ProcessManager pm;
  TypedBeam beam(transport::ParticleType::neutron, 1.0, {0, 0, 0}, {1, 0, 0});
  sim::Simulation simn(geo, pm, beam, {}, {}, kSeed);
  REQUIRE_THROWS_AS(simn.run(1), std::logic_error);
}

TEST_CASE("f_max validation", "[electron][transport]")
{
  const DataLibrary lib = constant_s_lib();
  const Material mat = constant_s_material(lib);
  geometry::SlabGeometry geo = geometry::SlabGeometry::stack({{&mat, 1.0}});
  transport::LoopConfig cfg;
  cfg.electron_f_max = 0.0;
  REQUIRE_THROWS_AS(transport::ElectronLoop(geo, cfg, {}),
                    std::invalid_argument);
  cfg.electron_f_max = 1.0;
  REQUIRE_THROWS_AS(transport::ElectronLoop(geo, cfg, {}),
                    std::invalid_argument);
}

#ifdef NSE_TEST_DATA_DIR

namespace
{

std::filesystem::path data_dir() { return NSE_TEST_DATA_DIR; }

DataLibrary electron_lib()
{
  return DataLibrary::open(data_dir() / "processed" / "electron.bin");
}

DataLibrary photon_lib()
{
  return DataLibrary::open(data_dir() / "processed" / "photon.bin");
}

// tests/references/e1_depth_dose_water.txt: depth_cm  dose_MeV rows.
std::filesystem::path reference_path()
{
  return std::filesystem::path(NSE_TEST_DATA_DIR).parent_path() / "tests" /
         "references" / "e1_depth_dose_water.txt";
}

} // namespace

TEST_CASE("W5: 1 MeV depth dose in water - totals exact, tail sane, shape "
          "recorded",
          "[electron][transport][committed]")
{
  const DataLibrary lib = electron_lib();
  Material water =
      Material::from_atom_fractions("water", {{1, 2}, {8, 1}}, 1.0);
  water.bind_electron(lib);

  // 30 slabs of 0.2 mm cover 0.6 cm; the CSDA range at 1 MeV is ~0.44 cm,
  // so the stopping cell sits well inside and the tail cells stay empty.
  constexpr int kCells = 30;
  constexpr double kDx = 0.02;
  std::vector<geometry::SlabGeometry::Slab> slabs(
      kCells, geometry::SlabGeometry::Slab{&water, kDx});
  geometry::SlabGeometry geo = geometry::SlabGeometry::stack(slabs);

  physics::ProcessManager pm; // electrons only in E1: no photon coupling
  TypedBeam beam(transport::ParticleType::electron, 1.0, {0, 0, 0}, {1, 0, 0});
  tally::EnergyDepositionTally dep(kCells);
  transport::Tallies tallies;
  tallies.deposition = &dep;
  sim::Simulation simn(geo, pm, beam, {}, tallies, kSeed);
  const sim::RunResult r = simn.run(100);

  // Totals are exact (V4): every MeV deposits inside the phantom.
  REQUIRE_THAT(r.mean_deposited_energy, WithinRel(1.0, 1e-12));
  REQUIRE(r.mean_escaped_energy == 0.0);
  double sum = 0.0;
  for(std::size_t i = 0; i < kCells; ++i)
    sum += dep.deposited(i);
  REQUIRE_THAT(sum, WithinRel(1.0, 1e-12));

  // Monotone-tail sanity: straight-line CSDA dose rises with depth (S
  // grows as E falls) up to the stopping cell, then is identically zero.
  const double range = water.electron_csda_range(1.0);
  const auto stop_cell = static_cast<std::size_t>(range / kDx);
  for(std::size_t i = 0; i + 1 < stop_cell; ++i)
    REQUIRE(dep.deposited(i + 1) > dep.deposited(i));
  for(std::size_t i = stop_cell + 1; i < kCells; ++i)
    REQUIRE(dep.deposited(i) == 0.0);

  // Shape: recorded as a committed reference artefact for the E3/E4 A/B
  // comparisons. The shape is EXPECTED to be wrong vs published data at E1
  // (straight lines, no straggling — the documented staging error); what
  // is pinned here is OUR E1 curve. Regenerate with
  // NSE_WRITE_REFERENCES=1 (then commit the file and re-run).
  // std::getenv is the portable read-only lookup; MSVC deprecates it in favour
  // of _dupenv_s and (under /WX) errors on C4996. Silenced just here, the same
  // way app/src/main.cpp and cli/src/main.cpp do, rather than by defining
  // _CRT_SECURE_NO_WARNINGS across the build.
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4996)
#endif
  const char *const write_references = std::getenv("NSE_WRITE_REFERENCES");
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
  if(write_references != nullptr)
  {
    std::ofstream out(reference_path());
    REQUIRE(out.good());
    out << "# E1 depth dose: 1 MeV electron pencil beam into liquid water\n";
    out << "# columns: cell-front depth (cm) | mean deposit per history "
           "(MeV)\n";
    out.precision(17);
    for(std::size_t i = 0; i < kCells; ++i)
      out << i * kDx << " " << dep.deposited(i) << "\n";
  }

  std::ifstream in(reference_path());
  REQUIRE(in.good()); // missing reference = broken checkout (or first run:
                      // set NSE_WRITE_REFERENCES=1 to create it)
  std::string line;
  std::size_t i = 0;
  while(std::getline(in, line))
  {
    if(line.empty() || line[0] == '#')
      continue;
    std::istringstream ss(line);
    double depth = 0.0, dose = 0.0;
    REQUIRE((ss >> depth >> dose));
    REQUIRE(i < kCells);
    if(dose == 0.0)
      REQUIRE(dep.deposited(i) == 0.0);
    else
      REQUIRE_THAT(dep.deposited(i), WithinRel(dose, 1e-7));
    ++i;
  }
  REQUIRE(i == kCells);
}

TEST_CASE("W4: 511 keV line from a positron beam stopping in lead",
          "[electron][positron][committed]")
{
  const DataLibrary elib = electron_lib();
  const DataLibrary plib = photon_lib();
  Material pb = Material::from_atom_fractions("Pb", {{82, 1}}, 11.35);
  pb.bind(plib);
  pb.bind_electron(elib);

  geometry::SlabGeometry geo = geometry::SlabGeometry::stack({{&pb, 2.0}});
  physics::ProcessManager pm = physics::make_photon_processes();
  TypedBeam beam(transport::ParticleType::positron, 0.5, {0, 0, 0}, {1, 0, 0});

  // Photon spectrum in the slab: the annihilation line sits alone in its
  // bin; nothing can appear above it.
  const std::vector<double> edges = {0.001, 0.30, 0.505, 0.517, 0.60};
  tally::TrackLengthTally flux(2.0, edges);
  transport::Tallies tallies;
  tallies.flux = &flux;
  sim::Simulation simn(geo, pm, beam, {}, tallies, kSeed);
  simn.run(2000);

  const double line = flux.flux(2);      // [0.505, 0.517)
  const double above = flux.flux(3);     // (0.517, 0.60]
  const double continuum = flux.flux(1); // downscatter [0.30, 0.505)
  REQUIRE(line > 0.0);
  REQUIRE(above == 0.0);
  REQUIRE(line > 5.0 * continuum);
}

TEST_CASE("V5: determinism with electron/positron histories in the mix",
          "[electron][determinism][committed]")
{
  const DataLibrary elib = electron_lib();
  const DataLibrary plib = photon_lib();
  Material water =
      Material::from_atom_fractions("water", {{1, 2}, {8, 1}}, 1.0);
  water.bind(plib);
  water.bind_electron(elib);
  geometry::SlabGeometry geo = geometry::SlabGeometry::stack({{&water, 3.0}});
  physics::ProcessManager pm = physics::make_photon_processes();
  MixedTypeSource src(1.0, {0.5, 0, 0});

  // Per-history audit computed in isolation (the unit of work a thread
  // would own), then in shuffled order: bit-identical either way.
  auto history_audit = [&](std::uint64_t k) {
    random::Rng rng(kSeed, k);
    transport::Particle primary = src.emit(rng, k);
    transport::TransportLoop photon_loop(geo, pm, {}, {});
    transport::ElectronLoop electron_loop(geo, {}, {});
    transport::ParticleStack stack;
    stack.push(primary);
    transport::StepAudit hist;
    while(!stack.empty())
    {
      transport::Particle p = stack.pop();
      const transport::StepAudit a =
          p.type == transport::ParticleType::photon
              ? photon_loop.transport(p, rng, stack)
              : electron_loop.transport(p, rng, stack);
      hist.deposited += a.deposited;
      hist.escaped += a.escaped;
    }
    return hist;
  };

  constexpr std::uint64_t N = 600;
  std::vector<double> dep_a(N), dep_b(N);
  for(std::uint64_t k = 0; k < N; ++k)
    dep_a[k] = history_audit(k).deposited;
  for(std::uint64_t k = N; k-- > 0;)
    dep_b[k] = history_audit(k).deposited;
  for(std::uint64_t k = 0; k < N; ++k)
    REQUIRE(dep_a[k] == dep_b[k]);

  // And a full Simulation run repeats bit-for-bit.
  auto run_once = [&] {
    tally::EnergyDepositionTally dep(1);
    transport::Tallies tallies;
    tallies.deposition = &dep;
    sim::Simulation simn(geo, pm, src, {}, tallies, kSeed);
    const sim::RunResult r = simn.run(3000);
    return std::pair<double, double>(r.mean_deposited_energy, dep.deposited(0));
  };
  REQUIRE(run_once() == run_once());
}

#endif // NSE_TEST_DATA_DIR
