#pragma once

// SurfaceTally (SRP): weighted crossings of a surface -> transmission
// fraction (plan section 6). The headline slab number. Scores the particle
// weight each time a particle crosses the tallied surface; buffers within a
// history and commits ONE score at history end, so a history that sends
// several correlated crossings does not fake the error down.
//
// For a unit-weight source emitting one primary per history, the committed
// mean is the expected transmitted weight per source particle == the
// transmission fraction.
//
// Like the binned tallies it is a link in stage G2's merge chain:
// clone_empty() / merge() / clear(), with the same open-history rule
// (G2-D5) - an uncommitted history cannot be seen by looking at the buffer,
// because a history that crossed nothing is legal and leaves a zero.

#include "nse/tally/moment_accumulator.hpp"

#include <stdexcept>
#include <string>

namespace nse::tally
{

class SurfaceTally
{
public:
  // Record a crossing carrying statistical weight `weight`.
  void score(double weight)
  {
    dirty_ = true;
    history_ += weight;
  }

  // Close the current history: commit the buffered weight and reset.
  void commit()
  {
    acc_.add(history_);
    history_ = 0.0;
    dirty_ = false;
  }

  // Is a history OPEN — scored into but not yet committed?
  bool dirty() const { return dirty_; }

  const MomentAccumulator &results() const { return acc_; }
  double transmission() const { return acc_.mean(); }
  double relative_error() const { return acc_.relative_error(); }

  // --- the merge chain (G2-D4) ---------------------------------------------

  SurfaceTally clone_empty() const { return SurfaceTally{}; }

  void merge(const SurfaceTally &other)
  {
    require_not_self(this, &other, "SurfaceTally::merge");
    require_clean("merge");
    other.require_clean("merge (source)");
    acc_.merge(other.acc_);
  }

  void clear()
  {
    require_clean("clear");
    acc_.clear();
    // history_ is already 0: commit() leaves it so, and nothing has scored
    // since (that is what the check above just established).
  }

private:
  void require_clean(const char *what) const
  {
    if(dirty_)
      throw std::logic_error(
          std::string("SurfaceTally::") + what +
          ": a history is still open (scored but not committed)");
  }

  MomentAccumulator acc_;
  double history_ = 0.0;
  bool dirty_ = false;
};

} // namespace nse::tally
