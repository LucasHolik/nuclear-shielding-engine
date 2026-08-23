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
#include <limits>
#include <stdexcept>
#include <vector>

using namespace nse::tally;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using nse::random::Rng;

TEST_CASE("MomentAccumulator matches closed-form mean and variance",
          "[tally][moments]")
{
  MomentAccumulator a;
  for(double x : {1.0, 2.0, 3.0, 4.0, 5.0})
    a.add(x);
  REQUIRE(a.count() == 5);
  REQUIRE_THAT(a.mean(), WithinRel(3.0, 1e-15));
  // Unbiased sample variance of {1..5} is 2.5.
  REQUIRE_THAT(a.sample_variance(), WithinRel(2.5, 1e-15));
  REQUIRE_THAT(a.variance_of_mean(), WithinRel(0.5, 1e-15));
  REQUIRE_THAT(a.std_error(), WithinRel(std::sqrt(0.5), 1e-15));
  REQUIRE_THAT(a.relative_error(), WithinRel(std::sqrt(0.5) / 3.0, 1e-15));
  REQUIRE(a.max_score() == 5.0);
}

TEST_CASE("A constant tally has zero error", "[tally][moments]")
{
  MomentAccumulator a;
  for(int i = 0; i < 100; ++i)
    a.add(2.5);
  REQUIRE_THAT(a.mean(), WithinRel(2.5, 1e-15));
  REQUIRE(a.sample_variance() == 0.0);
  REQUIRE(a.relative_error() == 0.0);
}

// ===========================================================================
// The Welford/Chan form (plan O9, G2-D2)
// ===========================================================================

namespace
{
// A sample whose variance is known EXACTLY in binary: x_k = 1 + k*2^-32 for
// k = -1000..1000. Every value is exactly representable (the offsets are
// multiples of the ulp), the mean is exactly 1, and
//   sum (x_k - 1)^2 = 2^-64 * 2 * sum_{k=1}^{1000} k^2 = 2^-64 * 667667000,
// so the unbiased sample variance is 2^-64 * 667667000 / 2000, exactly. That
// is what makes this a test of the ACCUMULATOR rather than of a reference
// implementation with its own rounding.
constexpr int kTightHalfWidth = 1000;
constexpr double kTightStep = 1.0 / 4294967296.0; // 2^-32, exact
constexpr double kTightMean = 1.0;

double tight_sample(int k)
{
  return kTightMean + static_cast<double>(k) * kTightStep;
}

double tight_sample_variance()
{
  // 2 * sum_{k=1}^{1000} k^2 = 667667000, exact in double.
  const double sum_k2 = 667667000.0;
  const double n = 2.0 * kTightHalfWidth + 1.0;
  return sum_k2 * kTightStep * kTightStep / (n - 1.0);
}
} // namespace

TEST_CASE("the accumulator's precision does not depend on the data's shape",
          "[tally][moments][welford]")
{
  // THE REASON THE FORM WAS CHOSEN (plan O9): a spread-to-mean ratio of
  // ~1e-7 is exactly where expanding the square first falls over - it would
  // obtain an answer of size N*sigma^2 by subtracting two quantities of size
  // N*mean^2, a conditioning penalty of (mean/sigma)^2 ~ 5e13 that leaves NO
  // correct digits at all. Accumulating the deviations directly is flat at
  // the eps*sqrt(N) floor instead, and this case is the property under test,
  // not a number someone recorded.
  MomentAccumulator a;
  for(int k = -kTightHalfWidth; k <= kTightHalfWidth; ++k)
    a.add(tight_sample(k));

  REQUIRE(a.count() == 2 * kTightHalfWidth + 1);
  REQUIRE_THAT(a.mean(), WithinRel(kTightMean, 1e-15));
  REQUIRE_THAT(a.sample_variance(), WithinRel(tight_sample_variance(), 1e-10));
  REQUIRE(a.max_score() == tight_sample(kTightHalfWidth));
}

