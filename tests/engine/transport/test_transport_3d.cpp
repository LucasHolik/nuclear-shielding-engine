// Phase 5 Step 4: photon MC in 3D — validation before features. No new
// physics: the existing loop runs over the CsgNavigator and must reproduce
// (a) the Phase 4 slab results through CSG boxes (slab equivalence), (b)
// closed-form 3D anchors (point source in homogeneous and two-shell
// spheres), (c) the analytic uncollided flux in a thin detector shell via
// the per-cell track-length tally (D8), with the V4 energy audit and V5
// same-seed determinism intact over a CSG geometry.

#include "nse/data/data_library.hpp"
#include "nse/data/material.hpp"
#include "nse/data/relaxation_data.hpp"
#include "nse/geometry/csg.hpp"
#include "nse/geometry/csg_navigator.hpp"
#include "nse/geometry/slab_geometry.hpp"
#include "nse/physics/process_manager.hpp"
#include "nse/sim/simulation.hpp"
#include "nse/tally/dose.hpp"
#include "nse/tally/energy_deposition_tally.hpp"
#include "nse/tally/surface_tally.hpp"
#include "nse/tally/track_length_tally.hpp"
#include "nse/transport/source.hpp"
#include "nse/transport/transport_loop.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <filesystem>
#include <numbers>
#include <vector>

using namespace nse;
using Catch::Matchers::WithinAbs;
using core::Vec3;
using data::DataLibrary;
using data::Material;
using geometry::Axis;
using geometry::CsgGeometryBuilder;
using geometry::CsgNavigator;
using geometry::Shape;

#ifdef NSE_TEST_DATA_DIR
namespace
{
constexpr std::uint64_t kSeed = 0x3D5EED2026ull;

DataLibrary photon_lib()
{
  return DataLibrary::open(std::filesystem::path(NSE_TEST_DATA_DIR) /
                           "processed" / "photon.bin");
}

Material water()
{
  return Material::from_atom_fractions("H2O", {{1, 2.0}, {8, 1.0}}, 1.0);
}
Material lead()
{
  return Material::from_atom_fractions("Pb", {{82, 1.0}}, 11.35);
}
Material aluminium()
{
  return Material::from_atom_fractions("Al", {{13, 1.0}}, 2.70);
}
// A thin gas for detector shells: negligible but nonzero attenuation.
Material air()
{
  return Material::from_atom_fractions("air", {{7, 0.79}, {8, 0.21}}, 1.205e-3);
}
} // namespace

TEST_CASE("slab equivalence: the Phase 4 stack rebuilt as CSG boxes",
          "[transport][geometry][3d][validation][committed]")
{
  const DataLibrary lib = photon_lib();
  Material w = water(), pb = lead(), al = aluminium();
  w.bind(lib);
  pb.bind(lib);
  al.bind(lib);

  // The multi-slab stack: water 4 | lead 1 | aluminium 2 along +x.
  const double t_w = 4.0, t_pb = 1.0, t_al = 2.0;
  geometry::SlabGeometry slab =
      geometry::SlabGeometry::stack({{&w, t_w}, {&pb, t_pb}, {&al, t_al}});

  // The same stack as CSG boxes, wide in y/z so side leakage is negligible.
  const double kWide = 1000.0;
  CsgGeometryBuilder b;
  b.add_cell(Shape::box({0, -kWide, -kWide}, {t_w, kWide, kWide}), &w);
  b.add_cell(Shape::box({t_w, -kWide, -kWide}, {t_w + t_pb, kWide, kWide}),
             &pb);
  b.add_cell(Shape::box({t_w + t_pb, -kWide, -kWide},
                        {t_w + t_pb + t_al, kWide, kWide}),
             &al);
  const CsgNavigator csg(b.compile());

  const double E = 1.0;
  transport::PencilBeam beam(E, {0, 0, 0}, {1, 0, 0});

  auto transmission = [&](const geometry::Navigator &nav, bool terminal,
                          std::uint64_t n) {
    tally::SurfaceTally t;
    transport::LoopConfig cfg;
    cfg.terminal_collisions = terminal;
    physics::ProcessManager pm =
        terminal ? physics::make_photon_processes_without_coherent()
                 : physics::make_photon_processes();
    transport::Tallies tallies;
    tallies.transmission = &t;
    sim::Simulation simn(nav, pm, beam, cfg, tallies, kSeed);
    simn.run(n);
    return std::pair{t.transmission(), t.results().std_error()};
  };

  SECTION("scatter disabled: Beer-Lambert through the CSG path")
  {
    const std::uint64_t N = 400000;
    const double expected =
        std::exp(-(w.sigma_macro_total_without_coherent(E) * t_w +
                   pb.sigma_macro_total_without_coherent(E) * t_pb +
                   al.sigma_macro_total_without_coherent(E) * t_al));
    const auto [t_csg, se_csg] = transmission(csg, true, N);
    const auto [t_slab, se_slab] = transmission(slab, true, N);
    const double se =
        std::sqrt(expected * (1.0 - expected) / static_cast<double>(N));
    INFO("expected=" << expected << " csg=" << t_csg << " slab=" << t_slab);
    REQUIRE_THAT(t_csg, WithinAbs(expected, 4.0 * se + 1e-9));
    // Same seeds, same physics, same planes: the two geometries transport
    // identical trajectories, so the estimates agree far inside 1 sigma.
    REQUIRE_THAT(t_csg, WithinAbs(t_slab, 1.0 * (se_csg + se_slab) + 1e-9));
  }

  SECTION("full physics: CSG agrees with SlabGeometry within error bars")
  {
    const std::uint64_t N = 150000;
    const auto [t_csg, se_csg] = transmission(csg, false, N);
    const auto [t_slab, se_slab] = transmission(slab, false, N);
    const double combined = std::sqrt(se_csg * se_csg + se_slab * se_slab);
    INFO("csg=" << t_csg << " slab=" << t_slab << " se=" << combined);
    REQUIRE(t_csg > 0.0);
    REQUIRE_THAT(t_csg, WithinAbs(t_slab, 4.0 * combined));
  }
}

