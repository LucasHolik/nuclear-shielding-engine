// Phase 5 Step 1: the flat surface kernels the compiled CSG runtime ray-
// traces against. Analytic hit distances, inside/outside/on-surface starts,
// grazing (tangent) rays, rays parallel to planes and cylinder axes, both
// quadratic roots, and the D5 tolerance rule at the boundary.

#include "nse/geometry/surface.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <limits>

using namespace nse;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using geometry::Axis;
using geometry::distance_to_surface;
using geometry::kSurfaceTolerance;
using geometry::sense;
using geometry::sense_derivative;
using geometry::Surface;

namespace
{
constexpr double kInf = std::numeric_limits<double>::infinity();

Surface plane(Axis a, double offset)
{
  Surface s;
  s.kind = Surface::Kind::plane;
  s.axis = a;
  s.offset = offset;
  return s;
}

Surface sphere(core::Vec3 center, double r)
{
  Surface s;
  s.kind = Surface::Kind::sphere;
  s.center = center;
  s.radius = r;
  return s;
}

Surface cylinder(Axis a, core::Vec3 center, double r)
{
  Surface s;
  s.kind = Surface::Kind::cylinder;
  s.axis = a;
  s.center = center;
  s.radius = r;
  return s;
}
} // namespace

TEST_CASE("plane: sense sign convention and analytic distances",
          "[geometry][surface]")
{
  const Surface s = plane(Axis::x, 2.0);
  REQUIRE(sense(s, {1.0, 5.0, -3.0}) < 0.0);
  REQUIRE(sense(s, {3.0, 0.0, 0.0}) > 0.0);
  REQUIRE(sense(s, {2.0, 7.0, 7.0}) == 0.0); // on-surface: f == 0 (positive)

  // Head-on from below and above.
  REQUIRE_THAT(distance_to_surface(s, {0, 0, 0}, {1, 0, 0}),
               WithinRel(2.0, 1e-15));
  REQUIRE_THAT(distance_to_surface(s, {5, 1, 1}, {-1, 0, 0}),
               WithinRel(3.0, 1e-15));
  // Oblique: distance is along the ray, not along the normal.
  const double inv_sqrt2 = 1.0 / std::sqrt(2.0);
  REQUIRE_THAT(distance_to_surface(s, {0, 0, 0}, {inv_sqrt2, inv_sqrt2, 0.0}),
               WithinRel(2.0 * std::sqrt(2.0), 1e-15));
  // Moving away: the plane is behind.
  REQUIRE(distance_to_surface(s, {0, 0, 0}, {-1, 0, 0}) == kInf);
  // Parallel to the plane: never crosses.
  REQUIRE(distance_to_surface(s, {0, 0, 0}, {0, 1, 0}) == kInf);
  // y/z planes use their own axis.
  REQUIRE_THAT(distance_to_surface(plane(Axis::y, -1.0), {0, 4, 0}, {0, -1, 0}),
               WithinRel(5.0, 1e-15));
  REQUIRE_THAT(distance_to_surface(plane(Axis::z, 10.0), {0, 0, 4}, {0, 0, 1}),
               WithinRel(6.0, 1e-15));
}

TEST_CASE("plane: on-surface starts obey the tolerance rule",
          "[geometry][surface]")
{
  const Surface s = plane(Axis::x, 1.0);
  // Exactly on the plane, moving off it either way: the (zero-distance)
  // crossing is excluded, not returned as 0.
  REQUIRE(distance_to_surface(s, {1.0, 0, 0}, {1, 0, 0}) == kInf);
  REQUIRE(distance_to_surface(s, {1.0, 0, 0}, {-1, 0, 0}) == kInf);
  // A hair below tolerance away is still "on the surface"...
  REQUIRE(distance_to_surface(s, {1.0 - 0.5 * kSurfaceTolerance, 0, 0},
                              {1, 0, 0}) == kInf);
  // ...but a real (if small) gap is a real crossing. (Loose tolerance:
  // representing 1.0 - gap already costs ~eps/gap relative error.)
  const double gap = 10.0 * kSurfaceTolerance;
  REQUIRE_THAT(distance_to_surface(s, {1.0 - gap, 0, 0}, {1, 0, 0}),
               WithinRel(gap, 1e-4));
}

TEST_CASE("sphere: senses, both roots, tangent and on-surface starts",
          "[geometry][surface]")
{
  const Surface s = sphere({1.0, 2.0, 3.0}, 2.0);
  REQUIRE(sense(s, {1.0, 2.0, 3.0}) < 0.0);  // center
  REQUIRE(sense(s, {5.0, 2.0, 3.0}) > 0.0);  // outside
  REQUIRE(sense(s, {3.0, 2.0, 3.0}) == 0.0); // on-surface

  // Outside, heading in: the NEAR root.
  REQUIRE_THAT(distance_to_surface(s, {-4.0, 2.0, 3.0}, {1, 0, 0}),
               WithinRel(3.0, 1e-12));
  // Inside (center): the FAR (only positive) root, any direction.
  REQUIRE_THAT(distance_to_surface(s, {1.0, 2.0, 3.0}, {0, 0, 1}),
               WithinRel(2.0, 1e-12));
  // Inside, off-center: asymmetric chord.
  REQUIRE_THAT(distance_to_surface(s, {2.0, 2.0, 3.0}, {1, 0, 0}),
               WithinRel(1.0, 1e-12));
  REQUIRE_THAT(distance_to_surface(s, {2.0, 2.0, 3.0}, {-1, 0, 0}),
               WithinRel(3.0, 1e-12));
  // Outside, heading away: no crossing.
  REQUIRE(distance_to_surface(s, {5.0, 2.0, 3.0}, {1, 0, 0}) == kInf);
  // Exact tangent (grazing): treated as a miss, not a double crossing.
  REQUIRE(distance_to_surface(s, {-10.0, 4.0, 3.0}, {1, 0, 0}) == kInf);
  // Clear miss.
  REQUIRE(distance_to_surface(s, {-10.0, 7.0, 3.0}, {1, 0, 0}) == kInf);

  // On the surface moving outward: nothing ahead (t=0 excluded).
  REQUIRE(distance_to_surface(s, {3.0, 2.0, 3.0}, {1, 0, 0}) == kInf);
  // On the surface moving inward: the far crossing, the full diameter.
  REQUIRE_THAT(distance_to_surface(s, {3.0, 2.0, 3.0}, {-1, 0, 0}),
               WithinRel(4.0, 1e-12));
}

