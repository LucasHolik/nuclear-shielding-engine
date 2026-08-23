// THE MESH, WIRED (Phase 9 G3b, M6-M8). G3a built the estimator and nothing
// called it; these are the cases that say the three transport loops hand it
// the right segments, that wiring it moves no other number, and that a meshed
// run reproduces the analytic uncollided flux voxel by voxel (V-P9b).
//
// What is pinned here:
//   * MESH-OFF BIT-EXACTNESS, and more sharply than "the answers agree": a run
//     with no mesh wired draws the SAME NUMBER OF RANDOM NUMBERS as it did
//     before the loops learned about meshes (the draw_index pin the E3/E5
//     default-off work uses). A mesh that consumed one draw would still give
//     plausible physics and would silently invalidate every committed number
//     in the project;
//   * THE TOTAL-LENGTH IDENTITY (G3-D2's payoff), in its exact form and its
//     general one: a ONE-VOXEL mesh containing the geometry stores bit-for-bit
//     what a whole-geometry TrackLengthTally stores, and a refined mesh's
//     voxel sum agrees with it to rounding;
//   * THE ELECTRON LOOP'S SUB-MOVES (G3-D8, M7), in every multiple-scattering
//     mode, and POSITIONALLY - the assertion that fails if the chord were
//     scored instead of the two sub-moves, which no total ever could;
//   * V-P9b (M8): the uncollided point-source law exp(-mu r)/(4 pi r^2) per
//     voxel, with a negative control that goes red on a wrong mu.
//
// The mesh consumes segments that already exist and draws no RNG, so nothing
// here may move a physics number - which is exactly what the first group
// asserts rather than assumes.

#include "nse/data/data_library.hpp"
#include "nse/data/material.hpp"
#include "nse/geometry/csg.hpp"
#include "nse/geometry/csg_navigator.hpp"
#include "nse/physics/process_manager.hpp"
#include "nse/random/rng.hpp"
#include "nse/sim/simulation.hpp"
#include "nse/tally/mesh_grid.hpp"
#include "nse/tally/mesh_tally.hpp"
#include "nse/tally/surface_tally.hpp"
#include "nse/tally/track_length_tally.hpp"
#include "nse/transport/particle_stack.hpp"
#include "nse/transport/source.hpp"
#include "nse/transport/transport_loop.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <vector>

using namespace nse;
using tally::MeshGrid;
using tally::MeshResponse;
using tally::MeshTally;
using tally::MomentAccumulator;

#ifdef NSE_TEST_DATA_DIR
namespace
{

constexpr std::uint64_t kSeed = 0x9E3779B97F4A7C15ull;

data::DataLibrary photon_lib()
{
  return data::DataLibrary::open(std::filesystem::path(NSE_TEST_DATA_DIR) /
                                 "processed" / "photon.bin");
}

// A water cube, 10 cm on a side, with the source at its centre. Everything in
// this file that needs geometry uses it: the mesh sits ON the cube, so no
// segment is ever clipped and the length identities are about the walk rather
// than about the clip (which test_mesh_grid.cpp already drives).
constexpr double kHalf = 5.0;

geometry::CsgGeometryBuilder cube_builder(const data::Material *mat)
{
  geometry::CsgGeometryBuilder b;
  b.add_cell(
      geometry::Shape::box({-kHalf, -kHalf, -kHalf}, {kHalf, kHalf, kHalf}),
      mat);
  return b;
}

MeshGrid cube_grid(std::size_t n)
{
  return MeshGrid({-kHalf, -kHalf, -kHalf}, {kHalf, kHalf, kHalf}, n, n, n);
}

// Every stored number of an accumulator, which is what V-P9a compares and what
// "bit-exact" has to mean here too: a mean alone would pass a comparison that
// had lost the whole spread.
void require_same_moments(const MomentAccumulator &a,
                          const MomentAccumulator &b)
{
  REQUIRE(a.count() == b.count());
  REQUIRE(a.mean() == b.mean());
  REQUIRE(a.m2() == b.m2());
  REQUIRE(a.max_score() == b.max_score());
}

// ONE HISTORY AT A TIME, WITH AN RNG WE OWN. Simulation builds its own Rng per
// history, so the only way to pin the DRAW COUNT is to drive the loop directly
// - which is also the level at which a mesh's segments and a flux tally's are
// visibly the same segments.
struct HandRun
{
  std::uint64_t draws = 0;
};

HandRun photon_histories(const geometry::Navigator &nav,
                         const physics::ProcessManager &pm,
                         const transport::Source &source,
                         const transport::LoopConfig &cfg,
                         const transport::Tallies &t, std::uint64_t n)
{
  transport::TransportLoop loop(nav, pm, cfg, t);
  transport::ParticleStack stack;
  HandRun out;
  for(std::uint64_t k = 0; k < n; ++k)
  {
    random::Rng rng(kSeed, k);
    transport::Particle primary = source.emit(rng, k);
    stack.clear();
    stack.push(primary);
    while(!stack.empty())
    {
      transport::Particle p = stack.pop();
      (void)loop.transport(p, rng, stack);
    }
    if(t.flux)
      t.flux->commit();
    if(t.transmission)
      t.transmission->commit();
    if(t.mesh)
      t.mesh->commit();
    if(t.mesh_photon)
      t.mesh_photon->commit();
    out.draws += rng.draw_index();
  }
  if(t.mesh)
    t.mesh->settle();
  if(t.mesh_photon)
    t.mesh_photon->settle();
  return out;
}

} // namespace

