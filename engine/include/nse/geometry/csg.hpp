#pragma once

// CSG geometry, both layers of D2 in the Phase 5 plan.
//
// Builder layer (full SOLID, setup time, cold): Shape is a small validated
// CSG *tree* — Box / Sphere / Cylinder primitives combined by Union /
// Intersection / Difference nodes — and CsgGeometryBuilder pairs shapes with
// Materials into Cells. This is what tests, presets, and (later) the GUI
// construct. It throws on nonsense and is free to be readable.
//
// Compiled runtime layer (hot path, SOLID relaxed): compile() lowers the
// tree to the classic surface/cell representation — a deduplicated flat
// array of Surface records plus, per cell, a short postfix boolean
// expression over signed surface senses. A box lowers to 6 axis-aligned
// planes; a finite cylinder to an infinite cylinder + 2 cap planes; a sphere
// stays a sphere. Evaluation is a fixed-depth stack machine over flat
// arrays — no virtuals, no pointer chasing per flight step.
//
// v1 restrictions (D3/D4): axis-aligned boxes, spheres anywhere, cylinders
// along x/y/z (translated, not rotated); cells must be NON-OVERLAPPING —
// every point belongs to exactly one cell (the CsgNavigator's Debug checks
// and the point_in_cell fuzzer enforce it; the builder cannot see overlap
// cheaply and does not try).

#include "nse/geometry/surface.hpp"

#include <cstdint>
#include <memory>
#include <vector>

namespace nse::data
{
class Material;
}

namespace nse::geometry
{

// ---------------------------------------------------------------------
// Builder layer: the CSG tree.
// ---------------------------------------------------------------------

class Shape;
using ShapeHandle = std::shared_ptr<const Shape>;

class Shape
{
public:
  enum class Kind : std::uint8_t
  {
    box,          // axis-aligned box [min, max]
    sphere,       // center + radius
    cylinder,     // finite, axis-aligned: axis, center, radius, half-height
    union_op,     // lhs OR rhs
    intersect_op, // lhs AND rhs
    subtract_op,  // lhs AND NOT rhs
  };

  // Primitive factories. Throw std::invalid_argument on non-positive
  // extents (min must be strictly below max componentwise; radius and
  // half-height must be > 0).
  static ShapeHandle box(const core::Vec3 &min, const core::Vec3 &max);
  static ShapeHandle sphere(const core::Vec3 &center, double radius);
  static ShapeHandle cylinder(Axis axis, const core::Vec3 &center,
                              double radius, double half_height);

  // Boolean factories. Throw std::invalid_argument on null children.
  static ShapeHandle union_of(ShapeHandle a, ShapeHandle b);
  static ShapeHandle intersection_of(ShapeHandle a, ShapeHandle b);
  static ShapeHandle difference_of(ShapeHandle a, ShapeHandle b);

  Kind kind() const { return kind_; }
  // Primitive payload accessors (meaningful for the corresponding kinds).
  const core::Vec3 &box_min() const { return a_; }
  const core::Vec3 &box_max() const { return b_; }
  const core::Vec3 &center() const { return a_; }
  double radius() const { return radius_; }
  double half_height() const { return half_height_; }
  Axis axis() const { return axis_; }
  // Boolean children (null for primitives).
  const ShapeHandle &lhs() const { return lhs_; }
  const ShapeHandle &rhs() const { return rhs_; }

private:
  Shape() = default;

  // The one construction funnel all validating factories use.
  static ShapeHandle make(Kind kind, const core::Vec3 &a, const core::Vec3 &b,
                          double radius, double half_height, Axis axis,
                          ShapeHandle lhs, ShapeHandle rhs);

  Kind kind_ = Kind::box;
  core::Vec3 a_{}, b_{}; // box min/max; sphere/cylinder center in a_
  double radius_ = 0.0;
  double half_height_ = 0.0;
  Axis axis_ = Axis::z;
  ShapeHandle lhs_, rhs_;
};

// ---------------------------------------------------------------------
// Compiled runtime layer.
// ---------------------------------------------------------------------

// One token of a cell's postfix membership expression. A leaf asserts the
// sense of one surface (per the f >= 0 convention in surface.hpp);
// operators pop from / push to the evaluation stack.
struct CsgToken
{
  enum class Op : std::uint8_t
  {
    surface_neg, // true when f(pos) <  0 (the "inside" of a primitive)
    surface_pos, // true when f(pos) >= 0
    op_and,
    op_or,
    op_not,
  };
  Op op = Op::surface_neg;
  std::uint32_t surface = 0; // index into CompiledGeometry::surfaces (leaves)
};

struct CompiledCell
{
  // [begin, end) ranges into the shared flat arrays below.
  std::uint32_t token_begin = 0, token_end = 0;     // postfix expression
  std::uint32_t surface_begin = 0, surface_end = 0; // unique surface refs
  // Conservative axis-aligned bounding box (find_cell early-out).
  core::Vec3 aabb_min{}, aabb_max{};
  const data::Material *material = nullptr;
};

struct CompiledGeometry
{
  std::vector<Surface> surfaces;            // deduplicated across cells
  std::vector<CsgToken> tokens;             // all cells' expressions
  std::vector<std::uint32_t> cell_surfaces; // per-cell unique surface lists
  std::vector<CompiledCell> cells;

  int num_cells() const { return static_cast<int>(cells.size()); }
  // Summary counts for display / diagnostics, so readers outside the
  // engine (e.g. the GUI) never touch the flat runtime arrays directly.
  std::size_t num_surfaces() const { return surfaces.size(); }
};

// Position-only membership: evaluate `cell`'s expression at `pos` with the
// documented on-surface convention (f >= 0 is the positive side). This is
// what find_cell uses — deterministic, no direction needed.
bool cell_contains(const CompiledGeometry &g, int cell, const core::Vec3 &pos);

// Membership just PAST `pos` along `dir`: any surface whose f(pos) is
// within rounding of zero (a surface being crossed) has its sense resolved
// by the direction of motion instead of the sign of f, so a point computed
// to lie exactly on a boundary lands on the side the ray is entering, not
// on a rounding-noise side. Used by distance_to_boundary's crossing
// iteration (D5), never by find_cell.
bool cell_contains_along(const CompiledGeometry &g, int cell,
                         const core::Vec3 &pos, const core::Vec3 &dir);

// ---------------------------------------------------------------------
// Builder.
// ---------------------------------------------------------------------

class CsgGeometryBuilder
{
public:
  struct Cell
  {
    ShapeHandle shape;
    const data::Material *material;
  };

  // Add a cell; returns its index (the Navigator cell handle it will keep).
  // Throws std::invalid_argument on a null shape or null material.
  int add_cell(ShapeHandle shape, const data::Material *material);

  // Lower every cell to the flat runtime form. Throws std::invalid_argument
  // when no cells were added.
  CompiledGeometry compile() const;

  const std::vector<Cell> &cells() const { return cells_; }

private:
  std::vector<Cell> cells_;
};

} // namespace nse::geometry
