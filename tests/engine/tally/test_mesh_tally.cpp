// MeshTally (plan G3 M4, G3-D1's composition): the two modes, the response,
// the cap, the flux normalisation and the tally-level merge chain.
//
// The geometry has its own file and the bookkeeping has its own file, so this
// one drives what is LEFT: a wrong mode or a wrong normalisation. Everything
// here runs on synthetic segments with no transport anywhere.

#include "nse/tally/dose.hpp"
#include "nse/tally/mesh_tally.hpp"

#include "flux_to_dose_fixture.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

using Catch::Matchers::WithinRel;
using nse::core::Vec3;
using nse::tally::kDefaultMeshAccumulatorCap;
using nse::tally::MeshGrid;
using nse::tally::MeshMode;
using nse::tally::MeshResponse;
using nse::tally::MeshTally;
using nse::test::ambient_dose_table;

namespace
{

// The 4 x 4 x 4 grid over the unit box: voxel edges are exactly 0.25 cm and
// the voxel volume exactly 0.015625 cm^3, so the analytic expectations below
// are exact rather than nearly so.
MeshGrid unit_grid() { return MeshGrid({0, 0, 0}, {1, 1, 1}, 4, 4, 4); }

const std::vector<double> kEdges = {0.05, 0.1, 0.3, 0.8, 1.5, 3.0, 8.0};

} // namespace

// ===========================================================================
// One known segment through a known grid, in both modes
// ===========================================================================

TEST_CASE("A mode-A mesh deposits known lengths in known voxels",
          "[tally][mesh]")
{
  MeshTally mesh(unit_grid(), MeshResponse{});
  REQUIRE(mesh.mode() == MeshMode::ResponseWeighted);
  REQUIRE(mesh.bins() == 1);
  REQUIRE(mesh.accumulators() == 64);

  // Along +x through the row (j, k) = (2, 1), weight 3: each of the four
  // voxels gets 0.25 cm * 3.
  mesh.score({0.0, 0.6, 0.3}, {1, 0, 0}, 1.0, 1.0, 3.0);
  REQUIRE(mesh.dirty());
  mesh.commit();
  REQUIRE_FALSE(mesh.dirty());
  mesh.settle();

  const MeshGrid &g = mesh.grid();
  for(std::size_t i = 0; i < 4; ++i)
  {
    INFO("i = " << i);
    REQUIRE_THAT(mesh.voxel_results(g.index(i, 2, 1)).mean(),
                 WithinRel(0.75, 1e-14));
  }
  // And nothing anywhere else - every other voxel is a genuine sample of zero.
  double elsewhere = 0.0;
  for(std::size_t v = 0; v < g.voxels(); ++v)
  {
    std::size_t i = 0, j = 0, k = 0;
    g.ijk(v, i, j, k);
    if(j != 2 || k != 1)
      elsewhere += mesh.voxel_results(v).mean();
    REQUIRE(mesh.voxel_results(v).count() == 1);
  }
  REQUIRE(elsewhere == 0.0);
}

TEST_CASE("A mode-B mesh deposits into the segment's energy bin",
          "[tally][mesh]")
{
  MeshTally mesh(unit_grid(), kEdges);
  REQUIRE(mesh.mode() == MeshMode::EnergyBinned);
  REQUIRE(mesh.bins() == 6);
  REQUIRE(mesh.accumulators() == 64 * 6);

  mesh.score({0.0, 0.6, 0.3}, {1, 0, 0}, 1.0, 1.0, 3.0); // bin 3: [0.8, 1.5)
  mesh.commit();
  mesh.settle();

  const MeshGrid &g = mesh.grid();
  for(std::size_t i = 0; i < 4; ++i)
  {
    const std::size_t v = g.index(i, 2, 1);
    REQUIRE_THAT(mesh.voxel_results(v, 3).mean(), WithinRel(0.75, 1e-14));
    for(std::size_t b = 0; b < 6; ++b)
      if(b != 3)
        REQUIRE(mesh.voxel_results(v, b).mean() == 0.0);
  }
}

