// V1 unit-level physics: Compton kinematics, momentum transfer, and the two
// exact Klein-Nishina samplers vs the analytic dsigma/dcos (chi-square with
// fixed seeds so CI is deterministic). No data library needed here.

#include "nse/core/constants.hpp"
#include "nse/physics/kinematics.hpp"
#include "nse/random/rng.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <array>
#include <cmath>

using namespace nse::physics;
using nse::core::kElectronMassMeV;
using nse::random::Rng;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

namespace {
constexpr std::uint64_t kSeed = 0xABCDEF0123456789ull;

// Normalised analytic KN probability per cos-theta bin, by fine trapezoidal
// integration of dsigma/dcos over [-1, 1].
template <std::size_t Bins>
std::array<double, Bins> kn_bin_probabilities(double energy) {
    std::array<double, Bins> p{};
    constexpr int kSub = 200;
    const double bw = 2.0 / Bins;
    double total = 0.0;
    for (std::size_t b = 0; b < Bins; ++b) {
        const double c0 = -1.0 + bw * b;
        double acc = 0.0;
        for (int s = 0; s <= kSub; ++s) {
            const double c = c0 + bw * s / kSub;
            const double w = (s == 0 || s == kSub) ? 0.5 : 1.0;
            acc += w * klein_nishina_dsigma_dcos(energy, c);
        }
        p[b] = acc;
        total += acc;
    }
    for (auto& v : p) v /= total;
    return p;
}

template <std::size_t Bins>
double kn_chi_square(double energy, Rng& rng, int n,
                     double (*sampler)(double, Rng&)) {
    const auto prob = kn_bin_probabilities<Bins>(energy);
    std::array<int, Bins> hist{};
    for (int i = 0; i < n; ++i) {
        const double c = sampler(energy, rng);
        auto b = static_cast<std::size_t>((c + 1.0) * 0.5 * Bins);
        if (b >= Bins) b = Bins - 1;
        ++hist[b];
    }
    double chi2 = 0.0;
    for (std::size_t b = 0; b < Bins; ++b) {
        const double e = prob[b] * n;
        const double d = hist[b] - e;
        chi2 += d * d / e;
    }
    return chi2;
}
}  // namespace

TEST_CASE("Momentum transfer matches a known (E, theta) pair", "[physics][kinematics]") {
    // 100 keV backscatter (theta = 180 deg, cos = -1): x = E_keV / hc.
    REQUIRE_THAT(momentum_transfer(0.1, -1.0),
                 WithinRel(100.0 / nse::core::kHcKeVAngstrom, 1e-12));
    // Forward (cos = 1): zero momentum transfer.
    REQUIRE_THAT(momentum_transfer(1.0, 1.0), WithinAbs(0.0, 1e-15));
    // Monotone increasing from forward to backward.
    REQUIRE(momentum_transfer(1.0, 0.5) < momentum_transfer(1.0, -0.5));
}

TEST_CASE("Compton scattered energy (@eq:compton-kin)", "[physics][kinematics]") {
    const double E = 1.0;  // MeV
    // Forward scatter: no energy loss.
    REQUIRE_THAT(compton_scattered_energy(E, 1.0), WithinRel(E, 1e-15));
    // Backscatter: E' = E / (1 + 2 alpha).
    const double alpha = E / kElectronMassMeV;
    REQUIRE_THAT(compton_scattered_energy(E, -1.0),
                 WithinRel(E / (1.0 + 2.0 * alpha), 1e-14));
    // 90 degrees: E' = E / (1 + alpha).
    REQUIRE_THAT(compton_scattered_energy(E, 0.0),
                 WithinRel(E / (1.0 + alpha), 1e-14));
    // Energy monotonically drops as the angle opens.
    REQUIRE(compton_scattered_energy(E, 0.5) > compton_scattered_energy(E, -0.5));
}

