// MeshPlane (Phase 9 G6e S11), driven with no window and no GL.
//
// WHAT IS PINNED HERE, and why each is a case rather than a paragraph:
//
//   * THE MAPPING AND ITS EXTENT ARE ONE SENTENCE. They were two spellings in
//     run_snapshot.cpp and are now one definition with two call sites, so the
//     case drives the promoted pair against the rule it states and against the
//     grid the engine actually indexes;
//   * WHICH WORLD AXIS A ROW AND A COLUMN RUN ALONG - the half E-R2 found
//     nothing anywhere stated, and exactly the half a transposed heatmap gets
//     wrong. Asserted by MOVING one index and watching which world coordinate
//     moves, not by restating the table;
//   * A VOXEL CENTRE IS THE GRID'S OWN, bit for bit, on a TRANSLATED,
//     NON-CUBIC mesh with distinct extents on every axis - the shape that
//     catches a transposition a cube cannot;
//   * THE DUPLICATION E-R1 FOUND IS PINNED RATHER THAN TOLERATED: the counts
//     exist twice on the invariants, filled by two functions from one grid, and
//     a case requires them equal so that naming one of them (E-D2) is safe;
//   * A SAMPLED PICTURE IS A GRID OF CELLS AT ITS VOXELS' TRUE POSITIONS
//     (E-D5). The unsampled case must fall out as exactly one cell per voxel
//     with no special path, and the sampled one must be the midpoint blocks -
//     because a single stretched quad paints row 0's value across the first
//     third of the plane;
//   * PICKING GOES THROUGH THE GRID AND NEVER THROUGH THE PICTURE (E-D6),
//     including the case the gate names: a click on a voxel the sampler did not
//     show returns THAT voxel and not its nearest shown neighbour;
//   * AND THE FBO'S VERTICAL FLIP IS ACCOUNTED FOR EXACTLY ONCE. The round trip
//     project -> viewport_ray -> voxel returns the voxel it started from,
//     through the real Camera and the real ResolvedViewport, rather than
//     restating the flip anywhere new.

#include "mesh_plane.hpp"

#include "app_run_fixture.hpp"
#include "viewport_input.hpp"

#include "nse/tally/mesh_tally.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <span>
#include <vector>

using nse::app::axis_component;
using nse::app::Camera;
using nse::app::CameraRay;
using nse::app::ImageRect;
using nse::app::mesh_cell_spans;
using nse::app::mesh_picture_geometry;
using nse::app::mesh_plane_geometry;
using nse::app::mesh_voxel_centre;
using nse::app::MeshCellSpan;
using nse::app::MeshGridIndex;
using nse::app::MeshPlaneGeometry;
using nse::app::nearest_shown;
using nse::app::pick_mesh_voxel;
using nse::app::plane_axes;
using nse::app::plane_extent;
using nse::app::plane_to_grid;
using nse::app::read_invariants;
using nse::app::ResolvedViewport;
using nse::app::RunInvariants;
using nse::app::SceneBounds;
using nse::sim::MeshAxis;

namespace
{

constexpr MeshAxis kAxes[] = {MeshAxis::x, MeshAxis::y, MeshAxis::z};

// A TRANSLATED, NON-CUBIC MESH WITH A DIFFERENT COUNT ON EVERY AXIS. None of
// the three numbers is interchangeable with another, and the box is nowhere
// near the origin - so a transposition, a sign error or a forgotten offset
// cannot pass by symmetry.
nse::sim::Scenario skewed_mesh_scenario(std::uint64_t histories = 4)
{
  nse::sim::Scenario scenario = nse_test_app::cask_scenario(histories);
  scenario.tallies.mesh.lo_cm = {-30.0, 10.0, -145.0};
  scenario.tallies.mesh.hi_cm = {50.0, 70.0, 5.0};
  scenario.tallies.mesh.nx = 4;
  scenario.tallies.mesh.ny = 5;
  scenario.tallies.mesh.nz = 3;
  return scenario;
}

struct CompiledMesh
{
  std::unique_ptr<nse::sim::RunSetup> setup;
  RunInvariants invariants;
};

CompiledMesh compile_skewed()
{
  CompiledMesh out;
  const nse::sim::Scenario scenario = skewed_mesh_scenario();
  out.setup = nse_test_app::compile_cask(scenario);
  out.invariants = read_invariants(*out.setup, scenario.histories, 1024);
  return out;
}

// A ray aimed at a point from outside the box, along the plane's own normal.
CameraRay ray_at(const MeshPlaneGeometry &plane, const nse::core::Vec3 &target,
                 double from)
{
  nse::core::Vec3 origin = target;
  nse::core::Vec3 direction{};
  switch(plane.axes.normal)
  {
  case MeshAxis::x:
    origin.x = from;
    direction.x = plane.normal_centre_cm > from ? 1.0 : -1.0;
    break;
  case MeshAxis::y:
    origin.y = from;
    direction.y = plane.normal_centre_cm > from ? 1.0 : -1.0;
    break;
  case MeshAxis::z:
    origin.z = from;
    direction.z = plane.normal_centre_cm > from ? 1.0 : -1.0;
    break;
  }
  return {origin, direction};
}

} // namespace

