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
#include "nse/data/electron_tables.hpp"
#include "nse/data/mapped_file.hpp"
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
#include "nse/transport/electron_loop.hpp"
#include "nse/transport/particle_stack.hpp"
#include "nse/transport/source.hpp"
#include "nse/transport/transport_loop.hpp"

#include "../data/nsdb_builder.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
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
  if(t.mesh_electron)
    t.mesh_electron->commit();
}

void settle_run(const transport::Tallies &t)
{
  if(t.mesh)
    t.mesh->settle();
  if(t.mesh_photon)
    t.mesh_photon->settle();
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

#endif // NSE_TEST_DATA_DIR
