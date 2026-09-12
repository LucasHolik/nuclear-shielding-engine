// Phase 5 Step 5: cell importances + geometry splitting / roulette (D6/D7).
// Unit-level split arithmetic on a tiny fake geometry; exact weight/energy
// books for deterministic integer splits; ensemble balance for downward-
// crossing roulette; unbiasedness + FOM efficacy on a deep (~10 mfp)
// problem with the largest-score diagnostic kept sane.

#include "nse/data/data_library.hpp"
#include "nse/data/material.hpp"
#include "nse/geometry/csg.hpp"
#include "nse/geometry/csg_navigator.hpp"
#include "nse/geometry/slab_geometry.hpp"
#include "nse/physics/process_manager.hpp"
#include "nse/sim/simulation.hpp"
#include "nse/tally/surface_tally.hpp"
#include "nse/transport/particle.hpp"
#include "nse/transport/particle_stack.hpp"
#include "nse/transport/source.hpp"
#include "nse/transport/transport_loop.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <limits>
#include <numeric>
#include <random>
#include <stdexcept>
#include <vector>

using namespace nse;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using data::DataLibrary;
using data::Material;
using geometry::CsgGeometryBuilder;
using geometry::CsgNavigator;
using geometry::Shape;

#ifdef NSE_TEST_DATA_DIR
namespace
{
constexpr std::uint64_t kSeed = 0x5EED5011D5ull;

DataLibrary photon_lib()
{
  return DataLibrary::open(std::filesystem::path(NSE_TEST_DATA_DIR) /
                           "processed" / "photon.bin");
}

// Effectively transparent: mean free path ~1e13 cm, so nothing collides
// inside cm-scale test geometries — splits and roulette are the only
// events, and every particle's weighted energy must land in `escaped`.
Material near_vacuum()
{
  return Material::from_atom_fractions("thin H", {{1, 1.0}}, 1e-12);
}

// Two transparent boxes along +x; the pencil beam crosses one boundary.
CsgNavigator two_boxes(const Material &m)
{
  CsgGeometryBuilder b;
  b.add_cell(Shape::box({0, -50, -50}, {1, 50, 50}), &m);
  b.add_cell(Shape::box({1, -50, -50}, {2, 50, 50}), &m);
  return CsgNavigator(b.compile());
}
} // namespace