TEST_CASE("mesh plane: the mapping and its extent are one sentence",
          "[app][mesh-plane]")
{
  // THE RULE, SPELLED OUT ONCE HERE TOO - deliberately, because this is the one
  // place a reader can check the promoted function against the sentence the
  // engine's own writer keeps: x cuts (ny, nz), y cuts (nx, nz), z cuts
  // (nx, ny), row outermost.
  CHECK(plane_to_grid(MeshAxis::x, 7, 2, 3) == MeshGridIndex{7, 2, 3});
  CHECK(plane_to_grid(MeshAxis::y, 7, 2, 3) == MeshGridIndex{2, 7, 3});
  CHECK(plane_to_grid(MeshAxis::z, 7, 2, 3) == MeshGridIndex{2, 3, 7});

  CHECK(plane_extent(MeshAxis::x, 4, 5, 3) ==
        nse::app::MeshPlaneExtent{4, 5, 3});
  CHECK(plane_extent(MeshAxis::y, 4, 5, 3) ==
        nse::app::MeshPlaneExtent{5, 4, 3});
  CHECK(plane_extent(MeshAxis::z, 4, 5, 3) ==
        nse::app::MeshPlaneExtent{3, 4, 5});

  // THE TWO HALVES AGREE BY CONSTRUCTION, and this is the assertion that says
  // so: an index inside the extent maps to a grid index inside the grid, for
  // every axis and every corner of the plane.
  for(MeshAxis axis : kAxes)
  {
    const nse::app::MeshPlaneExtent extent = plane_extent(axis, 4, 5, 3);
    for(std::size_t plane = 0; plane < extent.planes; ++plane)
      for(std::size_t row : {std::size_t{0}, extent.rows - 1})
        for(std::size_t col : {std::size_t{0}, extent.cols - 1})
        {
          const MeshGridIndex at = plane_to_grid(axis, plane, row, col);
          CHECK(at.i < 4);
          CHECK(at.j < 5);
          CHECK(at.k < 3);
        }
  }
}

TEST_CASE("mesh plane: a row and a column run along known world axes",
          "[app][mesh-plane]")
{
  const CompiledMesh mesh = compile_skewed();
  // THE COUNTS EXIST TWICE AND MUST AGREE (E-R1/E-D2). `read_run_scene` and
  // `read_invariants` fill them from one grid at two sites, and this file reads
  // the scene's - so the duplication is pinned rather than merely tolerated.
  CHECK(mesh.invariants.scene.mesh_nx == mesh.invariants.mesh_nx);
  CHECK(mesh.invariants.scene.mesh_ny == mesh.invariants.mesh_ny);
  CHECK(mesh.invariants.scene.mesh_nz == mesh.invariants.mesh_nz);

  for(MeshAxis axis : kAxes)
  {
    const MeshPlaneGeometry plane =
        mesh_plane_geometry(mesh.invariants, axis, 1);
    REQUIRE(plane.available);
    const nse::app::MeshPlaneAxes axes = plane_axes(axis);
    CHECK(plane.axes == axes);
    // THE THREE ARE A PERMUTATION OF THE THREE WORLD AXES - said once here so
    // that "which axis a row runs along" cannot be answered with two of them.
    CHECK(axes.row != axes.col);
    CHECK(axes.row != axes.normal);
    CHECK(axes.col != axes.normal);

    // MOVED, NOT RESTATED: stepping the ROW index moves the row axis' world
    // coordinate and leaves the other two exactly where they were.
    const nse::core::Vec3 at = mesh_voxel_centre(plane, 0, 0);
    const nse::core::Vec3 row_step = mesh_voxel_centre(plane, 1, 0);
    const nse::core::Vec3 col_step = mesh_voxel_centre(plane, 0, 1);
    CHECK(axis_component(row_step, axes.row) > axis_component(at, axes.row));
    CHECK(axis_component(row_step, axes.col) == axis_component(at, axes.col));
    CHECK(axis_component(row_step, axes.normal) ==
          axis_component(at, axes.normal));
    CHECK(axis_component(col_step, axes.col) > axis_component(at, axes.col));
    CHECK(axis_component(col_step, axes.row) == axis_component(at, axes.row));
  }
}