TEST_CASE("3D analytic sphere: point-source escape fractions",
          "[transport][geometry][3d][validation][committed]")
{
  const DataLibrary lib = photon_lib();
  Material w = water(), pb = lead();
  w.bind(lib);
  pb.bind(lib);
  const double E = 1.0;
  physics::ProcessManager pm =
      physics::make_photon_processes_without_coherent();
  transport::PointIsotropic src(E, {0, 0, 0});
  transport::LoopConfig cfg;
  cfg.terminal_collisions = true; // scatter disabled: closed-form answer

  auto escape_fraction = [&](const geometry::Navigator &nav, std::uint64_t n) {
    transport::Tallies tallies;
    sim::Simulation simn(nav, pm, src, cfg, tallies, kSeed);
    const sim::RunResult r = simn.run(n);
    // Terminal collisions: a photon either deposits E or escapes with E,
    // so the mean escaped energy / E is exactly the escape probability.
    return r.mean_escaped_energy / E;
  };

  const std::uint64_t N = 300000;

  SECTION("homogeneous sphere: e^(-mu R), a pure curved-boundary test")
  {
    const double R = 10.0;
    CsgGeometryBuilder b;
    b.add_cell(Shape::sphere({0, 0, 0}, R), &w);
    const CsgNavigator nav(b.compile());
    const double mu = w.sigma_macro_total_without_coherent(E);
    const double expected = std::exp(-mu * R);
    const double got = escape_fraction(nav, N);
    const double se =
        std::sqrt(expected * (1.0 - expected) / static_cast<double>(N));
    INFO("mu=" << mu << " expected=" << expected << " got=" << got);
    REQUIRE_THAT(got, WithinAbs(expected, 4.0 * se));
  }

  SECTION("two-shell sphere: water inside lead, curved interior boundary")
  {
    const double R1 = 5.0, R2 = 6.0;
    const auto inner = Shape::sphere({0, 0, 0}, R1);
    CsgGeometryBuilder b;
    b.add_cell(inner, &w);
    b.add_cell(Shape::difference_of(Shape::sphere({0, 0, 0}, R2), inner), &pb);
    const CsgNavigator nav(b.compile());
    const double mu1 = w.sigma_macro_total_without_coherent(E);
    const double mu2 = pb.sigma_macro_total_without_coherent(E);
    const double expected = std::exp(-mu1 * R1 - mu2 * (R2 - R1));
    const double got = escape_fraction(nav, N);
    const double se =
        std::sqrt(expected * (1.0 - expected) / static_cast<double>(N));
    INFO("expected=" << expected << " got=" << got);
    REQUIRE_THAT(got, WithinAbs(expected, 4.0 * se));
  }
}

