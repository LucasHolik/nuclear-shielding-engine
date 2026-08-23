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
// Each (region, energy) bin accumulates PER HISTORY via the shared
// BinnedHistoryAccumulator (buffer during the history, commit one score at
// history end — the same machinery EnergyDepositionTally composes). With
// no energy edges the spectrum axis is a single total-flux bin.

#include "nse/tally/binned_history_accumulator.hpp"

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
        edges_(std::move(energy_edges)), scores_(bins())
  {
    if(!(volume_cm3 > 0.0))
      throw std::invalid_argument("TrackLengthTally: volume must be > 0");
  }

  // Per-cell mode (D8): `region_volumes[r]` is cell r's volume in cm^3.
  explicit TrackLengthTally(std::vector<double> region_volumes,
                            std::vector<double> energy_edges = {})
      : per_region_(true), volumes_(std::move(region_volumes)),
        edges_(std::move(energy_edges)), scores_(volumes_.size() * bins())
  {
    if(volumes_.empty())
      throw std::invalid_argument("TrackLengthTally: no regions");
    for(double v : volumes_)
      if(!(v > 0.0))
        throw std::invalid_argument("TrackLengthTally: volume must be > 0");
  }

  std::size_t regions() const { return volumes_.size(); }
  std::size_t bins() const { return edges_.empty() ? 1 : edges_.size() - 1; }

  // Add a flight segment of length `length_cm` at energy `energy_MeV`
  // carrying weight `weight`, travelled in cell `region`. Whole-geometry
  // tallies ignore `region`; per-cell tallies drop segments in regions
  // beyond the volume list. Segments whose energy falls outside the bin
  // edges are ignored (out of the tallied spectrum).
  //
  // AN IGNORED SEGMENT STILL OPENS THE HISTORY, which is why the two
  // out-of-range cases are routed to an out-of-range BIN rather than returned
  // early (G2-D5). `dirty()` means "a score arrived during this history", and
  // that must not depend on where the score happened to land - a flight
  // through an untallied cell is a normal event, not a non-event. Routing it
  // also keeps "out of range is ignored" in ONE place, the buffer, which is
  // where EnergyDepositionTally's out-of-range regions already decide it.
  void score(std::size_t region, double weight, double length_cm,
             double energy_MeV)
  {
    if(!per_region_)
      region = 0;
    std::size_t flat = kNoBin; // an index the buffer ignores
    if(region < volumes_.size())
    {
      const std::size_t b = bin_of(energy_MeV);
      if(b != kNoBin)
        flat = region * bins() + b;
    }
    scores_.score(flat, weight * length_cm);
  }

  // Whole-geometry convenience (the pre-Phase-5 signature).
  void score(double weight, double length_cm, double energy_MeV)
  {
    score(0, weight, length_cm, energy_MeV);
  }

  // Close the current history for every (region, energy) bin.
  void commit() { scores_.commit(); }

  // Is a history OPEN — scored into but not yet committed (G2-D5)?
  bool dirty() const { return scores_.dirty(); }

  // --- the merge chain (G2-D4) ---------------------------------------------

  // A tally of the SAME SHAPE with no histories in it: same mode, same
  // volumes, same edges. The shape lives here rather than in the reduction,
  // which is the point - a chunk partial asks each tally to clone itself and
  // never learns what a mode or an edge grid is.
  TrackLengthTally clone_empty() const
  {
    return per_region_ ? TrackLengthTally(volumes_, edges_)
                       : TrackLengthTally(volumes_.front(), edges_);
  }

  // Same mode, same volumes, same edges — compared EXACTLY. A volume or an
  // edge that differs in its last bit is a different tally, and merging the
  // two would produce a flux nobody could attribute to a geometry.
  bool same_shape_as(const TrackLengthTally &other) const
  {
    return other.per_region_ == per_region_ && other.volumes_ == volumes_ &&
           other.edges_ == edges_;
  }

  // Fold another tally's histories into this one.
  void merge(const TrackLengthTally &other)
  {
    require_not_self(this, &other, "TrackLengthTally::merge");
    if(!same_shape_as(other))
      throw std::invalid_argument(
          "TrackLengthTally::merge: the two tallies have different shapes "
          "(mode, volumes or energy edges)");
    scores_.merge(other.scores_);
  }

  void clear() { scores_.clear(); }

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
    return scores_.results(region * bins() + b);
  }

  double volume(std::size_t region = 0) const { return volumes_[region]; }

private:
  static constexpr std::size_t kNoBin = static_cast<std::size_t>(-1);

  std::size_t bin_of(double energy) const
  {
    if(edges_.empty())
      return 0;
    // NEGATED, so a NaN energy is OUT of range rather than through it: written
    // as `energy < front || energy > back` both comparisons are false for a
    // NaN, and the upper_bound below then returns end() and the clamp puts it
    // in the LAST bin - the top of the tallied spectrum, silently. Same
    // spelling as MeshResponse::coefficient_for and MeshTally::bin_of, which
    // is the point: one rule for "outside the grid" across the tally seam.
    if(!(energy >= edges_.front()) || !(energy <= edges_.back()))
      return kNoBin;
    const auto it = std::upper_bound(edges_.begin(), edges_.end(), energy);
    std::size_t b = static_cast<std::size_t>(it - edges_.begin());
    // ONLY THE TOP CLAMP FIRES: an energy exactly ON the last edge sends
    // upper_bound to end(), one past the last bin. The bottom one CANNOT fire
    // - the range test has already established energy >= front, so upper_bound
    // never returns begin() - and it is kept as depth on the same footing as
    // sample_variance()'s negative-variance clamp: one predictable branch, and
    // a bug report if it ever fires.
    if(b == 0)
      b = 1;
    if(b > edges_.size() - 1)
      b = edges_.size() - 1;
    return b - 1;
  }

  bool per_region_;
  std::vector<double> volumes_; // size 1 in whole-geometry mode
  std::vector<double> edges_;
  // regions x bins, row-major. Declared last: sized from the members above.
  BinnedHistoryAccumulator scores_;
};

} // namespace nse::tally