TEST_CASE("splitting arithmetic at a crossing (unit level)",
          "[transport][vr][importance][committed]")
{
  const DataLibrary lib = photon_lib();
  Material m = near_vacuum();
  m.bind(lib);
  const CsgNavigator nav = two_boxes(m);
  physics::ProcessManager pm = physics::make_photon_processes();

  auto cross_once = [&](std::vector<double> importances, std::uint64_t hist) {
    transport::LoopConfig cfg;
    cfg.vr.importances = std::move(importances);
    transport::TransportLoop loop(nav, pm, cfg, {});
    random::Rng rng(kSeed, hist);
    transport::ParticleStack stack;
    transport::Particle p;
    p.energy = 1.0;
    p.position = {0.5, 0.0, 0.0};
    p.direction = {1.0, 0.0, 0.0};
    const transport::StepAudit a = loop.transport(p, rng, stack);
    return std::pair{a, std::move(stack)};
  };

  SECTION("integer ratio 3: two copies of weight 1/3, exact books")
  {
    auto [audit, stack] = cross_once({1.0, 3.0}, 0);
    // The continuing particle escaped carrying w = 1/3.
    REQUIRE_THAT(audit.escaped, WithinRel(1.0 / 3.0, 1e-12));
    // Integer split: no VR residual to book — the audit term is zero.
    REQUIRE_THAT(audit.vr_delta, WithinAbs(0.0, 1e-12));
    REQUIRE(stack.size() == 2);
    double total = audit.escaped;
    random::Rng rng(kSeed, 1);
    transport::ParticleStack dummy;
    while(!stack.empty())
    {
      transport::Particle c = stack.pop();
      REQUIRE_THAT(c.weight, WithinRel(1.0 / 3.0, 1e-12));
      REQUIRE_THAT(c.energy, WithinRel(1.0, 1e-15));
      // Copies sit just inside the new cell, not on the boundary.
      REQUIRE(nav.find_cell(c.position) == 1);
      transport::LoopConfig cfg;
      cfg.vr.importances = {1.0, 3.0};
      transport::TransportLoop loop(nav, pm, cfg, {});
      total += loop.transport(c, rng, dummy).escaped;
    }
    // Deterministic integer split: weight * energy conserved EXACTLY.
    REQUIRE_THAT(total, WithinAbs(1.0, 1e-12));
  }

  SECTION("non-integer ratio 2.5: floor + Bernoulli, weight w/2.5 exactly")
  {
    const int kHistories = 2000;
    long copies = 0;
    for(int h = 0; h < kHistories; ++h)
    {
      auto [audit, stack] =
          cross_once({1.0, 2.5}, static_cast<std::uint64_t>(h));
      REQUIRE((stack.size() == 1 || stack.size() == 2)); // n in {2, 3}
      copies += static_cast<long>(stack.size());
      REQUIRE_THAT(audit.escaped, WithinRel(1.0 / 2.5, 1e-12));
      // The stochastic residual is booked into vr_delta, so the history's
      // books close exactly: source = (escaped later by the n particles)
      // - vr_delta = n * w/2.5 - (n * w/2.5 - w) = w.
      const double n_total = static_cast<double>(stack.size()) + 1.0;
      REQUIRE_THAT(audit.vr_delta, WithinAbs(n_total / 2.5 - 1.0, 1e-12));
      while(!stack.empty())
        REQUIRE_THAT(stack.pop().weight, WithinRel(1.0 / 2.5, 1e-12));
    }
    // E[copies per crossing] = 1.5 (n = 2 + Bernoulli(0.5) minus the
    // continuing particle); Bernoulli se = sqrt(0.25 / N).
    const double mean = static_cast<double>(copies) / kHistories;
    const double se = std::sqrt(0.25 / kHistories);
    REQUIRE_THAT(mean, WithinAbs(1.5, 4.0 * se));
  }

  SECTION("downward roulette books its delta: source = escaped - vr_delta")
  {
    for(std::uint64_t h = 0; h < 32; ++h)
    {
      auto [audit, stack] = cross_once({4.0, 1.0}, h);
      REQUIRE(stack.size() == 0);
      // Kill: escaped 0, vr_delta -1. Survive: escaped 4 (w = 1/0.25),
      // vr_delta +3. Either way the audit identity closes exactly.
      REQUIRE_THAT(audit.escaped - audit.vr_delta, WithinAbs(1.0, 1e-12));
    }
  }

  SECTION("importance validation: wrong size / non-positive values throw")
  {
    transport::LoopConfig cfg;
    cfg.vr.importances = {1.0}; // 2 cells
    REQUIRE_THROWS_AS(transport::TransportLoop(nav, pm, cfg, {}),
                      std::invalid_argument);
    cfg.vr.importances = {1.0, 0.0};
    REQUIRE_THROWS_AS(transport::TransportLoop(nav, pm, cfg, {}),
                      std::invalid_argument);
    cfg.vr.importances = {1.0, std::numeric_limits<double>::infinity()};
    REQUIRE_THROWS_AS(transport::TransportLoop(nav, pm, cfg, {}),
                      std::invalid_argument);
  }

  SECTION("unsupported jumps fail before splitting or roulette")
  {
    for(const auto &importances :
        std::vector<std::vector<double>>{{1.0, 1024.5},
                                         {1024.5, 1.0},
                                         {1.0, 1e12},
                                         {1e-300, 1e300},
                                         {1e300, 1e-300}})
    {
      transport::LoopConfig cfg;
      cfg.vr.importances = importances;
      const transport::TransportLoop loop(nav, pm, cfg, {});
      random::Rng rng(kSeed, 0);
      transport::ParticleStack stack;
      transport::Particle p;
      p.energy = 1.0;
      p.position = {0.5, 0.0, 0.0};
      p.direction = {1.0, 0.0, 0.0};
      REQUIRE_THROWS_AS(loop.transport(p, rng, stack), std::invalid_argument);
      CHECK(stack.empty());
      CHECK(p.weight == 1.0);
    }
  }

  SECTION("the maximum supported split remains exact")
  {
    auto [audit, stack] = cross_once({1.0, 1024.0}, 0);
    CHECK(stack.size() == 1023);
    CHECK(audit.escaped == 1.0 / 1024.0);
    CHECK(audit.vr_delta == 0.0);
  }
}

