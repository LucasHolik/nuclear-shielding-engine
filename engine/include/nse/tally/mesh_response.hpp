#pragma once

// MeshResponse: the response function a mode-A mesh tally weights its scores
// with (plan G3-D5). A STEP FUNCTION over energy bins — ascending edges and one
// constant coefficient per bin — and that shape is the whole design decision,
// not an implementation shortcut.
//
// WHY A STEP FUNCTION AND NOT THE CONTINUOUS TABLE. A mode-A mesh scores
// w * l * R(E) into one accumulator per voxel; a mode-B mesh tallies the
// spectrum and folds it afterwards with tally::fold_flux_to_dose. V-P9c
// requires the two to agree voxel by voxel to round-off, because that identity
// is what makes the cheap dose map (one accumulator per voxel) trustworthy as
// the same map as the expensive one. THEY DO NOT AGREE FOR AN ARBITRARY R:
// fold_flux_to_dose evaluates the coefficient ONCE PER BIN at the bin's
// geometric midpoint, while a mode-A tally handed the continuous log-log
// FluxToDoseTable would evaluate it at each segment's actual energy. The two
// differ by the curvature of h(E) across a bin — a real physical difference,
// not a rounding one — and a gate written against it would either fail
// honestly or be weakened to a tolerance that proves nothing. Making the
// response piecewise-constant over THE SAME bins makes V-P9c a genuine
// identity between two arrangements of one arithmetic.
//
// THREE CONSEQUENCES, stated rather than left to be discovered:
//   * the null response — plain track-length flux, R = 1 everywhere — is an
//     EMPTY MeshResponse, not a null pointer, so the scoring path has no
//     branch to mispredict and the shape check no special case;
//   * an energy outside the grid scores ZERO, mirroring TrackLengthTally's
//     out-of-range bin exactly (and, like it, still opening the history);
//   * NO VIRTUAL AND NO std::function ANYWHERE NEAR THE SCORING PATH. A
//     response is consulted once per SEGMENT, which is the order of a lookup,
//     and CLAUDE.md allows a virtual per collision and forbids one per lookup.
//     A concrete type with a binary search is the whole design.

#include "nse/tally/dose.hpp"

#include <algorithm>
#include <cstddef>
#include <span>
#include <vector>

namespace nse::tally
{

class MeshResponse
{
public:
  // The null response: R = 1 at every energy, i.e. plain track-length flux.
  MeshResponse() = default;

  // `edges` ascending and finite (size bins+1, bins >= 1), one non-negative
  // coefficient per bin. Throws std::invalid_argument otherwise.
  MeshResponse(std::vector<double> edges, std::vector<double> coefficients);

  // The step function fold_flux_to_dose would apply: coefficient b is
  // `table` evaluated at bin b's geometric midpoint, through the one
  // definition of that rule (tally::bin_midpoint_energy). Throws
  // std::out_of_range if a midpoint falls outside the table's coverage —
  // dose coefficients are never extrapolated silently.
  static MeshResponse from_flux_to_dose(std::span<const double> energy_edges,
                                        const FluxToDoseTable &table);

  bool empty() const { return edges_.empty(); }
  std::size_t bins() const { return edges_.empty() ? 0 : edges_.size() - 1; }
  const std::vector<double> &edges() const { return edges_; }
  const std::vector<double> &coefficients() const { return coefficients_; }

  // R at `energy_MeV`: 1.0 for the null response, the containing bin's
  // constant inside the grid, 0.0 outside it. An energy exactly on the bottom
  // edge scores in the first bin and one exactly on the top edge in the last,
  // which is TrackLengthTally's rule for the same boundary.
  double coefficient_for(double energy_MeV) const
  {
    if(edges_.empty())
      return 1.0;
    if(!(energy_MeV >= edges_.front()) || !(energy_MeV <= edges_.back()))
      return 0.0; // outside the grid, and NaN with it
    const auto it = std::upper_bound(edges_.begin(), edges_.end(), energy_MeV);
    std::size_t b = static_cast<std::size_t>(it - edges_.begin());
    // ONLY THE TOP CLAMP FIRES: an energy exactly ON the last edge sends
    // upper_bound to end(), one past the last bin. The bottom one CANNOT fire
    // - the range test has already established energy >= front, so upper_bound
    // never returns begin() - and it is kept as depth on the same footing as
    // sample_variance()'s negative-variance clamp: one predictable branch, and
    // a bug report if it ever fires. Same three lines as MeshTally::bin_of and
    // TrackLengthTally::bin_of, which is the property (G3-D5).
    if(b == 0)
      b = 1;
    if(b > coefficients_.size())
      b = coefficients_.size();
    return coefficients_[b - 1];
  }

  // Compared EXACTLY, for the reason every other shape in the merge chain is:
  // a coefficient differing in its last bit is a different response, and
  // merging two of them would produce a dose map nobody could attribute to a
  // conversion table.
  bool operator==(const MeshResponse &other) const
  {
    return edges_ == other.edges_ && coefficients_ == other.coefficients_;
  }

private:
  std::vector<double> edges_;        // empty => R = 1 everywhere
  std::vector<double> coefficients_; // one per bin
};

} // namespace nse::tally
