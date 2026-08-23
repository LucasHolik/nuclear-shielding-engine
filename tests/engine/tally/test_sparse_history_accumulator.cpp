// The mesh tally's sparse bookkeeping (plan G3 M2, G3-D3/G3-D4):
// MomentAccumulator::add_zeros and SparseHistoryAccumulator.
//
// This is the one piece of stage G3 that is load-bearing rather than plumbing
// (G3-O1): the zero-fill is an algebraic identity that, if wrong, gives means
// and error bars wrong by a factor nobody would spot in a heatmap — the
// picture would still look like a heatmap. So it is driven against a DENSE
// REFERENCE that already works: n0 calls to add(0.0) for the closed form, and
// BinnedHistoryAccumulator, the trusted implementation of the same contract,
// for the buffer.

#include "nse/random/rng.hpp"
#include "nse/tally/binned_history_accumulator.hpp"
#include "nse/tally/moment_accumulator.hpp"
#include "nse/tally/sparse_history_accumulator.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <utility>
#include <vector>

using Catch::Matchers::WithinRel;
using nse::random::Rng;
using nse::tally::BinnedHistoryAccumulator;
using nse::tally::MomentAccumulator;
using nse::tally::SparseHistoryAccumulator;

// ===========================================================================
// add_zeros against the dense truth (G3-D3(b))
// ===========================================================================

TEST_CASE("add_zeros matches adding the zeros one at a time", "[tally][mesh]")
{
  // Samples spanning ten orders of magnitude, and batch sizes spanning four:
  // the closed form's error term is mean^2 * na*n0/(na+n0), so a wrong
  // grouping shows up as the ratio of the two counts moves.
  const std::vector<std::vector<double>> samples = {{1.0},
                                                    {1.0, 3.0},
                                                    {2.5, 2.5, 2.5},
                                                    {1e-6, 4e-6, 9e-6},
                                                    {1e6, 3e6, 2e6, 7e6},
                                                    {0.0, 0.0},
                                                    {5.0, 0.0, 5.0, 0.0}};
  const std::vector<std::uint64_t> batches = {1, 2, 7, 100, 9999};

  for(const std::vector<double> &sample : samples)
    for(std::uint64_t n0 : batches)
    {
      MomentAccumulator closed, dense;
      for(double x : sample)
      {
        closed.add(x);
        dense.add(x);
      }
      closed.add_zeros(n0);
      for(std::uint64_t i = 0; i < n0; ++i)
        dense.add(0.0);

      // Counts are integers and must agree EXACTLY: a lost or doubled zero is
      // a wrong denominator, not a rounding difference.
      REQUIRE(closed.count() == dense.count());
      REQUIRE(closed.max_score() == dense.max_score());
      REQUIRE_THAT(closed.mean(), WithinRel(dense.mean(), 1e-14));
      REQUIRE_THAT(closed.m2(), WithinRel(dense.m2(), 1e-14));
    }
}

TEST_CASE("add_zeros on an empty accumulator is just the zeros",
          "[tally][mesh]")
{
  MomentAccumulator closed, dense;
  closed.add_zeros(50);
  for(int i = 0; i < 50; ++i)
    dense.add(0.0);
  REQUIRE(closed.count() == 50);
  REQUIRE(closed.count() == dense.count());
  REQUIRE(closed.mean() == 0.0);
  REQUIRE(closed.m2() == 0.0);
  REQUIRE(closed.relative_error() == 0.0);
}

TEST_CASE("add_zeros(0) is inert", "[tally][mesh]")
{
  MomentAccumulator a;
  a.add(3.0);
  a.add(7.0);
  const double mean = a.mean(), m2 = a.m2(), max = a.max_score();
  const std::uint64_t count = a.count();
  a.add_zeros(0);
  // Bit-exact, not close: settle() calls this for every bin that owes nothing,
  // and it runs once per chunk.
  REQUIRE(a.count() == count);
  REQUIRE(a.mean() == mean);
  REQUIRE(a.m2() == m2);
  REQUIRE(a.max_score() == max);
}