// NOTE: no semicolons in test names — Catch2's catch_discover_tests parses
// the JSON test listing through an unquoted CMake variable expansion, and
// newer CMakes list-split it at any ';', breaking test discovery.
TEST_CASE("integer-ratio splits keep the energy books exact and roulette "
          "balances in ensemble",
          "[transport][vr][importance][committed]")
{
  const DataLibrary lib = photon_lib();
  Material m = near_vacuum();
  m.bind(lib);
  physics::ProcessManager pm = physics::make_photon_processes();
  transport::PencilBeam beam(1.0, {0.1, 0, 0}, {1, 0, 0});

  SECTION("upward integer chain 1:2:4 conserves exactly per history")
  {
    CsgGeometryBuilder b;
    Material m2 = m, m3 = m; // distinct cells, same transparent stuff
    m2.bind(lib);
    m3.bind(lib);
    b.add_cell(Shape::box({0, -50, -50}, {1, 50, 50}), &m);
    b.add_cell(Shape::box({1, -50, -50}, {2, 50, 50}), &m2);
    b.add_cell(Shape::box({2, -50, -50}, {3, 50, 50}), &m3);
    const CsgNavigator nav(b.compile());

    transport::LoopConfig cfg;
    cfg.vr.importances = {1.0, 2.0, 4.0};
    transport::Tallies tallies;
    sim::Simulation simn(nav, pm, beam, cfg, tallies, kSeed);
    const sim::RunResult r = simn.run(500);
    // Every history: 1 -> 2 -> 4 copies, weights 1/2 then 1/4; all escape.
    // Deterministic, so the balance is exact, not statistical.
    REQUIRE_THAT(r.mean_escaped_energy, WithinAbs(1.0, 1e-12));
    REQUIRE_THAT(r.energy_balance_residual(), WithinAbs(0.0, 1e-12));
  }

  SECTION("downward crossing roulettes; expectation preserved")
  {
    const Material m2 = m;
    CsgGeometryBuilder b;
    b.add_cell(Shape::box({0, -50, -50}, {1, 50, 50}), &m);
    b.add_cell(Shape::box({1, -50, -50}, {2, 50, 50}), &m2);
    const CsgNavigator nav(b.compile());

    transport::LoopConfig cfg;
    cfg.vr.importances = {4.0, 1.0}; // ratio 0.25 across the boundary
    tally::SurfaceTally t;
    transport::Tallies tallies;
    tallies.transmission = &t;
    sim::Simulation simn(nav, pm, beam, cfg, tallies, kSeed);
    const std::uint64_t N = 20000;
    const sim::RunResult r = simn.run(N);

    // Survivors (p = 1/4) carry weight 4: transmission scores are {0, 4}
    // with mean 1 and variance 3.
    const double se = std::sqrt(3.0 / static_cast<double>(N));
    REQUIRE_THAT(t.transmission(), WithinAbs(1.0, 4.0 * se));
    REQUIRE_THAT(r.mean_escaped_energy, WithinAbs(1.0, 4.0 * se));
  }
}

TEST_CASE("V5 with splitting: a history is bit-identical in any order",
          "[transport][vr][importance][determinism][committed]")
{
  // Split copies ride the history's OWN RNG substream and drain inside the
  // history, so processing order still cannot matter — V5 survives the new
  // machinery. Same shuffle protocol as the Phase 4 V5 test, over a CSG
  // geometry with an active map.
  const DataLibrary lib = photon_lib();
  Material pb = Material::from_atom_fractions("Pb", {{82, 1.0}}, 11.35);
  pb.bind(lib);
  CsgGeometryBuilder b;
  b.add_cell(Shape::box({0, -50, -50}, {1, 50, 50}), &pb);
  b.add_cell(Shape::box({1, -50, -50}, {2, 50, 50}), &pb);
  b.add_cell(Shape::box({2, -50, -50}, {3, 50, 50}), &pb);
  const CsgNavigator nav(b.compile());
  physics::ProcessManager pm = physics::make_photon_processes();
  transport::PencilBeam beam(1.0, {0, 0, 0}, {1, 0, 0});
  transport::LoopConfig cfg;
  cfg.vr.implicit_capture = true;
  cfg.vr.roulette = true;
  cfg.vr.importances = {1.0, 2.0, 4.0};

  auto history_escaped = [&](std::uint64_t k) {
    random::Rng rng(kSeed, k);
    transport::Particle primary = beam.emit(rng, k);
    transport::TransportLoop loop(nav, pm, cfg, {});
    transport::ParticleStack stack;
    stack.push(primary);
    double escaped = 0.0;
    while(!stack.empty())
    {
      transport::Particle p = stack.pop();
      escaped += loop.transport(p, rng, stack).escaped;
    }
    return escaped;
  };

  constexpr std::uint64_t N = 2000;
  std::vector<double> in_order(N), shuffled(N);
  for(std::uint64_t k = 0; k < N; ++k)
    in_order[k] = history_escaped(k);
  std::vector<std::uint64_t> order(N);
  std::iota(order.begin(), order.end(), 0);
  std::mt19937_64 shuffle_rng(999);
  std::shuffle(order.begin(), order.end(), shuffle_rng);
  for(std::uint64_t k : order)
    shuffled[k] = history_escaped(k);
  for(std::uint64_t k = 0; k < N; ++k)
    REQUIRE(in_order[k] == shuffled[k]);
}

