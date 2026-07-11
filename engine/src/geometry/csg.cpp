#include "nse/geometry/csg.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <tuple>

namespace nse::geometry
{

// ---------------------------------------------------------------------
// Shape factories (builder layer): validate, then freeze.
// ---------------------------------------------------------------------

ShapeHandle Shape::make(Kind kind, const core::Vec3 &a, const core::Vec3 &b,
                        double radius, double half_height, Axis axis,
                        ShapeHandle lhs, ShapeHandle rhs)
{
  Shape s;
  s.kind_ = kind;
  s.a_ = a;
  s.b_ = b;
  s.radius_ = radius;
  s.half_height_ = half_height;
  s.axis_ = axis;
  s.lhs_ = std::move(lhs);
  s.rhs_ = std::move(rhs);
  return std::make_shared<const Shape>(std::move(s));
}

ShapeHandle Shape::box(const core::Vec3 &min, const core::Vec3 &max)
{
  if(!(min.x < max.x && min.y < max.y && min.z < max.z))
    throw std::invalid_argument(
        "Shape::box: min must be strictly below max on every axis");
  return make(Kind::box, min, max, 0.0, 0.0, Axis::x, nullptr, nullptr);
}

ShapeHandle Shape::sphere(const core::Vec3 &center, double radius)
{
  if(!(radius > 0.0))
    throw std::invalid_argument("Shape::sphere: radius must be > 0");
  return make(Kind::sphere, center, {}, radius, 0.0, Axis::x, nullptr, nullptr);
}

ShapeHandle Shape::cylinder(Axis axis, const core::Vec3 &center, double radius,
                            double half_height)
{
  if(!(radius > 0.0))
    throw std::invalid_argument("Shape::cylinder: radius must be > 0");
  if(!(half_height > 0.0))
    throw std::invalid_argument("Shape::cylinder: half-height must be > 0");
  return make(Kind::cylinder, center, {}, radius, half_height, axis, nullptr,
              nullptr);
}

namespace
{
void require_children(const ShapeHandle &a, const ShapeHandle &b,
                      const char *what)
{
  if(a == nullptr || b == nullptr)
    throw std::invalid_argument(std::string(what) + ": null child shape");
}
} // namespace

ShapeHandle Shape::union_of(ShapeHandle a, ShapeHandle b)
{
  require_children(a, b, "Shape::union_of");
  return make(Kind::union_op, {}, {}, 0.0, 0.0, Axis::x, std::move(a),
              std::move(b));
}

ShapeHandle Shape::intersection_of(ShapeHandle a, ShapeHandle b)
{
  require_children(a, b, "Shape::intersection_of");
  return make(Kind::intersect_op, {}, {}, 0.0, 0.0, Axis::x, std::move(a),
              std::move(b));
}

ShapeHandle Shape::difference_of(ShapeHandle a, ShapeHandle b)
{
  require_children(a, b, "Shape::difference_of");
  return make(Kind::subtract_op, {}, {}, 0.0, 0.0, Axis::x, std::move(a),
              std::move(b));
}

// ---------------------------------------------------------------------
// Expression evaluation (runtime layer).
// ---------------------------------------------------------------------

namespace
{

// Postfix evaluation stack depth. compile() rejects expressions that would
// exceed it, so the hot-path evaluator never range-checks per token.
constexpr int kMaxEvalDepth = 64;

// "Is f within rounding noise of the surface?" — the band inside which the
// position-only sign of f is unreliable and the direction of motion decides
// instead (cell_contains_along). Linearized in *distance*: for quadrics
// f = d^2 - r^2 ~ 2r * (d - r), so the band on f scales with the radius.
// 1e-10 cm is orders above double rounding at cm scale and orders below any
// physical feature size.
constexpr double kOnSurfaceDistance = 1e-10; // cm

double on_surface_band(const Surface &s)
{
  if(s.kind == Surface::Kind::plane)
    return kOnSurfaceDistance;
  return kOnSurfaceDistance * 2.0 * s.radius;
}

// Evaluate one cell's postfix expression; `leaf(surface_index)` answers
// "is the point on the positive side of that surface?".
template <typename LeafSense>
bool eval_cell(const CompiledGeometry &g, const CompiledCell &c,
               LeafSense &&leaf)
{
  bool stack[kMaxEvalDepth];
  int top = 0;
  for(std::uint32_t i = c.token_begin; i < c.token_end; ++i)
  {
    const CsgToken &t = g.tokens[i];
    switch(t.op)
    {
    case CsgToken::Op::surface_pos:
      stack[top++] = leaf(t.surface);
      break;
    case CsgToken::Op::surface_neg:
      stack[top++] = !leaf(t.surface);
      break;
    case CsgToken::Op::op_and:
      --top;
      stack[top - 1] = stack[top - 1] && stack[top];
      break;
    case CsgToken::Op::op_or:
      --top;
      stack[top - 1] = stack[top - 1] || stack[top];
      break;
    case CsgToken::Op::op_not:
      stack[top - 1] = !stack[top - 1];
      break;
    }
  }
  assert(top == 1 && "malformed CSG expression");
  return stack[0];
}

} // namespace

bool cell_contains(const CompiledGeometry &g, int cell, const core::Vec3 &pos)
{
  const CompiledCell &c = g.cells[static_cast<std::size_t>(cell)];
  return eval_cell(g, c, [&](std::uint32_t si) {
    return sense(g.surfaces[si], pos) >= 0.0;
  });
}

bool cell_contains_along(const CompiledGeometry &g, int cell,
                         const core::Vec3 &pos, const core::Vec3 &dir)
{
  const CompiledCell &c = g.cells[static_cast<std::size_t>(cell)];
  return eval_cell(g, c, [&](std::uint32_t si) {
    const Surface &s = g.surfaces[si];
    const double f = sense(s, pos);
    if(std::abs(f) <= on_surface_band(s))
    {
      // On (being crossed / grazed): the side ahead is where f is heading.
      const double df = sense_derivative(s, pos, dir);
      if(df != 0.0)
        return df > 0.0;
      // Exactly tangential: fall back to the position-only convention.
    }
    return f >= 0.0;
  });
}

// ---------------------------------------------------------------------
// compile(): lower the trees to the flat runtime form.
// ---------------------------------------------------------------------

namespace
{

// Exact-value surface deduplication key. Lowering always zeroes unused
// fields, so adjacent cells built from the same coordinates share records
// (e.g. two boxes sharing a face reference one plane).
using SurfaceKey = std::tuple<std::uint8_t, std::uint8_t, double, double,
                              double, double, double>;

SurfaceKey key_of(const Surface &s)
{
  return {static_cast<std::uint8_t>(s.kind),
          static_cast<std::uint8_t>(s.axis),
          s.center.x,
          s.center.y,
          s.center.z,
          s.radius,
          s.offset};
}

struct Aabb
{
  core::Vec3 min, max;
};

Aabb aabb_union(const Aabb &a, const Aabb &b)
{
  return {{std::min(a.min.x, b.min.x), std::min(a.min.y, b.min.y),
           std::min(a.min.z, b.min.z)},
          {std::max(a.max.x, b.max.x), std::max(a.max.y, b.max.y),
           std::max(a.max.z, b.max.z)}};
}

Aabb aabb_intersection(const Aabb &a, const Aabb &b)
{
  // May come out inverted (empty intersection); that is fine — the AABB
  // early-out then rejects every point, as the expression itself would.
  return {{std::max(a.min.x, b.min.x), std::max(a.min.y, b.min.y),
           std::max(a.min.z, b.min.z)},
          {std::min(a.max.x, b.max.x), std::min(a.max.y, b.max.y),
           std::min(a.max.z, b.max.z)}};
}

double axis_of(const core::Vec3 &v, Axis a)
{
  switch(a)
  {
  case Axis::x:
    return v.x;
  case Axis::y:
    return v.y;
  default:
    return v.z;
  }
}

core::Vec3 with_axis(core::Vec3 v, Axis a, double value)
{
  switch(a)
  {
  case Axis::x:
    v.x = value;
    break;
  case Axis::y:
    v.y = value;
    break;
  default:
    v.z = value;
    break;
  }
  return v;
}

// One compile() invocation's working state.
struct Lowering
{
  CompiledGeometry &g;
  std::map<SurfaceKey, std::uint32_t> dedup;
  std::set<std::uint32_t> cell_refs; // surfaces of the cell being lowered
  int depth = 0, max_depth = 0;      // evaluation stack usage tracking

