#pragma once

// SparseHistoryAccumulator: BinnedHistoryAccumulator's contract at mesh sizes
// (plan G3-D1, G3-D3, G3-D4). Same shape — score into a per-bin buffer during
// a history, commit() closes it, first and second moments per bin, and the
// same merge chain — but with the per-history cost proportional to what the
// history TOUCHED rather than to how many bins exist.
//
// WHY IT IS A SECOND TYPE RATHER THAN A CHANGE TO THE FIRST. The dense
// accumulator's unconditional sweep is correct and free at the sizes every
// tally before the mesh had: a per-cell flux tally on the committed cask is
// ~210 bins. A 64^3 mesh with 20 energy bins is 5.2 MILLION, and a history
// that walked forty voxels would still pay 5.2 million add() calls — more
// than the transport being measured (plan O2). The dense type keeps its
// simplicity and stays the trusted reference this one is tested against; the
// sparse type pays the cost the mesh actually incurs.
//
// THE TWO HALVES OF THE ANSWER (G3-D3):
//   (a) THE BUFFER REMEMBERS WHAT IT TOUCHED. The first score into a bin in
//       this history pushes that bin onto a touched list (a per-bin `queued`
//       byte says whether it is already there). commit() walks the touched
//       list alone, so it costs O(bins this history touched).
//   (b) THE ZEROS ARE FOLDED IN ONCE PER CHUNK, IN CLOSED FORM. A bin that
//       missed n0 histories needs n0 samples of zero — real samples, not an
//       omission: a bin that scored nothing in a history genuinely sampled
//       zero there, and leaving them out would inflate every mean and destroy
//       every error bar. settle() gives each bin its missing zeros through
//       MomentAccumulator::add_zeros, which is O(1) per bin however many
//       histories it missed.
//
// SETTLING IS THEREFORE EXPLICIT, AND AN UNSETTLED READ IS A REFUSAL (G3-D4).
// Between a commit and the next settle() the per-bin counts legitimately
// disagree with the number of histories committed. That is fine mid-flight and
// a wrong number at every door it could leave by, which is exactly the shape
// of the G2-D5 dirty flag — so it gets the same treatment: results() refuses,
// merge() refuses an unsettled SOURCE (it cannot settle a const one, and
// settling it silently is how a partial that was never finished gets folded in
// as though it had been), and merge() settles ITSELF because it can.
//
// A hand-wired caller that scores and commits directly must call settle()
// before reading. That is a deliberate one-line requirement rather than a
// hidden one, and the exception says so.

