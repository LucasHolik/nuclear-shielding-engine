// Phase 5 Step 3: CsgNavigator over hand-checked geometries, the boundary-
// robustness cases the docs call out BY NAME (grazing rays, shared faces,
// corners, on-boundary starts moving off), a surface-to-surface march
// asserting the exact cell sequence, and the point_in_cell fuzzer.

#include "nse/data/material.hpp"
#include "nse/geometry/csg.hpp"
#include "nse/geometry/csg_navigator.hpp"
#include "nse/random/rng.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <vector>

using namespace nse;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using core::Vec3;
using data::Material;
using geometry::Axis;
using geometry::cell_contains;
using geometry::CsgGeometryBuilder;
using geometry::CsgNavigator;
using geometry::Navigator;
using geometry::Shape;

namespace
{
// Unbound Materials: navigation never touches cross sections.
const Material kMatA = Material::from_atom_fractions("A", {{1, 1.0}}, 1.0);
const Material kMatB = Material::from_atom_fractions("B", {{1, 1.0}}, 1.0);
const Material kMatC = Material::from_atom_fractions("C", {{1, 1.0}}, 1.0);

constexpr double kBump = 1e-9; // the transport loop's boundary bump

// March a ray surface-to-surface (the way TransportLoop crosses cells) and
// record the visited cell sequence, starting from the cell containing
// `pos`, until escape or `max_steps`.
std::vector<int> march(const Navigator &nav, Vec3 pos, const Vec3 &dir,
                       int max_steps = 32)
{
  std::vector<int> cells;
  cells.push_back(nav.find_cell(pos));
  for(int i = 0; i < max_steps; ++i)
  {
    const double d = nav.distance_to_boundary(pos, dir);
    if(!std::isfinite(d))
      break; // escaped for good (interior voids report entry distances)
    pos += dir * d;
    cells.push_back(nav.find_cell(pos + dir * kBump));
  }
  return cells;
}
} // namespace

TEST_CASE("single sphere in void", "[geometry][navigator]")
{
  CsgGeometryBuilder b;
  b.add_cell(Shape::sphere({0, 0, 0}, 3.0), &kMatA);
  const CsgNavigator nav(b.compile());

  REQUIRE(nav.num_cells() == 1);
  REQUIRE(nav.find_cell({0, 0, 0}) == 0);
  REQUIRE(nav.find_cell({2.9, 0, 0}) == 0);
  REQUIRE(nav.find_cell({3.1, 0, 0}) == Navigator::kOutside);
  REQUIRE(nav.material(0) == &kMatA);
  REQUIRE(nav.material(Navigator::kOutside) == nullptr);

  // From the center, the boundary is one radius away in any direction.
  REQUIRE_THAT(nav.distance_to_boundary({0, 0, 0}, {0, 0, 1}),
               WithinRel(3.0, 1e-12));
  // From outside heading in: entry distance (SlabGeometry convention).
  REQUIRE_THAT(nav.distance_to_boundary({-10, 0, 0}, {1, 0, 0}),
               WithinRel(7.0, 1e-12));
  // From outside heading away: never meets the geometry.
  REQUIRE(!std::isfinite(nav.distance_to_boundary({-10, 0, 0}, {-1, 0, 0})));
}

TEST_CASE("two boxes sharing a face: crossing and shared-face membership",
          "[geometry][navigator]")
{
  CsgGeometryBuilder b;
  b.add_cell(Shape::box({0, -1, -1}, {2, 1, 1}), &kMatA);
  b.add_cell(Shape::box({2, -1, -1}, {5, 1, 1}), &kMatB);
  const CsgNavigator nav(b.compile());

  // The shared face belongs to exactly one cell (the upper, half-open).
  REQUIRE(nav.find_cell({2.0, 0, 0}) == 1);
  REQUIRE(nav.find_cell({1.0, 0, 0}) == 0);
  REQUIRE(nav.find_cell({3.0, 0, 0}) == 1);

  // March straight through: A -> B -> outside, with the right distances.
  REQUIRE(march(nav, {0.5, 0, 0}, {1, 0, 0}) == std::vector<int>{0, 1, -1});
  REQUIRE_THAT(nav.distance_to_boundary({0.5, 0, 0}, {1, 0, 0}),
               WithinRel(1.5, 1e-12));
  REQUIRE_THAT(nav.distance_to_boundary({3.0, 0, 0}, {1, 0, 0}),
               WithinRel(2.0, 1e-12));
}

