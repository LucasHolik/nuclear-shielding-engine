#include "viewport_guides.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <limits>

namespace
{

using nse::app::RenderMapping;
using nse::app::RunInvariants;
using nse::app::RunSnapshot;
using nse::app::ViewportGuides;
using nse::app::build_viewport_guides;
using nse::sim::MeshAxis;
using nse::sim::Scenario;
using nse::sim::SourceKind;

Scenario make_basic_scenario()
{
  Scenario s;
  s.name = "guides";
  s.histories = 10;
  s.shells.push_back({"shield", {"water", {}}, 10.0, 10.0, 1.0});
  s.source.kind = SourceKind::point_isotropic;
  s.source.position = {1.0, 2.0, 3.0};
  s.tallies.mesh.lo_cm = {-10.0, -10.0, -10.0};
  s.tallies.mesh.hi_cm = {10.0, 10.0, 10.0};
  return s;
}

RunInvariants make_mesh_invariants()
{
  RunInvariants inv;
  inv.has_mesh = true;
  inv.mesh_nx = 4;
  inv.mesh_ny = 4;
  inv.mesh_nz = 4;
  inv.scene.mesh_nx = 4;
  inv.scene.mesh_ny = 4;
  inv.scene.mesh_nz = 4;
  inv.scene.mesh_bounds = {true, {-10.0, -10.0, -10.0}, {10.0, 10.0, 10.0}};
  return inv;
}

} // namespace

TEST_CASE("viewport guides: preview mode emits source, axes, and optional mesh",
          "[app][viewport_guides]")
{
  Scenario s = make_basic_scenario();
  const RenderMapping map{{0.0, 0.0, 0.0}, 20.0};

  const ViewportGuides no_mesh =
      build_viewport_guides(s, true, nullptr, nullptr, map);
  CHECK_FALSE(no_mesh.has_selected_voxel);
  CHECK(no_mesh.has_source);
  CHECK_FALSE(no_mesh.has_mesh_bounds);
  CHECK(no_mesh.has_axes_triad);
  CHECK(no_mesh.lines.size() == 6); // 3 crosshair + 3 triad

  s.tallies.mesh.enabled = true;
  const ViewportGuides with_mesh =
      build_viewport_guides(s, true, nullptr, nullptr, map);
  CHECK_FALSE(with_mesh.has_selected_voxel);
  CHECK(with_mesh.has_source);
  CHECK(with_mesh.has_mesh_bounds);
  CHECK(with_mesh.has_axes_triad);
  CHECK(with_mesh.lines.size() == 18); // 3 crosshair + 12 mesh + 3 triad

  s.source.kind = SourceKind::pencil_beam;
  s.source.direction = {0.0, 0.0, 2.0};
  const ViewportGuides beam =
      build_viewport_guides(s, true, nullptr, nullptr, map);
  CHECK(beam.has_source);
  CHECK(beam.lines.size() == 21); // +1 shaft +2 barbs

  // Zero-norm pencil-beam direction omits shaft/barbs cleanly.
  s.source.direction = {0.0, 0.0, 0.0};
  const ViewportGuides bad_dir =
      build_viewport_guides(s, true, nullptr, nullptr, map);
  CHECK(bad_dir.has_source);
  CHECK(bad_dir.lines.size() == 18);
}

TEST_CASE("viewport guides: active run emits selected voxel and run mesh "
          "bounds",
          "[app][viewport_guides]")
{
  Scenario s = make_basic_scenario();
  s.tallies.mesh.enabled = false;
  const RenderMapping map{{0.0, 0.0, 0.0}, 20.0};
  const RunInvariants inv = make_mesh_invariants();

  RunSnapshot frame;
  frame.mesh.available = true;
  frame.mesh.axis = MeshAxis::z;
  frame.mesh.index = 1; // centre at z = -10 + 1.5 * 5 = -2.5 cm -> -0.125f
  frame.mesh.selected.available = true;
  frame.mesh.selected.row = 1; // x in [-5, 0] -> [-0.25f, 0.0f]
  frame.mesh.selected.col = 2; // y in [0, 5] -> [0.0f, 0.25f]

  const ViewportGuides active =
      build_viewport_guides(s, false, &inv, &frame, map);
  CHECK(active.has_selected_voxel);
  CHECK(active.has_source);
  CHECK(active.has_mesh_bounds);
  CHECK(active.has_axes_triad);
  CHECK(active.lines.size() == 22); // 4 voxel + 3 source + 12 mesh + 3 triad

  for(std::size_t i = 0; i < 4; ++i)
  {
    CHECK(std::abs(active.lines[i].a[2] - (-0.125f)) < 1e-6f);
    CHECK(std::abs(active.lines[i].b[2] - (-0.125f)) < 1e-6f);
  }

  // Working preview suppresses selected voxel and uses working mesh.enabled.
  const ViewportGuides preview =
      build_viewport_guides(s, true, &inv, &frame, map);
  CHECK_FALSE(preview.has_selected_voxel);
  CHECK_FALSE(preview.has_mesh_bounds);

  // Out-of-range voxel selection is skipped cleanly.
  frame.mesh.selected.row = 99;
  const ViewportGuides oob = build_viewport_guides(s, false, &inv, &frame, map);
  CHECK_FALSE(oob.has_selected_voxel);
  CHECK(oob.has_mesh_bounds);
}

TEST_CASE("viewport guides: unrepresentable or degenerate inputs drop cleanly",
          "[app][viewport_guides]")
{
  Scenario s = make_basic_scenario();
  s.tallies.mesh.enabled = true;

  const ViewportGuides bad_scale =
      build_viewport_guides(s, true, nullptr, nullptr, {{0.0, 0.0, 0.0}, 0.0});
  CHECK_FALSE(bad_scale.has_selected_voxel);
  CHECK_FALSE(bad_scale.has_source);
  CHECK_FALSE(bad_scale.has_mesh_bounds);
  CHECK_FALSE(bad_scale.has_axes_triad);
  CHECK(bad_scale.lines.empty());

  const RenderMapping map{{0.0, 0.0, 0.0}, 10.0};
  s.source.position = {std::numeric_limits<double>::quiet_NaN(), 0.0, 0.0};
  s.tallies.mesh.lo_cm = {5.0, -5.0, -5.0};
  s.tallies.mesh.hi_cm = {5.0, 5.0, 5.0}; // degenerate x span
  const ViewportGuides partial =
      build_viewport_guides(s, true, nullptr, nullptr, map);
  CHECK_FALSE(partial.has_source);
  CHECK_FALSE(partial.has_mesh_bounds);
  CHECK(partial.has_axes_triad);
  CHECK(partial.lines.size() == 3);

  // Unrepresentable {0,0,0} falls back to map.origin for the axes triad.
  Scenario far_s = make_basic_scenario();
  const RenderMapping far_map{{1e40, 0.0, 0.0}, 1.0};
  const ViewportGuides fallback =
      build_viewport_guides(far_s, true, nullptr, nullptr, far_map);
  CHECK_FALSE(fallback.has_source);
  CHECK(fallback.has_axes_triad);
  CHECK(fallback.lines.size() == 3);
}