TEST_CASE("A mesh scores nothing outside its response or its spectrum, and "
          "still opens the history",
          "[tally][mesh]")
{
  const MeshResponse response({0.5, 2.0}, {7.0});
  MeshTally mode_a(unit_grid(), response);
  MeshTally mode_b(unit_grid(), kEdges);

  // 10 MeV is above both grids.
  mode_a.score({0.0, 0.6, 0.3}, {1, 0, 0}, 1.0, 10.0, 1.0);
  mode_b.score({0.0, 0.6, 0.3}, {1, 0, 0}, 1.0, 10.0, 1.0);
  REQUIRE(mode_a.dirty());
  REQUIRE(mode_b.dirty());
  mode_a.commit();
  mode_b.commit();
  mode_a.settle();
  mode_b.settle();

  // The history counted - a segment out of range is a normal event, not a
  // non-event (G2-D5) - and it scored nothing.
  REQUIRE(mode_a.histories() == 1);
  REQUIRE(mode_b.histories() == 1);
  for(std::size_t v = 0; v < mode_a.voxels(); ++v)
  {
    REQUIRE(mode_a.voxel_results(v).count() == 1);
    REQUIRE(mode_a.voxel_results(v).mean() == 0.0);
  }

  // And a segment that missed the MESH does the same.
  MeshTally missed(unit_grid(), MeshResponse{});
  missed.score({-5.0, -5.0, -5.0}, {-1, 0, 0}, 1.0, 1.0, 1.0);
  REQUIRE(missed.dirty());
  missed.commit();
  missed.settle();
  REQUIRE(missed.histories() == 1);
  REQUIRE(missed.voxel_results(0).count() == 1);
}

TEST_CASE("A NaN energy is outside the spectrum in BOTH modes", "[tally][mesh]")
{
  // A NaN is out of range in the only sense the two modes can agree on, and
  // agreeing is the point: MeshResponse spells its range test negated and
  // returns 0 for a NaN, so if MeshTally's bin lookup let one through it would
  // land in the LAST bin - every comparison against a NaN is false, so
  // upper_bound walks off the end and the top-edge clamp catches it. Mode A
  // would then score nothing where mode B scored the top of the spectrum, and
  // V-P9c's voxel-by-voxel identity between the two would be false for that
  // segment. Driven at the tally, not at the private helper, because it is the
  // scored numbers that have to match.
  const double nan_E = std::numeric_limits<double>::quiet_NaN();
  const std::vector<double> edges = {0.5, 2.0, 8.0};
  const std::vector<double> coefficients = {3.0, 11.0};

  MeshTally mode_a(unit_grid(), MeshResponse(edges, coefficients));
  MeshTally mode_b(unit_grid(), edges);
  mode_a.score({0.0, 0.6, 0.3}, {1, 0, 0}, 1.0, nan_E, 1.0);
  mode_b.score({0.0, 0.6, 0.3}, {1, 0, 0}, 1.0, nan_E, 1.0);

  // Still a normal event: the history is open and it counts (G2-D5).
  REQUIRE(mode_a.dirty());
  REQUIRE(mode_b.dirty());
  mode_a.commit();
  mode_b.commit();
  mode_a.settle();
  mode_b.settle();
  REQUIRE(mode_a.histories() == 1);
  REQUIRE(mode_b.histories() == 1);

  for(std::size_t v = 0; v < mode_b.voxels(); ++v)
  {
    REQUIRE(mode_a.voxel_results(v).mean() == 0.0);
    // The TOP bin especially - that is where a NaN would have landed.
    for(std::size_t b = 0; b < mode_b.bins(); ++b)
      REQUIRE(mode_b.voxel_results(v, b).mean() == 0.0);
    REQUIRE(mode_b.voxel_results(v, mode_b.bins() - 1).mean() == 0.0);
  }

  // The infinities were never the risk (they compare true against an edge),
  // but they are the other two ends of the same test.
  MeshTally infinities(unit_grid(), edges);
  infinities.score({0.0, 0.6, 0.3}, {1, 0, 0}, 1.0,
                   std::numeric_limits<double>::infinity(), 1.0);
  infinities.score({0.0, 0.6, 0.3}, {1, 0, 0}, 1.0,
                   -std::numeric_limits<double>::infinity(), 1.0);
  infinities.commit();
  infinities.settle();
  for(std::size_t v = 0; v < infinities.voxels(); ++v)
    for(std::size_t b = 0; b < infinities.bins(); ++b)
      REQUIRE(infinities.voxel_results(v, b).mean() == 0.0);
}