TEST_CASE("mesh plane: a voxel centre is the grid's own on every axis",
          "[app][mesh-plane]")
{
  const CompiledMesh mesh = compile_skewed();
  const nse::tally::MeshTally *tally = mesh.setup->tallies().mesh();
  REQUIRE(tally != nullptr);
  const nse::tally::MeshGrid &grid = tally->grid();

  for(MeshAxis axis : kAxes)
  {
    const nse::app::MeshPlaneExtent extent =
        plane_extent(axis, grid.nx(), grid.ny(), grid.nz());
    for(std::size_t index = 0; index < extent.planes; ++index)
    {
      const MeshPlaneGeometry plane =
          mesh_plane_geometry(mesh.invariants, axis, index);
      REQUIRE(plane.available);
      CHECK(plane.extent == extent);
      for(std::size_t row = 0; row < extent.rows; ++row)
        for(std::size_t col = 0; col < extent.cols; ++col)
        {
          const MeshGridIndex at = plane_to_grid(axis, index, row, col);
          const nse::core::Vec3 expected = grid.voxel_centre(at.i, at.j, at.k);
          const nse::core::Vec3 got = mesh_voxel_centre(plane, row, col);
          // EXACTLY, not to a tolerance: both are `lo + (n + 0.5) * cell` with
          // the same `cell`, so a difference is a different rule rather than a
          // rounding.
          CHECK(got.x == expected.x);
          CHECK(got.y == expected.y);
          CHECK(got.z == expected.z);
        }
    }
  }
}

TEST_CASE("mesh plane: the rectangle is the box, and a bad request is answered",
          "[app][mesh-plane]")
{
  const CompiledMesh mesh = compile_skewed();
  const SceneBounds &box = mesh.invariants.scene.mesh_bounds;
  REQUIRE(box.available);

  const MeshPlaneGeometry plane =
      mesh_plane_geometry(mesh.invariants, MeshAxis::z, 0);
  REQUIRE(plane.available);
  CHECK(plane.row_lo_cm == box.lo.x);
  CHECK(plane.row_hi_cm == box.hi.x);
  CHECK(plane.col_lo_cm == box.lo.y);
  CHECK(plane.col_hi_cm == box.hi.y);
  CHECK(plane.row_voxel_cm ==
        (box.hi.x - box.lo.x) / static_cast<double>(plane.extent.rows));
  // The slab, and the mid-plane every voxel centre in it lies on.
  CHECK(plane.normal_lo_cm == box.lo.z);
  CHECK(plane.normal_centre_cm > plane.normal_lo_cm);
  CHECK(plane.normal_centre_cm < plane.normal_hi_cm);
  CHECK(mesh_voxel_centre(plane, 0, 0).z == plane.normal_centre_cm);

  // A PLANE THAT DOES NOT EXIST IS UNAVAILABLE, not a throw and not a clamp to
  // the last one - a panel draws the state.
  CHECK_FALSE(
      mesh_plane_geometry(mesh.invariants, MeshAxis::z, plane.extent.planes)
          .available);
  // AND SO IS A SCENARIO WITH NO MESH AT ALL.
  RunInvariants none;
  CHECK_FALSE(mesh_plane_geometry(none, MeshAxis::z, 0).available);
  CHECK_FALSE(pick_mesh_voxel(mesh_plane_geometry(none, MeshAxis::z, 0),
                              {{0, 0, 10}, {0, 0, -1}})
                  .hit);
}

