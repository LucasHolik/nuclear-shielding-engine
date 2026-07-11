// Phase 5 Step 2: the CSG builder layer and its lowering to the flat
// surface/cell runtime form — lowering counts, surface deduplication across
// cells, expression truth tables against hand-computed memberships, AABBs,
// and builder validation.

#include "nse/data/material.hpp"
#include "nse/geometry/csg.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <stdexcept>

using namespace nse;
using Catch::Matchers::WithinRel;
using data::Material;
using geometry::Axis;
using geometry::cell_contains;
using geometry::CompiledGeometry;
using geometry::CsgGeometryBuilder;
using geometry::CsgToken;
using geometry::Shape;
using geometry::Surface;

namespace
{
// The builder only stores Material pointers; unbound Materials are fine
// for geometry-only tests.
Material test_material(const char *name = "M")
{
  return Material::from_atom_fractions(name, {{1, 1.0}}, 1.0);
}

std::size_t count_tokens(const CompiledGeometry &g, int cell, CsgToken::Op op)
{
  const auto &c = g.cells[static_cast<std::size_t>(cell)];
  std::size_t n = 0;
  for(std::uint32_t i = c.token_begin; i < c.token_end; ++i)
    if(g.tokens[i].op == op)
      ++n;
  return n;
}

std::size_t cell_surface_count(const CompiledGeometry &g, int cell)
{
  const auto &c = g.cells[static_cast<std::size_t>(cell)];
  return c.surface_end - c.surface_begin;
}
} // namespace

TEST_CASE("lowering counts: box -> 6 planes, cylinder -> 3 surfaces, "
          "sphere -> 1",
          "[geometry][csg]")
{
  const Material m = test_material();

  CsgGeometryBuilder box_builder;
  box_builder.add_cell(Shape::box({0, 0, 0}, {1, 2, 3}), &m);
  const CompiledGeometry gb = box_builder.compile();
  REQUIRE(gb.surfaces.size() == 6);
  for(const Surface &s : gb.surfaces)
    REQUIRE(s.kind == Surface::Kind::plane);
  REQUIRE(cell_surface_count(gb, 0) == 6);
  // 6 leaves AND-ed together: 5 ANDs.
  REQUIRE(count_tokens(gb, 0, CsgToken::Op::op_and) == 5);

  CsgGeometryBuilder cyl_builder;
  cyl_builder.add_cell(Shape::cylinder(Axis::z, {0, 0, 0}, 2.0, 5.0), &m);
  const CompiledGeometry gc = cyl_builder.compile();
  REQUIRE(gc.surfaces.size() == 3); // infinite cylinder + 2 cap planes
  REQUIRE(gc.surfaces[0].kind == Surface::Kind::cylinder);
  REQUIRE(cell_surface_count(gc, 0) == 3);

  CsgGeometryBuilder sph_builder;
  sph_builder.add_cell(Shape::sphere({1, 1, 1}, 4.0), &m);
  const CompiledGeometry gs = sph_builder.compile();
  REQUIRE(gs.surfaces.size() == 1);
  REQUIRE(gs.surfaces[0].kind == Surface::Kind::sphere);
  REQUIRE(gs.tokens.size() == 1); // a single negative-sense leaf
}

TEST_CASE("adjacent cells sharing a face share the surface record",
          "[geometry][csg]")
{
  const Material m1 = test_material("A"), m2 = test_material("B");
  CsgGeometryBuilder b;
  b.add_cell(Shape::box({0, 0, 0}, {1, 1, 1}), &m1);
  b.add_cell(Shape::box({1, 0, 0}, {2, 1, 1}), &m2); // shares the x=1 face
  const CompiledGeometry g = b.compile();
  // 6 + 6 planes, minus the shared x=1 plane and the shared y/z face
  // planes (y=0, y=1, z=0, z=1 are identical for both boxes): 7 unique.
  REQUIRE(g.surfaces.size() == 7);
}

TEST_CASE("expression truth tables: union / intersection / difference",
          "[geometry][csg]")
{
  const Material m = test_material();
  const auto s1 = Shape::sphere({0, 0, 0}, 2.0);
  const auto s2 = Shape::sphere({3, 0, 0}, 2.0); // overlaps s1 in [1, 2]

  const core::Vec3 in_s1_only{-1.0, 0, 0};
  const core::Vec3 in_s2_only{4.0, 0, 0};
  const core::Vec3 in_both{1.5, 0, 0};
  const core::Vec3 in_neither{0.0, 5.0, 0};

  SECTION("union")
  {
    CsgGeometryBuilder b;
    b.add_cell(Shape::union_of(s1, s2), &m);
    const CompiledGeometry g = b.compile();
    REQUIRE(cell_contains(g, 0, in_s1_only));
    REQUIRE(cell_contains(g, 0, in_s2_only));
    REQUIRE(cell_contains(g, 0, in_both));
    REQUIRE_FALSE(cell_contains(g, 0, in_neither));
  }
  SECTION("intersection")
  {
    CsgGeometryBuilder b;
    b.add_cell(Shape::intersection_of(s1, s2), &m);
    const CompiledGeometry g = b.compile();
    REQUIRE_FALSE(cell_contains(g, 0, in_s1_only));
    REQUIRE_FALSE(cell_contains(g, 0, in_s2_only));
    REQUIRE(cell_contains(g, 0, in_both));
    REQUIRE_FALSE(cell_contains(g, 0, in_neither));
  }
  SECTION("difference")
  {
    CsgGeometryBuilder b;
    b.add_cell(Shape::difference_of(s1, s2), &m);
    const CompiledGeometry g = b.compile();
    REQUIRE(cell_contains(g, 0, in_s1_only));
    REQUIRE_FALSE(cell_contains(g, 0, in_s2_only));
    REQUIRE_FALSE(cell_contains(g, 0, in_both));
    REQUIRE_FALSE(cell_contains(g, 0, in_neither));
  }
}

