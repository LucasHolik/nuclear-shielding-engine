// The heatmap's two vertex streams and the two keys that decide when they are
// re-uploaded (Phase 9 G6f S12), driven with no window and no GL.
//
// WHAT IS PINNED HERE:
//
//   * EVERY CELL SITS AT ITS OWN CORNERS. The positions are compared against
//     `mesh_plane_point` of the cell grid's own spans put through the active
//     render mapping - the same two functions the picking ray is answered with
//     - so a transposed picture, a cell drawn a voxel out and a quad placed by
//     a second rule are all one comparison rather than three;
//   * ONE UNREPRESENTABLE CORNER CLEARS THE WHOLE PICTURE, prefix included.
//     That is B-D3's rule, which `set_cylinders` and `build_track_segments`
//     already keep: a subset shown as the whole answer is the defect;
//   * THE THREE SAMPLE KINDS REACH THEIR OWN ATTRIBUTE. "No value" and "under
//     range" are not points on the ramp, so they may never travel as a position
//     on it - the two off-ramp colours exist precisely so they are not (F-D1);
//   * THE TWO KEYS MOVE ON EXACTLY WHAT THEY ARE MEANT TO MOVE ON (F-D2).
//     Positions on the plane, the cell grid and the mapping; scalars on the
//     values and the scale; NEITHER on a camera gesture, an opacity change or a
//     callback that moved no number. That is what makes "a scale change
//     re-reads no engine object" a counted fact rather than a claim;
//   * A SUPPRESSED PICTURE BUILDS AN EMPTY BUFFER RATHER THAN NONE, which is
//     what CLEARS the last run's slice after a New or an Open instead of
//     leaving it floating inside the geometry being edited (F-R9, G6-D2);
//   * A CLICK COUNTS ONLY WHERE ITS ANSWER CAN BE RECORDED (the G6f review,
//     and the review of it). A pick is answered against the plane that was
//     DRAWN - the value the aim carries across the frame boundary, not the one
//     a newer callback has left in hand - and recorded against the plane the
//     REQUEST names, so the two must index the same grid axes; and a picture
//     that drew no cells is nothing to aim at;
//   * AND THE LAYOUT RULE (F-D8), which decides whether a panel is reachable at
//     all - the question that has now gone wrong twice - together with the
//     number written back into the ini, which must never be behind the one
//     read.

#include "heatmap_view.hpp"
#include "layout.hpp"
#include "mesh_plane.hpp"
#include "run_scene.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cmath>
#include <cstddef>
#include <limits>
#include <span>
#include <vector>

using nse::app::build_heatmap_positions;
using nse::app::build_heatmap_scalars;
using nse::app::heatmap_aim;
using nse::app::heatmap_display_cost;
using nse::app::heatmap_sample_kind_attribute;
using nse::app::heatmap_view;
using nse::app::heatmap_visible;
using nse::app::HeatmapAim;
using nse::app::HeatmapDisplay;
using nse::app::HeatmapPositionKey;
using nse::app::HeatmapPositions;
using nse::app::HeatmapSampleKind;
using nse::app::HeatmapScalarKey;
using nse::app::HeatmapScalars;
using nse::app::HeatmapScale;
using nse::app::HeatmapView;
using nse::app::kHeatmapVerticesPerCell;
using nse::app::kLayoutVersion;
using nse::app::layout_decision;
using nse::app::layout_preset_name;
using nse::app::layout_version_to_store;
using nse::app::LayoutPreset;
using nse::app::mesh_plane_point;
using nse::app::render_mapping;
using nse::app::render_position;
using nse::app::RenderMapping;
using nse::app::RunInvariants;
using nse::app::RunSnapshot;
using nse::app::RunState;
using nse::app::SceneBounds;
using nse::app::SceneGeometry;
using nse::app::SceneSelection;
using nse::app::SnapshotRequest;
using nse::core::Vec3;
using nse::sim::MeshAxis;