TEST_CASE("add_zeros leaves max_score alone, which is exact not approximate",
          "[tally][mesh]")
{
  // max_score_ starts at 0.0 and only ever rises, so it is >= 0 whatever the
  // samples - even all-negative ones, where the largest score really is the
  // initial 0.0 and a zero sample cannot beat it.
  MomentAccumulator closed, dense;
  for(double x : {-5.0, -1.0, -9.0})
  {
    closed.add(x);
    dense.add(x);
  }
  closed.add_zeros(4);
  for(int i = 0; i < 4; ++i)
    dense.add(0.0);
  REQUIRE(closed.max_score() == dense.max_score());
  REQUIRE(closed.max_score() == 0.0);
}

// ===========================================================================
// Sparse == dense, on scripted score/commit sequences
// ===========================================================================

namespace
{

// One history: the (bin, value) pairs it scores, in order. An EMPTY history is
// a history that opened and scored nothing, which is legal and must still
// count.
using History = std::vector<std::pair<std::size_t, double>>;

// Drive both accumulators with the same script and compare bin by bin. The
// sparse one is settled at the end, exactly as the reduction settles a partial
// at chunk end.
void compare_sparse_against_dense(std::size_t bins,
                                  const std::vector<History> &script)
{
  SparseHistoryAccumulator sparse(bins);
  BinnedHistoryAccumulator dense(bins);
  for(const History &history : script)
  {
    for(const auto &[bin, value] : history)
    {
      sparse.score(bin, value);
      dense.score(bin, value);
    }
    if(history.empty())
    {
      // The dense buffer's history opens on any score, in range or not; the
      // sparse one is told directly. Both must end up committing a history.
      sparse.open_history();
      dense.score(bins, 0.0); // out of range, so it only opens the history
    }
    REQUIRE(sparse.dirty() == dense.dirty());
    sparse.commit();
    dense.commit();
  }
  sparse.settle();

  REQUIRE(sparse.histories() == script.size());
  for(std::size_t b = 0; b < bins; ++b)
  {
    INFO("bin " << b);
    REQUIRE(sparse.results(b).count() == dense.results(b).count());
    REQUIRE(sparse.results(b).count() == script.size());
    REQUIRE(sparse.results(b).max_score() == dense.results(b).max_score());
    // WithinRel against a target of exactly 0.0 degenerates to exact
    // equality, which is the right answer for an untouched bin: both routes
    // accumulate nothing but zeros there.
    REQUIRE_THAT(sparse.results(b).mean(),
                 WithinRel(dense.results(b).mean(), 1e-13));
    REQUIRE_THAT(sparse.results(b).m2(),
                 WithinRel(dense.results(b).m2(), 1e-12));
  }
}

} // namespace

TEST_CASE("A sparse accumulator matches a dense one bin for bin",
          "[tally][mesh]")
{
  SECTION("one bin, every history scoring")
  {
    compare_sparse_against_dense(1, {{{0, 1.0}}, {{0, 2.0}}, {{0, 3.0}}});
  }
  SECTION("many bins, one touched per history - the mesh's own shape")
  {
    std::vector<History> script;
    for(std::size_t h = 0; h < 40; ++h)
      script.push_back({{h % 17, 1.0 + static_cast<double>(h)}});
    compare_sparse_against_dense(17, script);
  }
  SECTION("empty histories between scoring ones")
  {
    compare_sparse_against_dense(
        5, {{{2, 4.0}}, {}, {}, {{2, 6.0}, {4, 1.0}}, {}, {{0, 0.5}}});
  }
  SECTION("a bin written several times in one history accumulates once")
  {
    compare_sparse_against_dense(
        3, {{{1, 1.0}, {1, 2.0}, {1, 3.0}}, {{1, 6.0}}, {{0, 1.0}, {1, 1.0}}});
  }
  SECTION("every bin touched every history - the dense pattern")
  {
    std::vector<History> script;
    for(std::size_t h = 0; h < 12; ++h)
    {
      History history;
      for(std::size_t b = 0; b < 6; ++b)
        history.push_back({b, static_cast<double>(h * 6 + b)});
      script.push_back(history);
    }
    compare_sparse_against_dense(6, script);
  }
  SECTION("a pseudo-random sparse pattern")
  {
    Rng rng(20260823u, 3u);
    std::vector<History> script;
    for(int h = 0; h < 200; ++h)
    {
      History history;
      const int touches = static_cast<int>(4.0 * rng.next_double());
      for(int t = 0; t < touches; ++t)
        history.push_back({static_cast<std::size_t>(64.0 * rng.next_double()),
                           rng.next_double()});
      script.push_back(history);
    }
    compare_sparse_against_dense(64, script);
  }
}

