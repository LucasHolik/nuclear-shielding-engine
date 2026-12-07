#include "viewport_guides.hpp"

#include "mesh_plane.hpp"

#include <cmath>
#include <cstddef>
#include <utility>

namespace nse::app
{
namespace
{

bool finite_vec3(const core::Vec3 &v)
{
  return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

bool emit_segment(std::vector<ViewportGuideLine> &lines, core::Vec3 a_cm,
                  core::Vec3 b_cm, const RenderMapping &map,
                  const std::array<float, 4> &color)
{
  const auto a = render_position(a_cm, map);
  const auto b = render_position(b_cm, map);
  if(!a || !b)
    return false;
  lines.push_back({*a, *b, color});
  return true;
}

void append_selected_voxel(ViewportGuides &guides, bool working_preview,
                           const RunInvariants *invariants,
                           const RunSnapshot *frame, const RenderMapping &map)
{
  if(working_preview || invariants == nullptr || frame == nullptr ||
     !frame->mesh.available || !frame->mesh.selected.available)
    return;

  const MeshPlaneGeometry plane =
      mesh_plane_geometry(*invariants, frame->mesh.axis, frame->mesh.index);
  const std::size_t row = frame->mesh.selected.row;
  const std::size_t col = frame->mesh.selected.col;
  if(!plane.available || row >= plane.extent.rows || col >= plane.extent.cols)
    return;

  const double r0 =
      plane.row_lo_cm + static_cast<double>(row) * plane.row_voxel_cm;
  const double r1 =
      (row + 1 == plane.extent.rows)
          ? plane.row_hi_cm
          : plane.row_lo_cm + static_cast<double>(row + 1) * plane.row_voxel_cm;
  const double c0 =
      plane.col_lo_cm + static_cast<double>(col) * plane.col_voxel_cm;
  const double c1 =
      (col + 1 == plane.extent.cols)
          ? plane.col_hi_cm
          : plane.col_lo_cm + static_cast<double>(col + 1) * plane.col_voxel_cm;

  const auto p00 = render_position(mesh_plane_point(plane, r0, c0), map);
  const auto p10 = render_position(mesh_plane_point(plane, r1, c0), map);
  const auto p11 = render_position(mesh_plane_point(plane, r1, c1), map);
  const auto p01 = render_position(mesh_plane_point(plane, r0, c1), map);
  if(!p00 || !p10 || !p11 || !p01)
    return;

  constexpr std::array<float, 4> kHighlightColor{1.0f, 0.90f, 0.25f, 1.0f};
  guides.lines.push_back({*p00, *p10, kHighlightColor});
  guides.lines.push_back({*p10, *p11, kHighlightColor});
  guides.lines.push_back({*p11, *p01, kHighlightColor});
  guides.lines.push_back({*p01, *p00, kHighlightColor});
  guides.has_selected_voxel = true;
}

void append_source_marker(ViewportGuides &guides, const sim::Scenario &working,
                          const RenderMapping &map)
{
  if(!std::isfinite(map.scale) || map.scale <= 0.0 ||
     !finite_vec3(working.source.position))
    return;

  const core::Vec3 pos = working.source.position;
  const double arm = 0.06 * map.scale;
  if(!std::isfinite(arm) || arm <= 0.0)
    return;

  constexpr std::array<float, 4> kSourceColor{1.0f, 0.62f, 0.15f, 1.0f};
  bool emitted = false;
  emitted |= emit_segment(guides.lines, pos - core::Vec3{arm, 0.0, 0.0},
                          pos + core::Vec3{arm, 0.0, 0.0}, map, kSourceColor);
  emitted |= emit_segment(guides.lines, pos - core::Vec3{0.0, arm, 0.0},
                          pos + core::Vec3{0.0, arm, 0.0}, map, kSourceColor);
  emitted |= emit_segment(guides.lines, pos - core::Vec3{0.0, 0.0, arm},
                          pos + core::Vec3{0.0, 0.0, arm}, map, kSourceColor);

  if(working.source.kind == sim::SourceKind::pencil_beam &&
     finite_vec3(working.source.direction))
  {
    const core::Vec3 dir = working.source.direction;
    const double norm = std::hypot(dir.x, dir.y, dir.z);
    if(std::isfinite(norm) && norm > 0.0)
    {
      const core::Vec3 u = dir / norm;
      const double shaft = 0.22 * map.scale;
      if(std::isfinite(shaft) && shaft > 0.0)
      {
        const core::Vec3 tip = pos + u * shaft;
        if(finite_vec3(tip))
        {
          emitted |= emit_segment(guides.lines, pos, tip, map, kSourceColor);
          const core::Vec3 ref = (std::abs(u.z) < 0.9)
                                     ? core::Vec3{0.0, 0.0, 1.0}
                                     : core::Vec3{1.0, 0.0, 0.0};
          const core::Vec3 raw_side = u.cross(ref);
          const double side_norm =
              std::hypot(raw_side.x, raw_side.y, raw_side.z);
          if(std::isfinite(side_norm) && side_norm > 0.0)
          {
            const core::Vec3 side = raw_side / side_norm;
            const double barb_back = 0.055 * map.scale;
            const double barb_side = 0.03 * map.scale;
            emitted |= emit_segment(guides.lines, tip,
                                    tip - u * barb_back + side * barb_side, map,
                                    kSourceColor);
            emitted |= emit_segment(guides.lines, tip,
                                    tip - u * barb_back - side * barb_side, map,
                                    kSourceColor);
          }
        }
      }
    }
  }
  guides.has_source = emitted;
}

void append_mesh_bounds(ViewportGuides &guides, const sim::Scenario &working,
                        bool working_preview, const RunInvariants *invariants,
                        const RenderMapping &map)
{
  bool active = false;
  core::Vec3 lo{};
  core::Vec3 hi{};
  if(!working_preview && invariants != nullptr)
  {
    if(invariants->has_mesh && invariants->scene.mesh_bounds.available)
    {
      active = true;
      lo = invariants->scene.mesh_bounds.lo;
      hi = invariants->scene.mesh_bounds.hi;
    }
  }
  else if(working.tallies.mesh.enabled)
  {
    active = true;
    lo = working.tallies.mesh.lo_cm;
    hi = working.tallies.mesh.hi_cm;
  }

  if(!active || !finite_vec3(lo) || !finite_vec3(hi) || !(lo.x < hi.x) ||
     !(lo.y < hi.y) || !(lo.z < hi.z))
    return;

  const std::array<core::Vec3, 8> corners_cm{{
      {lo.x, lo.y, lo.z},
      {hi.x, lo.y, lo.z},
      {hi.x, hi.y, lo.z},
      {lo.x, hi.y, lo.z},
      {lo.x, lo.y, hi.z},
      {hi.x, lo.y, hi.z},
      {hi.x, hi.y, hi.z},
      {lo.x, hi.y, hi.z},
  }};
  std::array<std::array<float, 3>, 8> q{};
  for(std::size_t i = 0; i < 8; ++i)
  {
    const auto p = render_position(corners_cm[i], map);
    if(!p)
      return;
    q[i] = *p;
  }

  constexpr std::array<std::pair<std::size_t, std::size_t>, 12> kEdges{{
      {0, 1},
      {1, 2},
      {2, 3},
      {3, 0},
      {4, 5},
      {5, 6},
      {6, 7},
      {7, 4},
      {0, 4},
      {1, 5},
      {2, 6},
      {3, 7},
  }};
  constexpr std::array<float, 4> kMeshColor{0.35f, 0.80f, 0.90f, 0.70f};
  for(const auto &[a, b] : kEdges)
    guides.lines.push_back({q[a], q[b], kMeshColor});
  guides.has_mesh_bounds = true;
}

void append_axes_triad(ViewportGuides &guides, const RenderMapping &map)
{
  if(!std::isfinite(map.scale) || map.scale <= 0.0)
    return;
  const double len = 0.18 * map.scale;
  if(!std::isfinite(len) || len <= 0.0)
    return;

  auto try_anchor = [&](core::Vec3 anchor) -> bool {
    const auto p0 = render_position(anchor, map);
    const auto px = render_position(anchor + core::Vec3{len, 0.0, 0.0}, map);
    const auto py = render_position(anchor + core::Vec3{0.0, len, 0.0}, map);
    const auto pz = render_position(anchor + core::Vec3{0.0, 0.0, len}, map);
    if(!p0 || !px || !py || !pz)
      return false;
    guides.lines.push_back({*p0, *px, {0.90f, 0.25f, 0.25f, 0.95f}});
    guides.lines.push_back({*p0, *py, {0.25f, 0.85f, 0.35f, 0.95f}});
    guides.lines.push_back({*p0, *pz, {0.30f, 0.60f, 0.95f, 0.95f}});
    guides.has_axes_triad = true;
    return true;
  };

  if(!try_anchor(core::Vec3{0.0, 0.0, 0.0}))
    try_anchor(map.origin);
}

} // namespace

ViewportGuides build_viewport_guides(const sim::Scenario &working,
                                     bool working_preview,
                                     const RunInvariants *invariants,
                                     const RunSnapshot *frame,
                                     const RenderMapping &map)
{
  ViewportGuides guides;
  append_selected_voxel(guides, working_preview, invariants, frame, map);
  append_source_marker(guides, working, map);
  append_mesh_bounds(guides, working, working_preview, invariants, map);
  append_axes_triad(guides, map);
  return guides;
}

} // namespace nse::app