TEST_CASE("Kahn sampler matches Klein-Nishina below the crossover",
          "[physics][kinematics][kn]") {
    Rng rng(kSeed, 1);
    // 20 bins -> dof 19, critical ~43.8 at p=0.001.
    for (double E : {0.05, 0.2, 0.662, 1.25}) {
        auto sampler = +[](double e, Rng& r) {
            return sample_kn_kahn(e, r).cos_theta;
        };
        const double chi2 = kn_chi_square<20>(E, rng, 200000, sampler);
        INFO("Kahn E=" << E << " chi2=" << chi2);
        REQUIRE(chi2 < 43.8);
    }
}

TEST_CASE("Koblinger sampler matches Klein-Nishina above the crossover",
          "[physics][kinematics][kn]") {
    Rng rng(kSeed, 2);
    for (double E : {1.6, 3.0, 6.0, 20.0}) {
        auto sampler = +[](double e, Rng& r) {
            return sample_kn_koblinger(e, r).cos_theta;
        };
        const double chi2 = kn_chi_square<20>(E, rng, 200000, sampler);
        INFO("Koblinger E=" << E << " chi2=" << chi2);
        REQUIRE(chi2 < 43.8);
    }
}

TEST_CASE("Both KN samplers agree in the crossover region", "[physics][kinematics][kn]") {
    // At the crossover energy the two methods must sample the SAME
    // distribution (both exact) — compare their histograms.
    const double E = kKahnKoblingerCrossoverMeV;
    Rng ra(kSeed, 3), rb(kSeed, 4);
    auto kahn = +[](double e, Rng& r) { return sample_kn_kahn(e, r).cos_theta; };
    auto kob = +[](double e, Rng& r) { return sample_kn_koblinger(e, r).cos_theta; };
    REQUIRE(kn_chi_square<20>(E, ra, 200000, kahn) < 43.8);
    REQUIRE(kn_chi_square<20>(E, rb, 200000, kob) < 43.8);
}

TEST_CASE("Sampler efficiencies behave as D2 describes", "[physics][kinematics][kn]") {
    Rng rng(kSeed, 5);
    constexpr int kN = 100000;
    auto efficiency = [&](double E) {
        long trials = 0;
        for (int i = 0; i < kN; ++i) trials += sample_kn_kahn(E, rng).trials;
        return static_cast<double>(kN) / trials;
    };
    // Kahn is efficient near the crossover but its rejection efficiency
    // collapses at high energy — the reason Koblinger's rejection-free direct
    // method takes over above it (D2). Measured: ~0.64 at 1 MeV, ~0.34 at
    // 10 MeV.
    const double eff_mid = efficiency(1.0);
    const double eff_high = efficiency(10.0);
    REQUIRE(eff_mid > 0.6);
    REQUIRE(eff_high < 0.45);
    REQUIRE(eff_high < eff_mid);
    // Koblinger is rejection-free everywhere (efficiency exactly 1).
    for (int i = 0; i < 1000; ++i)
        REQUIRE(sample_kn_koblinger(5.0, rng).trials == 1);
}

TEST_CASE("rotate_direction preserves norm and the scattering cosine",
          "[physics][kinematics]") {
    Rng rng(kSeed, 6);
    for (int i = 0; i < 1000; ++i) {
        const auto axis = rng.isotropic_direction();
        const double cos_theta = 2.0 * rng.next_double() - 1.0;
        const double phi = 6.283185307179586 * rng.next_double();
        const auto out = rotate_direction(axis, cos_theta, phi);
        REQUIRE_THAT(out.norm(), WithinAbs(1.0, 1e-12));
        // The angle between old and new direction has cosine cos_theta.
        REQUIRE_THAT(axis.dot(out), WithinAbs(cos_theta, 1e-9));
    }
    // Forward scatter returns the same direction.
    const nse::core::Vec3 d{0, 0, 1};
    const auto fwd = rotate_direction(d, 1.0, 1.0);
    REQUIRE_THAT(fwd.dot(d), WithinAbs(1.0, 1e-12));
}
