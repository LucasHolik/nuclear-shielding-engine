#pragma once

// MomentAccumulator: the one place Monte Carlo statistics live (plan
// section 6; docs @eq:stats). It accumulates first and second moments of
// PER-HISTORY scores and reports the mean, its standard error, the relative
// error R, and the largest single-history score (the "no history dominates"
// diagnostic). Every score has already been multiplied by the particle
// weight before it arrives here.
//
// THE STORED STATE IS (count, mean, M2, max) - Welford's form, not
// (sum, sum of squares). Both routes compute the same
// M2 = sum_k (x_k - mean)^2, and the reason for this one is a PROPERTY rather
// than a number (plan O9, decided 2026-08-11): the shape of the data should
// not be a factor in precision. Expanding the square first would obtain an
// answer of size N*sigma^2 by subtracting two quantities of size N*mean^2, a
// conditioning penalty of (mean/sigma)^2 that the form inflicts on itself.
// Welford accumulates M2 directly, so every operation is on the scale of the
// DEVIATIONS and nothing large is ever subtracted from anything large: the
// relative error of the variance sits at the eps*sqrt(N) floor whatever the
// tally's spread-to-mean ratio happens to be. Measured over ten orders of
// magnitude of that ratio before the form was chosen; the sweep is in plan.txt
// under O9.
//
// Convention (MCNP-style): with N committed histories,
//   add(x)     ++N;  d = x - mean;  mean += d/N;  M2 += d*(x - mean)
//   mean       the running mean itself, no division at read time
//   sample var = M2 / (N - 1)
//   var(mean)  = sample var / N
//   std error  = sqrt(var(mean))
//   R          = std error / mean
//   FOM        = 1 / (R^2 * T)   (T = elapsed seconds; caller supplies it)
//
// MERGING is Chan's parallel-axis combination, and it is what makes the
// chunked reduction possible (plan G2-D3/G2-D4): two partials over disjoint
// history sets combine into the accumulator their concatenation would have
// produced, up to floating-point rounding. The correction term is exactly the
// two partials' means each sitting off the combined mean:
//   N = N_A + N_B;  d = mean_B - mean_A
//   M2 = M2_A + M2_B + d^2 * N_A*N_B/N;   mean = mean_A + d*N_B/N
// merge() is NOT associative in floating point and nothing here claims it is:
// the reduction is a LEFT FOLD in ascending chunk order, and bit-exactness
// across thread counts comes from that order being fixed, never from an
// algebraic property of merge.
//
// There is deliberately NO sum(). The whole point of comparing two runs is to
// compare the STORED STATE, and a derived sum() would look exactly like stored
// state at a call site while being a different number in its last ulps - a
// comparison of two runs' sum() would pass while the spread it was meant to
// pin had gone. Call sites that want the total say mean() * count() and mean
// it.
//
// Scores are committed once per history (see the tallies) so correlated
// events within a history do not fake the error down.

#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>

namespace nse::tally
{

// NOTHING IN THE MERGE CHAIN MAY BE MERGED WITH ITSELF, and this is the ONE
// definition of that refusal - every link calls it and names itself, so the
// rule has one meaning and one exception type wherever you meet it.
//
// Chan's combination on two copies of one accumulator is not an error, it is
// an ANSWER: the history count doubles, the second moment with it, and nothing
// downstream can tell. The chunked reduction refuses it at its own door
// (ChunkPartial), which is the only door a caller reaches today - this is the
// same rule sitting on the objects themselves, so it holds for a caller that
// arrives another way, and holds whatever the tally's shape is. An empty
// tally merged with itself must refuse just as loudly as a full one: a guard
// that fires only when there is something to corrupt is a guard you cannot
// rely on.
inline void require_not_self(const void *lhs, const void *rhs, const char *who)
{
  if(lhs != rhs)
    return;
  throw std::invalid_argument(
      std::string(who) +
      ": merging with itself. Every accumulator would be combined with a copy "
      "of itself, doubling its history count and its second moment in silence "
      "- merge a DISJOINT set of histories in, or nothing at all.");
}

class MomentAccumulator
{
public:
  // Commit one history's score (may be 0 — a history that contributed
  // nothing still counts toward N).
  void add(double x)
  {
    ++count_;
    const double delta = x - mean_;
    mean_ += delta / static_cast<double>(count_);
    m2_ += delta * (x - mean_); // the second factor uses the UPDATED mean
    if(x > max_score_)
      max_score_ = x;
  }