TEST_CASE("nested cylinders: a 2-cell cask slice", "[geometry][navigator]")
{
  const auto inner = Shape::cylinder(Axis::z, {0, 0, 0}, 2.0, 5.0);
  const auto outer = Shape::cylinder(Axis::z, {0, 0, 0}, 4.0, 5.0);
  CsgGeometryBuilder b;
  b.add_cell(inner, &kMatA);
  b.add_cell(Shape::difference_of(outer, inner), &kMatB);
  const CsgNavigator nav(b.compile());

  REQUIRE(nav.find_cell({0, 0, 0}) == 0);
  REQUIRE(nav.find_cell({3.0, 0, 0}) == 1);
  REQUIRE(nav.find_cell({3.0, 0, 6.0}) == Navigator::kOutside);

  // Radial march from the axis: inner -> annulus -> outside.
  REQUIRE(march(nav, {0, 0, 0}, {1, 0, 0}) == std::vector<int>{0, 1, -1});
  REQUIRE_THAT(nav.distance_to_boundary({0, 0, 0}, {1, 0, 0}),
               WithinRel(2.0, 1e-12));
  REQUIRE_THAT(nav.distance_to_boundary({3.0, 0, 0}, {1, 0, 0}),
               WithinRel(1.0, 1e-12));
  // Inward from the annulus: the boundary is the shared curved surface.
  REQUIRE_THAT(nav.distance_to_boundary({3.0, 0, 0}, {-1, 0, 0}),
               WithinRel(1.0, 1e-12));
  // Axially inside the annulus: the cap plane, not the curved surfaces.
  REQUIRE_THAT(nav.distance_to_boundary({3.0, 0, 0}, {0, 0, 1}),
               WithinRel(5.0, 1e-12));
}

TEST_CASE("cylinder with a spherical cavity via Difference",
          "[geometry][navigator]")
{
  const auto cavity = Shape::sphere({0, 0, 0}, 1.0);
  CsgGeometryBuilder b;
  b.add_cell(Shape::difference_of(Shape::cylinder(Axis::z, {0, 0, 0}, 3.0, 4.0),
                                  cavity),
             &kMatA);
  const CsgNavigator nav(b.compile());

  // The cavity is unclaimed space: kOutside.
  REQUIRE(nav.find_cell({0, 0, 0}) == Navigator::kOutside);
  REQUIRE(nav.find_cell({2.0, 0, 0}) == 0);

  // From inside the material heading at the cavity, the boundary is the
  // cavity surface — the far extension of the cylinder wall behind it is a
  // pseudo-crossing the navigator must not report.
  REQUIRE_THAT(nav.distance_to_boundary({2.0, 0, 0}, {-1, 0, 0}),
               WithinRel(1.0, 1e-12));
  // From the cavity center, entry into the material is one cavity radius.
  REQUIRE_THAT(nav.distance_to_boundary({0, 0, 0}, {1, 0, 0}),
               WithinRel(1.0, 1e-12));
}

TEST_CASE("robustness: grazing rays, corners, on-boundary starts",
          "[geometry][navigator]")
{
  CsgGeometryBuilder b;
  b.add_cell(Shape::box({0, 0, 0}, {4, 4, 4}), &kMatA);
  b.add_cell(Shape::difference_of(Shape::box({4, 0, 0}, {8, 4, 4}),
                                  Shape::sphere({6, 2, 2}, 1.0)),
             &kMatB);
  const CsgNavigator nav(b.compile());

  SECTION("on-boundary start moving off it never yields a zero step")
  {
    // On the shared x=4 face (cell 1 by half-open), heading forward: the
    // next boundary is the cavity surface, not the face underfoot.
    const double d = nav.distance_to_boundary({4.0, 2.0, 2.0}, {1, 0, 0});
    REQUIRE(d > 0.0);
    REQUIRE_THAT(d, WithinRel(1.0, 1e-12));
    // Heading backward off the face: crosses cell 0 entirely.
    const double dback = nav.distance_to_boundary({4.0, 2.0, 2.0}, {-1, 0, 0});
    REQUIRE(dback > 0.0);
    REQUIRE_THAT(dback, WithinRel(4.0, 1e-12));
  }

  SECTION("grazing ray tangent to the cavity passes straight through")
  {
    // Tangent to the sphere at y = 3 exactly: treated as a miss; the ray
    // crosses cell 1 to the far face in one step.
    const double d = nav.distance_to_boundary({4.0, 3.0, 2.0}, {1, 0, 0});
    REQUIRE_THAT(d, WithinRel(4.0, 1e-12));
  }

  SECTION("corner-directed ray stays finite and lands somewhere valid")
  {
    // Aim exactly at the (4,4,4) corner from inside cell 0.
    const Vec3 pos{3.0, 3.0, 3.0};
    const Vec3 dir = Vec3{1, 1, 1}.normalised();
    const double d = nav.distance_to_boundary(pos, dir);
    REQUIRE(d > 0.0);
    REQUIRE_THAT(d, WithinRel(std::sqrt(3.0), 1e-12));
    // Past the corner (bumped), the point resolves deterministically.
    const int next = nav.find_cell(pos + dir * (d + kBump));
    REQUIRE((next == Navigator::kOutside || next == 1));
  }

  SECTION("march visits the exact expected cell sequence")
  {
    // Through both boxes and the cavity: A -> B -> cavity(void) -> B -> out.
    REQUIRE(march(nav, {1.0, 2.0, 2.0}, {1, 0, 0}) ==
            std::vector<int>{0, 1, -1, 1, -1});
  }
}

