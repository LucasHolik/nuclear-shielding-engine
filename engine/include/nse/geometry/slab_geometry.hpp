#pragma once

// SlabGeometry: the Phase 4 Navigator implementation (plan section 2). An
// ordered stack of parallel slabs along +x, finite in x and infinite in y/z.
// Boundaries are planes perpendicular to x; cell i is the half-open interval
// [boundary_i, boundary_{i+1}), so a point exactly on an interior boundary
// belongs to the cell above it. Everything below the first / at-or-above the
// last boundary is kOutside (vacuum).
//
// Only x matters for navigation: a direction with dir.x == 0 never crosses a
// boundary (distance = +infinity). This is the geometry Phase 3's analytic
// slab and Phase 4's Beer-Lambert / buildup validation run in.

#include "nse/data/material.hpp"
#include "nse/geometry/navigator.hpp"

#include <utility>
#include <vector>

namespace nse::geometry
{

class SlabGeometry final : public Navigator
{
public:
  // A slab: a Material and its thickness in cm (> 0).
  struct Slab
  {
    const data::Material *material;
    double thickness_cm;
  };

  // Build from an ordered list of slabs stacked along +x starting at
  // x_start (default 0). Throws std::invalid_argument on an empty stack, a
  // null material, or a non-positive thickness.
  static SlabGeometry stack(const std::vector<Slab> &slabs,
                            double x_start_cm = 0.0);

  // Direct construction from n+1 ascending boundary planes and n materials.
  // Throws std::invalid_argument on mismatched sizes (< 1 slab) or
  // non-ascending boundaries.
  SlabGeometry(std::vector<double> boundaries_cm,
               std::vector<const data::Material *> materials);

  int find_cell(const core::Vec3 &pos) const override;
  // The plane search is O(log n) already; the hinted overload (inherited
  // default) just forwards here.
  using Navigator::distance_to_boundary;
  double distance_to_boundary(const core::Vec3 &pos,
                              const core::Vec3 &dir) const override;
  const data::Material *material(int cell) const override;
  int num_cells() const override { return static_cast<int>(materials_.size()); }

  // Geometry extent along x (front and back boundary planes).
  double x_min() const { return boundaries_.front(); }
  double x_max() const { return boundaries_.back(); }

private:
  std::vector<double> boundaries_;                // size n+1, ascending
  std::vector<const data::Material *> materials_; // size n
};

} // namespace nse::geometry