#include "nse/tally/moment_accumulator.hpp"

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace nse::tally
{

class SparseHistoryAccumulator
{
public:
  // An index the buffer ignores, for a caller that has to open a history
  // without scoring into any bin. Spelled the same way TrackLengthTally spells
  // its out-of-range bin, and for the same reason.
  static constexpr std::size_t kNoBin = static_cast<std::size_t>(-1);

  explicit SparseHistoryAccumulator(std::size_t bins)
      : acc_(bins), value_(bins, 0.0), queued_(bins, 0)
  {}

  std::size_t size() const { return acc_.size(); }

  // How many histories have been committed. Not the same as any bin's count
  // until settle() has run — that difference IS the design (G3-D3(b)).
  std::uint64_t histories() const { return histories_; }

  // Open the current history without scoring anything into it. A flight
  // segment that missed the mesh entirely is a normal event, not a non-event
  // (G2-D5), and `dirty()` has to say so or a chunk can silently lose exactly
  // one history's worth of scores.
  void open_history() { dirty_ = true; }

  // Buffer `value` into `bin` for the current history. Out-of-range bins are
  // ignored — and still open the history, as above.
  void score(std::size_t bin, double value)
  {
    open_history();
    if(bin >= value_.size())
      return;
    if(queued_[bin] == 0)
    {
      queued_[bin] = 1;
      touched_.push_back(bin);
    }
    value_[bin] += value;
  }

  // Close the current history. Only the touched bins are visited; every other
  // bin now owes one more zero, which settle() will give it.
  void commit()
  {
    for(std::size_t bin : touched_)
    {
      acc_[bin].add(value_[bin]);
      value_[bin] = 0.0;
      queued_[bin] = 0;
    }
    touched_.clear();
    ++histories_;
    dirty_ = false;
  }

  // Is a history OPEN — scored into but not yet committed (G2-D5)?
  bool dirty() const { return dirty_; }

  // --- settling (G3-D4) -----------------------------------------------------

  // Bring every bin up to the committed history count. Non-const, idempotent,
  // O(bins), and the ONLY caller of MomentAccumulator::add_zeros.
  //
  // Refuses an open history for merge()'s and clear()'s reason: settling
  // mid-history would give every untouched bin a zero for a history that has
  // not finished, and the commit that followed would give it a second one.
  void settle()
  {
    require_clean("settle");
    for(MomentAccumulator &a : acc_)
    {
      // A bin can never be AHEAD of the history count, and the comparison is
      // here anyway rather than as an assertion because the subtraction is
      // unsigned: were the invariant ever broken, `histories_ - count` would
      // wrap to ~1.8e19 zeros rather than fail.
      const std::uint64_t have = a.count();
      if(have < histories_)
        a.add_zeros(histories_ - have);
    }
    settled_upto_ = histories_;
  }

  // Has settle() run since the last commit?
  //
  // THIS IS THE HONEST QUESTION AND NOT QUITE THE OTHER ONE. "Is every bin's
  // count equal to the history count" is O(bins) to answer and would report
  // true for a history that happened to touch every bin — so this reports
  // whether the tally has been SETTLED, which is O(1) and is what the doors
  // below actually need to know. The cost of the difference is that a caller
  // whose histories touch everything still has to call settle(); settle() is
  // idempotent and the requirement is stated at every refusal.
  bool settled() const { return settled_upto_ == histories_; }

  // --- reading --------------------------------------------------------------

  // Refuses an unsettled accumulator rather than returning a count that
  // disagrees with the number of histories run. A reader that quietly settled
  // would be a const method mutating shared state — a lie to the thread-safety
  // checker and a data race the moment two panels read one tally.
  const MomentAccumulator &results(std::size_t bin) const
  {
    require_settled("results");
    return acc_[bin];
  }

  // --- the merge chain (G2-D4) ----------------------------------------------

  SparseHistoryAccumulator clone_empty() const
  {
    return SparseHistoryAccumulator(acc_.size());
  }

  // Fold `other`'s histories into this one, bin by bin.
  //
  // THE ORDER OF THE REFUSALS IS PART OF THE CONTRACT, and it runs from the
  // checks that must not depend on there being any state to corrupt down to
  // the ones that do: self, then shape, then an open history on either side,
  // then an unsettled source. Only after all four does it settle ITSELF —
  // which it may, being non-const — so a caller that gets an exception gets it
  // with nothing already mutated.
  void merge(const SparseHistoryAccumulator &other)
  {
    require_not_self(this, &other, "SparseHistoryAccumulator::merge");
    if(other.acc_.size() != acc_.size())
      throw std::invalid_argument(
          "SparseHistoryAccumulator::merge: bin counts differ (" +
          std::to_string(acc_.size()) + " vs " +
          std::to_string(other.acc_.size()) + ")");
    require_clean("merge");
    other.require_clean("merge (source)");
    other.require_settled("merge (source)");
    settle();
    for(std::size_t i = 0; i < acc_.size(); ++i)
      acc_[i].merge(other.acc_[i]);
    histories_ += other.histories_;
    // Both sides were settled bin by bin, so every bin is now at the combined
    // history count and the result is settled too.
    settled_upto_ = histories_;
  }

  // Back to freshly constructed, so a pooled partial can be re-used rather
  // than reallocated. `touched_` keeps its capacity, which is not observable
  // state and is the whole point of pooling.
  void clear()
  {
    require_clean("clear");
    for(MomentAccumulator &a : acc_)
      a.clear();
    histories_ = 0;
    settled_upto_ = 0;
    // value_ is already all zeros and queued_ all clear: commit() leaves them
    // so, and require_clean has just established that nothing arrived since.
  }

private:
  void require_clean(const char *what) const
  {
    if(dirty_)
      throw std::logic_error(std::string("SparseHistoryAccumulator::") + what +
                             ": a history is still open (scored but not "
                             "committed)");
  }

  void require_settled(const char *what) const
  {
    if(!settled())
      throw std::logic_error(
          std::string("SparseHistoryAccumulator::") + what +
          ": the tally is not settled - " + std::to_string(histories_) +
          " histories have been committed and the per-bin zero samples for "
          "them have not been folded in yet, so every count, mean and error "
          "bar here would be wrong. Call settle() first (it is idempotent, and "
          "the chunked reduction calls it once at chunk end).");
  }

  std::vector<MomentAccumulator> acc_;
  std::vector<double> value_;         // current history's per-bin buffer
  std::vector<unsigned char> queued_; // is this bin already on touched_?
  std::vector<std::size_t> touched_;  // bins written during this history
  std::uint64_t histories_ = 0;       // committed histories
  std::uint64_t settled_upto_ = 0;    // histories_ at the last settle()
  bool dirty_ = false;                // a score has arrived since the commit
};

} // namespace nse::tally