namespace
{

// A PICTURE WITH NO RUN BEHIND IT, built through the PRODUCTION derivation.
// The invariants and the slice are synthetic - what matters here is the cell
// grid and the samples, and a real run cannot be made to produce a chosen value
// in a chosen voxel - but `heatmap_view()` is the real one, so these cases
// exercise the plane geometry, the cell grid and the scale rule the panel gets.
HeatmapView synthetic_view(Vec3 lo, Vec3 hi, std::size_t n, MeshAxis axis,
                           std::size_t index, std::span<const double> values,
                           const HeatmapDisplay &display,
                           std::size_t shown_stride = 0)
{
  RunInvariants invariants;
  invariants.has_mesh = true;
  invariants.mesh_nx = invariants.mesh_ny = invariants.mesh_nz = n;
  invariants.mesh_quantity = "flux_per_cm2_per_history";
  invariants.scene.mesh_bounds = {true, lo, hi};
  invariants.scene.mesh_nx = n;
  invariants.scene.mesh_ny = n;
  invariants.scene.mesh_nz = n;

  const nse::app::MeshPlaneExtent extent =
      nse::app::plane_extent(axis, n, n, n);
  RunSnapshot frame;
  frame.run_id = 1;
  frame.progress.histories_done = 1;
  nse::app::MeshSliceSnapshot &slice = frame.mesh;
  slice.available = true;
  slice.axis = axis;
  slice.index = index;
  slice.planes = extent.planes;
  slice.rows = extent.rows;
  slice.cols = extent.cols;
  // `shown_stride` 0 is the whole plane; 2 shows every other index, which is
  // the sampled picture the cell grid is a grid of blocks for.
  const std::size_t stride = shown_stride == 0 ? 1 : shown_stride;
  for(std::size_t row = 0; row < extent.rows; row += stride)
    slice.row_index.push_back(row);
  for(std::size_t col = 0; col < extent.cols; col += stride)
    slice.col_index.push_back(col);
  slice.shown_rows = slice.row_index.size();
  slice.shown_cols = slice.col_index.size();
  slice.sampled =
      slice.shown_rows != slice.rows || slice.shown_cols != slice.cols;
  for(std::size_t at = 0; at < slice.shown_rows * slice.shown_cols; ++at)
  {
    slice.value.push_back(at < values.size() ? values[at] : 1.0 + double(at));
    slice.relative_error.push_back(0.1);
  }

  SnapshotRequest request;
  request.mesh_axis = axis;
  request.mesh_index = index;
  return heatmap_view(RunState::finished, &invariants, &frame, request,
                      display);
}

HeatmapView square_view(std::size_t n = 4, std::size_t shown_stride = 0)
{
  return synthetic_view({-2, -2, -2}, {2, 2, 2}, n, MeshAxis::z, 1, {},
                        HeatmapDisplay{}, shown_stride);
}

// A FRAME WHOSE SLICE HAS NOT BEEN READ INTO IT YET - the `waiting` picture,
// which a live run holds until its next publisher callback. Its plane is the
// REQUEST's rectangle, so the panel can say where the numbers will be; its cell
// grid is empty, so nothing at all is drawn.
HeatmapView unfilled_view()
{
  RunInvariants invariants;
  invariants.has_mesh = true;
  invariants.mesh_nx = invariants.mesh_ny = invariants.mesh_nz = 4;
  invariants.mesh_quantity = "flux_per_cm2_per_history";
  invariants.scene.mesh_bounds = {true, {-2, -2, -2}, {2, 2, 2}};
  invariants.scene.mesh_nx = invariants.scene.mesh_ny =
      invariants.scene.mesh_nz = 4;

  RunSnapshot frame;
  frame.run_id = 1;
  frame.progress.histories_done = 1;
  // `frame.mesh.available` stays false - an unsettled master is answered with a
  // slice that is not there rather than with a throw (run_snapshot.cpp).

  SnapshotRequest request;
  request.mesh_axis = MeshAxis::z;
  request.mesh_index = 1;
  return heatmap_view(RunState::running, &invariants, &frame, request,
                      HeatmapDisplay{});
}

RenderMapping unit_mapping()
{
  const auto map = render_mapping(SceneBounds{true, {-2, -2, -2}, {2, 2, 2}});
  REQUIRE(map.has_value());
  return *map;
}

} // namespace