TEST_CASE("per-cell track-length flux in a thin detector shell (D8)",
          "[transport][tally][3d][validation][committed]")
{
  const DataLibrary lib = photon_lib();
  Material w = water(), gas = air();
  w.bind(lib);
  gas.bind(lib);
  const double E = 1.0;
  const double R = 5.0, t = 1.0; // water ball + thin gas detector shell

  const auto ball = Shape::sphere({0, 0, 0}, R);
  CsgGeometryBuilder b;
  b.add_cell(ball, &w);
  b.add_cell(Shape::difference_of(Shape::sphere({0, 0, 0}, R + t), ball), &gas);
  const CsgNavigator nav(b.compile());

  const double pi = std::numbers::pi;
  const double v_ball = 4.0 / 3.0 * pi * R * R * R;
  const double v_shell =
      4.0 / 3.0 * pi * ((R + t) * (R + t) * (R + t)) - v_ball;
  tally::TrackLengthTally flux(std::vector<double>{v_ball, v_shell});

  physics::ProcessManager pm =
      physics::make_photon_processes_without_coherent();
  transport::PointIsotropic src(E, {0, 0, 0});
  transport::LoopConfig cfg;
  cfg.terminal_collisions = true; // uncollided flux: closed form
  transport::Tallies tallies;
  tallies.flux = &flux;
  sim::Simulation simn(nav, pm, src, cfg, tallies, kSeed);
  const std::uint64_t N = 300000;
  simn.run(N);

  // Analytic uncollided flux integrated over the shell: per source photon,
  // integral over the shell of e^(-tau(r)) / (4 pi r^2) dV
  //   = int_R^{R+t} exp(-mu_w R - mu_g (r - R)) dr
  //   = e^(-mu_w R) (1 - e^(-mu_g t)) / mu_g,
  // which equals the expected track length per history in the shell; the
  // tally reports it divided by the shell volume.
  const double mu_w = w.sigma_macro_total_without_coherent(E);
  const double mu_g = gas.sigma_macro_total_without_coherent(E);
  const double expected_tl =
      std::exp(-mu_w * R) * (1.0 - std::exp(-mu_g * t)) / mu_g;
  const double expected_flux = expected_tl / v_shell;

  const double got = flux.region_flux(1);
  const double se = flux.region_results(1).std_error() / v_shell;
  INFO("expected=" << expected_flux << " got=" << got << " se=" << se);
  REQUIRE_THAT(got, WithinAbs(expected_flux, 4.0 * se));
  // The ball region also scored (every history starts there).
  REQUIRE(flux.region_flux(0) > 0.0);
}