// ===========================================================================
// Flux normalisation
// ===========================================================================

TEST_CASE("Mesh flux is mean per-history track length over voxel volume",
          "[tally][mesh]")
{
  // A uniform beam of unit weight straight down a column of voxels: each
  // voxel's flux must be (path length in it) / (voxel volume), analytically,
  // whatever the history count.
  MeshTally mesh(unit_grid(), MeshResponse{});
  const MeshGrid &g = mesh.grid();
  for(int h = 0; h < 10; ++h)
  {
    mesh.score({0.0, 0.6, 0.3}, {1, 0, 0}, 1.0, 1.0, 1.0);
    mesh.commit();
  }
  mesh.settle();

  const double expected = 0.25 / g.voxel_volume(); // 0.25 cm through 0.015625
  for(std::size_t i = 0; i < 4; ++i)
    REQUIRE_THAT(mesh.voxel_flux(g.index(i, 2, 1)), WithinRel(expected, 1e-14));
  REQUIRE_THAT(g.voxel_volume(), WithinRel(0.015625, 1e-15));

  // Every history scored the same, so the estimate is exact and R is zero.
  REQUIRE(mesh.voxel_relative_error(g.index(0, 2, 1)) == 0.0);
}

TEST_CASE("A mesh reports error bars, and a voxel nothing reached reads zero",
          "[tally][mesh]")
{
  MeshTally mesh(unit_grid(), MeshResponse{});
  const MeshGrid &g = mesh.grid();
  const std::size_t scored = g.index(0, 2, 1);

  // Two histories with different scores: a real spread, so a real error bar.
  mesh.score({0.0, 0.6, 0.3}, {1, 0, 0}, 0.1, 1.0, 1.0);
  mesh.commit();
  mesh.score({0.0, 0.6, 0.3}, {1, 0, 0}, 0.2, 1.0, 1.0);
  mesh.commit();
  mesh.settle();

  REQUIRE(mesh.voxel_results(scored).count() == 2);
  REQUIRE(mesh.voxel_relative_error(scored) > 0.0);
  REQUIRE_THAT(mesh.voxel_results(scored).mean(), WithinRel(0.15, 1e-14));
  REQUIRE(mesh.voxel_results(scored).max_score() == 0.2);

  // A voxel no history reached: mean 0 with R = 0, the accumulator's
  // documented all-zero answer (not the +inf a zero mean with a real spread
  // gives).
  const std::size_t untouched = g.index(3, 3, 3);
  REQUIRE(mesh.voxel_results(untouched).count() == 2);
  REQUIRE(mesh.voxel_results(untouched).mean() == 0.0);
  REQUIRE(mesh.voxel_relative_error(untouched) == 0.0);
}

// ===========================================================================
// V-P9c at the tally level: mode A with a built response == mode B folded
// ===========================================================================