TEST_CASE("A sparse accumulator ignores an out-of-range bin but opens the "
          "history",
          "[tally][mesh]")
{
  SparseHistoryAccumulator sparse(3);
  sparse.score(SparseHistoryAccumulator::kNoBin, 5.0);
  REQUIRE(sparse.dirty());
  sparse.score(99, 5.0);
  sparse.commit();
  sparse.settle();
  REQUIRE(sparse.histories() == 1);
  for(std::size_t b = 0; b < 3; ++b)
  {
    REQUIRE(sparse.results(b).count() == 1);
    REQUIRE(sparse.results(b).mean() == 0.0);
  }
}

// ===========================================================================
// Settling (G3-D4)
// ===========================================================================

TEST_CASE("settle is idempotent", "[tally][mesh]")
{
  SparseHistoryAccumulator sparse(4);
  sparse.score(1, 2.0);
  sparse.commit();
  sparse.score(2, 4.0);
  sparse.commit();
  sparse.settle();

  std::vector<double> mean(4), m2(4);
  std::vector<std::uint64_t> count(4);
  for(std::size_t b = 0; b < 4; ++b)
  {
    mean[b] = sparse.results(b).mean();
    m2[b] = sparse.results(b).m2();
    count[b] = sparse.results(b).count();
  }
  sparse.settle();
  sparse.settle();
  for(std::size_t b = 0; b < 4; ++b)
  {
    // Bit-exact: the second settle adds zero zeros, and add_zeros(0) is inert.
    REQUIRE(sparse.results(b).count() == count[b]);
    REQUIRE(sparse.results(b).mean() == mean[b]);
    REQUIRE(sparse.results(b).m2() == m2[b]);
  }
}

TEST_CASE("Settling an empty accumulator is a no-op", "[tally][mesh]")
{
  SparseHistoryAccumulator sparse(3);
  REQUIRE(sparse.settled()); // nothing committed, nothing owed
  sparse.settle();
  REQUIRE(sparse.histories() == 0);
  for(std::size_t b = 0; b < 3; ++b)
  {
    REQUIRE(sparse.results(b).count() == 0);
    REQUIRE(sparse.results(b).mean() == 0.0);
  }
}

TEST_CASE("A committed history leaves the accumulator unsettled",
          "[tally][mesh]")
{
  SparseHistoryAccumulator sparse(2);
  REQUIRE(sparse.settled());
  sparse.score(0, 1.0);
  sparse.commit();
  REQUIRE_FALSE(sparse.settled());
  sparse.settle();
  REQUIRE(sparse.settled());
  sparse.score(0, 1.0);
  sparse.commit();
  REQUIRE_FALSE(sparse.settled());
}

// ===========================================================================
// The refusals, each driven to its exception
// ===========================================================================

TEST_CASE("A sparse accumulator refuses an unsettled read", "[tally][mesh]")
{
  SparseHistoryAccumulator sparse(2);
  sparse.score(0, 1.0);
  sparse.commit();
  REQUIRE_THROWS_AS(sparse.results(0), std::logic_error);
  sparse.settle();
  REQUIRE_NOTHROW(sparse.results(0));
}

TEST_CASE("A sparse accumulator refuses an unsettled merge source",
          "[tally][mesh]")
{
  SparseHistoryAccumulator into(2), from(2);
  into.score(0, 1.0);
  into.commit();
  from.score(1, 2.0);
  from.commit();
  // The DESTINATION being unsettled is fine - merge settles itself.
  REQUIRE_THROWS_AS(into.merge(from), std::logic_error);
  from.settle();
  REQUIRE_NOTHROW(into.merge(from));
  REQUIRE(into.settled());
  REQUIRE(into.histories() == 2);
}