TEST_CASE("storage cask end to end: error-barred flux in the detector shell",
          "[transport][3d][cask][validation][committed]")
{
  // The cask smoke test (A5): the same nested-cylinder layout as the app
  // preset, built here from engine pieces (engine tests do not depend on
  // product presets). A 1 MeV point source in the cavity, full physics —
  // since Phase 6 the FULL photon cascade (fluorescence + annihilation) —
  // implicit capture + roulette + the outward importance map; the headline
  // is the track-length flux in the outermost air (detector) shell with a
  // usable error bar, now also reported as an absorbed dose (D6a).
  const DataLibrary lib = photon_lib();
  const DataLibrary relax_lib =
      DataLibrary::open(std::filesystem::path(NSE_TEST_DATA_DIR) /
                        "processed" / "relaxation.bin");
  const nse::data::RelaxationData relax(relax_lib);
  Material gas = air();
  Material steel =
      Material::from_weight_fractions("steel", {{6, 0.01}, {26, 0.99}}, 7.85);
  Material pb = lead();
  Material resin = Material::from_weight_fractions(
      "borated resin", {{1, 0.1365}, {5, 0.05}, {6, 0.8135}}, 0.95);
  gas.bind(lib);
  steel.bind(lib);
  pb.bind(lib);
  resin.bind(lib);

  // The preset's layout, with the 10 cm lead shield subdivided into four
  // 2.5 cm (~2 mfp) VR sub-shells — physically identical (same material,
  // same extents), but it lets the importance map follow the factor-of-2-
  // per-mfp heuristic instead of demanding one giant split at the lead
  // face. Importances: ~2 per mfp of shield crossed, rounded to powers
  // of 4 across the lead.
  struct Shell
  {
    const Material *mat;
    double r, hh, importance;
  };
  const Shell shells[] = {
      {&gas, 40.0, 90.0, 1.0},   // source cavity
      {&steel, 45.0, 95.0, 1.0}, // liner (~2.3 mfp)
      {&pb, 47.5, 97.5, 4.0},    // gamma shield, ~2 mfp per sub-shell
      {&pb, 50.0, 100.0, 16.0},
      {&pb, 52.5, 102.5, 64.0},
      {&pb, 55.0, 105.0, 256.0},
      {&resin, 70.0, 120.0, 512.0},  // neutron layer (photon-only for now)
      {&steel, 73.0, 123.0, 1024.0}, // outer shell
      {&gas, 100.0, 150.0, 2048.0},  // detector shell
  };

  CsgGeometryBuilder b;
  geometry::ShapeHandle previous;
  std::vector<double> volumes;
  std::vector<double> importances;
  double v_prev = 0.0;
  const double pi = std::numbers::pi;
  for(const Shell &s : shells)
  {
    auto cyl = Shape::cylinder(Axis::z, {0, 0, 0}, s.r, s.hh);
    b.add_cell(previous ? Shape::difference_of(cyl, previous) : cyl, s.mat);
    previous = std::move(cyl);
    const double v = pi * s.r * s.r * 2.0 * s.hh;
    volumes.push_back(v - v_prev);
    v_prev = v;
    importances.push_back(s.importance);
  }
  const CsgNavigator nav(b.compile());

  tally::TrackLengthTally flux(volumes);
  tally::EnergyDepositionTally dose(volumes.size());
  transport::PointIsotropic src(1.0, {0, 0, 0});
  transport::LoopConfig cfg;
  cfg.vr.implicit_capture = true;
  cfg.vr.roulette = true;
  cfg.vr.roulette_weight = 1e-3;
  cfg.vr.roulette_survival = 0.5;
  cfg.vr.importances = importances;
  transport::Tallies tallies;
  tallies.flux = &flux;
  tallies.deposition = &dose;
  physics::ProcessManager pm = physics::make_photon_processes(&relax);
  sim::Simulation simn(nav, pm, src, cfg, tallies, kSeed);
  const sim::RunResult r = simn.run(40000);

  const std::size_t det = volumes.size() - 1;
  INFO("detector flux=" << flux.region_flux(det)
                        << " R=" << flux.region_relative_error(det)
                        << " residual=" << r.energy_balance_residual());
  // Photons do get out through ~8 mfp of lead+steel, and the estimate is
  // usable: a real error bar well under the 10% trustworthiness rule.
  REQUIRE(flux.region_flux(det) > 0.0);
  REQUIRE(flux.region_relative_error(det) < 0.10);
  // Energy-deposition route (the dose headline) also carries an error bar,
  // and converts to an absorbed dose via the analytic shell mass (D6a).
  REQUIRE(dose.deposited(det) > 0.0);
  REQUIRE(std::isfinite(dose.relative_error(det)));
  const double mass_kg = volumes[det] * 1.205e-3 * 1e-3; // rho_air, g -> kg
  const double gray = tally::dose_gray_per_source_particle(
      dose.deposited(det), mass_kg);
  INFO("detector dose=" << gray << " Gy/source photon");
  REQUIRE(gray > 0.0);
  REQUIRE(std::isfinite(gray));
  // VR on: the books balance in ensemble, not per history.
  REQUIRE_THAT(r.energy_balance_residual(), WithinAbs(0.0, 5e-3));
}

TEST_CASE("V4/V5 over CSG: strict energy audit and same-seed determinism",
          "[transport][3d][validation][committed]")
{
  const DataLibrary lib = photon_lib();
  Material w = water(), pb = lead();
  w.bind(lib);
  pb.bind(lib);

  const auto inner = Shape::sphere({0, 0, 0}, 5.0);
  CsgGeometryBuilder b;
  b.add_cell(inner, &w);
  b.add_cell(Shape::difference_of(Shape::sphere({0, 0, 0}, 6.5), inner), &pb);
  const CsgNavigator nav(b.compile());

  physics::ProcessManager pm = physics::make_photon_processes();
  transport::PointIsotropic src(1.0, {0, 0, 0});
  transport::LoopConfig cfg; // analog: the Debug per-history assert runs

  auto run = [&](std::uint64_t seed) {
    tally::SurfaceTally t;
    transport::Tallies tallies;
    tallies.transmission = &t;
    sim::Simulation simn(nav, pm, src, cfg, tallies, seed);
    const sim::RunResult r = simn.run(30000);
    return std::pair{r, t.transmission()};
  };

  const auto [r1, t1] = run(kSeed);
  REQUIRE_THAT(r1.mean_source_energy, WithinAbs(1.0, 1e-12));
  REQUIRE_THAT(r1.energy_balance_residual(), WithinAbs(0.0, 1e-9));
  REQUIRE(r1.mean_deposited_energy > 0.0);
  REQUIRE(r1.mean_escaped_energy > 0.0);

  // Same seed => bit-identical results (per-history substreams; V5).
  const auto [r2, t2] = run(kSeed);
  REQUIRE(t1 == t2);
  REQUIRE(r1.mean_deposited_energy == r2.mean_deposited_energy);
  REQUIRE(r1.mean_escaped_energy == r2.mean_escaped_energy);
}