TEST_CASE("A mode-A dose map equals a mode-B spectrum folded afterwards",
          "[tally][mesh]")
{
  // This is V-P9c without a run, and it is what makes the cheap dose map
  // trustworthy: the same segment stream into a mode-A tally carrying a
  // response built from the table, and into a mode-B tally folded afterwards
  // by fold_flux_to_dose, must agree voxel by voxel.
  MeshTally mode_a(unit_grid(), MeshResponse::from_flux_to_dose(
                                    kEdges, ambient_dose_table()));
  MeshTally mode_b(unit_grid(), kEdges);

  const Vec3 dirs[] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
  const double energies[] = {0.07, 0.2, 0.5, 1.0, 2.0, 5.0};
  int segment = 0;
  for(int history = 0; history < 7; ++history)
  {
    for(int s = 0; s < 9; ++s, ++segment)
    {
      const Vec3 origin{0.05 * static_cast<double>((segment * 3) % 17),
                        0.04 * static_cast<double>((segment * 5) % 23),
                        0.03 * static_cast<double>((segment * 7) % 29)};
      const Vec3 dir = dirs[static_cast<std::size_t>(segment % 3)];
      const double energy = energies[static_cast<std::size_t>(segment % 6)];
      const double weight = 0.3 + 0.1 * static_cast<double>(segment % 5);
      const double length = 0.2 + 0.05 * static_cast<double>(segment % 11);
      mode_a.score(origin, dir, length, energy, weight);
      mode_b.score(origin, dir, length, energy, weight);
    }
    mode_a.commit();
    mode_b.commit();
  }
  mode_a.settle();
  mode_b.settle();

  int non_zero = 0;
  for(std::size_t v = 0; v < mode_a.voxels(); ++v)
  {
    INFO("voxel " << v);
    const double a = mode_a.voxel_flux(v);
    const double b = nse::tally::fold_flux_to_dose(
        kEdges, mode_b.voxel_spectrum(v), ambient_dose_table());
    // To round-off: the two are the same sum grouped differently (mode A folds
    // per segment, mode B per bin at the end), so they agree in every digit
    // but the last few. What they must NOT do is differ by the curvature of
    // h(E) across a bin, which is what a continuous response would cost -
    // that would show up here at 1e-3, not 1e-13.
    REQUIRE_THAT(a, WithinRel(b, 1e-13));
    if(a > 0.0)
      ++non_zero;
  }
  // The identity is worthless over an all-zero mesh.
  REQUIRE(non_zero > 20);
}

TEST_CASE("V-P9c negative control: a CONTINUOUS response does NOT equal "
          "mode B",
          "[tally][mesh]")
{
  // THE CONTROL THE GATE ASKS FOR, and the reason G3-D5 makes the response a
  // step function rather than the table itself.
  //
  // The case above holds at 1e-13 and argues in a comment that a continuous
  // response would show at 1e-3. An argument in a comment is not a check: this
  // one DRIVES the rejected arrangement and requires it to fail. Mode A here
  // evaluates the dose coefficient at each segment's ACTUAL energy - which is
  // what handing a mode-A tally the continuous FluxToDoseTable would do - while
  // fold_flux_to_dose evaluates it once per bin at the bin's geometric
  // midpoint. The two differ by the CURVATURE of h(E) across a bin: a real
  // physical difference, not a rounding one.
  //
  // It is scored by hand rather than through a MeshTally because the estimator
  // has no continuous-response mode to ask for - which is the point. Nothing
  // in the engine can be put in this state; the control exists so that the
  // number the design avoids is a measured one.
  const nse::tally::FluxToDoseTable &table = ambient_dose_table();
  const MeshResponse stepped = MeshResponse::from_flux_to_dose(kEdges, table);
  MeshTally mode_b(unit_grid(), kEdges);

  const MeshGrid &g = mode_b.grid();
  std::vector<double> continuous(g.voxels(), 0.0); // the rejected arrangement
  std::vector<double> matching(g.voxels(), 0.0);   // the real one, by hand

  const Vec3 dirs[] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
  // ENERGIES OFF THE BIN MIDPOINTS ON PURPOSE: a segment scored exactly at
  // sqrt(lo*hi) would make the two arrangements agree by construction, and a
  // control that cannot fail is not one.
  const double energies[] = {0.07, 0.2, 0.5, 1.0, 2.0, 5.0};
  int segment = 0;
  for(int history = 0; history < 7; ++history)
  {
    for(int s = 0; s < 9; ++s, ++segment)
    {
      const Vec3 origin{0.05 * static_cast<double>((segment * 3) % 17),
                        0.04 * static_cast<double>((segment * 5) % 23),
                        0.03 * static_cast<double>((segment * 7) % 29)};
      const Vec3 dir = dirs[static_cast<std::size_t>(segment % 3)];
      const double energy = energies[static_cast<std::size_t>(segment % 6)];
      const double weight = 0.3 + 0.1 * static_cast<double>(segment % 5);
      const double length = 0.2 + 0.05 * static_cast<double>(segment % 11);
      mode_b.score(origin, dir, length, energy, weight);
      g.walk(origin, dir, length, [&](std::size_t v, double l) {
        continuous[v] += weight * l * table.coefficient(energy);
        matching[v] += weight * l * stepped.coefficient_for(energy);
      });
    }
    mode_b.commit();
  }
  mode_b.settle();

  const double per_history = 7.0 * g.voxel_volume();
  double worst_continuous = 0.0;
  double worst_matching = 0.0;
  int compared = 0;
  for(std::size_t v = 0; v < g.voxels(); ++v)
  {
    const double b =
        nse::tally::fold_flux_to_dose(kEdges, mode_b.voxel_spectrum(v), table);
    if(!(b > 0.0))
      continue;
    ++compared;
    worst_continuous = std::max(worst_continuous,
                                std::abs(continuous[v] / per_history - b) / b);
    worst_matching =
        std::max(worst_matching, std::abs(matching[v] / per_history - b) / b);
  }
  REQUIRE(compared > 20);

  // THE CONTROL GOES RED WHERE THE REAL ARRANGEMENT IS GREEN. Measured on
  // this fixture: the step function reproduces the fold to 3.5e-16, and the
  // continuous table misses it by 0.155 - FIFTEEN PER CENT, because the ICRU
  // photon coefficient's curvature across these bins is steep at the soft end.
  // The 1e-3 bound below is deliberately far looser than that: what it has to
  // survive is three libms disagreeing about pow() and log(), not the gap it
  // is measuring, and no rounding difference moves a number by two orders of
  // magnitude. A bias this large is still invisible on a heatmap, which is why
  // the identity is worth making exact rather than toleranced.
  INFO("continuous " << worst_continuous << ", stepped " << worst_matching);
  REQUIRE(worst_matching < 1e-13);
  REQUIRE(worst_continuous > 1e-3);
}

