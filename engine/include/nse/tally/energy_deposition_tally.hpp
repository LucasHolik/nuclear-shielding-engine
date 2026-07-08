// EnergyDepositionTally (SRP): weighted energy deposited per region -> the
// dose route (a), where kerma deposits energy at the collision site (plan
// section 6). One accumulator per region (slab cell), buffered per history
// and committed once at history end.

#pragma once

#include "nse/tally/moment_accumulator.hpp"

#include <cstddef>
#include <vector>

namespace nse::tally {

class EnergyDepositionTally {
public:
    explicit EnergyDepositionTally(std::size_t regions)
        : acc_(regions), history_(regions, 0.0) {}

    std::size_t regions() const { return acc_.size(); }

    // Deposit weight*energy in `region` (a cell index). Out-of-range regions
    // are ignored (e.g. energy that escaped to vacuum is not deposited).
    void score(std::size_t region, double weight, double energy_MeV) {
        if (region < history_.size()) history_[region] += weight * energy_MeV;
    }

    void commit() {
        for (std::size_t r = 0; r < history_.size(); ++r) {
            acc_[r].add(history_[r]);
            history_[r] = 0.0;
        }
    }

    // Mean weighted energy deposited per history in a region.
    double deposited(std::size_t region) const { return acc_[region].mean(); }
    double relative_error(std::size_t region) const {
        return acc_[region].relative_error();
    }
    const MomentAccumulator& results(std::size_t region) const {
        return acc_[region];
    }

private:
    std::vector<MomentAccumulator> acc_;
    std::vector<double> history_;
};

}  // namespace nse::tally
