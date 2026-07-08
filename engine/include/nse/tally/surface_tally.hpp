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

#include "nse/tally/moment_accumulator.hpp"

namespace nse::tally {

class SurfaceTally {
public:
    // Record a crossing carrying statistical weight `weight`.
    void score(double weight) { history_ += weight; }

    // Close the current history: commit the buffered weight and reset.
    void commit() {
        acc_.add(history_);
        history_ = 0.0;
    }

    const MomentAccumulator& results() const { return acc_; }
    double transmission() const { return acc_.mean(); }
    double relative_error() const { return acc_.relative_error(); }

private:
    MomentAccumulator acc_;
    double history_ = 0.0;
};

}  // namespace nse::tally