  std::uint32_t surface_index(const Surface &s)
  {
    const auto [it, inserted] = dedup.try_emplace(
        key_of(s), static_cast<std::uint32_t>(g.surfaces.size()));
    if(inserted)
      g.surfaces.push_back(s);
    cell_refs.insert(it->second);
    return it->second;
  }

  void push(CsgToken::Op op, std::uint32_t surface = 0)
  {
    g.tokens.push_back({op, surface});
    if(op == CsgToken::Op::surface_pos || op == CsgToken::Op::surface_neg)
      max_depth = std::max(max_depth, ++depth);
    else if(op == CsgToken::Op::op_and || op == CsgToken::Op::op_or)
      --depth;
    // op_not leaves the depth unchanged.
  }

  void leaf(const Surface &s, CsgToken::Op sense_op)
  {
    push(sense_op, surface_index(s));
  }

  Surface plane(Axis axis, double offset) const
  {
    Surface s;
    s.kind = Surface::Kind::plane;
    s.axis = axis;
    s.offset = offset;
    return s;
  }

  // Emit `shape`'s postfix expression; return its bounding box.
  Aabb lower(const Shape &shape)
  {
    switch(shape.kind())
    {
    case Shape::Kind::box: {
      const core::Vec3 &lo = shape.box_min();
      const core::Vec3 &hi = shape.box_max();
      const Axis axes[3] = {Axis::x, Axis::y, Axis::z};
      bool first = true;
      for(Axis a : axes)
      {
        // Inside: at/above the low face, strictly below the high face
        // (the half-open convention that keeps shared faces unambiguous).
        leaf(plane(a, axis_of(lo, a)), CsgToken::Op::surface_pos);
        if(!first)
          push(CsgToken::Op::op_and);
        leaf(plane(a, axis_of(hi, a)), CsgToken::Op::surface_neg);
        push(CsgToken::Op::op_and);
        first = false;
      }
      return {lo, hi};
    }
    case Shape::Kind::sphere: {
      Surface s;
      s.kind = Surface::Kind::sphere;
      s.center = shape.center();
      s.radius = shape.radius();
      leaf(s, CsgToken::Op::surface_neg);
      const core::Vec3 r{shape.radius(), shape.radius(), shape.radius()};
      return {shape.center() - r, shape.center() + r};
    }
    case Shape::Kind::cylinder: {
      Surface s;
      s.kind = Surface::Kind::cylinder;
      s.axis = shape.axis();
      s.center = shape.center();
      s.radius = shape.radius();
      leaf(s, CsgToken::Op::surface_neg);
      const double c = axis_of(shape.center(), shape.axis());
      leaf(plane(shape.axis(), c - shape.half_height()),
           CsgToken::Op::surface_pos);
      push(CsgToken::Op::op_and);
      leaf(plane(shape.axis(), c + shape.half_height()),
           CsgToken::Op::surface_neg);
      push(CsgToken::Op::op_and);
      const core::Vec3 r =
          with_axis({shape.radius(), shape.radius(), shape.radius()},
                    shape.axis(), shape.half_height());
      return {shape.center() - r, shape.center() + r};
    }
    case Shape::Kind::union_op: {
      const Aabb a = lower(*shape.lhs());
      const Aabb b = lower(*shape.rhs());
      push(CsgToken::Op::op_or);
      return aabb_union(a, b);
    }
    case Shape::Kind::intersect_op: {
      const Aabb a = lower(*shape.lhs());
      const Aabb b = lower(*shape.rhs());
      push(CsgToken::Op::op_and);
      return aabb_intersection(a, b);
    }
    default: // subtract_op
    {
      const Aabb a = lower(*shape.lhs());
      lower(*shape.rhs());
      push(CsgToken::Op::op_not);
      push(CsgToken::Op::op_and);
      return a; // subtracting can only shrink the lhs
    }
    }
  }
};

} // namespace

int CsgGeometryBuilder::add_cell(ShapeHandle shape,
                                 const data::Material *material)
{
  if(shape == nullptr)
    throw std::invalid_argument("CsgGeometryBuilder::add_cell: null shape");
  if(material == nullptr)
    throw std::invalid_argument("CsgGeometryBuilder::add_cell: null material");
  cells_.push_back({std::move(shape), material});
  return static_cast<int>(cells_.size()) - 1;
}

CompiledGeometry CsgGeometryBuilder::compile() const
{
  if(cells_.empty())
    throw std::invalid_argument("CsgGeometryBuilder::compile: no cells");

  CompiledGeometry g;
  Lowering lowering{g, {}, {}, 0, 0};
  for(const Cell &cell : cells_)
  {
    CompiledCell out;
    out.token_begin = static_cast<std::uint32_t>(g.tokens.size());
    lowering.cell_refs.clear();
    lowering.depth = 0;
    const Aabb box = lowering.lower(*cell.shape);
    if(lowering.max_depth > kMaxEvalDepth)
      throw std::invalid_argument(
          "CsgGeometryBuilder::compile: expression nests too deeply");
    out.token_end = static_cast<std::uint32_t>(g.tokens.size());
    out.surface_begin = static_cast<std::uint32_t>(g.cell_surfaces.size());
    g.cell_surfaces.insert(g.cell_surfaces.end(), lowering.cell_refs.begin(),
                           lowering.cell_refs.end());
    out.surface_end = static_cast<std::uint32_t>(g.cell_surfaces.size());
    out.aabb_min = box.min;
    out.aabb_max = box.max;
    out.material = cell.material;
    g.cells.push_back(out);
  }
  return g;
}

} // namespace nse::geometry