  // Fold `other`'s histories into this one (Chan). `other` must be a DISJOINT
  // set of histories: merging an accumulator into itself is refused, BEFORE
  // the empty-partial branches below, so that the refusal does not depend on
  // how much state there happened to be to corrupt.
  //
  // The degenerate cases are code, not luck. The chunked reduction really can
  // produce an empty partial (a pool instance that never ran, a cancelled
  // run's untouched slot), and the general formula divides by the combined
  // count.
  void merge(const MomentAccumulator &other)
  {
    require_not_self(this, &other, "MomentAccumulator::merge");
    if(other.count_ == 0)
      return; // nothing to fold, including empty-into-empty
    if(count_ == 0)
    {
      *this = other; // merging INTO an empty accumulator copies
      return;
    }
    const double na = static_cast<double>(count_);
    const double nb = static_cast<double>(other.count_);
    const double n = na + nb;
    const double delta = other.mean_ - mean_;
    m2_ += other.m2_ + delta * delta * (na * nb / n);
    mean_ += delta * (nb / n);
    count_ += other.count_;
    if(other.max_score_ > max_score_)
      max_score_ = other.max_score_;
  }

  // Back to a freshly constructed accumulator. The reduction CLEARS a merged
  // partial and hands it back to the pool rather than destroying it, so this
  // has to leave nothing behind: cleared then re-used must be identical to
  // newly built.
  void clear() { *this = MomentAccumulator(); }

  std::uint64_t count() const { return count_; }
  double max_score() const { return max_score_; }

  double mean() const { return mean_; }

  // The stored second moment about the mean, sum_k (x_k - mean)^2. Exposed
  // because it IS the stored state: the thread-invariance gate compares it
  // directly rather than comparing a summary derived from it.
  double m2() const { return m2_; }

  // Unbiased sample variance of the per-history score distribution.
  double sample_variance() const
  {
    if(count_ < 2)
      return 0.0;
    const double var = m2_ / (static_cast<double>(count_) - 1.0);
    // Under Welford every M2 increment is non-negative in exact arithmetic,
    // so this should never fire — which is exactly why it stays. A clamp that
    // never fires costs one predictable branch; a clamp that does fire is a
    // bug report.
    return var < 0.0 ? 0.0 : var;
  }

  // Variance and standard error OF THE MEAN estimator.
  double variance_of_mean() const
  {
    return count_ == 0 ? 0.0 : sample_variance() / static_cast<double>(count_);
  }
  double std_error() const { return std::sqrt(variance_of_mean()); }

  // Relative error R = std_error / mean. Zero mean with a real spread
  // gives +inf (an untrustworthy estimate); a genuinely all-zero tally
  // gives 0.
  double relative_error() const
  {
    const double m = mean();
    if(m == 0.0)
      return std_error() == 0.0 ? 0.0 : std::numeric_limits<double>::infinity();
    return std_error() / m;
  }

  // Figure of merit 1/(R^2 T). Higher is better; roughly constant as N
  // grows for a well-behaved tally, which is what makes it a fair
  // efficiency comparison between VR settings.
  double figure_of_merit(double elapsed_seconds) const
  {
    const double r = relative_error();
    if(!(r > 0.0) || !(elapsed_seconds > 0.0))
      return 0.0;
    return 1.0 / (r * r * elapsed_seconds);
  }

private:
  double mean_ = 0.0;      // running mean of the committed scores
  double m2_ = 0.0;        // sum_k (x_k - mean)^2, accumulated directly
  double max_score_ = 0.0; // largest single-history score
  std::uint64_t count_ = 0;
};

} // namespace nse::tally
