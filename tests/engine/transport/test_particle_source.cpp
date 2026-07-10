// Particle value-type guarantees, ParticleStack LIFO, and the two Phase 4
// sources (plan Step 2).

#include "nse/random/rng.hpp"
#include "nse/transport/particle.hpp"
#include "nse/transport/particle_stack.hpp"
#include "nse/transport/source.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <type_traits>

using namespace nse::transport;
using nse::core::Vec3;
using nse::random::Rng;
using Catch::Matchers::WithinAbs;

static_assert(std::is_trivially_copyable_v<Particle>);
static_assert(std::is_standard_layout_v<Particle>);

TEST_CASE("Particle defaults are a live, unit-weight photon", "[transport][particle]") {
    Particle p;
    REQUIRE(p.type == ParticleType::photon);
    REQUIRE(p.alive);
    REQUIRE(p.weight == 1.0);
    p.kill();
    REQUIRE_FALSE(p.alive);
}

TEST_CASE("ParticleStack is LIFO and reusable", "[transport][stack]") {
    ParticleStack stack;
    REQUIRE(stack.empty());
    for (int i = 0; i < 5; ++i) {
        Particle p;
        p.energy = static_cast<double>(i);
        stack.push(p);
    }
    REQUIRE(stack.size() == 5);
    // Pop returns last-in first.
    for (int i = 4; i >= 0; --i) {
        REQUIRE(stack.pop().energy == static_cast<double>(i));
    }
    REQUIRE(stack.empty());

    stack.push(Particle{});
    stack.clear();
    REQUIRE(stack.empty());
}

TEST_CASE("PencilBeam is monoenergetic and collimated", "[transport][source]") {
    const double E = 1.25;  // MeV
    const Vec3 origin{0, 0, 0};
    const Vec3 dir{0, 0, 1};
    PencilBeam beam(E, origin, dir);

    Rng rng(1234, 0);
    for (std::uint64_t h = 0; h < 100; ++h) {
        Particle p = beam.emit(rng, h);
        REQUIRE(p.type == ParticleType::photon);
        REQUIRE(p.alive);
        REQUIRE(p.energy == E);
        REQUIRE(p.weight == 1.0);
        REQUIRE(p.history == h);
        REQUIRE_THAT(p.direction.norm(), WithinAbs(1.0, 1e-15));
        REQUIRE(p.direction == Vec3{0, 0, 1});
        REQUIRE(p.position == origin);
    }
}

TEST_CASE("PencilBeam normalises a non-unit direction", "[transport][source]") {
    PencilBeam beam(1.0, {0, 0, 0}, {0, 0, 5});
    Rng rng(1, 0);
    Particle p = beam.emit(rng, 0);
    REQUIRE_THAT(p.direction.norm(), WithinAbs(1.0, 1e-15));
    REQUIRE(p.direction == Vec3{0, 0, 1});
}

TEST_CASE("PointIsotropic is monoenergetic with directions uniform on the sphere",
          "[transport][source]") {
    const double E = 0.662;  // MeV (Cs-137)
    const Vec3 origin{1, 2, 3};
    PointIsotropic src(E, origin);

    Rng rng(777, 0);
    constexpr int kN = 200000;
    double mx = 0, my = 0, mz = 0;
    for (int i = 0; i < kN; ++i) {
        Particle p = src.emit(rng, static_cast<std::uint64_t>(i));
        REQUIRE(p.energy == E);
        REQUIRE(p.weight == 1.0);
        REQUIRE(p.position == origin);
        REQUIRE_THAT(p.direction.norm(), WithinAbs(1.0, 1e-12));
        mx += p.direction.x;
        my += p.direction.y;
        mz += p.direction.z;
    }
    REQUIRE_THAT(mx / kN, WithinAbs(0.0, 0.01));
    REQUIRE_THAT(my / kN, WithinAbs(0.0, 0.01));
    REQUIRE_THAT(mz / kN, WithinAbs(0.0, 0.01));
}
