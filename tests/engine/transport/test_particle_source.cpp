// Particle value-type guarantees, ParticleStack LIFO, and the two Phase 4
// sources (plan Step 2).

#include "nse/random/rng.hpp"
#include "nse/transport/particle.hpp"
#include "nse/transport/particle_stack.hpp"
#include "nse/transport/source.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <limits>
#include <stdexcept>
#include <type_traits>

using namespace nse::transport;
using Catch::Matchers::WithinAbs;
using nse::core::Vec3;
using nse::random::Rng;

static_assert(std::is_trivially_copyable_v<Particle>);
static_assert(std::is_standard_layout_v<Particle>);

TEST_CASE("Watt sampling refuses unsupported arithmetic and bounds rejection",
          "[transport][source][watt]")
{
  const PencilBeam inner(1.0, {}, {1, 0, 0}, ParticleType::neutron);
  SECTION("direct callers reject non-finite parameters and derived overflow")
  {
    for(double bad : {std::numeric_limits<double>::infinity(),
                      std::numeric_limits<double>::quiet_NaN()})
    {
      CHECK_THROWS_AS(WattSpectrumSource(inner, bad, 0.0, 20.0),
                      std::invalid_argument);
      CHECK_THROWS_AS(WattSpectrumSource(inner, 1.0, bad, 20.0),
                      std::invalid_argument);
      CHECK_THROWS_AS(WattSpectrumSource(inner, 1.0, 0.0, bad),
                      std::invalid_argument);
    }
    CHECK_THROWS_AS(WattSpectrumSource(inner, 1e200, 0.0, 1.0),
                    std::invalid_argument);
    CHECK_THROWS_AS(WattSpectrumSource(inner, 1e150, 1e20, 1.0),
                    std::invalid_argument);
  }
  SECTION("a negligible acceptance window fails after the documented budget")
  {
    const WattSpectrumSource source(inner, 1.0, 0.0, 1e-12);
    Rng rng(1, 0), reference(1, 0);
    REQUIRE_THROWS_AS(source.emit(rng, 0), std::runtime_error);
    for(unsigned i = 0; i < 4 * kMaxWattAttempts; ++i)
      (void)reference.next_double();
    CHECK(rng.next_double() == reference.next_double());
  }
  SECTION("overflow in a draw fails rather than endlessly rejecting NaN")
  {
    const WattSpectrumSource source(inner, 1e100, 1e100, 20.0);
    Rng rng(1, 0);
    REQUIRE_THROWS_AS(source.emit(rng, 0), std::runtime_error);
  }
  SECTION("the supported pure Maxwellian still emits a valid neutron")
  {
    const WattSpectrumSource source(inner, 1.025, 0.0, 20.0);
    Rng rng(1, 0);
    const Particle p = source.emit(rng, 42);
    CHECK(p.alive);
    CHECK(p.type == ParticleType::neutron);
    CHECK(p.history == 42);
    CHECK(p.energy > 0.0);
    CHECK(p.energy < 20.0);
  }
}

TEST_CASE("Particle defaults are a live, unit-weight photon",
          "[transport][particle]")
{
  Particle p;
  REQUIRE(p.type == ParticleType::photon);
  REQUIRE(p.alive);
  REQUIRE(p.weight == 1.0);
  p.kill();
  REQUIRE_FALSE(p.alive);
}

TEST_CASE("ParticleStack is LIFO and reusable", "[transport][stack]")
{
  ParticleStack stack;
  REQUIRE(stack.empty());
  for(int i = 0; i < 5; ++i)
  {
    Particle p;
    p.energy = static_cast<double>(i);
    stack.push(p);
  }
  REQUIRE(stack.size() == 5);
  // Pop returns last-in first.
  for(int i = 4; i >= 0; --i)
  {
    REQUIRE(stack.pop().energy == static_cast<double>(i));
  }
  REQUIRE(stack.empty());

  stack.push(Particle{});
  stack.clear();
  REQUIRE(stack.empty());
}

TEST_CASE("PencilBeam is monoenergetic and collimated", "[transport][source]")
{
  const double E = 1.25; // MeV
  const Vec3 origin{0, 0, 0};
  const Vec3 dir{0, 0, 1};
  PencilBeam beam(E, origin, dir);

  Rng rng(1234, 0);
  for(std::uint64_t h = 0; h < 100; ++h)
  {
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

TEST_CASE("PencilBeam normalises a non-unit direction", "[transport][source]")
{
  PencilBeam beam(1.0, {0, 0, 0}, {0, 0, 5});
  Rng rng(1, 0);
  Particle p = beam.emit(rng, 0);
  REQUIRE_THAT(p.direction.norm(), WithinAbs(1.0, 1e-15));
  REQUIRE(p.direction == Vec3{0, 0, 1});
}

TEST_CASE(
    "PointIsotropic is monoenergetic with directions uniform on the sphere",
    "[transport][source]")
{
  const double E = 0.662; // MeV (Cs-137)
  const Vec3 origin{1, 2, 3};
  PointIsotropic src(E, origin);

  Rng rng(777, 0);
  constexpr int kN = 200000;
  double mx = 0, my = 0, mz = 0;
  for(int i = 0; i < kN; ++i)
  {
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