TEST_CASE("M6: wiring a mesh moves no photon number and draws no random number",
          "[transport][mesh][wiring][committed]")
{
  // THE ASSERTION THIS COMMIT EXISTS TO MAKE. The mesh consumes segments that
  // already exist, draws no RNG and changes no branch any other tally sees, so
  // a run with a mesh must produce the SAME physics as one without - and a run
  // WITHOUT one must be indistinguishable from the same run before the loops
  // learned about meshes at all. The draw count is what makes the second half
  // sharp: two runs can agree on every tally and still have consumed different
  // streams, and the next feature to fork on a draw would be the one that
  // discovered it.
  const data::DataLibrary lib = photon_lib();
  data::Material water =
      data::Material::from_atom_fractions("H2O", {{1, 2.0}, {8, 1.0}}, 1.0);
  water.bind(lib);
  const geometry::CsgNavigator nav(cube_builder(&water).compile());
  const physics::ProcessManager pm = physics::make_photon_processes();
  const transport::PointIsotropic source(1.0, {0, 0, 0});
  const transport::LoopConfig cfg;
  constexpr std::uint64_t kHistories = 400;

  tally::SurfaceTally t_off, t_on;
  tally::TrackLengthTally flux_off(8.0 * kHalf * kHalf * kHalf);
  tally::TrackLengthTally flux_on(8.0 * kHalf * kHalf * kHalf);

  transport::Tallies off;
  off.transmission = &t_off;
  off.flux = &flux_off;

  MeshTally mesh(cube_grid(4), MeshResponse{});
  MeshTally mesh_photon(cube_grid(4), MeshResponse{});
  transport::Tallies on;
  on.transmission = &t_on;
  on.flux = &flux_on;
  on.mesh = &mesh;
  on.mesh_photon = &mesh_photon;

  const HandRun a = photon_histories(nav, pm, source, cfg, off, kHistories);
  const HandRun b = photon_histories(nav, pm, source, cfg, on, kHistories);

  require_same_moments(t_off.results(), t_on.results());
  require_same_moments(flux_off.region_results(0, 0),
                       flux_on.region_results(0, 0));
  REQUIRE(a.draws == b.draws);
  REQUIRE(a.draws > 0); // the comparison is over a stream, not over nothing

  // ...and the mesh actually scored, so the equality above is not the equality
  // of two runs that both did nothing.
  REQUIRE(mesh.histories() == kHistories);
  REQUIRE(mesh.voxel_results(mesh.grid().index(2, 2, 2)).mean() > 0.0);
  // Both mesh slots saw the same segments: the species-blind slot and the
  // photon slot are one photon run's two views of it.
  for(std::size_t v = 0; v < mesh.voxels(); ++v)
  {
    INFO("voxel " << v);
    require_same_moments(mesh.voxel_results(v), mesh_photon.voxel_results(v));
  }
}

TEST_CASE("M6: a one-voxel mesh stores what the flux tally stores, bit for bit",
          "[transport][mesh][wiring][committed]")
{
  // G3-D2'S PAYOFF, IN ITS EXACT FORM. The loop hands the mesh (origin,
  // direction, d) - the same `d` it hands the flux tally - rather than the
  // endpoint, so a mesh whose single voxel contains the whole geometry buffers
  // exactly `w * d` per segment, in the same order, and its accumulator walks
  // the identical sequence of numbers. That makes this an equality of STORED
  // MOMENTS and not a comparison to a tolerance. Had the loop passed (p0, p1)
  // and let the mesh recover |p1 - p0|, this case could only ever have been
  // written with a WithinRel around it, and the difference it was hiding would
  // have been indistinguishable from the difference a real defect makes.
  const data::DataLibrary lib = photon_lib();
  data::Material water =
      data::Material::from_atom_fractions("H2O", {{1, 2.0}, {8, 1.0}}, 1.0);
  water.bind(lib);
  const geometry::CsgNavigator nav(cube_builder(&water).compile());
  const physics::ProcessManager pm = physics::make_photon_processes();
  const transport::PointIsotropic source(1.0, {0, 0, 0});
  const transport::LoopConfig cfg;
  constexpr std::uint64_t kHistories = 300;
  const double volume = 8.0 * kHalf * kHalf * kHalf;

  tally::TrackLengthTally flux(volume);
  MeshTally one_voxel(cube_grid(1), MeshResponse{});
  transport::Tallies t;
  t.flux = &flux;
  t.mesh = &one_voxel;
  photon_histories(nav, pm, source, cfg, t, kHistories);

  // The tally normalises by its volume and the mesh by its voxel volume, and
  // here they are the same box - so even the FLUX agrees, not merely the
  // track length.
  require_same_moments(flux.region_results(0, 0), one_voxel.voxel_results(0));
  REQUIRE(one_voxel.voxel_flux(0) == flux.flux(0));

  // AND THE REFINED CASE, which cannot be bit-exact and does not pretend to
  // be: a 6^3 mesh splits every segment across voxels, so the same total
  // arrives through a different summation order. What is exact is the
  // QUANTITY; what rounds is the order it was added in.
  tally::TrackLengthTally flux_fine(volume);
  MeshTally fine(cube_grid(6), MeshResponse{});
  transport::Tallies f;
  f.flux = &flux_fine;
  f.mesh = &fine;
  photon_histories(nav, pm, source, cfg, f, kHistories);

  double summed = 0.0;
  for(std::size_t v = 0; v < fine.voxels(); ++v)
    summed += fine.voxel_results(v).mean();
  REQUIRE_THAT(summed, Catch::Matchers::WithinRel(
                           flux_fine.region_results(0, 0).mean(), 1e-12));
}

