#pragma once

// MomentAccumulator: the one place Monte Carlo statistics live (plan
// section 6; docs @eq:stats). It accumulates first and second moments of
// PER-HISTORY scores and reports the mean, its standard error, the relative
// error R, and the largest single-history score (the "no history dominates"
// diagnostic). Every score has already been multiplied by the particle
// weight before it arrives here.
//
// Convention (MCNP-style): with N committed histories,
//   mean       = S1 / N
//   sample var = (S2 - S1^2/N) / (N - 1)
//   var(mean)  = sample var / N
//   std error  = sqrt(var(mean))
//   R          = std error / mean
//   FOM        = 1 / (R^2 * T)   (T = elapsed seconds; caller supplies it)
//
// Scores are committed once per history (see the tallies) so correlated
// events within a history do not fake the error down.

#include <cmath>
#include <cstdint>
#include <limits>

namespace nse::tally {

class MomentAccumulator {
public:
    // Commit one history's score (may be 0 — a history that contributed
    // nothing still counts toward N).
    void add(double x) {
        sum_ += x;
        sum_sq_ += x * x;
        if (x > max_score_) max_score_ = x;
        ++count_;
    }

    std::uint64_t count() const { return count_; }
    double sum() const { return sum_; }
    double max_score() const { return max_score_; }

    double mean() const {
        return count_ == 0 ? 0.0 : sum_ / static_cast<double>(count_);
    }

    // Unbiased sample variance of the per-history score distribution.
    double sample_variance() const {
        if (count_ < 2) return 0.0;
        const double n = static_cast<double>(count_);
        const double var = (sum_sq_ - sum_ * sum_ / n) / (n - 1.0);
        return var < 0.0 ? 0.0 : var;  // guard tiny negative from rounding
    }

    // Variance and standard error OF THE MEAN estimator.
    double variance_of_mean() const {
        return count_ == 0 ? 0.0 : sample_variance() / static_cast<double>(count_);
    }
    double std_error() const { return std::sqrt(variance_of_mean()); }

    // Relative error R = std_error / mean. Zero mean with a real spread
    // gives +inf (an untrustworthy estimate); a genuinely all-zero tally
    // gives 0.
    double relative_error() const {
        const double m = mean();
        if (m == 0.0)
            return std_error() == 0.0 ? 0.0
                                      : std::numeric_limits<double>::infinity();
        return std_error() / m;
    }

    // Figure of merit 1/(R^2 T). Higher is better; roughly constant as N
    // grows for a well-behaved tally, which is what makes it a fair
    // efficiency comparison between VR settings.
    double figure_of_merit(double elapsed_seconds) const {
        const double r = relative_error();
        if (!(r > 0.0) || !(elapsed_seconds > 0.0)) return 0.0;
        return 1.0 / (r * r * elapsed_seconds);
    }

private:
    double sum_ = 0.0;
    double sum_sq_ = 0.0;
    double max_score_ = 0.0;
    std::uint64_t count_ = 0;
};

}  // namespace nse::tally