TEST_CASE("A mode-A mesh has no per-voxel spectrum to report", "[tally][mesh]")
{
  MeshTally mode_a(unit_grid(), MeshResponse{});
  mode_a.commit();
  mode_a.settle();
  REQUIRE_THROWS_AS(mode_a.voxel_spectrum(0), std::logic_error);
}

// ===========================================================================
// The cap (G3-D6)
// ===========================================================================

TEST_CASE("A mesh refuses to exceed its accumulator cap, and says what it "
          "would have cost",
          "[tally][mesh]")
{
  // 64^3 x 20 bins is the 5.2M case the plan sizes against: past the 2M
  // default, and an explicit opt-in rather than a silent 2.2 GiB of pool.
  std::vector<double> twenty_bins;
  for(int b = 0; b <= 20; ++b)
    twenty_bins.push_back(0.05 * (1.0 + static_cast<double>(b)));
  const MeshGrid big({0, 0, 0}, {1, 1, 1}, 64, 64, 64);

  REQUIRE_THROWS_AS(MeshTally(big, twenty_bins), std::invalid_argument);
  try
  {
    MeshTally refused(big, twenty_bins);
  }
  catch(const std::invalid_argument &e)
  {
    const std::string message = e.what();
    INFO(message);
    REQUIRE(message.find("5242880 accumulators") != std::string::npos);
    REQUIRE(message.find(std::to_string(kDefaultMeshAccumulatorCap)) !=
            std::string::npos);
    // BOTH numbers: the per-tally footprint and the pool multiple, because the
    // one a user needs is the second.
    REQUIRE(message.find("per tally") != std::string::npos);
    REQUIRE(message.find("pool slot") != std::string::npos);
    REQUIRE(message.find("8 threads") != std::string::npos);
  }

  // Raising it explicitly is allowed - that is what "opt-in" means. Built at
  // 8^3 x 20 so the case costs nothing.
  REQUIRE_NOTHROW(
      MeshTally(MeshGrid({0, 0, 0}, {1, 1, 1}, 8, 8, 8), twenty_bins, 20000));

  // A mode-A mesh past the cap is refused just as loudly.
  REQUIRE_THROWS_AS(
      MeshTally(MeshGrid({0, 0, 0}, {1, 1, 1}, 200, 200, 200), MeshResponse{}),
      std::invalid_argument);
  // And a cap of zero refuses everything, including a single voxel.
  REQUIRE_THROWS_AS(MeshTally(unit_grid(), MeshResponse{}, 0),
                    std::invalid_argument);
}