TEST_CASE("heatmap buffer: every cell sits at its own corners",
          "[app][heatmap][buffer]")
{
  // Both the unsampled picture (one cell per voxel) and a sampled one (blocks
  // between the midpoints of neighbouring shown voxels), because the cell grid
  // is the thing being placed and the two are its two shapes.
  const std::size_t stride = GENERATE_COPY(std::size_t{0}, std::size_t{2});
  const HeatmapView view = square_view(4, stride);
  REQUIRE(view.cells.available);
  const RenderMapping mapping = unit_mapping();

  const HeatmapPositions positions = build_heatmap_positions(view, mapping);
  REQUIRE(positions.valid);
  REQUIRE(positions.cells == view.cells.rows.size() * view.cells.cols.size());
  REQUIRE(positions.vertices.size() ==
          positions.cells * kHeatmapVerticesPerCell);

  std::size_t at = 0;
  for(const nse::app::MeshCellSpan &row : view.cells.rows)
    for(const nse::app::MeshCellSpan &col : view.cells.cols)
    {
      const auto corner = [&](double r, double c) {
        const auto p =
            render_position(mesh_plane_point(view.plane, r, c), mapping);
        REQUIRE(p.has_value());
        return *p;
      };
      // Two triangles over the cell's own rectangle, in the plane's own row and
      // column coordinates - the SAME `mesh_plane_point` the picking ray is
      // answered against, so a click and the cell under it cannot be placed by
      // two rules.
      const std::array<std::array<float, 3>, kHeatmapVerticesPerCell> want{
          corner(row.lo_cm, col.lo_cm), corner(row.lo_cm, col.hi_cm),
          corner(row.hi_cm, col.hi_cm), corner(row.lo_cm, col.lo_cm),
          corner(row.hi_cm, col.hi_cm), corner(row.hi_cm, col.lo_cm)};
      for(const std::array<float, 3> &vertex : want)
        CHECK(positions.vertices[at++] == vertex);
    }
  CHECK(at == positions.vertices.size());
}

TEST_CASE("heatmap buffer: one unrepresentable corner clears the whole picture",
          "[app][heatmap][buffer]")
{
  // A box whose FIRST cells map into float and whose last does not: the map is
  // affine, so |p| grows along the row, and 4 / 1e-38 is past the largest float
  // while 3 / 1e-38 is not. That is what makes this a PREFIX to discard rather
  // than a buffer that was never going to have anything in it.
  const HeatmapView view = synthetic_view({0, 0, 0}, {4, 4, 4}, 4, MeshAxis::z,
                                          0, {}, HeatmapDisplay{});
  REQUIRE(view.cells.available);
  const RenderMapping wide{{0, 0, 0}, 1e-38};

  // The prefix really is representable, so the clearing below is a choice and
  // not an accident of the input.
  CHECK(render_position(mesh_plane_point(view.plane, 1.0, 1.0), wide)
            .has_value());
  CHECK_FALSE(render_position(mesh_plane_point(view.plane, 4.0, 4.0), wide)
                  .has_value());

  const HeatmapPositions positions = build_heatmap_positions(view, wide);
  CHECK_FALSE(positions.valid);
  CHECK(positions.vertices.empty());
  CHECK(positions.cells == 0);
  CHECK_FALSE(positions.message.empty());

  // AND THE SCALARS ARE UNAFFECTED, because they are a different stream with a
  // different failure mode: what the renderer does about a picture with
  // positions for no cells and scalars for sixteen is refuse to draw it, which
  // is where the two counts are compared.
  const HeatmapScalars scalars = build_heatmap_scalars(view);
  CHECK(scalars.valid);
  CHECK(scalars.cells == 16);
}