TEST_CASE("point_in_cell fuzzer", "[geometry][navigator][fuzzer]")
{
  struct Geometry
  {
    const char *name;
    CsgNavigator nav;
    Vec3 lo, hi; // sampling box (a bit larger than the geometry)
  };

  auto nested_spheres = [] {
    const auto s1 = Shape::sphere({0, 0, 0}, 2.0);
    const auto s2 = Shape::sphere({0, 0, 0}, 4.0);
    CsgGeometryBuilder b;
    b.add_cell(s1, &kMatA);
    b.add_cell(Shape::difference_of(s2, s1), &kMatB);
    return CsgNavigator(b.compile());
  };
  auto cask_slice = [] {
    const auto c1 = Shape::cylinder(Axis::z, {0, 0, 0}, 1.5, 3.0);
    const auto c2 = Shape::cylinder(Axis::z, {0, 0, 0}, 3.0, 4.0);
    const auto c3 = Shape::cylinder(Axis::z, {0, 0, 0}, 4.5, 5.0);
    CsgGeometryBuilder b;
    b.add_cell(c1, &kMatA);
    b.add_cell(Shape::difference_of(c2, c1), &kMatB);
    b.add_cell(Shape::difference_of(c3, c2), &kMatC);
    return CsgNavigator(b.compile());
  };
  auto boxes_and_cavity = [] {
    CsgGeometryBuilder b;
    b.add_cell(Shape::box({0, 0, 0}, {4, 4, 4}), &kMatA);
    b.add_cell(Shape::difference_of(Shape::box({4, 0, 0}, {8, 4, 4}),
                                    Shape::sphere({6, 2, 2}, 1.5)),
               &kMatB);
    b.add_cell(Shape::sphere({6, 2, 2}, 1.5), &kMatC); // fills the cavity
    return CsgNavigator(b.compile());
  };

  Geometry geometries[] = {
      {"nested spheres", nested_spheres(), {-5, -5, -5}, {5, 5, 5}},
      {"3-cell cask slice", cask_slice(), {-6, -6, -6}, {6, 6, 6}},
      {"boxes + filled cavity", boxes_and_cavity(), {-1, -1, -1}, {9, 5, 5}},
  };

  constexpr int kPoints = 4000;
  random::Rng rng(0xF0221E55EEDull, 0); // deterministic seed: CI-stable

  for(Geometry &geo : geometries)
  {
    INFO("geometry: " << geo.name);
    const auto &g = geo.nav.geometry();
    for(int i = 0; i < kPoints; ++i)
    {
      const Vec3 pos{
          geo.lo.x + (geo.hi.x - geo.lo.x) * rng.next_double(),
          geo.lo.y + (geo.hi.y - geo.lo.y) * rng.next_double(),
          geo.lo.z + (geo.hi.z - geo.lo.z) * rng.next_double(),
      };
      const Vec3 dir = rng.isotropic_direction();
      INFO("pos=(" << pos.x << "," << pos.y << "," << pos.z << ") dir=("
                   << dir.x << "," << dir.y << "," << dir.z << ")");

      // (a) Exactly one cell claims each point (D4) — checked directly
      // against every cell expression, not just find_cell's first match.
      int claims = 0;
      for(int c = 0; c < geo.nav.num_cells(); ++c)
        if(cell_contains(g, c, pos))
          ++claims;
      REQUIRE(claims <= 1);
      const int cell = geo.nav.find_cell(pos);
      REQUIRE((cell == Navigator::kOutside ? 0 : 1) == claims);

      if(cell == Navigator::kOutside)
        continue;

      // (c) No point strictly inside a cell returns distance 0.
      const double d = geo.nav.distance_to_boundary(pos, dir);
      REQUIRE(d > 0.0);
      if(!std::isfinite(d))
        continue;

      // (b) Advancing by the boundary distance + bump lands in a
      // DIFFERENT cell (or outside) — no phantom boundaries.
      const int next = geo.nav.find_cell(pos + dir * (d + kBump));
      REQUIRE(next != cell);
    }
  }
}
