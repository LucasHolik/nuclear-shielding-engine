// RNG determinism, uniformity, substream independence, skip-ahead (plan
// Step 1 / V5). Fixed seeds keep every statistical check deterministic in CI.

#include "nse/random/philox.hpp"
#include "nse/random/rng.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

using nse::random::Rng;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

namespace {
constexpr std::uint64_t kSeed = 0xC0FFEE1234567890ull;
}

TEST_CASE("Philox is a pure function of (counter, key)", "[random][philox]") {
    using nse::random::philox4x32_10;
    constexpr nse::random::Counter c{1, 2, 3, 4};
    constexpr nse::random::Key k{5, 6};
    // Deterministic and constexpr-evaluable.
    constexpr auto out = philox4x32_10(c, k);
    REQUIRE(philox4x32_10(c, k) == out);
    // Different counter -> different output (bijection, no fixed points here).
    REQUIRE_FALSE(philox4x32_10({1, 2, 3, 5}, k) == out);
    REQUIRE_FALSE(philox4x32_10(c, {5, 7}) == out);
}

TEST_CASE("Same seed and history reproduce the stream bit-for-bit",
          "[random][rng][determinism]") {
    Rng a(kSeed, 42), b(kSeed, 42);
    for (int i = 0; i < 1000; ++i) REQUIRE(a.next_u64() == b.next_u64());
}

TEST_CASE("next_double lands in [0,1) and is uniform", "[random][rng]") {
    Rng rng(kSeed, 7);
    constexpr int kBins = 20;
    constexpr int kN = 200000;
    std::array<int, kBins> hist{};
    double sum = 0.0, sum2 = 0.0;
    for (int i = 0; i < kN; ++i) {
        const double u = rng.next_double();
        REQUIRE(u >= 0.0);
        REQUIRE(u < 1.0);
        ++hist[static_cast<std::size_t>(u * kBins)];
        sum += u;
        sum2 += u * u;
    }
    const double mean = sum / kN;
    const double var = sum2 / kN - mean * mean;
    REQUIRE_THAT(mean, WithinAbs(0.5, 0.005));
    REQUIRE_THAT(var, WithinAbs(1.0 / 12.0, 0.005));

    // Chi-square against a flat expectation; dof = 19, comfortably below the
    // ~43.8 (p=0.001) critical value for a well-distributed generator.
    const double expected = static_cast<double>(kN) / kBins;
    double chi2 = 0.0;
    for (int c : hist) {
        const double d = c - expected;
        chi2 += d * d / expected;
    }
    REQUIRE(chi2 < 43.8);
}

TEST_CASE("Distinct histories are independent substreams",
          "[random][rng][determinism]") {
    Rng a(kSeed, 1), b(kSeed, 2);
    // Not identical.
    bool differ = false;
    std::vector<double> va, vb;
    for (int i = 0; i < 5000; ++i) {
        va.push_back(a.next_double());
        vb.push_back(b.next_double());
        if (va.back() != vb.back()) differ = true;
    }
    REQUIRE(differ);
    // Cross-correlation about zero (independent streams).
    double cov = 0.0, ma = 0.0, mb = 0.0;
    for (std::size_t i = 0; i < va.size(); ++i) {
        ma += va[i];
        mb += vb[i];
    }
    ma /= va.size();
    mb /= vb.size();
    for (std::size_t i = 0; i < va.size(); ++i)
        cov += (va[i] - ma) * (vb[i] - mb);
    cov /= va.size();
    REQUIRE_THAT(cov, WithinAbs(0.0, 0.01));
}

TEST_CASE("Skip-ahead equals sequential draws", "[random][rng][determinism]") {
    // Draw n values from a reference stream; a fresh stream that skips n then
    // draws must match the reference's (n+1)-th draw onward.
    constexpr std::uint64_t n = 137;
    Rng reference(kSeed, 99);
    std::vector<std::uint64_t> seq;
    for (std::uint64_t i = 0; i < n + 10; ++i) seq.push_back(reference.next_u64());

    Rng skipped(kSeed, 99);
    skipped.skip(n);
    for (std::uint64_t i = 0; i < 10; ++i)
        REQUIRE(skipped.next_u64() == seq[n + i]);
}

TEST_CASE("Exponential free path samples the right distribution",
          "[random][rng]") {
    Rng rng(kSeed, 3);
    constexpr double sigma = 2.5;  // 1/cm
    constexpr int kN = 200000;
    double sum = 0.0;
    for (int i = 0; i < kN; ++i) {
        const double s = rng.exponential_free_path(sigma);
        REQUIRE(s >= 0.0);
        sum += s;
    }
    // Mean free path is 1/Sigma.
    REQUIRE_THAT(sum / kN, WithinRel(1.0 / sigma, 0.02));
}

TEST_CASE("Isotropic directions are unit and uniform on the sphere",
          "[random][rng]") {
    Rng rng(kSeed, 5);
    constexpr int kN = 200000;
    double mx = 0.0, my = 0.0, mz = 0.0;
    for (int i = 0; i < kN; ++i) {
        const auto d = rng.isotropic_direction();
        REQUIRE_THAT(d.norm(), WithinAbs(1.0, 1e-12));
        mx += d.x;
        my += d.y;
        mz += d.z;
    }
    // Mean direction is the zero vector for an isotropic source.
    REQUIRE_THAT(mx / kN, WithinAbs(0.0, 0.01));
    REQUIRE_THAT(my / kN, WithinAbs(0.0, 0.01));
    REQUIRE_THAT(mz / kN, WithinAbs(0.0, 0.01));
}
