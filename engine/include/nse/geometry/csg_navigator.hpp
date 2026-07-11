#pragma once

// CsgNavigator: the Phase 5 Navigator implementation over a compiled CSG
// geometry (plan D1). It honours the exact same find_cell /
// distance_to_boundary / material / num_cells contract SlabGeometry does, so
// TransportLoop runs in 3D with zero edits — the whole point of the seam.
//
// find_cell is position-only and deterministic: an exactly-on-surface point
// resolves by the f >= 0 convention documented in surface.hpp. Real
// crossings never rely on it, because the loop always probes from a bumped
// point.
//
// distance_to_boundary iterates the CURRENT cell's surface crossings until
// the cell's expression actually flips (D5): a crossing that does not end
// the cell — the far extension of a face plane, an internal face of a union
// — is skipped inside the navigator, so the documented contract "distance to
// the next cell boundary" stays literally true and transport never sees
// pseudo-crossings. Candidate distances below kSurfaceTolerance are excluded
// (a particle sitting on a boundary never gets a zero step).
//
// Deliberately NO acceleration structures (neighbour lists, KD-trees) in v1:
// cask-sized problems are dozens of surfaces, and find_cell already has a
// per-cell AABB early-out. Measure before adding machinery.

#include "nse/geometry/csg.hpp"
#include "nse/geometry/navigator.hpp"

namespace nse::geometry
{

class CsgNavigator final : public Navigator
{
public:
  // Takes ownership of the compiled form (see CsgGeometryBuilder). The
  // Materials the cells reference must outlive the navigator.
  explicit CsgNavigator(CompiledGeometry geometry);

  int find_cell(const core::Vec3 &pos) const override;
  double distance_to_boundary(const core::Vec3 &pos,
                              const core::Vec3 &dir) const override
  {
    return distance_to_boundary(pos, dir, kOutside);
  }
  // Hinted form (the hot path): a verified `current_cell` skips the
  // containing-cell scan; an unverified or invalid hint falls back to it,
  // so the result is identical to the two-argument form for every input.
  double distance_to_boundary(const core::Vec3 &pos, const core::Vec3 &dir,
                              int current_cell) const override;
  const data::Material *material(int cell) const override;
  int num_cells() const override { return g_.num_cells(); }

  const CompiledGeometry &geometry() const { return g_; }

private:
  // First cell whose expression claims the point just ahead of `pos` along
  // `dir` (kOutside when none does) — the direction-resolved counterpart of
  // find_cell, shared by the boundary query's inside and entry scans.
  int cell_ahead(const core::Vec3 &pos, const core::Vec3 &dir) const;

  // Smallest crossing distance from `pos` along `dir` over one cell's
  // surface list / over every surface (+inf when nothing ahead).
  double nearest_crossing(const CompiledCell &cell, const core::Vec3 &pos,
                          const core::Vec3 &dir) const;
  double nearest_crossing_any(const core::Vec3 &pos,
                              const core::Vec3 &dir) const;

  CompiledGeometry g_;
};

} // namespace nse::geometry