TEST_CASE("unclaimed space is vacuum: transport crosses voids and gaps",
          "[transport][geometry][3d][voids][committed]")
{
  // Unclaimed regions map to kOutside, but they are VACUUM, not escape: a
  // particle crossing into one must fly straight through and re-enter the
  // geometry on the far side, escaping only when nothing lies ahead. Each
  // section is a Beer-Lambert anchor whose analytic answer counts material
  // on BOTH sides of an unclaimed region — a loop that killed the particle
  // at the void (the pre-fix behaviour) sees only the near side and fails
  // decisively.
  const DataLibrary lib = photon_lib();
  Material pb = lead();
  pb.bind(lib);

  const double E = 1.0;
  const double mu = pb.sigma_macro_total_without_coherent(E);
  physics::ProcessManager pm =
      physics::make_photon_processes_without_coherent();
  transport::LoopConfig cfg;
  cfg.terminal_collisions = true; // Beer-Lambert: only uncollided photons exit

  auto transmission_through = [&](const geometry::Navigator &nav,
                                  const Vec3 &origin, std::uint64_t n) {
    transport::PencilBeam beam(E, origin, {1, 0, 0});
    tally::SurfaceTally t;
    transport::Tallies tallies;
    tallies.transmission = &t;
    sim::Simulation simn(nav, pm, beam, cfg, tallies, kSeed);
    const sim::RunResult r = simn.run(n);
    return std::pair{t.transmission(), r};
  };

  const double kWide = 1000.0;

  SECTION("gap between cells: Beer-Lambert sees both slabs")
  {
    // Two 1 cm lead slabs separated by a 3 cm unclaimed gap.
    const double t1 = 1.0, t2 = 1.0, gap = 3.0;
    CsgGeometryBuilder b;
    b.add_cell(Shape::box({0, -kWide, -kWide}, {t1, kWide, kWide}), &pb);
    b.add_cell(
        Shape::box({t1 + gap, -kWide, -kWide}, {t1 + gap + t2, kWide, kWide}),
        &pb);
    const CsgNavigator nav(b.compile());

    const std::uint64_t N = 100000;
    const double expected = std::exp(-mu * (t1 + t2));
    const double se =
        std::sqrt(expected * (1.0 - expected) / static_cast<double>(N));
    const auto [T, r] = transmission_through(nav, {0, 0, 0}, N);
    REQUIRE_THAT(T, WithinAbs(expected, 4.0 * se));
    // The gap neither absorbs nor scores: escaped energy = transmitted.
    REQUIRE_THAT(r.mean_escaped_energy, WithinAbs(expected * E, 4.0 * se * E));
  }

  SECTION("interior cavity via Difference: the void does not absorb")
  {
    // A 4 cm lead box with an unclaimed spherical cavity (radius 1) on the
    // beam axis: material path = 4 - 2 cm.
    CsgGeometryBuilder b;
    b.add_cell(Shape::difference_of(
                   Shape::box({0, -kWide, -kWide}, {4.0, kWide, kWide}),
                   Shape::sphere({2.0, 0, 0}, 1.0)),
               &pb);
    const CsgNavigator nav(b.compile());

    const std::uint64_t N = 100000;
    const double expected = std::exp(-mu * 2.0);
    const double se =
        std::sqrt(expected * (1.0 - expected) / static_cast<double>(N));
    const auto [T, r] = transmission_through(nav, {0, 0, 0}, N);
    REQUIRE_THAT(T, WithinAbs(expected, 4.0 * se));
    REQUIRE_THAT(r.mean_escaped_energy, WithinAbs(expected * E, 4.0 * se * E));
  }

  SECTION("born in vacuum ahead of the geometry: flies in, books balance")
  {
    // Source 5 cm before a single 1 cm slab. Born-outside used to discard
    // the history (breaking the energy books); it must transport normally.
    CsgGeometryBuilder b;
    b.add_cell(Shape::box({0, -kWide, -kWide}, {1.0, kWide, kWide}), &pb);
    const CsgNavigator nav(b.compile());

    const std::uint64_t N = 100000;
    const double expected = std::exp(-mu * 1.0);
    const double se =
        std::sqrt(expected * (1.0 - expected) / static_cast<double>(N));
    const auto [T, r] = transmission_through(nav, {-5.0, 0, 0}, N);
    REQUIRE_THAT(T, WithinAbs(expected, 4.0 * se));
    REQUIRE_THAT(r.energy_balance_residual(), WithinAbs(0.0, 1e-12));
  }
}

#endif // NSE_TEST_DATA_DIR
