#include "mesh_plane.hpp"

#include <algorithm>
#include <cmath>

namespace nse::app
{
namespace
{

// The rectangle's two edges, with the degenerate cases this file answers rather
// than divides by.
bool usable_span(double lo, double hi, std::size_t count)
{
  return count > 0 && std::isfinite(lo) && std::isfinite(hi) && hi > lo;
}

// Which voxel a coordinate falls in, clamped into range. The clamp is the same
// one `MeshGrid::voxel_of` makes and for the same reason: a point ON the box's
// high face is the last voxel read from the other side, not a voxel past the
// end.
std::size_t voxel_of(double at, double lo, double span, std::size_t count)
{
  const double scaled = std::floor((at - lo) / span);
  if(!(scaled > 0.0))
    return 0;
  const double top = static_cast<double>(count - 1);
  return static_cast<std::size_t>(scaled < top ? scaled : top);
}

// The write half of `axis_component`, which only this file needs.
void set_component(core::Vec3 &point, sim::MeshAxis axis, double value)
{
  switch(axis)
  {
  case sim::MeshAxis::x:
    point.x = value;
    return;
  case sim::MeshAxis::y:
    point.y = value;
    return;
  case sim::MeshAxis::z:
    break;
  }
  point.z = value;
}

} // namespace

MeshGridIndex plane_to_grid(sim::MeshAxis axis, std::size_t index,
                            std::size_t row, std::size_t col)
{
  switch(axis)
  {
  case sim::MeshAxis::x:
    return {index, row, col};
  case sim::MeshAxis::y:
    return {row, index, col};
  case sim::MeshAxis::z:
    break;
  }
  return {row, col, index};
}

MeshPlaneExtent plane_extent(sim::MeshAxis axis, std::size_t nx, std::size_t ny,
                             std::size_t nz)
{
  switch(axis)
  {
  case sim::MeshAxis::x:
    return {nx, ny, nz};
  case sim::MeshAxis::y:
    return {ny, nx, nz};
  case sim::MeshAxis::z:
    break;
  }
  return {nz, nx, ny};
}

MeshPlaneAxes plane_axes(sim::MeshAxis axis)
{
  // Read straight off `plane_to_grid`: for an x slice the row index is `j`,
  // which is the y axis, and the column index is `k`, which is z.
  switch(axis)
  {
  case sim::MeshAxis::x:
    return {sim::MeshAxis::y, sim::MeshAxis::z, sim::MeshAxis::x};
  case sim::MeshAxis::y:
    return {sim::MeshAxis::x, sim::MeshAxis::z, sim::MeshAxis::y};
  case sim::MeshAxis::z:
    break;
  }
  return {sim::MeshAxis::x, sim::MeshAxis::y, sim::MeshAxis::z};
}

double axis_component(const core::Vec3 &point, sim::MeshAxis axis)
{
  switch(axis)
  {
  case sim::MeshAxis::x:
    return point.x;
  case sim::MeshAxis::y:
    return point.y;
  case sim::MeshAxis::z:
    break;
  }
  return point.z;
}

const char *mesh_axis_name(sim::MeshAxis axis)
{
  switch(axis)
  {
  case sim::MeshAxis::x:
    return "x";
  case sim::MeshAxis::y:
    return "y";
  case sim::MeshAxis::z:
    break;
  }
  return "z";
}

MeshPlaneGeometry mesh_plane_geometry(const RunInvariants &invariants,
                                      sim::MeshAxis axis, std::size_t index)
{
  MeshPlaneGeometry plane;
  plane.axis = axis;
  plane.index = index;
  plane.axes = plane_axes(axis);

  // ONE COPY, NAMED (E-D2). `invariants.scene` carries the box and the counts
  // filled together from one grid at one site; the invariants' own
  // `mesh_nx/ny/nz` mirror them, and a case asserts the two agree.
  const RunScene &scene = invariants.scene;
  if(!invariants.has_mesh || !scene.mesh_bounds.available)
    return plane;
  plane.extent =
      plane_extent(axis, scene.mesh_nx, scene.mesh_ny, scene.mesh_nz);
  if(plane.extent.planes == 0 || index >= plane.extent.planes)
    return plane;

  const core::Vec3 &lo = scene.mesh_bounds.lo;
  const core::Vec3 &hi = scene.mesh_bounds.hi;
  const sim::MeshAxis row_axis = plane.axes.row;
  const sim::MeshAxis col_axis = plane.axes.col;
  const sim::MeshAxis normal_axis = plane.axes.normal;
  if(!usable_span(axis_component(lo, row_axis), axis_component(hi, row_axis),
                  plane.extent.rows) ||
     !usable_span(axis_component(lo, col_axis), axis_component(hi, col_axis),
                  plane.extent.cols) ||
     !usable_span(axis_component(lo, normal_axis),
                  axis_component(hi, normal_axis), plane.extent.planes))
    return plane;

  plane.row_lo_cm = axis_component(lo, row_axis);
  plane.row_hi_cm = axis_component(hi, row_axis);
  plane.col_lo_cm = axis_component(lo, col_axis);
  plane.col_hi_cm = axis_component(hi, col_axis);
  plane.row_voxel_cm = (plane.row_hi_cm - plane.row_lo_cm) /
                       static_cast<double>(plane.extent.rows);
  plane.col_voxel_cm = (plane.col_hi_cm - plane.col_lo_cm) /
                       static_cast<double>(plane.extent.cols);

  const double normal_lo = axis_component(lo, normal_axis);
  const double normal_voxel = (axis_component(hi, normal_axis) - normal_lo) /
                              static_cast<double>(plane.extent.planes);
  plane.normal_lo_cm = normal_lo + static_cast<double>(index) * normal_voxel;
  plane.normal_hi_cm = plane.normal_lo_cm + normal_voxel;
  // THE SAME ARITHMETIC `MeshGrid::voxel_centre` USES, not the midpoint of the
  // two faces above: the two differ in their last ulps, and a case pins this
  // against the engine's own centre.
  plane.normal_centre_cm =
      normal_lo + (static_cast<double>(index) + 0.5) * normal_voxel;

  plane.available = std::isfinite(plane.row_voxel_cm) &&
                    std::isfinite(plane.col_voxel_cm) &&
                    std::isfinite(plane.normal_centre_cm) &&
                    plane.row_voxel_cm > 0.0 && plane.col_voxel_cm > 0.0;
  return plane;
}

core::Vec3 mesh_plane_point(const MeshPlaneGeometry &plane, double row_cm,
                            double col_cm)
{
  core::Vec3 point{};
  set_component(point, plane.axes.row, row_cm);
  set_component(point, plane.axes.col, col_cm);
  set_component(point, plane.axes.normal, plane.normal_centre_cm);
  return point;
}

core::Vec3 mesh_voxel_centre(const MeshPlaneGeometry &plane, std::size_t row,
                             std::size_t col)
{
  return mesh_plane_point(
      plane,
      plane.row_lo_cm + (static_cast<double>(row) + 0.5) * plane.row_voxel_cm,
      plane.col_lo_cm + (static_cast<double>(col) + 0.5) * plane.col_voxel_cm);
}

std::vector<MeshCellSpan> mesh_cell_spans(double lo_cm, double hi_cm,
                                          double voxel_cm,
                                          std::span<const std::size_t> shown)
{
  std::vector<MeshCellSpan> spans;
  if(shown.empty() || !(voxel_cm > 0.0) || !std::isfinite(lo_cm) ||
     !std::isfinite(hi_cm) || !(hi_cm > lo_cm))
    return spans;

  // A SHOWN INDEX'S CENTRE, which is what the midpoints are taken between.
  const auto centre = [lo_cm, voxel_cm](std::size_t index) {
    return lo_cm + (static_cast<double>(index) + 0.5) * voxel_cm;
  };
  spans.reserve(shown.size());
  for(std::size_t a = 0; a < shown.size(); ++a)
  {
    MeshCellSpan span;
    span.index = shown[a];
    // CLIPPED TO THE BOX AT BOTH ENDS, which is what makes the first and last
    // cells reach the plane's edges. In the unsampled case the midpoint between
    // consecutive centres is the voxel face itself, so this is exactly one cell
    // per voxel with no special path.
    span.lo_cm =
        a == 0 ? lo_cm : 0.5 * (centre(shown[a - 1]) + centre(shown[a]));
    span.hi_cm = a + 1 == shown.size()
                     ? hi_cm
                     : 0.5 * (centre(shown[a]) + centre(shown[a + 1]));
    spans.push_back(span);
  }
  return spans;
}

MeshPictureGeometry mesh_picture_geometry(const MeshPlaneGeometry &plane,
                                          const MeshSliceSnapshot &slice)
{
  MeshPictureGeometry picture;
  // A COHERENCE CHECK AND NOT A FORMALITY: a picture placed with one plane's
  // rectangle and another plane's indices is a picture of nowhere, and the two
  // arrive from different places - the geometry off the invariants, the slice
  // off a published frame.
  if(!plane.available || !slice.available || slice.axis != plane.axis ||
     slice.index != plane.index || slice.rows != plane.extent.rows ||
     slice.cols != plane.extent.cols)
    return picture;
  picture.rows = mesh_cell_spans(plane.row_lo_cm, plane.row_hi_cm,
                                 plane.row_voxel_cm, slice.row_index);
  picture.cols = mesh_cell_spans(plane.col_lo_cm, plane.col_hi_cm,
                                 plane.col_voxel_cm, slice.col_index);
  picture.available = true;
  return picture;
}

std::size_t nearest_shown(std::span<const std::size_t> shown,
                          std::size_t original)
{
  if(shown.empty())
    return 0;
  // Strictly increasing by construction (`sampled_index`), so the first entry
  // at or past the target bounds the answer to two candidates.
  const auto it = std::lower_bound(shown.begin(), shown.end(), original);
  if(it == shown.begin())
    return 0;
  if(it == shown.end())
    return shown.size() - 1;
  const std::size_t above = static_cast<std::size_t>(it - shown.begin());
  const std::size_t below = above - 1;
  // TIES GO TO THE LOWER CELL, which is the same choice the world-coordinate
  // spans make for a centre landing exactly on a boundary.
  return (original - shown[below] <= shown[above] - original) ? below : above;
}

MeshPick pick_mesh_voxel(const MeshPlaneGeometry &plane, const CameraRay &ray)
{
  MeshPick pick;
  if(!plane.available)
    return pick;

  const double origin = axis_component(ray.origin, plane.axes.normal);
  const double direction = axis_component(ray.direction, plane.axes.normal);
  if(!std::isfinite(origin) || !std::isfinite(direction) || direction == 0.0)
    return pick; // parallel to the plane, or a ray that is not a ray
  const double t = (plane.normal_centre_cm - origin) / direction;
  // BEHIND THE EYE IS A MISS. The ray starts at the near plane, so a negative
  // distance is a slice the user is not looking at.
  if(!std::isfinite(t) || t < 0.0)
    return pick;

  const core::Vec3 at = ray.origin + ray.direction * t;
  const double row_cm = axis_component(at, plane.axes.row);
  const double col_cm = axis_component(at, plane.axes.col);
  if(!std::isfinite(row_cm) || !std::isfinite(col_cm))
    return pick;
  if(row_cm < plane.row_lo_cm || row_cm > plane.row_hi_cm ||
     col_cm < plane.col_lo_cm || col_cm > plane.col_hi_cm)
    return pick; // outside the plane's rectangle

  pick.hit = true;
  pick.point_cm = at;
  pick.row =
      voxel_of(row_cm, plane.row_lo_cm, plane.row_voxel_cm, plane.extent.rows);
  pick.col =
      voxel_of(col_cm, plane.col_lo_cm, plane.col_voxel_cm, plane.extent.cols);
  return pick;
}

} // namespace nse::app
