// Tally statistics: moment accumulator vs closed forms, weighted scoring,
// the per-history commit rule (correlated events must not fake the error
// down), track-length flux, and FOM / error scaling (plan Step 6).

#include "nse/random/rng.hpp"
#include "nse/tally/energy_deposition_tally.hpp"
#include "nse/tally/moment_accumulator.hpp"
#include "nse/tally/surface_tally.hpp"
#include "nse/tally/track_length_tally.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>

using namespace nse::tally;
using nse::random::Rng;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

TEST_CASE("MomentAccumulator matches closed-form mean and variance",
          "[tally][moments]") {
    MomentAccumulator a;
    for (double x : {1.0, 2.0, 3.0, 4.0, 5.0}) a.add(x);
    REQUIRE(a.count() == 5);
    REQUIRE_THAT(a.mean(), WithinRel(3.0, 1e-15));
    // Unbiased sample variance of {1..5} is 2.5.
    REQUIRE_THAT(a.sample_variance(), WithinRel(2.5, 1e-15));
    REQUIRE_THAT(a.variance_of_mean(), WithinRel(0.5, 1e-15));
    REQUIRE_THAT(a.std_error(), WithinRel(std::sqrt(0.5), 1e-15));
    REQUIRE_THAT(a.relative_error(), WithinRel(std::sqrt(0.5) / 3.0, 1e-15));
    REQUIRE(a.max_score() == 5.0);
}

TEST_CASE("A constant tally has zero error", "[tally][moments]") {
    MomentAccumulator a;
    for (int i = 0; i < 100; ++i) a.add(2.5);
    REQUIRE_THAT(a.mean(), WithinRel(2.5, 1e-15));
    REQUIRE(a.sample_variance() == 0.0);
    REQUIRE(a.relative_error() == 0.0);
}

TEST_CASE("SurfaceTally per-history commit vs per-event scoring",
          "[tally][surface][commit]") {
    // Correlated events within a history: half the histories cross twice, half
    // never cross. The per-history commit sees a spread (0 or 2) and reports
    // an honest error; scoring per event would see only 1's and report zero
    // error — the underestimate the commit rule prevents.
    SurfaceTally per_history;
    MomentAccumulator per_event;
    constexpr int kH = 200;
    for (int h = 0; h < kH; ++h) {
        if (h % 2 == 0) {
            per_history.score(1.0);
            per_history.score(1.0);
            per_event.add(1.0);
            per_event.add(1.0);
        }
        per_history.commit();  // commits 2 or 0
    }
    REQUIRE_THAT(per_history.transmission(), WithinRel(1.0, 1e-12));
    REQUIRE_THAT(per_event.mean(), WithinRel(1.0, 1e-12));
    // Same mean, but the per-history error is real and the per-event one is
    // spuriously zero.
    REQUIRE(per_history.relative_error() > 0.0);
    REQUIRE(per_event.relative_error() == 0.0);
}

TEST_CASE("SurfaceTally scores through weight", "[tally][surface]") {
    SurfaceTally t;
    t.score(0.3);
    t.score(0.2);
    t.commit();  // history 1 total 0.5
    t.score(0.5);
    t.commit();  // history 2 total 0.5
    REQUIRE_THAT(t.transmission(), WithinRel(0.5, 1e-15));
}

TEST_CASE("TrackLengthTally flux is sum(w*l)/(N*V)", "[tally][flux]") {
    const double V = 2.0;  // cm^3 (unit area * 2 cm)
    TrackLengthTally t(V);
    // Three histories, each a single weighted segment.
    t.score(1.0, 2.0, 1.0);
    t.commit();
    t.score(0.5, 4.0, 1.0);
    t.commit();
    t.score(1.0, 0.0, 1.0);
    t.commit();
    // mean per-history track length = (2 + 2 + 0)/3; flux = mean / V.
    REQUIRE_THAT(t.flux(), WithinRel((4.0 / 3.0) / V, 1e-15));
}

TEST_CASE("TrackLengthTally routes energy bins", "[tally][flux][spectrum]") {
    TrackLengthTally t(1.0, {0.0, 1.0, 2.0});  // two bins
    t.score(1.0, 3.0, 0.5);   // bin 0
    t.score(1.0, 5.0, 1.5);   // bin 1
    t.score(1.0, 9.0, 9.0);   // out of range -> ignored
    t.commit();
    REQUIRE(t.bins() == 2);
    REQUIRE_THAT(t.flux(0), WithinRel(3.0, 1e-15));
    REQUIRE_THAT(t.flux(1), WithinRel(5.0, 1e-15));
}

TEST_CASE("EnergyDepositionTally accumulates per region", "[tally][deposition]") {
    EnergyDepositionTally t(2);
    t.score(0, 1.0, 0.4);
    t.score(1, 2.0, 0.1);
    t.score(0, 1.0, 0.6);  // region 0 within same history
    t.commit();
    REQUIRE_THAT(t.deposited(0), WithinRel(1.0, 1e-15));  // 0.4 + 0.6
    REQUIRE_THAT(t.deposited(1), WithinRel(0.2, 1e-15));  // 2.0 * 0.1
}

TEST_CASE("Relative error falls as 1/sqrt(N)", "[tally][moments][fom]") {
    Rng rng(999, 0);
    auto rel_error = [&](int n) {
        MomentAccumulator a;
        for (int i = 0; i < n; ++i) a.add(rng.next_double());  // mean 0.5
        return a.relative_error();
    };
    const double r1 = rel_error(10000);
    const double r4 = rel_error(40000);
    // Quadrupling N halves R (within sampling noise).
    REQUIRE_THAT(r4, WithinRel(r1 / 2.0, 0.1));
    // FOM is finite and positive for a nonzero elapsed time.
    MomentAccumulator a;
    for (int i = 0; i < 10000; ++i) a.add(rng.next_double());
    REQUIRE(a.figure_of_merit(1.5) > 0.0);
}