TEST_CASE("mesh plane: cells are voxels unsampled and midpoint blocks sampled",
          "[app][mesh-plane]")
{
  // THE UNSAMPLED CASE HAS NO SPECIAL PATH, and this is what says so: with
  // every index shown, the midpoint rule puts each cell boundary exactly on a
  // voxel face.
  const std::vector<std::size_t> all{0, 1, 2, 3};
  const std::vector<MeshCellSpan> whole = mesh_cell_spans(-2.0, 2.0, 1.0, all);
  REQUIRE(whole.size() == 4);
  for(std::size_t a = 0; a < whole.size(); ++a)
  {
    CHECK(whole[a].index == a);
    CHECK(whole[a].lo_cm == Catch::Approx(-2.0 + static_cast<double>(a)));
    CHECK(whole[a].hi_cm == Catch::Approx(-1.0 + static_cast<double>(a)));
  }

  // SAMPLED: rows 0, 49 and 99 of a hundred are the plane's two EDGE voxels and
  // its middle, so the cells are the blocks between their midpoints, clipped to
  // the box - NOT three equal bands, which is what a stretched quad would draw.
  const std::vector<std::size_t> sampled{0, 49, 99};
  const std::vector<MeshCellSpan> parts =
      mesh_cell_spans(0.0, 100.0, 1.0, sampled);
  REQUIRE(parts.size() == 3);
  CHECK(parts[0].lo_cm == Catch::Approx(0.0));
  CHECK(parts[0].hi_cm == Catch::Approx(25.0)); // between 0.5 and 49.5
  CHECK(parts[1].lo_cm == Catch::Approx(25.0));
  CHECK(parts[1].hi_cm == Catch::Approx(74.5)); // between 49.5 and 99.5
  CHECK(parts[2].lo_cm == Catch::Approx(74.5));
  CHECK(parts[2].hi_cm == Catch::Approx(100.0)); // clipped to the box
  // CONTIGUOUS AND COMPLETE: no gap between two cells, and the picture covers
  // the plane exactly once.
  for(std::size_t a = 0; a + 1 < parts.size(); ++a)
    CHECK(parts[a].hi_cm == parts[a + 1].lo_cm);

  // ONE SHOWN INDEX STANDS FOR THE WHOLE PLANE, and none at all is an empty
  // picture rather than a refusal.
  const std::vector<std::size_t> one{7};
  const std::vector<MeshCellSpan> single = mesh_cell_spans(0.0, 10.0, 1.0, one);
  REQUIRE(single.size() == 1);
  CHECK(single[0].index == 7);
  CHECK(single[0].lo_cm == 0.0);
  CHECK(single[0].hi_cm == 10.0);
  CHECK(
      mesh_cell_spans(0.0, 10.0, 1.0, std::span<const std::size_t>{}).empty());
  // A degenerate box has no cells rather than infinite ones.
  CHECK(mesh_cell_spans(0.0, 0.0, 0.0, all).empty());

  // WHICH CELL COVERS AN ORIGINAL INDEX, by the same rule, ties going low.
  CHECK(nearest_shown(sampled, 0) == 0);
  CHECK(nearest_shown(sampled, 24) == 0);
  CHECK(nearest_shown(sampled, 25) == 1); // 25 is 25 from 0 and 24 from 49
  CHECK(nearest_shown(sampled, 49) == 1);
  CHECK(nearest_shown(sampled, 99) == 2);
  CHECK(nearest_shown(all, 2) == 2);
  CHECK(nearest_shown(std::span<const std::size_t>{}, 3) == 0);
}