TEST_CASE("box membership uses the half-open convention on shared faces",
          "[geometry][csg]")
{
  const Material m1 = test_material("A"), m2 = test_material("B");
  CsgGeometryBuilder b;
  b.add_cell(Shape::box({0, 0, 0}, {1, 1, 1}), &m1);
  b.add_cell(Shape::box({1, 0, 0}, {2, 1, 1}), &m2);
  const CompiledGeometry g = b.compile();

  // A point exactly on the shared x=1 face belongs to the upper box only
  // (f >= 0 on the second box's low face; f < 0 required on the first's
  // high face fails). Exactly one cell claims it — no gap, no overlap.
  const core::Vec3 on_face{1.0, 0.5, 0.5};
  REQUIRE_FALSE(cell_contains(g, 0, on_face));
  REQUIRE(cell_contains(g, 1, on_face));
  // Same at the outer low face: inclusive.
  REQUIRE(cell_contains(g, 0, {0.0, 0.5, 0.5}));
  // And the outer high face: exclusive.
  REQUIRE_FALSE(cell_contains(g, 1, {2.0, 0.5, 0.5}));
}

TEST_CASE("finite cylinder membership: caps and axis translation",
          "[geometry][csg]")
{
  const Material m = test_material();
  CsgGeometryBuilder b;
  b.add_cell(Shape::cylinder(Axis::y, {1, 10, 0}, 2.0, 3.0), &m);
  const CompiledGeometry g = b.compile();
  REQUIRE(cell_contains(g, 0, {1, 10, 0}));         // center
  REQUIRE(cell_contains(g, 0, {2.5, 12.0, 0.5}));   // inside, off-axis
  REQUIRE_FALSE(cell_contains(g, 0, {1, 14.0, 0})); // beyond the +y cap
  REQUIRE_FALSE(cell_contains(g, 0, {4.0, 10, 0})); // outside the radius
  // On the low cap: inclusive; on the high cap: exclusive (half-open).
  REQUIRE(cell_contains(g, 0, {1, 7.0, 0}));
  REQUIRE_FALSE(cell_contains(g, 0, {1, 13.0, 0}));
}

TEST_CASE("per-cell AABBs from lowering", "[geometry][csg]")
{
  const Material m = test_material();
  CsgGeometryBuilder b;
  // A sphere with a box bitten out: AABB is the sphere's (difference only
  // shrinks the lhs).
  b.add_cell(Shape::difference_of(Shape::sphere({0, 0, 0}, 5.0),
                                  Shape::box({0, 0, 0}, {9, 9, 9})),
             &m);
  b.add_cell(Shape::union_of(Shape::sphere({20, 0, 0}, 1.0),
                             Shape::sphere({25, 0, 0}, 2.0)),
             &m);
  const CompiledGeometry g = b.compile();

  REQUIRE_THAT(g.cells[0].aabb_min.x, WithinRel(-5.0, 1e-15));
  REQUIRE_THAT(g.cells[0].aabb_max.x, WithinRel(5.0, 1e-15));
  REQUIRE_THAT(g.cells[1].aabb_min.x, WithinRel(19.0, 1e-15));
  REQUIRE_THAT(g.cells[1].aabb_max.x, WithinRel(27.0, 1e-15));
  REQUIRE_THAT(g.cells[1].aabb_max.y, WithinRel(2.0, 1e-15));
}

TEST_CASE("builder and factory validation throws", "[geometry][csg]")
{
  const Material m = test_material();
  // Degenerate primitives.
  REQUIRE_THROWS_AS(Shape::box({1, 0, 0}, {0, 1, 1}), std::invalid_argument);
  REQUIRE_THROWS_AS(Shape::box({0, 0, 0}, {1, 0, 1}), std::invalid_argument);
  REQUIRE_THROWS_AS(Shape::sphere({0, 0, 0}, 0.0), std::invalid_argument);
  REQUIRE_THROWS_AS(Shape::sphere({0, 0, 0}, -1.0), std::invalid_argument);
  REQUIRE_THROWS_AS(Shape::cylinder(Axis::z, {0, 0, 0}, -2.0, 1.0),
                    std::invalid_argument);
  REQUIRE_THROWS_AS(Shape::cylinder(Axis::z, {0, 0, 0}, 2.0, 0.0),
                    std::invalid_argument);
  // Null boolean children.
  REQUIRE_THROWS_AS(Shape::union_of(nullptr, Shape::sphere({0, 0, 0}, 1.0)),
                    std::invalid_argument);
  REQUIRE_THROWS_AS(
      Shape::difference_of(Shape::sphere({0, 0, 0}, 1.0), nullptr),
      std::invalid_argument);
  // Builder: null shape / material, empty compile.
  CsgGeometryBuilder b;
  REQUIRE_THROWS_AS(b.add_cell(nullptr, &m), std::invalid_argument);
  REQUIRE_THROWS_AS(b.add_cell(Shape::sphere({0, 0, 0}, 1.0), nullptr),
                    std::invalid_argument);
  REQUIRE_THROWS_AS(b.compile(), std::invalid_argument);
}