TEST_CASE("heatmap buffer: the three sample kinds reach their own attribute",
          "[app][heatmap][buffer]")
{
  // A LOG scale over a plane holding a positive value, a zero and a NaN, which
  // is the one input that produces all three kinds at once (E-D8).
  HeatmapDisplay display;
  display.scale = HeatmapScale::log;
  const std::vector<double> values{
      1.0, 0.0, std::numeric_limits<double>::quiet_NaN(), 100.0};
  const HeatmapView view = synthetic_view({-2, -2, -2}, {2, 2, 2}, 2,
                                          MeshAxis::z, 0, values, display);
  REQUIRE(view.cells.available);
  REQUIRE(view.samples.size() == 4);
  CHECK(view.samples[0].kind == HeatmapSampleKind::value);
  CHECK(view.samples[1].kind == HeatmapSampleKind::under_range);
  CHECK(view.samples[2].kind == HeatmapSampleKind::no_value);
  CHECK(view.samples[3].kind == HeatmapSampleKind::value);

  const HeatmapScalars scalars = build_heatmap_scalars(view);
  REQUIRE(scalars.valid);
  REQUIRE(scalars.vertices.size() == 4 * kHeatmapVerticesPerCell);
  // THE THREE ATTRIBUTE VALUES ARE DISTINCT, which is what stops a shader
  // reading one kind as another.
  CHECK(heatmap_sample_kind_attribute(HeatmapSampleKind::value) == 0.0f);
  CHECK(heatmap_sample_kind_attribute(HeatmapSampleKind::no_value) == 1.0f);
  CHECK(heatmap_sample_kind_attribute(HeatmapSampleKind::under_range) == 2.0f);

  for(std::size_t cell = 0; cell < 4; ++cell)
    for(std::size_t v = 0; v < kHeatmapVerticesPerCell; ++v)
    {
      const auto &vertex = scalars.vertices[cell * kHeatmapVerticesPerCell + v];
      CHECK(vertex.kind ==
            heatmap_sample_kind_attribute(view.samples[cell].kind));
      // AND NEITHER OFF-RAMP KIND CARRIES A POSITION ON THE RAMP. A sentinel
      // position would be two meanings in one float, which is how "no value"
      // acquires a plausible colour.
      if(view.samples[cell].kind == HeatmapSampleKind::value)
        CHECK(vertex.position == view.samples[cell].position);
      else
        CHECK(vertex.position == 0.0f);
    }
}

TEST_CASE("heatmap buffer: the position key moves on the plane, the grid and "
          "the mapping",
          "[app][heatmap][buffer]")
{
  HeatmapPositionKey key;
  const HeatmapView plane_one = square_view();
  const RenderMapping mapping = unit_mapping();

  // The first call always uploads: there is nothing on the GPU to compare with.
  CHECK(key.update(1, true, plane_one.plane, plane_one.cells, mapping));
  CHECK_FALSE(key.update(1, true, plane_one.plane, plane_one.cells, mapping));

  // A DIFFERENT PLANE OF THE SAME MESH, which moves the rectangle along its
  // normal.
  const HeatmapView plane_two = synthetic_view(
      {-2, -2, -2}, {2, 2, 2}, 4, MeshAxis::z, 2, {}, HeatmapDisplay{});
  CHECK(key.update(1, true, plane_two.plane, plane_two.cells, mapping));
  CHECK_FALSE(key.update(1, true, plane_two.plane, plane_two.cells, mapping));

  // A SAMPLED GRID over the same plane: the rectangle is identical and the
  // CELLS are not, which is exactly the change a display budget makes.
  const HeatmapView sampled = synthetic_view(
      {-2, -2, -2}, {2, 2, 2}, 4, MeshAxis::z, 2, {}, HeatmapDisplay{}, 2);
  REQUIRE(sampled.plane == plane_two.plane);
  CHECK(key.update(1, true, sampled.plane, sampled.cells, mapping));

  // THE RENDER MAPPING, which is what a scene whose bounds grew hands the
  // buffer - and the one thing a camera GESTURE never changes.
  const RenderMapping other{{1, 0, 0}, 2.0};
  CHECK(key.update(1, true, sampled.plane, sampled.cells, other));
  CHECK_FALSE(key.update(1, true, sampled.plane, sampled.cells, other));

  // THE RUN IDENTITY and the visibility decision, which is what CLEARS the
  // picture rather than leaving the last run's slice on screen.
  CHECK(key.update(2, true, sampled.plane, sampled.cells, other));
  CHECK(key.update(2, false, sampled.plane, sampled.cells, other));
  CHECK_FALSE(key.update(2, false, sampled.plane, sampled.cells, other));

  // AND THE VALUES ARE NOT IN IT. A live run re-uploads the SCALARS alone,
  // which is E-D3's requirement expressed as a buffer rather than a promise.
  HeatmapDisplay log;
  log.scale = HeatmapScale::log;
  const HeatmapView rescaled =
      synthetic_view({-2, -2, -2}, {2, 2, 2}, 4, MeshAxis::z, 2, {}, log, 2);
  CHECK_FALSE(key.update(2, false, rescaled.plane, rescaled.cells, other));
}