TEST_CASE("cylinder: senses and crossings ignore the axis coordinate",
          "[geometry][surface]")
{
  const Surface s = cylinder(Axis::z, {1.0, 1.0, 0.0}, 3.0);
  REQUIRE(sense(s, {1.0, 1.0, 99.0}) < 0.0);   // on the axis, any z
  REQUIRE(sense(s, {10.0, 1.0, -50.0}) > 0.0); // outside, any z
  REQUIRE(sense(s, {4.0, 1.0, 7.0}) == 0.0);   // on-surface

  // Radial crossing from outside (z motion is irrelevant).
  const double d = distance_to_surface(s, {-6.0, 1.0, 42.0}, {1, 0, 0});
  REQUIRE_THAT(d, WithinRel(4.0, 1e-12));
  // From the axis outward: the radius.
  REQUIRE_THAT(distance_to_surface(s, {1.0, 1.0, 0.0}, {0, 1, 0}),
               WithinRel(3.0, 1e-12));
  // Parallel to the axis: f is constant along the ray — never crosses.
  REQUIRE(distance_to_surface(s, {1.0, 1.0, 0.0}, {0, 0, 1}) == kInf);
  REQUIRE(distance_to_surface(s, {10.0, 1.0, 0.0}, {0, 0, -1}) == kInf);
  // Oblique ray: only the perpendicular components count. dir has
  // |perp| = 1/sqrt(2), so the ray distance is sqrt(2) * the radial gap.
  const double inv_sqrt2 = 1.0 / std::sqrt(2.0);
  REQUIRE_THAT(
      distance_to_surface(s, {-6.0, 1.0, 0.0}, {inv_sqrt2, 0.0, inv_sqrt2}),
      WithinRel(4.0 * std::sqrt(2.0), 1e-12));
  // Tangent (grazing) ray: a miss.
  REQUIRE(distance_to_surface(s, {-10.0, 4.0, 0.0}, {1, 0, 0}) == kInf);
  // Cylinders along x and y.
  REQUIRE_THAT(distance_to_surface(cylinder(Axis::x, {0, 0, 0}, 2.0),
                                   {5.0, -6.0, 0.0}, {0, 1, 0}),
               WithinRel(4.0, 1e-12));
  REQUIRE_THAT(distance_to_surface(cylinder(Axis::y, {0, 0, 0}, 2.0),
                                   {0.0, 3.0, 8.0}, {0, 0, -1}),
               WithinRel(6.0, 1e-12));
}

TEST_CASE("sense_derivative gives the direction of crossing",
          "[geometry][surface]")
{
  // Plane: just the direction component along the normal.
  REQUIRE(sense_derivative(plane(Axis::y, 0.0), {0, 0, 0}, {0, 1, 0}) > 0.0);
  REQUIRE(sense_derivative(plane(Axis::y, 0.0), {0, 0, 0}, {0, -1, 0}) < 0.0);
  REQUIRE(sense_derivative(plane(Axis::y, 0.0), {0, 5, 0}, {1, 0, 0}) == 0.0);

  // Sphere: on the surface, outward motion has positive derivative.
  const Surface s = sphere({0, 0, 0}, 2.0);
  REQUIRE(sense_derivative(s, {2, 0, 0}, {1, 0, 0}) > 0.0);
  REQUIRE(sense_derivative(s, {2, 0, 0}, {-1, 0, 0}) < 0.0);
  // Tangential motion at the surface: zero derivative (grazing).
  REQUIRE(sense_derivative(s, {2, 0, 0}, {0, 1, 0}) == 0.0);

  // Cylinder: axis motion never changes f.
  const Surface c = cylinder(Axis::z, {0, 0, 0}, 2.0);
  REQUIRE(sense_derivative(c, {2, 0, -7}, {0, 0, 1}) == 0.0);
  REQUIRE(sense_derivative(c, {2, 0, -7}, {1, 0, 0}) > 0.0);
  REQUIRE(sense_derivative(c, {2, 0, -7}, {-1, 0, 0}) < 0.0);
}

TEST_CASE("quadratic robustness: grazing near-tangent rays stay finite",
          "[geometry][surface]")
{
  // A ray passing 1e-8 inside the tangent height of a big sphere: the naive
  // quadratic loses the near root to cancellation; the stable form must
  // return two real, positive, ordered crossings (we see the near one).
  const double R = 100.0;
  const Surface s = sphere({0, 0, 0}, R);
  const double y = R - 1e-8;
  const double d = distance_to_surface(s, {-2.0 * R, y, 0.0}, {1, 0, 0});
  REQUIRE(std::isfinite(d));
  // Analytic near crossing: x = -sqrt(R^2 - y^2) from -2R.
  const double x_hit = -std::sqrt(R * R - y * y);
  REQUIRE_THAT(d, WithinRel(2.0 * R + x_hit, 1e-6));
}
