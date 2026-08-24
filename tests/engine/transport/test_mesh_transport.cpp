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
//     scored instead of the two sub-moves, which no total ever could - and,
//     since the G3b second review, in every one of the SIX arms the move block
//     can take rather than only the one an unobstructed legacy step reaches;
//   * V-P9b (M8): the uncollided point-source law exp(-mu r)/(4 pi r^2) per
//     voxel, with a negative control that goes red on a wrong mu.
//
// The mesh consumes segments that already exist and draws no RNG, so nothing
// here may move a physics number - which is exactly what the first group
// asserts rather than assumes.

#include "nse/data/data_library.hpp"
#include "nse/data/electron_tables.hpp"
#include "nse/data/mapped_file.hpp"
#include "nse/data/material.hpp"
#include "nse/data/neutron_data.hpp"
#include "nse/geometry/csg.hpp"
#include "nse/geometry/csg_navigator.hpp"
#include "nse/physics/neutron_process_manager.hpp"
#include "nse/physics/process_manager.hpp"
#include "nse/random/rng.hpp"
#include "nse/sim/simulation.hpp"
#include "nse/tally/mesh_grid.hpp"
#include "nse/tally/mesh_tally.hpp"
#include "nse/tally/surface_tally.hpp"
#include "nse/tally/track_length_tally.hpp"
#include "nse/transport/electron_loop.hpp"
#include "nse/transport/neutron_loop.hpp"
#include "nse/transport/particle_stack.hpp"
#include "nse/transport/source.hpp"
#include "nse/transport/transport_loop.hpp"

#include "../data/nsdb_builder.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <numbers>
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

// What Simulation's commit_tallies() and settle_tallies() do, over the slots
// this file wires.
void commit_history(const transport::Tallies &t)
{
  if(t.flux)
    t.flux->commit();
  if(t.transmission)
    t.transmission->commit();
  if(t.mesh)
    t.mesh->commit();
  if(t.mesh_photon)
    t.mesh_photon->commit();
  if(t.mesh_neutron)
    t.mesh_neutron->commit();
  if(t.mesh_electron)
    t.mesh_electron->commit();
}

void settle_run(const transport::Tallies &t)
{
  if(t.mesh)
    t.mesh->settle();
  if(t.mesh_photon)
    t.mesh_photon->settle();
  if(t.mesh_neutron)
    t.mesh_neutron->settle();
  if(t.mesh_electron)
    t.mesh_electron->settle();
}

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
    commit_history(t);
    out.draws += rng.draw_index();
  }
  settle_run(t);
  return out;
}