TEST_CASE("merging two halves reproduces a single pass over both",
          "[tally][moments][merge]")
{
  // Chan's combination, on the same ill-conditioned sample: the merged pair
  // has to land on the same variance as the straight-through pass, to well
  // inside the accuracy either one has. This is the leaf of the chain the
  // chunked reduction folds (G2-D3) - the arithmetic that makes a partial
  // worth having.
  MomentAccumulator whole, first, second;
  for(int k = -kTightHalfWidth; k <= kTightHalfWidth; ++k)
  {
    whole.add(tight_sample(k));
    if(k < 0)
      first.add(tight_sample(k));
    else
      second.add(tight_sample(k));
  }
  first.merge(second);

  REQUIRE(first.count() == whole.count());
  REQUIRE(first.max_score() == whole.max_score());
  REQUIRE_THAT(first.mean(), WithinRel(whole.mean(), 1e-14));
  REQUIRE_THAT(first.m2(), WithinRel(whole.m2(), 1e-10));
  REQUIRE_THAT(first.sample_variance(),
               WithinRel(tight_sample_variance(), 1e-10));
}

TEST_CASE("merging unequal partials is exact for a two-point sample",
          "[tally][moments][merge]")
{
  // The parallel-axis correction, checked against arithmetic small enough to
  // do by hand: {2, 4, 4, 4, 5, 5, 7, 9} has mean 5 and M2 = 32. Split 3/5
  // so the two partials have different counts AND different means, which is
  // the only case where the delta^2 * N_A*N_B/N term does any work.
  const double all[] = {2.0, 4.0, 4.0, 4.0, 5.0, 5.0, 7.0, 9.0};
  MomentAccumulator a, b;
  for(int i = 0; i < 3; ++i)
    a.add(all[i]);
  for(int i = 3; i < 8; ++i)
    b.add(all[i]);
  a.merge(b);

  REQUIRE(a.count() == 8);
  REQUIRE_THAT(a.mean(), WithinRel(5.0, 1e-15));
  REQUIRE_THAT(a.m2(), WithinRel(32.0, 1e-14));
  REQUIRE_THAT(a.sample_variance(), WithinRel(32.0 / 7.0, 1e-14));
  REQUIRE(a.max_score() == 9.0);
}

TEST_CASE("the degenerate merges are code, not luck", "[tally][moments][merge]")
{
  // The chunked reduction really does produce empty partials (a pool instance
  // that never ran, a cancelled run's untouched slot), and the general
  // formula divides by the combined count - so each of these is a branch that
  // exists on purpose.
  MomentAccumulator populated;
  for(double x : {1.0, 2.0, 6.0})
    populated.add(x);

  SECTION("merging an empty partial changes nothing, bit for bit")
  {
    MomentAccumulator a = populated;
    a.merge(MomentAccumulator{});
    REQUIRE(a.count() == populated.count());
    REQUIRE(a.mean() == populated.mean());
    REQUIRE(a.m2() == populated.m2());
    REQUIRE(a.max_score() == populated.max_score());
  }

  SECTION("merging INTO an empty partial copies, bit for bit")
  {
    MomentAccumulator a;
    a.merge(populated);
    REQUIRE(a.count() == populated.count());
    REQUIRE(a.mean() == populated.mean());
    REQUIRE(a.m2() == populated.m2());
    REQUIRE(a.max_score() == populated.max_score());
  }

  SECTION("merging two empties leaves an empty")
  {
    MomentAccumulator a, b;
    a.merge(b);
    REQUIRE(a.count() == 0);
    REQUIRE(a.mean() == 0.0);
    REQUIRE(a.m2() == 0.0);
    REQUIRE(a.sample_variance() == 0.0);
    REQUIRE(a.relative_error() == 0.0);
  }

  SECTION("two singletons merge to the pair")
  {
    MomentAccumulator a, b;
    a.add(3.0);
    b.add(5.0);
    // A single history has no spread to report, and it must not invent one.
    REQUIRE(a.sample_variance() == 0.0);
    a.merge(b);
    REQUIRE(a.count() == 2);
    REQUIRE_THAT(a.mean(), WithinRel(4.0, 1e-15));
    REQUIRE_THAT(a.m2(), WithinRel(2.0, 1e-14));
    REQUIRE(a.max_score() == 5.0);
  }
}

