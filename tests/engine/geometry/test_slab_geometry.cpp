// SlabGeometry navigation: find_cell (interiors + boundaries), distance to
// boundary (forward/backward/oblique/grazing), exit rays (plan Step 3).

#include "nse/core/vec3.hpp"
#include "nse/data/material.hpp"
#include "nse/geometry/slab_geometry.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <numbers>

using nse::core::Vec3;
using nse::data::Material;
using nse::geometry::Navigator;
using nse::geometry::SlabGeometry;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

namespace {
// Unbound Materials — geometry never touches cross sections, only pointer
// identity is exercised here.
Material make_material(const char* name) {
    return Material::from_atom_fractions(name, {{1, 1.0}}, 1.0);
}
}  // namespace

TEST_CASE("Single slab: find_cell interior, boundaries, and outside",
          "[geometry][slab]") {
    Material water = make_material("water");
    SlabGeometry geo = SlabGeometry::stack({{&water, 10.0}});

    REQUIRE(geo.num_cells() == 1);
    REQUIRE(geo.find_cell({5.0, 0, 0}) == 0);
    // Lower boundary is inclusive; upper boundary is outside (half-open).
    REQUIRE(geo.find_cell({0.0, 0, 0}) == 0);
    REQUIRE(geo.find_cell({10.0, 0, 0}) == Navigator::kOutside);
    REQUIRE(geo.find_cell({-0.1, 0, 0}) == Navigator::kOutside);
    REQUIRE(geo.find_cell({10.1, 0, 0}) == Navigator::kOutside);
    // y/z are irrelevant to the cell.
    REQUIRE(geo.find_cell({5.0, 1e6, -1e6}) == 0);

    REQUIRE(geo.material(0) == &water);
    REQUIRE(geo.material(Navigator::kOutside) == nullptr);
}

TEST_CASE("Distance to boundary: forward, backward, oblique, parallel",
          "[geometry][slab]") {
    Material water = make_material("water");
    SlabGeometry geo = SlabGeometry::stack({{&water, 10.0}});

    // Forward (+x) from x=2 to the back plane at x=10.
    REQUIRE_THAT(geo.distance_to_boundary({2, 0, 0}, {1, 0, 0}),
                 WithinAbs(8.0, 1e-12));
    // Backward (-x) from x=2 to the front plane at x=0.
    REQUIRE_THAT(geo.distance_to_boundary({2, 0, 0}, {-1, 0, 0}),
                 WithinAbs(2.0, 1e-12));
    // Oblique: 45 deg in x-z. vx = 1/sqrt2, so path length is 8 / vx.
    const Vec3 oblique = Vec3{1, 0, 1}.normalised();
    REQUIRE_THAT(geo.distance_to_boundary({2, 0, 0}, oblique),
                 WithinRel(8.0 / oblique.x, 1e-12));
    // Parallel to the slab (vx = 0): never crosses.
    REQUIRE(std::isinf(geo.distance_to_boundary({2, 0, 0}, {0, 1, 0})));
}

TEST_CASE("Multi-slab stack: cells, interfaces, and traversal", "[geometry][slab]") {
    Material a = make_material("a"), b = make_material("b"), c = make_material("c");
    // Boundaries at 0, 1, 3, 6.
    SlabGeometry geo =
        SlabGeometry::stack({{&a, 1.0}, {&b, 2.0}, {&c, 3.0}});

    REQUIRE(geo.num_cells() == 3);
    REQUIRE(geo.find_cell({0.5, 0, 0}) == 0);
    REQUIRE(geo.find_cell({2.0, 0, 0}) == 1);
    REQUIRE(geo.find_cell({5.9, 0, 0}) == 2);
    // Interior boundary belongs to the cell above it.
    REQUIRE(geo.find_cell({1.0, 0, 0}) == 1);
    REQUIRE(geo.find_cell({3.0, 0, 0}) == 2);
    REQUIRE(geo.find_cell({6.0, 0, 0}) == Navigator::kOutside);

    REQUIRE(geo.material(0) == &a);
    REQUIRE(geo.material(1) == &b);
    REQUIRE(geo.material(2) == &c);

    // From x=0.5 forward, next boundary is x=1 (distance 0.5).
    REQUIRE_THAT(geo.distance_to_boundary({0.5, 0, 0}, {1, 0, 0}),
                 WithinAbs(0.5, 1e-12));
    // Exactly on the x=1 interface moving +x crosses the whole B slab (to 3).
    REQUIRE_THAT(geo.distance_to_boundary({1.0, 0, 0}, {1, 0, 0}),
                 WithinAbs(2.0, 1e-12));
    // Exactly on the x=1 interface moving -x crosses to the front (to 0).
    REQUIRE_THAT(geo.distance_to_boundary({1.0, 0, 0}, {-1, 0, 0}),
                 WithinAbs(1.0, 1e-12));
}

TEST_CASE("A ray exits the geometry through the back plane", "[geometry][slab]") {
    Material water = make_material("water");
    SlabGeometry geo = SlabGeometry::stack({{&water, 6.0}});

    // From x=5 forward, boundary at x=6 (distance 1); after moving there the
    // particle is outside.
    const Vec3 pos{5, 0, 0};
    const Vec3 dir{1, 0, 0};
    const double d = geo.distance_to_boundary(pos, dir);
    REQUIRE_THAT(d, WithinAbs(1.0, 1e-12));
    const Vec3 exit = pos + dir * d;  // x = 6
    REQUIRE(geo.find_cell(exit) == Navigator::kOutside);
    // Continuing outward, no further boundary.
    REQUIRE(std::isinf(geo.distance_to_boundary(exit, dir)));
}

TEST_CASE("Construction rejects malformed stacks", "[geometry][slab]") {
    REQUIRE_THROWS(SlabGeometry::stack({}));
    Material w = make_material("w");
    REQUIRE_THROWS(SlabGeometry::stack({{&w, 0.0}}));
    REQUIRE_THROWS(SlabGeometry::stack({{nullptr, 1.0}}));
    REQUIRE_THROWS(SlabGeometry({0.0, 1.0}, {}));            // size mismatch
    REQUIRE_THROWS(SlabGeometry({1.0, 0.0}, {&w}));          // non-ascending
}