TEST_CASE("heatmap buffer: the scalar key moves on the values and the scale",
          "[app][heatmap][buffer]")
{
  HeatmapScalarKey key;
  const HeatmapView linear = square_view();
  CHECK(key.update(1, true, linear.samples));
  CHECK_FALSE(key.update(1, true, linear.samples));

  // A SCALE CHANGE, which reads no tally at all and rebuilds this stream alone.
  HeatmapDisplay log;
  log.scale = HeatmapScale::log;
  const HeatmapView logarithmic =
      synthetic_view({-2, -2, -2}, {2, 2, 2}, 4, MeshAxis::z, 1, {}, log);
  REQUIRE(logarithmic.samples.size() == linear.samples.size());
  CHECK(key.update(1, true, logarithmic.samples));
  CHECK_FALSE(key.update(1, true, logarithmic.samples));

  // NEW NUMBERS FROM THE SAME PLANE - a progress callback that actually moved
  // something.
  const std::vector<double> moved{5.0, 6.0, 7.0, 8.0};
  const HeatmapView later = synthetic_view(
      {-2, -2, -2}, {2, 2, 2}, 2, MeshAxis::z, 0, moved, HeatmapDisplay{});
  CHECK(key.update(1, true, later.samples));

  // AND THE MAPPING IS NOT IN IT: a camera gesture, a resize and a scene whose
  // bounds grew all leave this stream alone.
  CHECK_FALSE(key.update(1, true, later.samples));
  CHECK(key.update(1, false, later.samples));
  CHECK(key.update(3, false, later.samples));
}

TEST_CASE("heatmap buffer: a suppressed picture clears rather than persists",
          "[app][heatmap][buffer]")
{
  // THE DRAW-TIME FENCE, the same three clauses `visible_tracks` keeps (F-R9).
  const SceneGeometry geometry;
  RunSnapshot frame;
  frame.run_id = 7;
  SceneSelection run{&geometry, 7, true, {}};
  CHECK(heatmap_visible(run, &frame));
  // A working preview suppresses overlays: pending edits must never relocate a
  // recorded result.
  SceneSelection preview{&geometry, 0, false, {}};
  CHECK_FALSE(heatmap_visible(preview, &frame));
  // A frame belonging to ANOTHER run is another picture's.
  SceneSelection other{&geometry, 9, true, {}};
  CHECK_FALSE(heatmap_visible(other, &frame));
  // And no frame at all draws nothing.
  CHECK_FALSE(heatmap_visible(run, nullptr));

  // A SUPPRESSED PICTURE IS AN EMPTY BUFFER AND NOT A MISSING ONE, which is
  // what clears the old slice off the screen.
  const HeatmapView nothing;
  const HeatmapPositions positions =
      build_heatmap_positions(nothing, unit_mapping());
  const HeatmapScalars scalars = build_heatmap_scalars(nothing);
  CHECK(positions.valid);
  CHECK(positions.vertices.empty());
  CHECK(scalars.valid);
  CHECK(scalars.vertices.empty());
  CHECK(heatmap_display_cost(nothing).cells == 0);
}