TEST_CASE("importance map is unbiased and lifts the FOM on a deep problem",
          "[transport][vr][importance][validation][committed]")
{
  // ~10 mean free paths of lead at 1 MeV, split into 10 equal cells with a
  // factor-of-2 importance step per cell (the classic heuristic; here one
  // cell is ~1 mfp). Baseline: implicit capture + weight roulette — the
  // Phase 4 VR. Test: the same plus the importance map.
  const DataLibrary lib = photon_lib();
  Material pb = Material::from_atom_fractions("Pb", {{82, 1.0}}, 11.35);
  pb.bind(lib);
  const double E = 1.0;
  const double mu = pb.sigma_macro_total(E);
  const double total_thickness = 10.0 / mu; // exactly 10 mfp
  const int kCells = 10;

  std::vector<geometry::SlabGeometry::Slab> slabs(
      kCells, {&pb, total_thickness / kCells});
  const geometry::SlabGeometry geo = geometry::SlabGeometry::stack(slabs);
  physics::ProcessManager pm = physics::make_photon_processes();
  transport::PencilBeam beam(E, {0, 0, 0}, {1, 0, 0});

  auto run = [&](bool with_map, std::uint64_t n) {
    transport::LoopConfig cfg;
    cfg.vr.implicit_capture = true;
    cfg.vr.roulette = true;
    cfg.vr.roulette_weight = 1e-3;
    cfg.vr.roulette_survival = 0.5;
    if(with_map)
    {
      cfg.vr.importances.resize(kCells);
      for(int i = 0; i < kCells; ++i)
        cfg.vr.importances[static_cast<std::size_t>(i)] = std::pow(2.0, i);
    }
    tally::SurfaceTally t;
    transport::Tallies tallies;
    tallies.transmission = &t;
    sim::Simulation simn(geo, pm, beam, cfg, tallies, kSeed);
    const sim::RunResult r = simn.run(n);
    return std::pair{t, r};
  };

  const auto [t_base, r_base] = run(false, 40000);
  const auto [t_map, r_map] = run(true, 40000);

  const double m_b = t_base.transmission();
  const double m_m = t_map.transmission();
  const double se_b = t_base.results().std_error();
  const double se_m = t_map.results().std_error();
  const double fom_b = t_base.results().figure_of_merit(r_base.seconds);
  const double fom_m = t_map.results().figure_of_merit(r_map.seconds);
  INFO("baseline T=" << m_b << " R=" << t_base.relative_error()
                     << " FOM=" << fom_b << "; map T=" << m_m
                     << " R=" << t_map.relative_error() << " FOM=" << fom_m);

  // UNBIASEDNESS: the two estimates agree within combined error bars.
  REQUIRE(m_b > 0.0);
  REQUIRE(m_m > 0.0);
  const double combined = std::sqrt(se_b * se_b + se_m * se_m);
  REQUIRE_THAT(m_m, WithinAbs(m_b, 4.0 * combined));

  // EFFICACY: the population is held up with depth instead of decaying, so
  // the relative error drops decisively at equal histories, and the FOM
  // (which charges for the extra tracking work) still rises by a healthy
  // factor. Generous margins + fixed seed keep CI stable.
  REQUIRE(t_map.relative_error() < 0.5 * t_base.relative_error());
  REQUIRE(fom_m > 1.5 * fom_b);

  // The docs' overdone-VR tripwire: no single history dominates the score.
  // The comparison is against the TOTAL scored weight, which is what the
  // accumulator's mean times its history count is (there is no sum() -
  // moment_accumulator.hpp says why).
  const auto &acc = t_map.results();
  REQUIRE(acc.max_score() <
          0.02 * acc.mean() * static_cast<double>(acc.count()));
}

#endif // NSE_TEST_DATA_DIR
