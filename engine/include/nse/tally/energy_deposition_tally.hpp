// EnergyDepositionTally (SRP): weighted energy deposited per region -> the
// dose route (a), where kerma deposits energy at the collision site (plan
// section 6). One accumulator per region (slab cell), buffered per history
// and committed once at history end (the shared BinnedHistoryAccumulator).

#pragma once

#include "nse/tally/binned_history_accumulator.hpp"

#include <cstddef>
#include <stdexcept>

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

  // Is a history OPEN — scored into but not yet committed (G2-D5)?
  bool dirty() const { return bins_.dirty(); }

  // --- the merge chain (G2-D4) ---------------------------------------------

  EnergyDepositionTally clone_empty() const
  {
    return EnergyDepositionTally(bins_.size());
  }

  bool same_shape_as(const EnergyDepositionTally &other) const
  {
    return other.regions() == regions();
  }

  void merge(const EnergyDepositionTally &other)
  {
    require_not_self(this, &other, "EnergyDepositionTally::merge");
    if(!same_shape_as(other))
      throw std::invalid_argument(
          "EnergyDepositionTally::merge: region counts differ");
    bins_.merge(other.bins_);
  }

  void clear() { bins_.clear(); }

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