TEST_CASE("A sparse accumulator refuses merge and clear with a history open",
          "[tally][mesh]")
{
  SparseHistoryAccumulator into(2), from(2);
  from.commit();
  from.settle();

  into.score(0, 1.0); // opened, not committed
  REQUIRE_THROWS_AS(into.merge(from), std::logic_error);
  REQUIRE_THROWS_AS(into.clear(), std::logic_error);
  REQUIRE_THROWS_AS(into.settle(), std::logic_error);
  into.commit();
  into.settle();
  REQUIRE_NOTHROW(into.merge(from));

  // And the source side of the same rule.
  SparseHistoryAccumulator dirty_source(2);
  dirty_source.score(0, 1.0);
  SparseHistoryAccumulator clean(2);
  REQUIRE_THROWS_AS(clean.merge(dirty_source), std::logic_error);
}

TEST_CASE("A sparse accumulator refuses a shape mismatch and itself",
          "[tally][mesh]")
{
  SparseHistoryAccumulator a(3), b(4);
  REQUIRE_THROWS_AS(a.merge(b), std::invalid_argument);
  REQUIRE_THROWS_AS(a.merge(a), std::invalid_argument);
  // Empty merged with itself refuses just as loudly as a full one: a guard
  // that fires only when there is something to corrupt is not a guard.
  SparseHistoryAccumulator zero_bins(0);
  REQUIRE_THROWS_AS(zero_bins.merge(zero_bins), std::invalid_argument);
}

// ===========================================================================
// The merge chain and the pool's contract
// ===========================================================================

TEST_CASE("A left fold of sparse partials equals the whole", "[tally][mesh]")
{
  // The G2-D3 form: three chunks merged in ascending order against one
  // accumulator that saw every history.
  const std::vector<History> chunks[3] = {
      {{{0, 1.0}}, {{1, 2.0}}},
      {{{1, 3.0}, {2, 1.0}}, {}},
      {{{0, 5.0}}, {{2, 7.0}}, {{0, 1.0}, {1, 1.0}}},
  };

  SparseHistoryAccumulator whole(3);
  for(const auto &chunk : chunks)
    for(const History &history : chunk)
    {
      for(const auto &[bin, value] : history)
        whole.score(bin, value);
      if(history.empty())
        whole.open_history();
      whole.commit();
    }
  whole.settle();

  SparseHistoryAccumulator folded(3);
  for(const auto &chunk : chunks)
  {
    SparseHistoryAccumulator partial = folded.clone_empty();
    REQUIRE(partial.size() == 3);
    REQUIRE(partial.histories() == 0);
    for(const History &history : chunk)
    {
      for(const auto &[bin, value] : history)
        partial.score(bin, value);
      if(history.empty())
        partial.open_history();
      partial.commit();
    }
    partial.settle();
    folded.merge(partial);
  }

  REQUIRE(folded.histories() == whole.histories());
  for(std::size_t b = 0; b < 3; ++b)
  {
    INFO("bin " << b);
    REQUIRE(folded.results(b).count() == whole.results(b).count());
    REQUIRE(folded.results(b).max_score() == whole.results(b).max_score());
    REQUIRE_THAT(folded.results(b).mean(),
                 WithinRel(whole.results(b).mean(), 1e-13));
    REQUIRE_THAT(folded.results(b).m2(),
                 WithinRel(whole.results(b).m2(), 1e-13));
  }
}

TEST_CASE("A cleared sparse accumulator is identical to a fresh one",
          "[tally][mesh]")
{
  SparseHistoryAccumulator reused(4);
  for(int h = 0; h < 5; ++h)
  {
    reused.score(static_cast<std::size_t>(h % 4), 1.0 + h);
    reused.commit();
  }
  reused.settle();
  reused.clear();

  SparseHistoryAccumulator fresh(4);

  // Same script into both, from their two starting states.
  for(SparseHistoryAccumulator *a : {&reused, &fresh})
  {
    a->score(2, 3.0);
    a->commit();
    a->score(0, 1.0);
    a->score(2, 1.0);
    a->commit();
    a->settle();
  }
  REQUIRE(reused.histories() == fresh.histories());
  for(std::size_t b = 0; b < 4; ++b)
  {
    INFO("bin " << b);
    // Bit-exact: the same operations in the same order on the same state.
    REQUIRE(reused.results(b).count() == fresh.results(b).count());
    REQUIRE(reused.results(b).mean() == fresh.results(b).mean());
    REQUIRE(reused.results(b).m2() == fresh.results(b).m2());
    REQUIRE(reused.results(b).max_score() == fresh.results(b).max_score());
  }
}
