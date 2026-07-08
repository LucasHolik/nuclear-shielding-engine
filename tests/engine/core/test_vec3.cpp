// Vec3 algebra identities and value-type guarantees (plan Step 1).

#include "nse/core/vec3.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <type_traits>

using nse::core::Vec3;
using Catch::Matchers::WithinAbs;

// A trivially-copyable, standard-layout value type: safe to memcpy / hold in
// flat particle arrays (plan section 0, hot path).
static_assert(std::is_trivially_copyable_v<Vec3>);
static_assert(std::is_standard_layout_v<Vec3>);

TEST_CASE("Vec3 addition and subtraction are componentwise", "[core][vec3]") {
    constexpr Vec3 a{1.0, 2.0, 3.0};
    constexpr Vec3 b{4.0, -5.0, 6.0};
    STATIC_REQUIRE((a + b) == Vec3{5.0, -3.0, 9.0});
    STATIC_REQUIRE((a - b) == Vec3{-3.0, 7.0, -3.0});
    STATIC_REQUIRE((-a) == Vec3{-1.0, -2.0, -3.0});
    // Commutative add.
    STATIC_REQUIRE((a + b) == (b + a));
}

TEST_CASE("Vec3 scaling distributes over addition", "[core][vec3]") {
    constexpr Vec3 a{1.0, 2.0, 3.0};
    constexpr Vec3 b{4.0, -5.0, 6.0};
    STATIC_REQUIRE((2.0 * (a + b)) == (a * 2.0 + b * 2.0));
    STATIC_REQUIRE((a / 2.0) == Vec3{0.5, 1.0, 1.5});
}

TEST_CASE("Vec3 dot and cross products", "[core][vec3]") {
    constexpr Vec3 x{1.0, 0.0, 0.0};
    constexpr Vec3 y{0.0, 1.0, 0.0};
    constexpr Vec3 z{0.0, 0.0, 1.0};
    // Right-handed basis.
    STATIC_REQUIRE(x.cross(y) == z);
    STATIC_REQUIRE(y.cross(z) == x);
    STATIC_REQUIRE(z.cross(x) == y);
    // Orthogonal vectors have zero dot.
    STATIC_REQUIRE(x.dot(y) == 0.0);
    // dot is symmetric.
    constexpr Vec3 a{1.0, 2.0, 3.0};
    constexpr Vec3 b{4.0, -5.0, 6.0};
    STATIC_REQUIRE(a.dot(b) == b.dot(a));
    // The cross product is orthogonal to both operands.
    constexpr Vec3 c = a.cross(b);
    STATIC_REQUIRE(c.dot(a) == 0.0);
    STATIC_REQUIRE(c.dot(b) == 0.0);
}

TEST_CASE("Vec3 norm and normalisation", "[core][vec3]") {
    const Vec3 v{3.0, 4.0, 0.0};
    REQUIRE_THAT(v.norm(), WithinAbs(5.0, 1e-15));
    REQUIRE(v.norm2() == 25.0);

    const Vec3 u = v.normalised();
    REQUIRE_THAT(u.norm(), WithinAbs(1.0, 1e-15));
    // Direction preserved.
    REQUIRE_THAT(u.x, WithinAbs(0.6, 1e-15));
    REQUIRE_THAT(u.y, WithinAbs(0.8, 1e-15));
}
