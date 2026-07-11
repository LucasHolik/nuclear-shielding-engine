#pragma once

// BinnedHistoryAccumulator: the per-history buffering EVERY binned tally
// shares — score() adds into a per-bin buffer for the current history,
// commit() closes the history by pushing each buffer entry into its
// MomentAccumulator and clearing it. One copy of the buffer/commit
// machinery, composed by EnergyDepositionTally (bins = regions) and
// TrackLengthTally (bins = regions x energy bins), so a fix to the
// per-history bookkeeping lands in every tally at once. First and second
// moments per bin: results always carry error bars.

#include "nse/tally/moment_accumulator.hpp"

#include <cstddef>
#include <vector>

namespace nse::tally
{

class BinnedHistoryAccumulator
{
public:
  explicit BinnedHistoryAccumulator(std::size_t bins)
      : acc_(bins), history_(bins, 0.0)
  {}

  std::size_t size() const { return acc_.size(); }

  // Buffer `value` into `bin` for the current history. Out-of-range bins
  // are ignored — callers decide what out-of-range means (e.g. energy
  // deposited outside every tallied region).
  void score(std::size_t bin, double value)
  {
    if(bin < history_.size())
      history_[bin] += value;
  }

  // Close the current history for every bin.
  void commit()
  {
    for(std::size_t i = 0; i < history_.size(); ++i)
    {
      acc_[i].add(history_[i]);
      history_[i] = 0.0;
    }
  }

  const MomentAccumulator &results(std::size_t bin) const { return acc_[bin]; }

private:
  std::vector<MomentAccumulator> acc_;
  std::vector<double> history_; // current history's per-bin buffer
};

} // namespace nse::tally
