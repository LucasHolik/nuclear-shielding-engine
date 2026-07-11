#include "nse/geometry/csg_navigator.hpp"

#include <cassert>
#include <cmath>
#include <utility>

namespace nse::geometry
{

namespace
{

bool aabb_contains(const CompiledCell &c, const core::Vec3 &p)
{
  return p.x >= c.aabb_min.x - kAabbSlack && p.x <= c.aabb_max.x + kAabbSlack &&
         p.y >= c.aabb_min.y - kAabbSlack && p.y <= c.aabb_max.y + kAabbSlack &&
         p.z >= c.aabb_min.z - kAabbSlack && p.z <= c.aabb_max.z + kAabbSlack;
}

} // namespace

CsgNavigator::CsgNavigator(CompiledGeometry geometry) : g_(std::move(geometry))
{}

int CsgNavigator::find_cell(const core::Vec3 &pos) const
{
  const int n = g_.num_cells();
  for(int i = 0; i < n; ++i)
  {
    const CompiledCell &c = g_.cells[static_cast<std::size_t>(i)];
    if(!aabb_contains(c, pos))
      continue;
    if(cell_contains(g_, i, pos))
    {
#ifndef NDEBUG
      // D4: cells are non-overlapping — no later cell may also claim pos.
      for(int j = i + 1; j < n; ++j)
      {
        assert(!(aabb_contains(g_.cells[static_cast<std::size_t>(j)], pos) &&
                 cell_contains(g_, j, pos)) &&
               "overlapping CSG cells: a point belongs to two cells (D4)");
      }
#endif
      return i;
    }
  }
  return kOutside;
}

int CsgNavigator::cell_ahead(const core::Vec3 &pos, const core::Vec3 &dir) const
{
  const int n = g_.num_cells();
  for(int i = 0; i < n; ++i)
  {
    if(aabb_contains(g_.cells[static_cast<std::size_t>(i)], pos) &&
       cell_contains_along(g_, i, pos, dir))
      return i;
  }
  return kOutside;
}

double CsgNavigator::nearest_crossing(const CompiledCell &cell,
                                      const core::Vec3 &pos,
                                      const core::Vec3 &dir) const
{
  double best = infinity();
  for(std::uint32_t i = cell.surface_begin; i < cell.surface_end; ++i)
  {
    const Surface &s = g_.surfaces[g_.cell_surfaces[i]];
    const double d = distance_to_surface(s, pos, dir);
    if(d < best)
      best = d;
  }
  return best;
}

double CsgNavigator::nearest_crossing_any(const core::Vec3 &pos,
                                          const core::Vec3 &dir) const
{
  double best = infinity();
  for(const Surface &s : g_.surfaces)
  {
    const double d = distance_to_surface(s, pos, dir);
    if(d < best)
      best = d;
  }
  return best;
}

double CsgNavigator::distance_to_boundary(const core::Vec3 &pos,
                                          const core::Vec3 &dir,
                                          int current_cell) const
{
  // The cell the ray travels through JUST AHEAD of pos — for a point
  // strictly inside a cell this is find_cell(pos); for a point exactly on a
  // boundary it is the cell being entered, which keeps the documented
  // convention "on a boundary moving off it -> the crossing to the *next*
  // surface" (exactly SlabGeometry's behaviour on its planes). When the
  // caller's hint verifies, the O(cells) scan is skipped entirely — the
  // common flight step pays one membership check (D4 non-overlap makes the
  // verified hint and the scan agree by construction).
  int cell;
  if(current_cell >= 0 && current_cell < g_.num_cells() &&
     cell_contains_along(g_, current_cell, pos, dir))
    cell = current_cell;
  else
    cell = cell_ahead(pos, dir);

  if(cell != kOutside)
  {
    // Inside: walk this cell's surface crossings until the expression
    // flips. Each iteration advances by > kSurfaceTolerance, and a surface
    // contributes at most two real crossings, so the bound is generous.
    const CompiledCell &c = g_.cells[static_cast<std::size_t>(cell)];
    const int max_iter =
        4 * static_cast<int>(c.surface_end - c.surface_begin) + 8;
    double t = 0.0;
    for(int iter = 0; iter < max_iter; ++iter)
    {
      const double d = nearest_crossing(c, pos + dir * t, dir);
      if(!std::isfinite(d))
        return infinity(); // leaving through the outermost surface
      t += d;
      if(!cell_contains_along(g_, cell, pos + dir * t, dir))
        return t; // the cell really ends here
      // A pseudo-crossing (far plane extension, internal union face):
      // keep walking.
    }
    assert(false && "distance_to_boundary: crossing iteration exhausted");
    return t > 0.0 ? t : infinity();
  }

  // Outside: distance to ENTRY into any cell (mirrors SlabGeometry, which
  // reports the front face for a point ahead of the stack). Walk crossings
  // over every surface until some cell claims the point just past one.
  const int max_iter = 4 * static_cast<int>(g_.surfaces.size()) + 8;
  double t = 0.0;
  for(int iter = 0; iter < max_iter; ++iter)
  {
    const double d = nearest_crossing_any(pos + dir * t, dir);
    if(!std::isfinite(d))
      return infinity(); // never meets the geometry
    t += d;
    if(cell_ahead(pos + dir * t, dir) != kOutside)
      return t; // enters a cell here
  }
  return infinity();
}

const data::Material *CsgNavigator::material(int cell) const
{
  if(cell < 0 || cell >= g_.num_cells())
    return nullptr;
  return g_.cells[static_cast<std::size_t>(cell)].material;
}

} // namespace nse::geometry
