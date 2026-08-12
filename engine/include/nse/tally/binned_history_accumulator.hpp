#pragma once

// BinnedHistoryAccumulator: the per-history buffering EVERY binned tally
// shares — score() adds into a per-bin buffer for the current history,
// commit() closes the history by pushing each buffer entry into its
// MomentAccumulator and clearing it. One copy of the buffer/commit
// machinery, composed by EnergyDepositionTally (bins = regions) and
// TrackLengthTally (bins = regions x energy bins), so a fix to the
// per-history bookkeeping lands in every tally at once. First and second
// moments per bin: results always carry error bars.
//
// From stage G2 it is also a LINK IN THE MERGE CHAIN
// (MomentAccumulator -> here -> each tally -> ChunkPartial): clone_empty()
// makes a same-shaped empty copy, merge() folds another one's histories in,
// and clear() returns it to the pooled reduction empty.

#include "nse/tally/moment_accumulator.hpp"

#include <cstddef>
#include <stdexcept>
#include <string>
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
    // The history is OPEN from here until commit() closes it, whatever the
    // bin turned out to be. See dirty() on why this is a flag and not an
    // inspection of the buffer.
    dirty_ = true;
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
    dirty_ = false;
  }

  // Is a history OPEN — scored into but not yet committed?
  //
  // This cannot be answered by looking at the buffer, which is the whole
  // reason the flag exists (G2-D5): a history that scored nothing is legal
  // and leaves all zeros, indistinguishable from a committed one. It is
  // maintained in Release as well as Debug, deliberately - a flag that
  // existed only in Debug would make the two builds different shapes, and
  // this one is the difference between "a chunk silently lost one history's
  // scores" and an exception naming the tally.
  bool dirty() const { return dirty_; }

  const MomentAccumulator &results(std::size_t bin) const { return acc_[bin]; }

  // --- the merge chain (G2-D4) ---------------------------------------------

  // A same-shaped accumulator with no histories in it.
  BinnedHistoryAccumulator clone_empty() const
  {
    return BinnedHistoryAccumulator(acc_.size());
  }

  // Fold `other`'s histories into this one, bin by bin. `other` must have the
  // same shape, and NEITHER may have an open history: merging a dirty
  // accumulator would drop exactly one history's scores, silently and by an
  // amount nothing downstream could notice.
  void merge(const BinnedHistoryAccumulator &other)
  {
    // Named here rather than left to the accumulators below, so the refusal
    // does not depend on there being a bin to refuse in: a zero-bin
    // accumulator merged with itself would otherwise loop over nothing and
    // return as if it had worked.
    require_not_self(this, &other, "BinnedHistoryAccumulator::merge");
    if(other.acc_.size() != acc_.size())
      throw std::invalid_argument(
          "BinnedHistoryAccumulator::merge: bin counts differ");
    require_clean("merge");
    other.require_clean("merge (source)");
    for(std::size_t i = 0; i < acc_.size(); ++i)
      acc_[i].merge(other.acc_[i]);
  }

  // Back to freshly constructed, so a pooled partial can be re-used rather
  // than reallocated. Refuses an open history for merge()'s reason: clearing
  // one is the same silent loss.
  void clear()
  {
    require_clean("clear");
    for(MomentAccumulator &a : acc_)
      a.clear();
    // history_ is already all zeros: commit() leaves it so, and the check
    // above has just established that no score has arrived since.
  }

private:
  void require_clean(const char *what) const
  {
    if(dirty_)
      throw std::logic_error(std::string("BinnedHistoryAccumulator::") + what +
                             ": a history is still open (scored but not "
                             "committed)");
  }

  std::vector<MomentAccumulator> acc_;
  std::vector<double> history_; // current history's per-bin buffer
  bool dirty_ = false;          // a score has arrived since the last commit
};

} // namespace nse::tally
