#pragma once

// Navigator (seam; Interface Segregation). The ONLY geometry surface the
// transport loop sees (plan section 2): "where am I" and "how far to the next
// boundary" — nothing about slabs, planes, or the future CSG tree. Phase 5's
// CSG navigator implements this SAME interface and drops in with no transport
// change.
//
// A cell is a region of one Material. Cell indices are opaque handles the
// loop passes back to material(); `kOutside` denotes the unbounded vacuum
// surrounding the geometry (a particle there has escaped).

#include "nse/core/vec3.hpp"

#include <limits>

namespace nse::data
{
class Material;
}

namespace nse::geometry
{

class Navigator
{
public:
  virtual ~Navigator();

  // The cell containing `pos`, or kOutside if `pos` is outside the
  // geometry. Position-only and deterministic on boundaries (each
  // implementation documents its half-open convention).
  static constexpr int kOutside = -1;
  virtual int find_cell(const core::Vec3 &pos) const = 0;

  // Distance along the unit direction `dir` from `pos` to the next cell
  // boundary (a surface crossing). +infinity when the ray meets no
  // boundary (e.g. travelling parallel to every surface, or already
  // leaving through the outermost one). Always > 0 for a point strictly
  // inside a cell, and > 0 for a point exactly on a boundary that is
  // moving off it (the crossing to the *next* surface).
  virtual double distance_to_boundary(const core::Vec3 &pos,
                                      const core::Vec3 &dir) const = 0;

  // The same query with the caller's current cell as a HINT: transport
  // already tracks which cell it is flying through, and implementations
  // whose containing-cell lookup is a search (CSG) use the hint to skip it
  // on the hot path. `current_cell` carries no new semantics — kOutside or
  // any invalid handle means "unknown", and the result must equal the
  // two-argument form's for every input. The default simply forwards.
  virtual double distance_to_boundary(const core::Vec3 &pos,
                                      const core::Vec3 &dir,
                                      int current_cell) const
  {
    (void)current_cell;
    return distance_to_boundary(pos, dir);
  }

  // The Material of `cell`, or nullptr for kOutside (vacuum). The returned
  // Material must outlive the Navigator.
  virtual const data::Material *material(int cell) const = 0;

  // Number of cells (Materials) in the geometry.
  virtual int num_cells() const = 0;

  static constexpr double infinity()
  {
    return std::numeric_limits<double>::infinity();
  }
};

} // namespace nse::geometry