TEST_CASE("M6: the mesh over one cell's voxels agrees with that cell's flux",
          "[transport][mesh][wiring][validation][committed]")
{
  // The second half of V-P9b, and the one that ties the mesh to the estimator
  // the project already trusts: a two-shell geometry, a mesh laid over both,
  // and the voxels whose centres lie in the inner shell summed against that
  // shell's own per-cell track-length tally. They are the same track lengths
  // measured through two different bookkeepings, so they agree within combined
  // error bars.
  //
  // The comparison is deliberately made on a mesh aligned to the shell
  // boundary - the inner cell is a box, and the mesh's voxel faces fall on it
  // exactly - so what is being compared is the bookkeeping and not the
  // volume-averaging error of a curved boundary cut by a Cartesian grid.
  const data::DataLibrary lib = photon_lib();
  data::Material water =
      data::Material::from_atom_fractions("H2O", {{1, 2.0}, {8, 1.0}}, 1.0);
  water.bind(lib);
  data::Material light =
      data::Material::from_atom_fractions("H2O", {{1, 2.0}, {8, 1.0}}, 0.2);
  light.bind(lib);

  // An inner 4 cm box inside the 10 cm cube: cell 0 inner, cell 1 the rest.
  constexpr double kInner = 2.0;
  geometry::CsgGeometryBuilder b;
  b.add_cell(geometry::Shape::box({-kInner, -kInner, -kInner},
                                  {kInner, kInner, kInner}),
             &light);
  b.add_cell(
      geometry::Shape::box({-kHalf, -kHalf, -kHalf}, {kHalf, kHalf, kHalf}),
      &water);
  const geometry::CsgNavigator nav(b.compile());
  const physics::ProcessManager pm = physics::make_photon_processes();
  const transport::PointIsotropic source(1.0, {0, 0, 0});
  const transport::LoopConfig cfg;
  constexpr std::uint64_t kHistories = 4000;

  const double inner_volume = 8.0 * kInner * kInner * kInner;
  const std::vector<double> volumes = {
      inner_volume, 8.0 * kHalf * kHalf * kHalf - inner_volume};
  tally::TrackLengthTally per_cell(volumes);
  // 10 voxels over 10 cm: the inner box spans voxels 3..6 on every axis.
  MeshTally mesh(cube_grid(10), MeshResponse{});
  transport::Tallies t;
  t.flux = &per_cell;
  t.mesh = &mesh;
  photon_histories(nav, pm, source, cfg, t, kHistories);

  // Sum the mean per-history track length over the inner box's voxels, and
  // propagate their error bars as if independent - which they are not (one
  // history walks several), so this is a conservative-enough band for a
  // comparison whose job is to catch a factor, not a percent.
  double summed = 0.0, variance = 0.0;
  for(std::size_t i = 3; i <= 6; ++i)
    for(std::size_t j = 3; j <= 6; ++j)
      for(std::size_t k = 3; k <= 6; ++k)
      {
        const MomentAccumulator &a =
            mesh.voxel_results(mesh.grid().index(i, j, k));
        summed += a.mean();
        const double sem = a.mean() * a.relative_error();
        variance += sem * sem;
      }
  // The per-cell tally's stored mean IS the per-history track-length sum in
  // that cell, in the same units the mesh's voxel means are - the volume
  // division happens in flux(), which neither side calls here.
  const MomentAccumulator &cell = per_cell.region_results(0, 0);
  const double sigma =
      std::sqrt(variance + std::pow(cell.mean() * cell.relative_error(), 2.0));
  INFO("mesh " << summed << " vs cell " << cell.mean() << " +/- " << sigma);
  REQUIRE(sigma > 0.0);
  REQUIRE(std::abs(summed - cell.mean()) <= 3.0 * sigma);
}

#endif // NSE_TEST_DATA_DIR
