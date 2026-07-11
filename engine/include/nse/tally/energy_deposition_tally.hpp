// EnergyDepositionTally (SRP): weighted energy deposited per region -> the
// dose route (a), where kerma deposits energy at the collision site (plan
// section 6). One accumulator per region (slab cell), buffered per history
// and committed once at history end (the shared BinnedHistoryAccumulator).

#pragma once

#include "nse/tally/binned_history_accumulator.hpp"

#include <cstddef>

namespace nse::tally
{

class EnergyDepositionTally
{
public:
  explicit EnergyDepositionTally(std::size_t regions) : bins_(regions) {}

  std::size_t regions() const { return bins_.size(); }

  // Deposit weight*energy in `region` (a cell index). Out-of-range regions
  // are ignored (e.g. energy that escaped to vacuum is not deposited).
  void score(std::size_t region, double weight, double energy_MeV)
  {
    bins_.score(region, weight * energy_MeV);
  }

  void commit() { bins_.commit(); }

  // Mean weighted energy deposited per history in a region.
  double deposited(std::size_t region) const
  {
    return bins_.results(region).mean();
  }
  double relative_error(std::size_t region) const
  {
    return bins_.results(region).relative_error();
  }
  const MomentAccumulator &results(std::size_t region) const
  {
    return bins_.results(region);
  }

private:
  BinnedHistoryAccumulator bins_; // one bin per region
};

} // namespace nse::tally