// The electron twin. Electrons push photons (annihilation, bremsstrahlung),
// which this file never wires a photon loop for - so `expect_no_secondaries`
// is asserted rather than assumed: a secondary quietly dropped would take its
// track length with it and no length identity below would be about the run it
// claimed to be about.
HandRun electron_histories(const geometry::Navigator &nav,
                           const transport::LoopConfig &cfg,
                           const transport::Tallies &t, std::uint64_t n,
                           double energy_MeV, core::Vec3 origin,
                           core::Vec3 direction)
{
  transport::ElectronLoop loop(nav, cfg, t, nullptr);
  transport::ParticleStack stack;
  HandRun out;
  for(std::uint64_t k = 0; k < n; ++k)
  {
    random::Rng rng(kSeed, k);
    transport::Particle p;
    p.type = transport::ParticleType::electron;
    p.energy = energy_MeV;
    p.position = origin;
    p.direction = direction;
    p.history = k;
    stack.clear();
    (void)loop.transport(p, rng, stack);
    REQUIRE(stack.empty());
    commit_history(t);
    out.draws += rng.draw_index();
  }
  settle_run(t);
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
  const geometry::ShapeHandle inner = geometry::Shape::box(
      {-kInner, -kInner, -kInner}, {kInner, kInner, kInner});
  const geometry::ShapeHandle outer =
      geometry::Shape::box({-kHalf, -kHalf, -kHalf}, {kHalf, kHalf, kHalf});
  geometry::CsgGeometryBuilder b;
  b.add_cell(inner, &light);
  // The shell is the DIFFERENCE and not the whole outer box: two cells that
  // both claim a point are a D4 violation, and the Debug navigator asserts on
  // it rather than picking one - which is how this case first ran.
  b.add_cell(geometry::Shape::difference_of(outer, inner), &water);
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

TEST_CASE("M6: a flight across unclaimed space is invisible to the mesh",
          "[transport][mesh][wiring][committed]")
{
  // THE ONE PLACE A PARTICLE MOVES WITHOUT A TALLY SEEING IT, and a spatial
  // estimator is the first tally in this project for which that is VISIBLE.
  // Unclaimed space is vacuum: both flight loops cross it with traverse_void(),
  // which assigns the landed position outright and scores nothing, because
  // there is no cell to score into. For a per-cell flux tally that is not a
  // question - a region nobody named has no bin. For a MESH it is: the voxels
  // over the gap have bins, the particles demonstrably fly through them, and
  // the heatmap reads zero there.
  //
  // Pinned rather than fixed, and the second half of this case is WHY: the
  // length lost in the gap is lost from the GEOMETRY'S OWN accounting too, so
  // the mesh and the cell tally still agree to rounding. The mesh reports what
  // the transport booked; the transport books nothing in vacuum. Scoring the
  // void hop would be a new number, not a redistributed one - it would break
  // the total-length identity the two cases above assert bit-for-bit - so it
  // is a decision for the stage that lets a scenario ASK for a mesh (G3c),
  // written up in docs/edge_cases.txt.
  const data::DataLibrary lib = photon_lib();
  data::Material water =
      data::Material::from_atom_fractions("H2O", {{1, 2.0}, {8, 1.0}}, 1.0);
  water.bind(lib);

  // Two 2 cm-thick slabs with a 2 cm VACUUM GAP between them, and a mesh of
  // six 1 cm voxels laid over the pair. Voxels 0-1 are the near slab, 4-5 the
  // far one, and 2-3 are the gap: unclaimed by any cell, so a photon in them
  // is in free flight.
  geometry::CsgGeometryBuilder b;
  b.add_cell(geometry::Shape::box({-3, -1, -1}, {-1, 1, 1}), &water);
  b.add_cell(geometry::Shape::box({1, -1, -1}, {3, 1, 1}), &water);
  const geometry::CsgNavigator nav(b.compile());
  const physics::ProcessManager pm = physics::make_photon_processes();
  const transport::LoopConfig cfg;
  constexpr std::uint64_t kHistories = 500;

  const MeshGrid grid({-3, -1, -1}, {3, 1, 1}, 6, 1, 1);
  MeshTally mesh(grid, MeshResponse{});
  // The two cells' own volumes, so the per-cell means below are track lengths
  // in exactly the boxes voxels 0-1 and 4-5 cover.
  tally::TrackLengthTally per_cell(std::vector<double>{8.0, 8.0});
  transport::Tallies t;
  t.mesh = &mesh;
  t.flux = &per_cell;

  // Fired along +x from just inside the near slab, at 5 MeV - a mean free path
  // of tens of cm in water, so most photons cross the gap rather than being
  // absorbed before it, which is what makes the far slab's reading a real one.
  transport::TransportLoop loop(nav, pm, cfg, t);
  transport::ParticleStack stack;
  for(std::uint64_t k = 0; k < kHistories; ++k)
  {
    random::Rng rng(kSeed, k);
    transport::Particle p;
    p.type = transport::ParticleType::photon;
    p.energy = 5.0;
    p.position = {-2.999, 0, 0};
    p.direction = {1, 0, 0};
    p.history = k;
    stack.clear();
    stack.push(p);
    while(!stack.empty())
    {
      transport::Particle q = stack.pop();
      (void)loop.transport(q, rng, stack);
    }
    commit_history(t);
  }
  settle_run(t);

  // The photons really did cross: both slabs carry track length, so the zeros
  // between them are a gap in the picture and not a run that stopped early.
  REQUIRE(mesh.voxel_results(grid.index(0, 0, 0)).mean() > 0.0);
  REQUIRE(mesh.voxel_results(grid.index(5, 0, 0)).mean() > 0.0);
  // ...and the gap is EXACTLY zero, not merely small: nothing is scored there
  // at all, so every history sampled a true zero in those voxels.
  REQUIRE(mesh.voxel_results(grid.index(2, 0, 0)).mean() == 0.0);
  REQUIRE(mesh.voxel_results(grid.index(3, 0, 0)).mean() == 0.0);
  REQUIRE(mesh.voxel_results(grid.index(2, 0, 0)).count() == kHistories);

  // WHY IT IS ACCEPTABLE, AS AN ASSERTION: the mesh's total is the geometry's
  // total. The 2 cm each photon spent in vacuum is missing from the cell tally
  // for the same reason it is missing from the mesh, so the two bookkeepings
  // still agree - the mesh has not lost anything the transport booked.
  double summed = 0.0;
  for(std::size_t v = 0; v < mesh.voxels(); ++v)
    summed += mesh.voxel_results(v).mean();
  const double cells = per_cell.region_results(0, 0).mean() +
                       per_cell.region_results(1, 0).mean();
  REQUIRE(cells > 0.0);
  REQUIRE_THAT(summed, Catch::Matchers::WithinRel(cells, 1e-12));
}

TEST_CASE("M6: the neutron loop scores the mesh through the same flight step",
          "[transport][mesh][neutron][wiring][committed]")
{
  // THE THIRD LOOP, AND THE HALF OF IT THAT IS NOT SHARED. The flight step
  // itself is one template instantiated twice (N2-D1), so the photon case
  // above already drives the scoring block - what is neutron-specific is the
  // Physics policy's slot resolution, which picks `mesh_neutron` rather than
  // `mesh_photon`. A policy that returned the wrong slot would leave the
  // neutron mesh empty and fill the photon one in a neutron run, and no
  // species-blind comparison would notice.
  const data::DataLibrary lib = data::DataLibrary::open(
      std::filesystem::path(NSE_TEST_DATA_DIR) / "processed" / "neutron.bin");
  const data::NeutronData nd(lib);
  data::Material poly =
      data::Material::from_atom_fractions("CH2", {{1, 2.0}, {6, 1.0}}, 0.94);
  poly.bind_neutron(nd);
  const physics::NeutronProcessManager npm = physics::make_neutron_processes();
  const geometry::CsgNavigator nav(cube_builder(&poly).compile());
  const transport::LoopConfig cfg;
  constexpr std::uint64_t kHistories = 200;

  auto run = [&](const transport::Tallies &t) {
    transport::NeutronLoop loop(nav, npm, cfg, t);
    transport::ParticleStack stack;
    std::uint64_t draws = 0;
    for(std::uint64_t k = 0; k < kHistories; ++k)
    {
      random::Rng rng(kSeed, k);
      transport::Particle primary;
      primary.type = transport::ParticleType::neutron;
      primary.energy = 2.0;
      primary.position = {-kHalf + 0.01, 0, 0};
      primary.direction = {1, 0, 0};
      primary.history = k;
      stack.clear();
      stack.push(primary);
      while(!stack.empty())
      {
        transport::Particle p = stack.pop();
        // Secondary photons a capture produces are dropped: this case is about
        // the neutron loop's slot, and there is no photon loop wired to
        // transport them. They are not scored by either arm, so the comparison
        // stays a comparison.
        if(p.type != transport::ParticleType::neutron)
          continue;
        (void)loop.transport(p, rng, stack);
      }
      commit_history(t);
      draws += rng.draw_index();
    }
    settle_run(t);
    return draws;
  };

  tally::TrackLengthTally flux_off(8.0 * kHalf * kHalf * kHalf);
  tally::TrackLengthTally flux_on(8.0 * kHalf * kHalf * kHalf);
  transport::Tallies off;
  off.flux = &flux_off;
  MeshTally mesh(cube_grid(4), MeshResponse{});
  MeshTally mesh_neutron(cube_grid(4), MeshResponse{});
  MeshTally mesh_photon(cube_grid(4), MeshResponse{});
  transport::Tallies on;
  on.flux = &flux_on;
  on.mesh = &mesh;
  on.mesh_neutron = &mesh_neutron;
  on.mesh_photon = &mesh_photon;

  const std::uint64_t draws_off = run(off);
  const std::uint64_t draws_on = run(on);

  require_same_moments(flux_off.region_results(0, 0),
                       flux_on.region_results(0, 0));
  REQUIRE(draws_off == draws_on);
  REQUIRE(draws_off > 0);

  // The neutron slot saw the run; the PHOTON slot, wired and offered to the
  // same loop, saw nothing at all.
  REQUIRE(mesh.voxel_results(mesh.grid().index(2, 2, 2)).mean() > 0.0);
  for(std::size_t v = 0; v < mesh.voxels(); ++v)
  {
    INFO("voxel " << v);
    require_same_moments(mesh.voxel_results(v), mesh_neutron.voxel_results(v));
    REQUIRE(mesh_photon.voxel_results(v).mean() == 0.0);
  }
}

// --- M7: THE ELECTRON LOOP'S SUB-MOVES (G3-D8) ------------------------------

namespace
{

// A synthetic strongly-scattering element: constant stopping powers plus an
// ISOTROPIC elastic law with a large cross section, so the hinge deflections
// are big enough to be visible in a voxel rather than in a sixth digit. Built
// here rather than read from electron.bin for the reason the E3 cases build
// theirs: the point is the transport mechanics, and a synthetic medium makes
// the step lengths a matter of arithmetic instead of a matter of data.
data::DataLibrary scattering_lib()
{
  namespace t = nse::data;
  const std::vector<double> grid = {1e-4, 1e-2, 1.0, 100.0};
  const std::vector<double> col(grid.size(), 3.0);
  const std::vector<double> rad(grid.size(), 1.0);
  const std::vector<double> el(grid.size(), 60.0);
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
  return data::DataLibrary::from_file(
      data::MappedFile::from_buffer(b.build(), "<syn>"), data::VerifyHash::on);
}

data::MsConfig ms_config()
{
  data::MsConfig c;
  c.legendre_terms = 24; // isotropic reconstructs exactly at any order
  c.mu_bins = 128;
  c.path_bins = 48;
  return c;
}

// The electron geometry: one box, and a mesh box PADDED AROUND IT. The padding
// is not slack - a legacy-mode hinge can deflect the second sub-move across a
// face and land the electron outside its cell (the documented E3 straddle), so
// a mesh flush with the geometry would CLIP that sub-move and the length
// identities below would be measuring the clip instead of the walk.
constexpr double kBox = 4.0;
constexpr double kPad = 6.0;

geometry::CsgNavigator electron_box(const data::Material *mat)
{
  geometry::CsgGeometryBuilder b;
  b.add_cell(geometry::Shape::box({-kBox, -kBox, -kBox}, {kBox, kBox, kBox}),
             mat);
  return geometry::CsgNavigator(b.compile());
}

MeshGrid padded_grid(std::size_t n)
{
  return MeshGrid({-kPad, -kPad, -kPad}, {kPad, kPad, kPad}, n, n, n);
}

} // namespace

TEST_CASE("M7: the electron loop's scored length is the step's, in every MS "
          "mode",
          "[transport][mesh][electron][wiring][committed]")
{
  // THE TOTAL-LENGTH IDENTITY, ASSERTED SEPARATELY IN EACH MS MODE, because
  // the four move shapes are the thing being got right: MS off is one straight
  // move, legacy interior is two with a rotation between them, legacy
  // boundary-limited is one, and exact mode is one or two depending on whether
  // the face comes before the hinge. Whatever the shape, the lengths must sum
  // to the `traversed` the flux tally is handed.
  const data::DataLibrary lib = scattering_lib();
  data::Material mat =
      data::Material::from_atom_fractions("D", {{1, 1.0}}, 1.0);
  const data::MsConfig ms = ms_config();
  mat.bind_electron(lib, {}, nullptr, &ms);
  const geometry::CsgNavigator nav = electron_box(&mat);
  constexpr std::uint64_t kHistories = 120;
  const double volume = 8.0 * kPad * kPad * kPad;

  struct Mode
  {
    const char *name;
    bool ms;
    bool exact;
    transport::MsModel model;
  };
  const Mode modes[] = {
      {"MS off", false, false, transport::MsModel::goudsmit_saunderson},
      {"legacy hinge (GS)", true, false,
       transport::MsModel::goudsmit_saunderson},
      {"legacy hinge (Highland)", true, false, transport::MsModel::highland},
      {"exact boundaries", true, true,
       transport::MsModel::goudsmit_saunderson}};

  for(const Mode &m : modes)
  {
    INFO(m.name);
    transport::LoopConfig cfg;
    cfg.electron_ms = m.ms;
    cfg.electron_exact_boundaries = m.exact;
    cfg.electron_ms_model = m.model;

    tally::TrackLengthTally flux(volume);
    MeshTally one_voxel(padded_grid(1), MeshResponse{});
    transport::Tallies t;
    t.flux = &flux;
    t.mesh = &one_voxel;
    electron_histories(nav, cfg, t, kHistories, 1.0, {0, 0, 0}, {1, 0, 0});

    REQUIRE(one_voxel.histories() == kHistories);
    REQUIRE(flux.region_results(0, 0).mean() > 0.0);
    const MomentAccumulator &f = flux.region_results(0, 0);
    const MomentAccumulator &g = one_voxel.voxel_results(0);
    REQUIRE(f.count() == g.count());
    if(!m.ms)
    {
      // MS OFF IS THE EXACT ARM: one straight sub-move whose length IS
      // `traversed`, buffered in the same order, so the two accumulators walk
      // an identical sequence of numbers.
      require_same_moments(f, g);
    }
    else
    {
      // WITH A HINGE IT CANNOT BE BIT-EXACT AND MUST NOT CLAIM TO BE: the mesh
      // is handed tau and (ds - tau) where the flux tally is handed ds, and
      // a + b == c is not a floating-point identity even when it is an
      // arithmetic one. The QUANTITY is the same; the last ulps are not.
      REQUIRE_THAT(g.mean(), Catch::Matchers::WithinRel(f.mean(), 1e-12));
      // M2 IS COMPARED ON THE QUANTITY'S SCALE AND NOT ON ITS OWN, which is
      // not a weakening: in this medium an electron always walks its whole
      // residual range, so every history's track length is the same number and
      // the true M2 is ZERO. What both accumulators hold is rounding noise
      // about zero, and a relative comparison between two piles of noise says
      // nothing. The scale that means something is the M2 a real spread would
      // have produced - count * mean^2 - and being within 1e-12 of that is the
      // statement worth making.
      const double scale = static_cast<double>(f.count()) * f.mean() * f.mean();
      REQUIRE(scale > 0.0);
      REQUIRE(std::abs(g.m2() - f.m2()) <= 1e-12 * scale);
    }
  }
}

TEST_CASE("M7: wiring a mesh moves no electron number and draws no random "
          "number",
          "[transport][mesh][electron][wiring][committed]")
{
  // M6's assertion for the loop that had to be TAUGHT the step shape, where
  // it matters more: the sub-move block is new code inside the move block, and
  // a `note()` that had drawn, reordered or perturbed anything would show here
  // as a moved deposit or a forked stream.
  const data::DataLibrary lib = scattering_lib();
  data::Material mat =
      data::Material::from_atom_fractions("D", {{1, 1.0}}, 1.0);
  const data::MsConfig ms = ms_config();
  mat.bind_electron(lib, {}, nullptr, &ms);
  const geometry::CsgNavigator nav = electron_box(&mat);
  constexpr std::uint64_t kHistories = 120;
  const double volume = 8.0 * kPad * kPad * kPad;

  transport::LoopConfig cfg;
  cfg.electron_ms = true;

  tally::TrackLengthTally flux_off(volume), flux_on(volume);
  transport::Tallies off;
  off.flux = &flux_off;
  MeshTally mesh(padded_grid(4), MeshResponse{});
  MeshTally mesh_electron(padded_grid(4), MeshResponse{});
  transport::Tallies on;
  on.flux = &flux_on;
  on.mesh = &mesh;
  on.mesh_electron = &mesh_electron;

  const HandRun a =
      electron_histories(nav, cfg, off, kHistories, 1.0, {0, 0, 0}, {1, 0, 0});
  const HandRun b =
      electron_histories(nav, cfg, on, kHistories, 1.0, {0, 0, 0}, {1, 0, 0});

  require_same_moments(flux_off.region_results(0, 0),
                       flux_on.region_results(0, 0));
  REQUIRE(a.draws == b.draws);
  REQUIRE(a.draws > 0);
  for(std::size_t v = 0; v < mesh.voxels(); ++v)
  {
    INFO("voxel " << v);
    require_same_moments(mesh.voxel_results(v), mesh_electron.voxel_results(v));
  }
}

TEST_CASE("M7: the hinge's second half lands where the electron went, not "
          "along the chord",
          "[transport][mesh][electron][wiring][committed]")
{
  // G3-O6's MITIGATION, AND IT IS DELIBERATELY POSITIONAL RATHER THAN A TOTAL.
  // A chord-scored step conserves length perfectly - the case above would pass
  // unchanged - and puts it through voxels the electron never entered. So this
  // one is built to separate the two arrangements geometrically:
  //
  //   * ONE STEP, and only one: f_max is raised so the first step takes the
  //     whole residual range (the terminal `Stop::cutoff` branch), s_max is
  //     +inf so the MS cap does not shorten it, and the box is far larger than
  //     the range so no face interrupts it. That the step really was the whole
  //     residual range is CHECKED against the material's own range table, not
  //     assumed;
  //   * the step is then S -> H -> E: straight along +x to the hinge, then
  //     deflected to the end point. With the deflection forward (asserted from
  //     the particle's final direction) the path's x INCREASES monotonically
  //     and never exceeds E.x;
  //   * so a mesh face placed exactly at x = E.x must receive NOTHING beyond
  //     it. The chord, meanwhile, is shorter than the path it replaces
  //     (|E - S| < traversed, asserted), so a chord-scored segment of the full
  //     length starting at S runs PAST E and deposits a computable, large
  //     amount in the far voxel. That number is quoted in the failure message,
  //     because a reader of a red run should be able to see at once whether
  //     the mesh has gone back to scoring chords.
  const data::DataLibrary lib = scattering_lib();
  data::Material mat =
      data::Material::from_atom_fractions("D", {{1, 1.0}}, 1.0);
  const data::MsConfig ms = ms_config();
  mat.bind_electron(lib, {}, nullptr, &ms);
  const geometry::CsgNavigator nav = electron_box(&mat);

  transport::LoopConfig cfg;
  cfg.electron_ms = true;
  cfg.electron_f_max = 0.9; // one step: e_frac = 0.1 E is under the cutoff
  cfg.electron_s_max = std::numeric_limits<double>::infinity();
  const double energy = 5.0 * cfg.energy_cutoff;
  const core::Vec3 start{0, 0, 0};
  const core::Vec3 dir{1, 0, 0};
  // The whole residual range, from the material's own tables - what the single
  // step must turn out to have travelled.
  const double r_res = mat.electron_restricted_range(energy) -
                       mat.electron_restricted_range(cfg.energy_cutoff);
  REQUIRE(r_res > 0.0);

  // PASS ONE: find a history whose hinge deflects FORWARD and by enough to be
  // worth asserting about. Which history that is, is a fact about the seed and
  // not a choice - the scan is deterministic and the chosen index is reported.
  auto one_step = [&](std::uint64_t k) {
    transport::ElectronLoop loop(nav, cfg, transport::Tallies{}, nullptr);
    transport::ParticleStack stack;
    random::Rng rng(kSeed, k);
    transport::Particle p;
    p.type = transport::ParticleType::electron;
    p.energy = energy;
    p.position = start;
    p.direction = dir;
    p.history = k;
    (void)loop.transport(p, rng, stack);
    return p;
  };

  std::uint64_t chosen = 0;
  bool found = false;
  transport::Particle end;
  for(std::uint64_t k = 0; k < 64 && !found; ++k)
  {
    const transport::Particle p = one_step(k);
    const double chord = (p.position - start).norm();
    if(p.direction.x > 0.1 && chord < 0.9 * r_res && p.position.x > 0.0)
    {
      chosen = k;
      end = p;
      found = true;
    }
  }
  REQUIRE(found);
  INFO("history " << chosen);

  const double chord = (end.position - start).norm();
  INFO("chord " << chord << " vs path " << r_res);
  REQUIRE(chord < r_res);

  // PASS TWO: the same history, with a mesh whose face falls at x = E.x. Two
  // voxels in x, one in y and z, and the y/z extent far larger than anything
  // the step can reach, so the only boundary in play is the one under test.
  const double face = end.position.x;
  const MeshGrid grid({start.x, -kPad, -kPad},
                      {start.x + 2.0 * face, kPad, kPad}, 2, 1, 1);
  MeshTally mesh(grid, MeshResponse{});
  transport::Tallies t;
  t.mesh = &mesh;
  tally::TrackLengthTally flux(1.0);
  t.flux = &flux;
  {
    transport::ElectronLoop loop(nav, cfg, t, nullptr);
    transport::ParticleStack stack;
    random::Rng rng(kSeed, chosen);
    transport::Particle p;
    p.type = transport::ParticleType::electron;
    p.energy = energy;
    p.position = start;
    p.direction = dir;
    p.history = chosen;
    (void)loop.transport(p, rng, stack);
    commit_history(t);
    settle_run(t);
  }

  // The single step took the whole residual range: one step, and the length
  // identity holds on it.
  REQUIRE_THAT(flux.region_results(0, 0).mean(),
               Catch::Matchers::WithinRel(r_res, 1e-15));

  const double near_voxel = mesh.voxel_results(grid.index(0, 0, 0)).mean();
  const double far_voxel = mesh.voxel_results(grid.index(1, 0, 0)).mean();
  // What a chord implementation would have put beyond the face: the part of a
  // straight segment of length r_res, laid along the chord direction, that
  // sticks out past E.
  const double chord_overshoot = r_res - chord;
  INFO("near " << near_voxel << " far " << far_voxel << " (a chord would put "
               << "about " << chord_overshoot << " beyond the face)");
  REQUIRE(chord_overshoot > 1e-3 * r_res); // the signal is real, not slop
  REQUIRE(far_voxel <= 1e-9 * r_res);
  REQUIRE_THAT(near_voxel, Catch::Matchers::WithinRel(r_res, 1e-12));
}

namespace
{

// THE STEP'S PATH, RECONSTRUCTED FROM OUTSIDE THE LOOP. A single condensed-
// history step is at most two straight moves: S along the incoming direction
// to a hinge H, then H to the landing point E. Everything needed to rebuild
// that path is observable without the loop's help - the start, the incoming
// direction, the landed position, and the length the FLUX tally was handed -
// because the hinge is fixed by the two lengths summing to `traversed`:
//
//   |E - (S + u*tau)| = R - tau   =>   tau = (R^2 - c^2) / (2 (R - dx))
//
// with R the traversed length, c = |E - S| and dx = (E - S).u. A step whose
// chord IS its length took one straight move and has no hinge to find.
//
// This is the reference the case below holds the loop's mesh against, and it
// is what makes that case positional in EVERY move shape rather than in the
// one shape an unobstructed step happens to take: it knows nothing about which
// branch ran, so it pins the branches nobody wrote a geometry for.
struct StepPath
{
  int segments = 0;
  core::Vec3 origin[2];
  core::Vec3 direction[2];
  double length[2] = {0.0, 0.0};
};

StepPath reconstruct_step(const core::Vec3 &start, const core::Vec3 &dir_in,
                          const core::Vec3 &end, double traversed)
{
  StepPath p;
  const core::Vec3 delta = end - start;
  const double chord = delta.norm();
  // One straight move: the chord IS the path. True of an MS-off step, of a
  // legacy step cut by a face (which rotates only its OUTGOING direction), and
  // of an exact-mode step whose face came before its hinge.
  if(traversed - chord <= 1e-9 * traversed)
  {
    p.segments = 1;
    p.origin[0] = start;
    p.direction[0] = dir_in;
    p.length[0] = traversed;
    return p;
  }
  const double dx = delta.dot(dir_in);
  const double tau =
      (traversed * traversed - chord * chord) / (2.0 * (traversed - dx));
  const core::Vec3 hinge = start + dir_in * tau;
  const core::Vec3 second = end - hinge;
  p.segments = 2;
  p.origin[0] = start;
  p.direction[0] = dir_in;
  p.length[0] = tau;
  p.origin[1] = hinge;
  p.direction[1] = second * (1.0 / second.norm());
  p.length[1] = traversed - tau;
  return p;
}

} // namespace

TEST_CASE("M7 review: every sub-move the loop records is scored where it was "
          "walked",
          "[transport][mesh][electron][wiring][committed]")
{
  // THE GAP THE G3b REVIEW FOUND, AND WHY IT MATTERS. The move block takes one
  // of SIX arms - MS off, legacy interior, legacy boundary-limited, and the
  // three exact-mode ones (face before the hinge, hinge then face, hinge and no
  // face) - and records a sub-move in eight places across them. M7's positional
  // case above reaches exactly ONE arm: it uses a box far larger than the
  // electron's range, so no face ever interrupts a step, and it leaves
  // electron_exact_boundaries at its default, so no exact-mode arm is taken.
  // Instrumenting the loop said so in numbers: over the whole [mesh] selection,
  // THREE arms - the legacy boundary-limited move and both exact-mode arms that
  // meet a face - were never executed at all with a mesh wired, and the other
  // two that did run were covered by total-length identities alone.
  //
  // Driven, both ways: laying the exact-mode second sub-move from the step
  // start instead of from the hinge, and recording the legacy boundary-limited
  // move's OUTGOING direction rather than the one it flew, each left the WHOLE
  // SUITE green. Both are pure placement errors that conserve every total
  // exactly - the class of defect G3-O6 exists for, in the arms its mitigation
  // did not reach.
  //
  // So this case asserts the mesh against an INDEPENDENTLY RECONSTRUCTED path
  // (reconstruct_step above), voxel by voxel, in five configurations chosen so
  // that between them every one of the six arms runs:
  //   * a box far larger than the range, MS off - the straight move;
  //   * the same box, legacy and exact - the interior hinge in both modes;
  //   * a face inside the range, legacy - the boundary-limited straight move;
  //   * the same face, exact - the face before the hinge, and the hinge before
  //     the face, one or the other per history, and BOTH are required to have
  //     happened rather than assumed.
  // Every history compared is ONE step, which is what makes the reconstruction
  // exact rather than approximate; the one configuration where that is not
  // guaranteed says so and filters, below.
  const data::DataLibrary lib = scattering_lib();
  data::Material mat =
      data::Material::from_atom_fractions("D", {{1, 1.0}}, 1.0);
  const data::MsConfig ms = ms_config();
  mat.bind_electron(lib, {}, nullptr, &ms);

  transport::LoopConfig base;
  base.electron_ms = true;
  base.electron_f_max = 0.9;
  base.electron_s_max = std::numeric_limits<double>::infinity();
  const double energy = 5.0 * base.energy_cutoff;
  const core::Vec3 start{0, 0, 0};
  const core::Vec3 dir{1, 0, 0};
  const double r_res = mat.electron_restricted_range(energy) -
                       mat.electron_restricted_range(base.energy_cutoff);
  REQUIRE(r_res > 0.0);

  // A face at 40% of the residual range, so a step aimed at the full range
  // always meets it; and a mesh fine enough that a misplaced sub-move lands in
  // different voxels (a quarter of the range per voxel, against deflections
  // that are order-of-the-range in this deliberately strong scatterer).
  const double face = 0.4 * r_res;
  const double m = 1.5 * r_res;
  const MeshGrid grid({-m, -m, -m}, {m, m, m}, 12, 12, 12);

  const geometry::CsgNavigator big = electron_box(&mat);
  geometry::CsgGeometryBuilder cut;
  cut.add_cell(geometry::Shape::box({-kBox, -kBox, -kBox}, {face, kBox, kBox}),
               &mat);
  const geometry::CsgNavigator cut_at_face(cut.compile());

  struct Config
  {
    const char *name;
    const geometry::CsgNavigator *nav;
    bool ms;
    bool exact;
    bool meets_a_face;
  };
  const Config configs[] = {
      {"MS off, no face", &big, false, false, false},
      {"legacy hinge, no face", &big, true, false, false},
      {"exact hinge, no face", &big, true, true, false},
      {"legacy, cut by a face", &cut_at_face, true, false, true},
      {"exact, cut by a face", &cut_at_face, true, true, true}};

  constexpr std::uint64_t kHistories = 40;
  for(const Config &c : configs)
  {
    INFO(c.name);
    transport::LoopConfig cfg = base;
    cfg.electron_ms = c.ms;
    cfg.electron_exact_boundaries = c.exact;

    // How many histories took each shape, so "this configuration exercised the
    // arm it was built for" is asserted rather than hoped for.
    int one_segment = 0, two_segments = 0, reentered = 0, near_straight = 0;
    for(std::uint64_t k = 0; k < kHistories; ++k)
    {
      INFO("history " << k);
      MeshTally mesh(grid, MeshResponse{});
      tally::TrackLengthTally flux(1.0);
      transport::Tallies t;
      t.mesh = &mesh;
      t.flux = &flux;

      transport::ElectronLoop loop(*c.nav, cfg, t, nullptr);
      transport::ParticleStack stack;
      random::Rng rng(kSeed, k);
      transport::Particle p;
      p.type = transport::ParticleType::electron;
      p.energy = energy;
      p.position = start;
      p.direction = dir;
      p.history = k;
      (void)loop.transport(p, rng, stack);
      REQUIRE(stack.empty());
      commit_history(t);
      settle_run(t);

      // ONE STEP, BECAUSE THE RECONSTRUCTION IS A STATEMENT ABOUT ONE. Four of
      // the five configurations are single-step by construction and the fifth
      // is filtered:
      //   * no face: the step takes the whole residual range and the electron
      //     is at the cutoff when it lands, so the history ends there;
      //   * a face in EXACT mode: a crossing is reached by tracing ALONG the
      //     direction of travel, so the electron is leaving when it gets there
      //     and does not come back - E5's own promise, and the reason the
      //     length here is READ rather than predicted (a bent step reaches the
      //     face over a longer path than the face's distance);
      //   * a face in LEGACY mode: the step goes straight to the face and only
      //     THEN rotates, so an inward deflection turns the electron back into
      //     the box and the history goes on. Those are dropped and counted -
      //     the single-step ones are exactly the escapes, whose one straight
      //     move is the face distance itself.
      const double traversed = flux.region_results(0, 0).mean();
      if(c.meets_a_face && !c.exact)
      {
        if(std::abs(traversed - face) > 1e-12 * face)
        {
          ++reentered;
          continue;
        }
      }
      else if(!c.meets_a_face)
      {
        REQUIRE_THAT(traversed, Catch::Matchers::WithinRel(r_res, 1e-12));
      }

      // THE TWO SHAPES HAVE TO BE CLEANLY SEPARATED FOR THE HINGE TO BE
      // SOLVABLE. A chord within rounding of the length is one straight move;
      // a chord a part per million short of it has a hinge worth solving for.
      // In between sits a hinge that barely deflected, where tau divides a
      // difference of two numbers that both approach the step length and the
      // solve stops being conditioned. Those are dropped and counted, and
      // nothing is lost by it: a step that did not bend cannot be laid along
      // the wrong bend, so the placement question this case exists to ask is
      // not asked of them.
      const double chord = (p.position - start).norm();
      const double bend = traversed - chord;
      if(bend > 1e-9 * traversed && bend <= 1e-6 * traversed)
      {
        ++near_straight;
        continue;
      }

      const StepPath path = reconstruct_step(start, dir, p.position, traversed);
      if(path.segments == 1)
        ++one_segment;
      else
        ++two_segments;
      // The reconstruction is self-consistent before it is used as a reference:
      // the second sub-move really does run from the hinge to the landing
      // point, and the two lengths really do sum to what the flux tally booked.
      REQUIRE_THAT(path.length[0] + path.length[1],
                   Catch::Matchers::WithinRel(traversed, 1e-9));
      if(path.segments == 2)
        REQUIRE_THAT(
            (path.origin[1] + path.direction[1] * path.length[1] - p.position)
                .norm(),
            Catch::Matchers::WithinAbs(0.0, 1e-12 * traversed));

      // THE REFERENCE: the same grid, scored with the segments this test
      // reconstructed rather than the ones the loop recorded. Nothing but the
      // PLACEMENT can differ - the lengths already agree by the assertion
      // above - so a voxel-by-voxel match is a statement about where the loop
      // put the path and about nothing else.
      MeshTally reference(grid, MeshResponse{});
      for(int s = 0; s < path.segments; ++s)
        reference.score(path.origin[s], path.direction[s], path.length[s],
                        energy, 1.0);
      reference.commit();
      reference.settle();

      double worst = 0.0;
      for(std::size_t v = 0; v < grid.voxels(); ++v)
        worst = std::max(worst, std::abs(mesh.voxel_results(v).mean() -
                                         reference.voxel_results(v).mean()));
      // The tolerance is on the SEGMENT'S scale, because that is what a
      // misplacement moves: the reconstruction differs from the loop's own
      // arithmetic only in its last few ulps, while laying a sub-move from the
      // wrong point moves a fraction of the step into other voxels entirely.
      INFO("worst voxel difference " << worst << " of " << traversed);
      REQUIRE(worst <= 1e-9 * traversed);
    }

    // The arm this configuration exists to reach really was reached. With MS
    // off every step is one straight move; an unobstructed step with MS on
    // always hinges; a legacy step cut by a face is always one straight move
    // (the deflection is applied to the OUTGOING direction only); an
    // exact-mode step cut by a face is one shape or the other according to
    // where the hinge fell, and over these histories BOTH occur - which is the
    // whole reason that configuration is here.
    INFO("one-segment " << one_segment << ", two-segment " << two_segments
                        << ", re-entered " << reentered << ", near-straight "
                        << near_straight);
    if(c.meets_a_face && c.exact)
    {
      REQUIRE(one_segment > 0);  // the face came before the hinge
      REQUIRE(two_segments > 0); // ...and, on other histories, after it
    }
    else if(c.meets_a_face)
    {
      REQUIRE(one_segment > 0); // always straight, and it happened
      REQUIRE(two_segments == 0);
    }
    else if(!c.ms)
    {
      REQUIRE(one_segment == static_cast<int>(kHistories)); // always straight
      REQUIRE(two_segments == 0);
      REQUIRE(reentered == 0);
      REQUIRE(near_straight == 0); // no hinge, so nothing to be ambiguous
    }
    else
    {
      // Always hinged, and the hinge always compared except for the handful
      // that barely deflected - a handful, which is asserted so that a medium
      // that stopped scattering could not empty this configuration out.
      REQUIRE(one_segment == 0);
      REQUIRE(reentered == 0);
      REQUIRE(two_segments == static_cast<int>(kHistories) - near_straight);
      REQUIRE(4 * near_straight < static_cast<int>(kHistories));
    }
  }
}

// --- M8: V-P9b, THE MESH AGAINST THE ANALYTIC UNCOLLIDED FLUX ---------------

namespace
{

// The uncollided point-source law: exp(-mu r) / (4 pi r^2), per source
// particle, in 1/cm^2.
double uncollided_flux(double mu, double r)
{
  return std::exp(-mu * r) / (4.0 * std::numbers::pi * r * r);
}

// The law AVERAGED OVER A VOXEL, by midpoint quadrature on a sub-grid. This is
// the reference the measurement is actually compared against, and it is a
// deterministic integral of the same closed form rather than a second Monte
// Carlo - so the only statistical error in the comparison is the run's own.
double voxel_average_flux(const MeshGrid &grid, std::size_t voxel, double mu,
                          int sub)
{
  const core::Vec3 c = grid.voxel_centre(voxel);
  const core::Vec3 h = grid.voxel_size();
  double sum = 0.0;
  for(int a = 0; a < sub; ++a)
    for(int b = 0; b < sub; ++b)
      for(int d = 0; d < sub; ++d)
      {
        const auto offset = [&](int i, double size) {
          return ((static_cast<double>(i) + 0.5) / static_cast<double>(sub) -
                  0.5) *
                 size;
        };
        const core::Vec3 p{c.x + offset(a, h.x), c.y + offset(b, h.y),
                           c.z + offset(d, h.z)};
        sum += uncollided_flux(mu, p.norm());
      }
  return sum / static_cast<double>(sub * sub * sub);
}

// The nearest and farthest points of a voxel from the origin. The flux law is
// monotone decreasing in r, so [phi(r_max), phi(r_min)] BRACKETS the voxel's
// true average - an analytic bound from the voxel's radial extent (G3-D13's
// "not a fudge factor"), which holds whatever the quadrature above does.
void voxel_radial_extent(const MeshGrid &grid, std::size_t voxel, double &r_min,
                         double &r_max)
{
  const core::Vec3 c = grid.voxel_centre(voxel);
  const core::Vec3 h = grid.voxel_size();
  double near2 = 0.0, far2 = 0.0;
  const double lo[3] = {c.x - 0.5 * h.x, c.y - 0.5 * h.y, c.z - 0.5 * h.z};
  const double hi[3] = {c.x + 0.5 * h.x, c.y + 0.5 * h.y, c.z + 0.5 * h.z};
  for(int a = 0; a < 3; ++a)
  {
    // Nearest coordinate to 0 in [lo, hi]; farthest is whichever end is
    // further out.
    const double n = lo[a] > 0.0 ? lo[a] : (hi[a] < 0.0 ? hi[a] : 0.0);
    const double f = std::max(std::abs(lo[a]), std::abs(hi[a]));
    near2 += n * n;
    far2 += f * f;
  }
  r_min = std::sqrt(near2);
  r_max = std::sqrt(far2);
}

} // namespace

TEST_CASE("V-P9b: the mesh reproduces the analytic uncollided flux per voxel",
          "[transport][mesh][validation][committed]")
{
  // THE GATE, IN THE GEOMETRY G3-D13 DECLARED IT WOULD USE. The gate as
  // originally written says "a homogeneous sphere"; what it is actually about
  // is the uncollided law exp(-mu r) / (4 pi r^2), which is a property of a
  // homogeneous MEDIUM and a point source and not of the outer boundary's
  // shape. A single-shell CYLINDER whose radius and half-height comfortably
  // contain every voxel under test gives the identical analytic answer, and it
  // is the shape v1 scenarios can express - so the divergence is declared here
  // rather than discovered at the gate.
  //
  // UNCOLLIDED IS MADE TRUE RATHER THAN ASSUMED: terminal_collisions is the
  // project's Beer-Lambert mode, where any collision kills, so a photon
  // contributes exactly one free path of track length and the track-length
  // estimator IS the uncollided flux. mu is then the loop's own
  // sigma_total - the number it samples the free path from - so the law and
  // the run cannot drift apart through a data lookup.
  const data::DataLibrary lib = photon_lib();
  data::Material water =
      data::Material::from_atom_fractions("H2O", {{1, 2.0}, {8, 1.0}}, 1.0);
  water.bind(lib);
  const physics::ProcessManager pm = physics::make_photon_processes();
  const double energy = 1.0;
  const double mu = pm.sigma_total(water, energy);
  REQUIRE(mu > 0.0);

  // The single shell: radius and half-height 20 cm around a mesh that reaches
  // 6 cm, so no voxel under test is anywhere near the boundary.
  geometry::CsgGeometryBuilder b;
  b.add_cell(
      geometry::Shape::cylinder(geometry::Axis::z, {0, 0, 0}, 20.0, 20.0),
      &water);
  const geometry::CsgNavigator nav(b.compile());

  const transport::PointIsotropic source(energy, {0, 0, 0});
  transport::LoopConfig cfg;
  cfg.terminal_collisions = true;

  const MeshGrid grid({-6.0, -6.0, -6.0}, {6.0, 6.0, 6.0}, 12, 12, 12);
  MeshTally mesh(grid, MeshResponse{});
  transport::Tallies t;
  t.mesh = &mesh;
  constexpr std::uint64_t kHistories = 1000000;
  photon_histories(nav, pm, source, cfg, t, kHistories);

  // Interior voxels only: far enough from the source that the 1 cm voxel is a
  // small fraction of r (the volume-averaging error grows without bound as
  // r -> 0, and the voxel CONTAINING the source has an infinite average), and
  // not so far that the corner of the mesh box is in play.
  auto measure = [&](double mu_law, double &rms_z, double &mean_ratio,
                     std::size_t &used, bool check_bracket) {
    double sum_z2 = 0.0, sum_ratio = 0.0;
    used = 0;
    for(std::size_t v = 0; v < mesh.voxels(); ++v)
    {
      double r_min = 0.0, r_max = 0.0;
      voxel_radial_extent(grid, v, r_min, r_max);
      if(r_min < 3.0 || r_max > 6.0)
        continue;
      const MomentAccumulator &a = mesh.voxel_results(v);
      const double volume = grid.voxel_volume();
      const double phi = a.mean() / volume;
      const double sigma = a.std_error() / volume;
      REQUIRE(sigma > 0.0);
      const double reference = voxel_average_flux(grid, v, mu_law, 8);
      if(check_bracket)
      {
        // THE ANALYTIC BRACKET, which holds whatever the quadrature says: the
        // law is monotone in r, so the voxel's true average lies between its
        // nearest and farthest points' values.
        INFO("voxel " << v << " r in [" << r_min << ", " << r_max << "]");
        REQUIRE(phi + 4.0 * sigma >= uncollided_flux(mu_law, r_max));
        REQUIRE(phi - 4.0 * sigma <= uncollided_flux(mu_law, r_min));
      }
      const double z = (phi - reference) / sigma;
      sum_z2 += z * z;
      sum_ratio += phi / reference;
      ++used;
    }
    rms_z = std::sqrt(sum_z2 / static_cast<double>(used));
    mean_ratio = sum_ratio / static_cast<double>(used);
  };

  double rms_z = 0.0, mean_ratio = 0.0;
  std::size_t used = 0;
  measure(mu, rms_z, mean_ratio, used, /*check_bracket=*/true);
  INFO("voxels compared " << used << ", rms z " << rms_z << ", mean ratio "
                          << mean_ratio);
  REQUIRE(used > 100); // the gate is over a population, not over one voxel
  // The measurement is the reference plus noise: the per-voxel deviations in
  // units of their own error bars have RMS about 1, and the ensemble ratio is
  // 1 to well under a percent.
  REQUIRE(rms_z < 1.5);
  REQUIRE(std::abs(mean_ratio - 1.0) < 0.01);

  // THE NEGATIVE CONTROL. A gate that compares two numbers must be shown to be
  // capable of going red: the same measurement against a law with mu 50% too
  // large has to fail both statements, and by a margin that leaves no doubt
  // which side moved. Fifty per cent rather than a token nudge because mu*r is
  // only 0.2 to 0.4 across the voxels under test - the attenuation is a modest
  // part of the 1/r^2 fall-off at these distances, so a small error in mu is
  // genuinely hard to see here, and saying so is better than choosing a
  // perturbation that flatters the gate.
  double bad_rms = 0.0, bad_ratio = 0.0;
  std::size_t bad_used = 0;
  measure(1.5 * mu, bad_rms, bad_ratio, bad_used, /*check_bracket=*/false);
  INFO("wrong-mu rms z " << bad_rms << ", mean ratio " << bad_ratio);
  REQUIRE(bad_used == used);
  REQUIRE(bad_rms > 5.0);
  REQUIRE(std::abs(bad_ratio - 1.0) > 0.02);
}

#endif // NSE_TEST_DATA_DIR