TEST_CASE("A mode-B mesh refuses an energy grid it cannot bin over",
          "[tally][mesh]")
{
  REQUIRE_THROWS_AS(MeshTally(unit_grid(), std::vector<double>{}),
                    std::invalid_argument);
  REQUIRE_THROWS_AS(MeshTally(unit_grid(), std::vector<double>{1.0}),
                    std::invalid_argument);
  REQUIRE_THROWS_AS(MeshTally(unit_grid(), std::vector<double>{2.0, 1.0}),
                    std::invalid_argument);
  REQUIRE_THROWS_AS(MeshTally(unit_grid(), std::vector<double>{1.0, 1.0}),
                    std::invalid_argument);
  REQUIRE_THROWS_AS(
      MeshTally(
          unit_grid(),
          std::vector<double>{1.0, std::numeric_limits<double>::infinity()}),
      std::invalid_argument);
}

// ===========================================================================
// The merge chain (G2-D3/G2-D4) at the tally level
// ===========================================================================

namespace
{

// One chunk of synthetic segments, scored and committed into `mesh`.
void score_chunk(MeshTally &mesh, int first_history, int histories)
{
  for(int h = first_history; h < first_history + histories; ++h)
  {
    const double t = 0.01 * static_cast<double>(h);
    mesh.score({0.0, 0.1 + t, 0.2 + t}, {1, 0, 0}, 0.6 + t, 1.0,
               1.0 + 0.25 * static_cast<double>(h % 4));
    mesh.score({0.3 + t, 0.0, 0.4}, {0, 1, 0}, 0.5, 1.0, 1.0);
    mesh.commit();
  }
}

} // namespace

TEST_CASE("A left fold of mesh partials equals the whole", "[tally][mesh]")
{
  MeshTally whole(unit_grid(), MeshResponse{});
  score_chunk(whole, 0, 4);
  score_chunk(whole, 4, 5);
  score_chunk(whole, 9, 3);
  whole.settle();

  MeshTally folded(unit_grid(), MeshResponse{});
  const int chunks[3][2] = {{0, 4}, {4, 5}, {9, 3}};
  for(const auto &chunk : chunks)
  {
    MeshTally partial = folded.clone_empty();
    REQUIRE(partial.same_shape_as(folded));
    REQUIRE(partial.histories() == 0);
    REQUIRE(partial.accumulator_cap() == folded.accumulator_cap());
    score_chunk(partial, chunk[0], chunk[1]);
    partial.settle();
    folded.merge(partial);
  }

  REQUIRE(folded.histories() == whole.histories());
  REQUIRE(folded.histories() == 12);
  int non_zero = 0;
  for(std::size_t v = 0; v < whole.voxels(); ++v)
  {
    INFO("voxel " << v);
    REQUIRE(folded.voxel_results(v).count() == whole.voxel_results(v).count());
    REQUIRE(folded.voxel_results(v).max_score() ==
            whole.voxel_results(v).max_score());
    REQUIRE_THAT(folded.voxel_results(v).mean(),
                 WithinRel(whole.voxel_results(v).mean(), 1e-13));
    REQUIRE_THAT(folded.voxel_results(v).m2(),
                 WithinRel(whole.voxel_results(v).m2(), 1e-12));
    if(whole.voxel_results(v).mean() > 0.0)
      ++non_zero;
  }
  REQUIRE(non_zero > 4);
}