TEST_CASE("mesh plane: a picture is placed against the plane it belongs to",
          "[app][mesh-plane]")
{
  const CompiledMesh mesh = compile_skewed();
  const MeshPlaneGeometry plane =
      mesh_plane_geometry(mesh.invariants, MeshAxis::y, 2);
  REQUIRE(plane.available);

  nse::app::MeshSliceSnapshot slice;
  slice.available = true;
  slice.axis = MeshAxis::y;
  slice.index = 2;
  slice.rows = plane.extent.rows;
  slice.cols = plane.extent.cols;
  slice.shown_rows = slice.rows;
  slice.shown_cols = slice.cols;
  for(std::size_t a = 0; a < slice.rows; ++a)
    slice.row_index.push_back(a);
  for(std::size_t b = 0; b < slice.cols; ++b)
    slice.col_index.push_back(b);

  const nse::app::MeshPictureGeometry picture =
      mesh_picture_geometry(plane, slice);
  REQUIRE(picture.available);
  CHECK(picture.rows.size() == slice.shown_rows);
  CHECK(picture.cols.size() == slice.shown_cols);
  // A cell's span contains the centre of the voxel it shows.
  for(std::size_t a = 0; a < picture.rows.size(); ++a)
  {
    const double centre =
        axis_component(mesh_voxel_centre(plane, a, 0), plane.axes.row);
    CHECK(picture.rows[a].lo_cm <= centre);
    CHECK(picture.rows[a].hi_cm >= centre);
  }

  // A SLICE OF ANOTHER PLANE IS REFUSED rather than drawn in this one's
  // rectangle: the two arrive from different places, and a picture placed with
  // one plane's box and another's indices is a picture of nowhere.
  nse::app::MeshSliceSnapshot other = slice;
  other.index = 0;
  CHECK_FALSE(mesh_picture_geometry(plane, other).available);
  other = slice;
  other.axis = MeshAxis::x;
  CHECK_FALSE(mesh_picture_geometry(plane, other).available);
  other = slice;
  other.available = false;
  CHECK_FALSE(mesh_picture_geometry(plane, other).available);
}

TEST_CASE("mesh plane: a ray picks the original voxel it hit",
          "[app][mesh-plane]")
{
  const CompiledMesh mesh = compile_skewed();
  for(MeshAxis axis : kAxes)
  {
    const MeshPlaneGeometry plane =
        mesh_plane_geometry(mesh.invariants, axis, 1);
    REQUIRE(plane.available);
    const double outside = axis_component(mesh.invariants.scene.mesh_bounds.lo,
                                          plane.axes.normal) -
                           500.0;

    for(std::size_t row = 0; row < plane.extent.rows; ++row)
      for(std::size_t col = 0; col < plane.extent.cols; ++col)
      {
        const nse::app::MeshPick pick = pick_mesh_voxel(
            plane, ray_at(plane, mesh_voxel_centre(plane, row, col), outside));
        REQUIRE(pick.hit);
        CHECK(pick.row == row);
        CHECK(pick.col == col);
      }

    // THE BOX'S OWN CORNERS ARE HITS, at the first and last voxels - a click on
    // the very edge of the drawn plane is inside it, not one voxel past the
    // end.
    const nse::app::MeshPick at_low = pick_mesh_voxel(
        plane, ray_at(plane,
                      nse::app::mesh_plane_point(plane, plane.row_lo_cm,
                                                 plane.col_lo_cm),
                      outside));
    const nse::app::MeshPick at_high = pick_mesh_voxel(
        plane, ray_at(plane,
                      nse::app::mesh_plane_point(plane, plane.row_hi_cm,
                                                 plane.col_hi_cm),
                      outside));
    REQUIRE(at_low.hit);
    REQUIRE(at_high.hit);
    CHECK(at_low.row == 0);
    CHECK(at_low.col == 0);
    CHECK(at_high.row == plane.extent.rows - 1);
    CHECK(at_high.col == plane.extent.cols - 1);

    // EVERY MISS IS ANSWERED. Outside the rectangle, parallel to the plane, and
    // a plane behind the eye: no selection, no throw.
    CHECK_FALSE(pick_mesh_voxel(plane, ray_at(plane,
                                              nse::app::mesh_plane_point(
                                                  plane, plane.row_hi_cm + 1.0,
                                                  plane.col_lo_cm),
                                              outside))
                    .hit);
    nse::core::Vec3 along{};
    switch(plane.axes.row)
    {
    case MeshAxis::x:
      along.x = 1.0;
      break;
    case MeshAxis::y:
      along.y = 1.0;
      break;
    case MeshAxis::z:
      along.z = 1.0;
      break;
    }
    CHECK_FALSE(
        pick_mesh_voxel(plane, {mesh_voxel_centre(plane, 0, 0), along}).hit);
    CameraRay behind = ray_at(plane, mesh_voxel_centre(plane, 0, 0), outside);
    behind.direction = behind.direction * -1.0;
    CHECK_FALSE(pick_mesh_voxel(plane, behind).hit);
  }
}