TEST_CASE("an ignored score still opens the history, in both binned tallies",
          "[tally][commit][merge]")
{
  // G2-D5. `dirty()` means "a score arrived during this history", and it must
  // not depend on WHERE the score landed: a flight through a cell nobody
  // tallies, or at an energy outside the bin edges, is an ordinary event and
  // not a non-event. The two binned tallies have to agree about it, because
  // the reduction asks them the same question - and they did not: the
  // deposition tally flagged an out-of-range region and the flux tally
  // silently dropped it, so a flux tally whose history happened to land
  // entirely outside the tallied range would let a merge or a clear through
  // and lose that history from N.
  const std::vector<double> volumes = {2.0, 3.0};
  const std::vector<double> edges = {0.1, 1.0, 5.0};

  SECTION("a segment in an untallied region")
  {
    TrackLengthTally flux(volumes, edges);
    flux.score(9, 1.0, 2.0, 0.5);
    REQUIRE(flux.dirty());

    EnergyDepositionTally dep(2);
    dep.score(9, 1.0, 2.0);
    REQUIRE(dep.dirty()); // the tally that always agreed

    // Nothing was buffered by either, which is the whole difficulty: the
    // open history cannot be read back off the buffer.
    flux.commit();
    dep.commit();
    REQUIRE(flux.region_results(0, 0).count() == 1);
    REQUIRE(flux.region_results(0, 0).mean() == 0.0);
    REQUIRE(dep.results(0).mean() == 0.0);
  }

  SECTION("a segment outside the energy edges")
  {
    TrackLengthTally flux(volumes, edges);
    flux.score(0, 1.0, 2.0, 50.0); // above the top edge
    REQUIRE(flux.dirty());
    TrackLengthTally soft(volumes, edges);
    soft.score(0, 1.0, 2.0, 0.001); // below the bottom edge
    REQUIRE(soft.dirty());
  }

  SECTION("and the open history is refused by merge and by clear")
  {
    // The consequence that makes it worth a flag at all: the refusal is what
    // stands between a dropped history and a silently wrong N.
    TrackLengthTally flux(volumes, edges);
    TrackLengthTally master(volumes, edges);
    flux.score(9, 1.0, 2.0, 0.5);
    REQUIRE_THROWS_AS(master.merge(flux), std::logic_error);
    REQUIRE_THROWS_AS(flux.clear(), std::logic_error);
    flux.commit();
    REQUIRE_NOTHROW(master.merge(flux));
    REQUIRE(master.region_results(0, 0).count() == 1);
  }

  SECTION("a whole-geometry tally ignores the region but not the energy")
  {
    // Whole-geometry mode drops the region argument by design, so only the
    // energy can put a score out of range there.
    TrackLengthTally whole(4.0, edges);
    whole.score(9, 1.0, 2.0, 0.5); // region ignored, energy in range
    REQUIRE(whole.dirty());
    whole.commit();
    REQUIRE(whole.results(0).mean() == 2.0);

    TrackLengthTally other(4.0, edges);
    other.score(0, 1.0, 2.0, 50.0);
    REQUIRE(other.dirty());
  }
}

TEST_CASE("clear leaves a freshly constructed accumulator",
          "[tally][moments][merge]")
{
  // The reduction CLEARS a merged partial and returns it to the pool rather
  // than destroying it, so re-use after clear() has to be indistinguishable
  // from a new one - otherwise a run's answer would depend on which pool slot
  // a chunk happened to get.
  MomentAccumulator reused;
  for(double x : {7.0, 1.0, -3.0, 11.0})
    reused.add(x);
  reused.clear();

  MomentAccumulator fresh;
  for(double x : {2.0, 4.0, 4.0, 4.0, 5.0})
  {
    reused.add(x);
    fresh.add(x);
  }
  REQUIRE(reused.count() == fresh.count());
  REQUIRE(reused.mean() == fresh.mean());
  REQUIRE(reused.m2() == fresh.m2());
  REQUIRE(reused.max_score() == fresh.max_score());
}

TEST_CASE("SurfaceTally per-history commit vs per-event scoring",
          "[tally][surface][commit]")
{
  // Correlated events within a history: half the histories cross twice, half
  // never cross. The per-history commit sees a spread (0 or 2) and reports
  // an honest error; scoring per event would see only 1's and report zero
  // error — the underestimate the commit rule prevents.
  SurfaceTally per_history;
  MomentAccumulator per_event;
  constexpr int kH = 200;
  for(int h = 0; h < kH; ++h)
  {
    if(h % 2 == 0)
    {
      per_history.score(1.0);
      per_history.score(1.0);
      per_event.add(1.0);
      per_event.add(1.0);
    }
    per_history.commit(); // commits 2 or 0
  }
  REQUIRE_THAT(per_history.transmission(), WithinRel(1.0, 1e-12));
  REQUIRE_THAT(per_event.mean(), WithinRel(1.0, 1e-12));
  // Same mean, but the per-history error is real and the per-event one is
  // spuriously zero.
  REQUIRE(per_history.relative_error() > 0.0);
  REQUIRE(per_event.relative_error() == 0.0);
}