TEST_CASE("heatmap buffer: a click counts only where it can be recorded",
          "[app][heatmap][buffer]")
{
  // THE DEFECT THIS PINS (the G6f review). A pick is ANSWERED against the plane
  // on screen and RECORDED against the plane the request names - the snapshot
  // fill reads `row` and `col` with the axis of the slice it is FILLING. Those
  // index (y, z) on x and (x, y) on z, so for as long as the drawn axis is
  // behind the requested one - until the next publisher callback, which on the
  // committed cask is tens of seconds - a click recorded a voxel the user never
  // pointed at, in a plane they were not looking at.
  HeatmapDisplay display;
  const HeatmapView view = square_view();
  REQUIRE(view.axis == view.requested_axis);
  const HeatmapAim drawn = heatmap_aim(view, display, true);
  CHECK(drawn.drawn);
  CHECK(nse::app::heatmap_pickable(drawn, view.requested_axis));

  // THE AIM CARRIES THE DRAWN PLANE ITSELF, which is what stops the answer
  // being re-derived from a view the picture was never made from (the review of
  // that review): main holds this across the frame boundary exactly as it holds
  // the camera pose, because a callback replaces the plane at the START of the
  // frame that answers a click made against the picture drawn at the END of the
  // one before.
  CHECK(drawn.plane == view.plane);
  CHECK(drawn.plane.axis == view.axis);

  // A PICTURE WHOSE AXIS IS NOT THE ONE ASKED FOR IS NOT PICKABLE. That is the
  // whole defect: the user has moved the control, the drawn slice has not
  // caught up, and the pair a click would produce means something else in the
  // plane it would be recorded in.
  CHECK_FALSE(nse::app::heatmap_pickable(drawn, MeshAxis::x));

  // BUT AN INDEX THAT IS BEHIND STILL IS, and that half is deliberate: every
  // plane of one stack indexes the same two grid axes, which is what lets a
  // crosshair hold still while a user steps through them. The rule takes an
  // AXIS and no index at all, which is that statement in the signature; the
  // drawn plane here is z:1, and z:2 - or any other z - is still pickable.
  REQUIRE(drawn.plane.index == 1);
  CHECK(nse::app::heatmap_pickable(drawn, MeshAxis::z));

  // A SUPPRESSED PICTURE IS NOT PICKABLE, for the reason it is not drawable.
  CHECK_FALSE(heatmap_aim(view, display, false).drawn);

  // NOR IS A PICTURE WITH NOTHING IN IT. A frame whose slice has not been read
  // yet still names a plane - `heatmap_view` gives it the request's rectangle
  // so the panel can say where the numbers will be - and draws NO cells at all.
  // Its rectangle is perfectly aimable, so without this clause a click through
  // an empty viewport moved the selection with nothing on screen to point at:
  // the hidden slice's defect, reached from the other side.
  const HeatmapView unfilled = unfilled_view();
  REQUIRE(unfilled.plane.available);
  REQUIRE_FALSE(unfilled.cells.available);
  CHECK(heatmap_display_cost(unfilled).cells == 0);
  CHECK_FALSE(heatmap_aim(unfilled, display, true).drawn);

  // NOR IS A HIDDEN ONE. Visibility stays a draw decision that rebuilds no
  // buffer (F-D3); what it also decides is whether there is anything to aim at,
  // and a click through a hidden slice would replace the selection a user hid
  // it to look around.
  display.visible = false;
  CHECK_FALSE(heatmap_aim(view, display, true).drawn);
  CHECK_FALSE(nse::app::heatmap_pickable(heatmap_aim(view, display, true),
                                         view.requested_axis));
}

TEST_CASE("heatmap buffer: the cost is the buffers it builds",
          "[app][heatmap][buffer]")
{
  const HeatmapView view = square_view();
  const nse::app::HeatmapDisplayCost cost = heatmap_display_cost(view);
  const HeatmapPositions positions =
      build_heatmap_positions(view, unit_mapping());
  const HeatmapScalars scalars = build_heatmap_scalars(view);
  REQUIRE(positions.valid);
  REQUIRE(scalars.valid);
  CHECK(cost.cells == positions.cells);
  CHECK(cost.vertices == positions.vertices.size());
  CHECK(cost.vertices == scalars.vertices.size());
  // Both streams, staged and on the GPU - the arithmetic the panel prints, said
  // once so the panel and the buffers cannot disagree.
  CHECK(cost.staging_bytes ==
        positions.vertices.size() * sizeof(std::array<float, 3>) +
            scalars.vertices.size() * sizeof(nse::app::HeatmapScalarVertex));
  CHECK(cost.gpu_bytes == cost.staging_bytes);
}

