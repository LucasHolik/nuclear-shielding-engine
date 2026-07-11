#pragma once

// TrackLengthTally (SRP): track-length estimate of the scalar flux,
// sum(w*l)/(N*V), optionally energy-binned for the Compton-softened spectrum
// with depth (plan section 6), and — since Phase 5 (D8) — optionally binned
// per CELL, exactly like EnergyDepositionTally's regions, so "flux in the
// detector shell cell" is scoreable in 3D.
//
// Two modes, fixed at construction:
//   * whole-geometry (the Phase 4 semantics, unchanged): one volume; every
//     segment scores regardless of which cell it lies in. For the 1D slab
//     the volume is a BOUNDED per-bin volume — unit cross-sectional area
//     times thickness — never a literally infinite slab volume.
//   * per-cell: one volume per region (cell); a segment scores in its
//     cell's row, and segments in cells beyond the list are ignored.
//
// Each (region, energy) bin accumulates PER HISTORY (buffer during the
// history, commit one score at history end). With no energy edges the
// spectrum axis is a single total-flux bin.

#include "nse/tally/moment_accumulator.hpp"

#include <algorithm>
#include <cstddef>
#include <stdexcept>
#include <utility>
#include <vector>

namespace nse::tally
{

class TrackLengthTally
{
public:
  // Whole-geometry mode. `volume_cm3` is the bounded scoring volume (unit
  // area * thickness). `energy_edges` (ascending, size bins+1) enables
  // spectra; empty => a single total-flux bin.
  explicit TrackLengthTally(double volume_cm3,
                            std::vector<double> energy_edges = {})
      : per_region_(false), volumes_{volume_cm3},
        edges_(std::move(energy_edges))
  {
    if(!(volume_cm3 > 0.0))
      throw std::invalid_argument("TrackLengthTally: volume must be > 0");
    allocate();
  }

  // Per-cell mode (D8): `region_volumes[r]` is cell r's volume in cm^3.
  explicit TrackLengthTally(std::vector<double> region_volumes,
                            std::vector<double> energy_edges = {})
      : per_region_(true), volumes_(std::move(region_volumes)),
        edges_(std::move(energy_edges))
  {
    if(volumes_.empty())
      throw std::invalid_argument("TrackLengthTally: no regions");
    for(double v : volumes_)
      if(!(v > 0.0))
        throw std::invalid_argument("TrackLengthTally: volume must be > 0");
    allocate();
  }

  std::size_t regions() const { return volumes_.size(); }
  std::size_t bins() const { return edges_.empty() ? 1 : edges_.size() - 1; }

  // Add a flight segment of length `length_cm` at energy `energy_MeV`
  // carrying weight `weight`, travelled in cell `region`. Whole-geometry
  // tallies ignore `region`; per-cell tallies drop segments in regions
  // beyond the volume list. Segments whose energy falls outside the bin
  // edges are ignored (out of the tallied spectrum).
  void score(std::size_t region, double weight, double length_cm,
             double energy_MeV)
  {
    if(!per_region_)
      region = 0;
    else if(region >= volumes_.size())
      return;
    const std::size_t b = bin_of(energy_MeV);
    if(b == kNoBin)
      return;
    history_[region * bins() + b] += weight * length_cm;
  }

  // Whole-geometry convenience (the pre-Phase-5 signature).
  void score(double weight, double length_cm, double energy_MeV)
  {
    score(0, weight, length_cm, energy_MeV);
  }

  // Close the current history for every (region, energy) bin.
  void commit()
  {
    for(std::size_t i = 0; i < history_.size(); ++i)
    {
      acc_[i].add(history_[i]);
      history_[i] = 0.0;
    }
  }

  // Flux in energy bin b of region 0 (the whole geometry in
  // whole-geometry mode) — the pre-Phase-5 accessors, semantics unchanged.
  double flux(std::size_t b = 0) const { return region_flux(0, b); }
  double flux_relative_error(std::size_t b = 0) const
  {
    return region_relative_error(0, b);
  }
  const MomentAccumulator &results(std::size_t b = 0) const
  {
    return region_results(0, b);
  }

  // Per-cell accessors: mean per-history track length / region volume.
  double region_flux(std::size_t region, std::size_t b = 0) const
  {
    return region_results(region, b).mean() / volumes_[region];
  }
  double region_relative_error(std::size_t region, std::size_t b = 0) const
  {
    return region_results(region, b).relative_error();
  }
  const MomentAccumulator &region_results(std::size_t region,
                                          std::size_t b = 0) const
  {
    return acc_[region * bins() + b];
  }

  double volume(std::size_t region = 0) const { return volumes_[region]; }

private:
  static constexpr std::size_t kNoBin = static_cast<std::size_t>(-1);

  void allocate()
  {
    const std::size_t n = volumes_.size() * bins();
    acc_.resize(n);
    history_.assign(n, 0.0);
  }

  std::size_t bin_of(double energy) const
  {
    if(edges_.empty())
      return 0;
    if(energy < edges_.front() || energy > edges_.back())
      return kNoBin;
    const auto it = std::upper_bound(edges_.begin(), edges_.end(), energy);
    std::size_t b = static_cast<std::size_t>(it - edges_.begin());
    if(b == 0)
      b = 1; // energy == front edge
    if(b > edges_.size() - 1)
      b = edges_.size() - 1;
    return b - 1;
  }

  bool per_region_;
  std::vector<double> volumes_; // size 1 in whole-geometry mode
  std::vector<double> edges_;
  std::vector<MomentAccumulator> acc_; // regions x bins, row-major
  std::vector<double> history_;
};

} // namespace nse::tally