TEST_CASE("SurfaceTally scores through weight", "[tally][surface]")
{
  SurfaceTally t;
  t.score(0.3);
  t.score(0.2);
  t.commit(); // history 1 total 0.5
  t.score(0.5);
  t.commit(); // history 2 total 0.5
  REQUIRE_THAT(t.transmission(), WithinRel(0.5, 1e-15));
}

TEST_CASE("TrackLengthTally flux is sum(w*l)/(N*V)", "[tally][flux]")
{
  const double V = 2.0; // cm^3 (unit area * 2 cm)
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

TEST_CASE("TrackLengthTally routes energy bins", "[tally][flux][spectrum]")
{
  TrackLengthTally t(1.0, {0.0, 1.0, 2.0}); // two bins
  t.score(1.0, 3.0, 0.5);                   // bin 0
  t.score(1.0, 5.0, 1.5);                   // bin 1
  t.score(1.0, 9.0, 9.0);                   // out of range -> ignored
  t.commit();
  REQUIRE(t.bins() == 2);
  REQUIRE_THAT(t.flux(0), WithinRel(3.0, 1e-15));
  REQUIRE_THAT(t.flux(1), WithinRel(5.0, 1e-15));
}

TEST_CASE("TrackLengthTally puts a NaN energy out of range, not in the top bin",
          "[tally][flux][spectrum]")
{
  // Every comparison against a NaN is false, so a range test written the
  // natural way round (`energy < front || energy > back`) lets one straight
  // through, and upper_bound - which compares the same way - then walks off
  // the end and the top-edge clamp deposits it in the LAST bin. A garbage
  // energy would arrive as a hard photon, at the end of the spectrum a
  // shielding answer is most sensitive to, with nothing anywhere saying so.
  // The infinities were never at risk; they are here as the other two ends of
  // the same range test.
  TrackLengthTally t(1.0, {0.0, 1.0, 2.0});
  t.score(1.0, 3.0, std::numeric_limits<double>::quiet_NaN());
  t.score(1.0, 3.0, std::numeric_limits<double>::infinity());
  t.score(1.0, 3.0, -std::numeric_limits<double>::infinity());
  t.commit();
  REQUIRE(t.flux(0) == 0.0);
  REQUIRE(t.flux(1) == 0.0);
  // Still one history: an out-of-range segment is a normal event (G2-D5).
  REQUIRE(t.results(0).count() == 1);
}

TEST_CASE("EnergyDepositionTally accumulates per region", "[tally][deposition]")
{
  EnergyDepositionTally t(2);
  t.score(0, 1.0, 0.4);
  t.score(1, 2.0, 0.1);
  t.score(0, 1.0, 0.6); // region 0 within same history
  t.commit();
  REQUIRE_THAT(t.deposited(0), WithinRel(1.0, 1e-15)); // 0.4 + 0.6
  REQUIRE_THAT(t.deposited(1), WithinRel(0.2, 1e-15)); // 2.0 * 0.1
}

TEST_CASE("Relative error falls as 1/sqrt(N)", "[tally][moments][fom]")
{
  Rng rng(999, 0);
  auto rel_error = [&](int n) {
    MomentAccumulator a;
    for(int i = 0; i < n; ++i)
      a.add(rng.next_double()); // mean 0.5
    return a.relative_error();
  };
  const double r1 = rel_error(10000);
  const double r4 = rel_error(40000);
  // Quadrupling N halves R (within sampling noise).
  REQUIRE_THAT(r4, WithinRel(r1 / 2.0, 0.1));
  // FOM is finite and positive for a nonzero elapsed time.
  MomentAccumulator a;
  for(int i = 0; i < 10000; ++i)
    a.add(rng.next_double());
  REQUIRE(a.figure_of_merit(1.5) > 0.0);
}