TEST_CASE("app layout: a stored layout older than this build is rebuilt once",
          "[app][layout]")
{
  // THE QUESTION THIS ANSWERS is whether a panel is reachable at all, and it
  // has gone wrong twice: the Files panel and the Tracks panel were each
  // invisible to anyone with an existing `imgui.ini`, because the default
  // layout was built only when the dock root was empty.
  CHECK(kLayoutVersion == 3);
  CHECK(layout_decision(true, 0, false).rebuild); // a first run
  CHECK(layout_decision(true, kLayoutVersion, false).rebuild);
  // AN INI WITH NO VERSION AT ALL is every layout written before G6f, and it is
  // the case the whole rule exists for.
  CHECK(layout_decision(false, 0, false).rebuild);
  CHECK(layout_decision(false, 2, false).rebuild);
  CHECK(layout_decision(false, kLayoutVersion - 1, false).rebuild);
  // THIS BUILD'S OWN LAYOUT IS LEFT ALONE, which is what makes a user's
  // arrangement survive the next run.
  CHECK_FALSE(layout_decision(false, 3, false).rebuild);
  CHECK_FALSE(layout_decision(false, kLayoutVersion, false).rebuild);
  // AND SO IS A LATER BUILD'S. Rebuilding it here would throw that build's
  // arrangement away every time the two were used in turn - a loop neither of
  // them could win.
  CHECK_FALSE(layout_decision(false, kLayoutVersion + 1, false).rebuild);
  // RESET WORKS WHATEVER THE STORED VERSION SAYS: it is the door out of an
  // arrangement a user has broken, and a menu item that did nothing on a
  // current ini would be one that lies.
  CHECK(layout_decision(false, kLayoutVersion, true).rebuild);
  CHECK(layout_decision(false, kLayoutVersion + 1, true).rebuild);

  // EVERY ANSWER CARRIES ITS REASON, including the ones that are no - a reader
  // of the value never has to infer it from the flag.
  CHECK(std::string(layout_decision(false, 0, false).reason).size() > 0);
  CHECK(
      std::string(layout_decision(false, kLayoutVersion, false).reason).size() >
      0);

  // AND THE NUMBER WRITTEN BACK IS NEVER BEHIND THE ONE READ (the G6f review),
  // which is the half that makes "a later build's layout is left alone" hold
  // past the first ini save. ImGui rewrites the whole file whenever settings
  // are dirty and again on shutdown, so a handler that always wrote THIS
  // build's number lowered a later build's version while leaving its layout -
  // and that build then rebuilt, and lost the user's arrangement, every time
  // the two were used in turn.
  CHECK(layout_version_to_store(0) == kLayoutVersion);
  CHECK(layout_version_to_store(2) == 3);
  CHECK(layout_version_to_store(kLayoutVersion - 1) == kLayoutVersion);
  CHECK(layout_version_to_store(kLayoutVersion) == kLayoutVersion);
  CHECK(layout_version_to_store(kLayoutVersion + 1) == kLayoutVersion + 1);
}

TEST_CASE("app layout: preset names match LayoutPreset values", "[app][layout]")
{
  CHECK(std::string(layout_preset_name(LayoutPreset::standard)) == "Standard");
  CHECK(std::string(layout_preset_name(LayoutPreset::split_analysis)) ==
        "Split Analysis");
  CHECK(std::string(layout_preset_name(LayoutPreset::focus_3d)) == "3D Focus");
}

TEST_CASE("app layout: preset keys round-trip and fall back to standard",
          "[app][layout]")
{
  CHECK(kLayoutVersion == 3);
  CHECK(std::string(nse::app::layout_preset_key(LayoutPreset::standard)) ==
        "standard");
  CHECK(
      std::string(nse::app::layout_preset_key(LayoutPreset::split_analysis)) ==
      "split_analysis");
  CHECK(std::string(nse::app::layout_preset_key(LayoutPreset::focus_3d)) ==
        "focus_3d");

  CHECK(nse::app::parse_layout_preset("standard") == LayoutPreset::standard);
  CHECK(nse::app::parse_layout_preset("split_analysis") ==
        LayoutPreset::split_analysis);
  CHECK(nse::app::parse_layout_preset("focus_3d") == LayoutPreset::focus_3d);

  CHECK(nse::app::parse_layout_preset("") == LayoutPreset::standard);
  CHECK(nse::app::parse_layout_preset("unknown") == LayoutPreset::standard);
  CHECK(nse::app::parse_layout_preset("Standard") == LayoutPreset::standard);
}