TEST_CASE("A mesh merge refuses a mismatched shape, itself, a dirty tally and "
          "an unsettled source",
          "[tally][mesh]")
{
  MeshTally a(unit_grid(), MeshResponse{});
  a.commit();
  a.settle();

  // Grid, mode, response and edges each make a different shape.
  MeshTally other_grid(MeshGrid({0, 0, 0}, {1, 1, 1}, 4, 4, 5), MeshResponse{});
  MeshTally other_mode(unit_grid(), kEdges);
  MeshTally other_response(unit_grid(), MeshResponse({1.0, 2.0}, {1.0}));
  MeshTally other_edges(unit_grid(), std::vector<double>{0.05, 8.0});
  other_grid.settle();
  other_mode.settle();
  other_response.settle();
  other_edges.settle();

  REQUIRE_FALSE(a.same_shape_as(other_grid));
  REQUIRE_FALSE(a.same_shape_as(other_mode));
  REQUIRE_FALSE(a.same_shape_as(other_response));
  REQUIRE_FALSE(other_mode.same_shape_as(other_edges));
  REQUIRE_THROWS_AS(a.merge(other_grid), std::invalid_argument);
  REQUIRE_THROWS_AS(a.merge(other_mode), std::invalid_argument);
  REQUIRE_THROWS_AS(a.merge(other_response), std::invalid_argument);
  REQUIRE_THROWS_AS(other_mode.merge(other_edges), std::invalid_argument);

  // Merging with itself, before any of the above and whatever the state.
  REQUIRE_THROWS_AS(a.merge(a), std::invalid_argument);

  // A dirty destination, a dirty source, and an unsettled source.
  MeshTally clean(unit_grid(), MeshResponse{});
  clean.commit();
  clean.settle();
  MeshTally dirty(unit_grid(), MeshResponse{});
  dirty.score({0.0, 0.5, 0.5}, {1, 0, 0}, 0.5, 1.0, 1.0);
  REQUIRE_THROWS_AS(dirty.merge(clean), std::logic_error);
  REQUIRE_THROWS_AS(clean.merge(dirty), std::logic_error);
  REQUIRE_THROWS_AS(dirty.clear(), std::logic_error);

  MeshTally unsettled(unit_grid(), MeshResponse{});
  unsettled.score({0.0, 0.5, 0.5}, {1, 0, 0}, 0.5, 1.0, 1.0);
  unsettled.commit();
  REQUIRE_FALSE(unsettled.settled());
  REQUIRE_THROWS_AS(clean.merge(unsettled), std::logic_error);
  REQUIRE_THROWS_AS(unsettled.voxel_flux(0), std::logic_error);
  REQUIRE_THROWS_AS(unsettled.voxel_results(0), std::logic_error);
  REQUIRE_THROWS_AS(unsettled.voxel_relative_error(0), std::logic_error);
  unsettled.settle();
  REQUIRE_NOTHROW(clean.merge(unsettled));
}

TEST_CASE("A mesh reader refuses a voxel or a bin outside the mesh",
          "[tally][mesh]")
{
  MeshTally mesh(unit_grid(), kEdges);
  mesh.commit();
  mesh.settle();
  REQUIRE_NOTHROW(mesh.voxel_results(63, 5));
  REQUIRE_THROWS_AS(mesh.voxel_results(64, 0), std::out_of_range);
  REQUIRE_THROWS_AS(mesh.voxel_results(0, 6), std::out_of_range);
  REQUIRE_THROWS_AS(mesh.voxel_spectrum(64), std::out_of_range);
}

TEST_CASE("A cleared mesh is identical to a fresh one", "[tally][mesh]")
{
  MeshTally reused(unit_grid(), MeshResponse{});
  score_chunk(reused, 0, 6);
  reused.settle();
  reused.clear();
  REQUIRE(reused.histories() == 0);
  REQUIRE(reused.settled());

  MeshTally fresh(unit_grid(), MeshResponse{});
  score_chunk(reused, 20, 3);
  score_chunk(fresh, 20, 3);
  reused.settle();
  fresh.settle();

  for(std::size_t v = 0; v < fresh.voxels(); ++v)
  {
    INFO("voxel " << v);
    // Bit-exact: the same operations in the same order on the same state.
    REQUIRE(reused.voxel_results(v).count() == fresh.voxel_results(v).count());
    REQUIRE(reused.voxel_results(v).mean() == fresh.voxel_results(v).mean());
    REQUIRE(reused.voxel_results(v).m2() == fresh.voxel_results(v).m2());
    REQUIRE(reused.voxel_results(v).max_score() ==
            fresh.voxel_results(v).max_score());
  }
}