TEST_CASE("mesh plane: a sampled picture does not move a picked voxel",
          "[app][mesh-plane]")
{
  const CompiledMesh mesh = compile_skewed();
  const MeshPlaneGeometry plane =
      mesh_plane_geometry(mesh.invariants, MeshAxis::z, 1);
  REQUIRE(plane.available);
  REQUIRE(plane.extent.rows == 4);

  // A picture showing two of the four rows: 0 and 3, by `sampled_index`'s own
  // rule. Row 1 is therefore drawn inside row 0's cell - and a click on row 1
  // must still select row 1, which is the gate's own sentence.
  const std::vector<std::size_t> shown{nse::app::sampled_index(4, 2, 0),
                                       nse::app::sampled_index(4, 2, 1)};
  REQUIRE(shown == std::vector<std::size_t>{0, 3});
  const double outside =
      axis_component(mesh.invariants.scene.mesh_bounds.lo, plane.axes.normal) -
      500.0;
  const nse::app::MeshPick pick = pick_mesh_voxel(
      plane, ray_at(plane, mesh_voxel_centre(plane, 1, 0), outside));
  REQUIRE(pick.hit);
  CHECK(pick.row == 1);
  // The cell drawn over it is a DIFFERENT voxel's, which is the labelled
  // property E-D6 keeps rather than hides.
  CHECK(nearest_shown(shown, pick.row) == 0);
  CHECK(shown[nearest_shown(shown, pick.row)] != pick.row);
}

TEST_CASE("mesh plane: project to ray to voxel is a round trip",
          "[app][mesh-plane]")
{
  // THE FLIP IS ACCOUNTED FOR EXACTLY ONCE, and this is what proves it: the
  // round trip goes out through `project` and back through the real
  // `viewport_ray`, which is the seam B-D5 reserved for picking. A second flip
  // anywhere in that path would mirror the answer, and a mirrored answer on a
  // NON-SQUARE plane is a different voxel rather than the same one.
  const CompiledMesh mesh = compile_skewed();
  const MeshPlaneGeometry plane =
      mesh_plane_geometry(mesh.invariants, MeshAxis::z, 1);
  REQUIRE(plane.available);

  ResolvedViewport view;
  view.rect = ImageRect{40.0, 17.0, 800.0, 450.0};
  Camera camera;
  REQUIRE(camera.reset(mesh.invariants.scene.framing,
                       view.rect.width / view.rect.height));
  // Looked at from a corner rather than straight down, so the ray is not the
  // plane's own normal and the projection is a real perspective one.
  REQUIRE(camera.orbit(120.0, 60.0));
  view.camera = camera.frame(mesh.invariants.scene.framing,
                             view.rect.width / view.rect.height);
  REQUIRE(view.camera.valid);

  std::size_t checked = 0;
  for(std::size_t row = 0; row < plane.extent.rows; ++row)
    for(std::size_t col = 0; col < plane.extent.cols; ++col)
    {
      const auto ndc =
          nse::app::project(view.camera, mesh_voxel_centre(plane, row, col));
      REQUIRE(ndc.has_value());
      if(std::abs(ndc->x) > 1.0 || std::abs(ndc->y) > 1.0)
        continue; // off screen at this pose: nothing to click on
      const double screen_x =
          view.rect.x + (ndc->x + 1.0) * 0.5 * view.rect.width;
      const double screen_y =
          view.rect.y + (1.0 - ndc->y) * 0.5 * view.rect.height;
      const auto ray = nse::app::viewport_ray(view, screen_x, screen_y);
      REQUIRE(ray.has_value());
      const nse::app::MeshPick pick = pick_mesh_voxel(plane, *ray);
      REQUIRE(pick.hit);
      CHECK(pick.row == row);
      CHECK(pick.col == col);
      ++checked;
    }
  // The pose is chosen so the whole plane is on screen; if a later change to
  // the camera moved it, this would say so rather than passing vacuously.
  CHECK(checked == plane.extent.rows * plane.extent.cols);
}
