#pragma once

// MeshTally: the SPATIAL estimator (plan D6, G3-D1's composition). Every other
// tally in this project answers a question about a region someone named in
// advance — a cell, a surface, an energy bin. A mesh answers one nobody named:
// it lays a grid over the geometry and reports what happened in each voxel,
// which is what a dose heatmap is.
//
// IT IS A COMPOSITION AND NOT A CLASS THAT DOES EVERYTHING (G3-D1), because
// the three halves of "a mesh tally" have three different failure modes:
//   MeshGrid                 - the geometry. A wrong voxel or a lost
//                              millimetre.
//   SparseHistoryAccumulator - the bookkeeping. A wrong history count or a
//                              lost zero.
//   MeshResponse             - the weighting. A wrong coefficient.
// What is left here is the composition itself, whose failure mode is a wrong
// MODE or a wrong NORMALISATION, and that is what this file's tests drive.
//
// TWO MODES, FIXED AT CONSTRUCTION (the TrackLengthTally precedent):
//   * RESPONSE-WEIGHTED (mode A) — ONE accumulator per voxel, scoring
//     w * l * R(E). With the null response that is plain track-length flux;
//     with a response built from a FluxToDoseTable it is a dose map directly,
//     at one accumulator per voxel instead of one per voxel per energy bin.
//   * ENERGY-BINNED (mode B) — voxels x energy bins, scoring w * l into the
//     segment's bin, to be folded afterwards by tally::fold_flux_to_dose. This
//     is the per-voxel spectrum ("click a voxel, read its spectrum"), and it
//     is also what makes mode A trustworthy: the two must agree voxel by voxel
//     (V-P9c), which they can because MeshResponse is a step function over the
//     same bins the fold uses (G3-D5).
//
// THE SEGMENT IS (origin, direction, length) — see mesh_grid.hpp on why. The
// mesh knows nothing of cells, materials or physics: it takes a segment and
// walks voxels.

#include "nse/core/vec3.hpp"
#include "nse/tally/mesh_grid.hpp"
#include "nse/tally/mesh_response.hpp"
#include "nse/tally/sparse_history_accumulator.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace nse::tally
{

enum class MeshMode
{
  ResponseWeighted, // mode A: one accumulator per voxel, scoring w*l*R(E)
  EnergyBinned,     // mode B: voxel x energy bin, folded afterwards
};

// THE DEFAULT CAP, and D6's memory figure corrected rather than inherited
// (G3-D6). D6 set 16M accumulators and called it ~256 MB; the arithmetic is
// checkable and it is not. sizeof(MomentAccumulator) is 32 bytes, and the
// sparse buffer adds 9 more per bin (a double of value and a byte of flag), so
// 41 bytes per accumulator and 16M of them is 626 MiB PER TALLY — and the
// reduction multiplies it, because the pool holds one clone per slot. Eight
// threads (ten pool slots plus the master, the multiple checked_size quotes)
// would put a 16M-accumulator mesh past 6.7 GiB.
//
// EVERY FIGURE IN THIS COMMENT IS THE ONE checked_size ACTUALLY PRINTS, at the
// same 41 bytes and the same pool multiple, and that is not pedantry: this
// paragraph exists BECAUSE D6's prose figure drifted from its own arithmetic,
// and a comment explaining a refusal while disagreeing with the refusal's own
// message is the same defect one level down.
//
// 2M is 78 MiB per tally and 860 MiB across the eleven copies, and it is not
// an arbitrary round number: it is a 128^3 response-weighted mesh, or 64^3
// with 8 energy bins, both of which are more resolution than a shielding
// heatmap reads at. The 64^3 x 20-bin case is 5.2M and is therefore an
// explicit opt-in — the right answer for a request that costs 205 MiB per
// tally and 2.2 GiB of pool. Overridable per tally at construction.
inline constexpr std::size_t kDefaultMeshAccumulatorCap = 2'000'000;

// WHAT ONE ACCUMULATOR COSTS: its moments, plus the sparse buffer's per-bin
// value and flag. TAKEN FROM THE TYPES rather than remembered — the figure D6
// carried was wrong by a factor of two and a half, and a sizeof written down in
// prose is exactly how that happens.
//
// IT IS HERE, AND NOT IN mesh_tally.cpp, FOR THE REASON sim::reduction_pool_
// slots IS A FUNCTION (G3c-D11). Two things now print a mesh's footprint —
// MeshTally's own cap refusal and the CLI's pre-run line — and a figure spelled
// once in each is a figure free to disagree the day SparseHistoryAccumulator's
// buffers change type. That is the same defect as the pool multiple's, one
// seam over, and it gets the same answer: one definition, both readers call it.
inline constexpr std::size_t kBytesPerAccumulator =
    sizeof(MomentAccumulator) + sizeof(double) + sizeof(unsigned char);

// That many accumulators as a rounded string, e.g. "78 MiB".
//
// MiB AND IT SAYS MiB. The divisor is 1024^2, which is what a reader will be
// comparing this against — `free`, RSS, a task manager all report that unit —
// and a figure labelled "MB" while carrying 2^20 is off by 5% against its own
// label. This is quoted in a refusal a user has to act on and in the line the
// CLI prints before a meshed run, so the label and the arithmetic agree in
// both.
//
// Takes a DOUBLE count, not a size_t, because both callers multiply by the pool
// copies: `total * copies` in size_t would wrap for a request big enough, and
// the one number in these messages a user cannot check by hand is exactly the
// one that would then be nonsense.
std::string accumulator_mebibytes(double accumulators);

class MeshTally
{
public:
  // MODE A. `response` empty (the default-constructed MeshResponse) gives
  // plain track-length flux; one built from a FluxToDoseTable gives a dose
  // map. Throws std::invalid_argument if the grid exceeds `accumulator_cap`.
  //
  // There is no default for `response`, deliberately: with one,
  // `MeshTally(grid, {})` would be ambiguous against the mode-B constructor
  // below, and the ambiguity would be between two DIFFERENT MODES. Spell the
  // null response `MeshResponse{}` and the mode is unmistakable at the call
  // site.
  MeshTally(MeshGrid grid, MeshResponse response,
            std::size_t accumulator_cap = kDefaultMeshAccumulatorCap);

  // MODE B. `energy_edges` ascending, size bins+1, bins >= 1.
  MeshTally(MeshGrid grid, std::vector<double> energy_edges,
            std::size_t accumulator_cap = kDefaultMeshAccumulatorCap);

  const MeshGrid &grid() const { return grid_; }
  MeshMode mode() const { return mode_; }
  const MeshResponse &response() const { return response_; }
  const std::vector<double> &energy_edges() const { return edges_; }
  std::size_t voxels() const { return grid_.voxels(); }
  std::size_t bins() const { return bins_; }
  std::size_t accumulators() const { return scores_.size(); }
  std::size_t accumulator_cap() const { return cap_; }

  // --- scoring --------------------------------------------------------------

  // Score one straight flight segment: `length_cm` travelled from `origin`
  // along the unit vector `direction`, at `energy_MeV`, carrying `weight`.
  //
  // The whole segment always OPENS the history, whatever the walk turns out to
  // emit (G2-D5): a flight that missed the mesh, or whose energy fell outside
  // a mode-B grid, is a normal event and not a non-event, and a chunk that
  // treated it as one would silently lose exactly one history's scores.
  //
  // AN ELECTRON STEP IS NOT ONE SEGMENT. With multiple scattering on, a
  // condensed-history step is two straight sub-moves with a rotation between
  // them, and scoring the chord would lay the whole path length through voxels
  // the electron never entered — a defect no scalar tally could see, because
  // the total would still balance. The electron loop calls this once per
  // sub-move (G3-D8); that wiring is G3b's, and this comment is here so the
  // requirement is visible from the estimator too.
  void score(const core::Vec3 &origin, const core::Vec3 &direction,
             double length_cm, double energy_MeV, double weight)
  {
    scores_.open_history();
    if(mode_ == MeshMode::ResponseWeighted)
    {
      // One binary search per SEGMENT, not per voxel: the response cannot
      // change along a straight flight at fixed energy.
      const double wr = weight * response_.coefficient_for(energy_MeV);
      if(wr == 0.0)
        return; // out of the response's grid, or a weightless particle
      grid_.walk(origin, direction, length_cm,
                 [&](std::size_t v, double l) { scores_.score(v, wr * l); });
    }
    else
    {
      const std::size_t b = bin_of(energy_MeV);
      if(b == kNoBin)
        return; // outside the tallied spectrum
      grid_.walk(origin, direction, length_cm, [&](std::size_t v, double l) {
        scores_.score(v * bins_ + b, weight * l);
      });
    }
  }

  // Close the current history for every voxel it touched.
  void commit() { scores_.commit(); }

  // Is a history OPEN — scored into but not yet committed (G2-D5)?
  bool dirty() const { return scores_.dirty(); }

  // --- settling (G3-D4) -----------------------------------------------------

  // Fold in the zero samples the untouched voxels are owed. Idempotent,
  // O(accumulators), and required before any read: see sparse_history_
  // accumulator.hpp on why an unsettled read is a refusal rather than a guess.
  void settle() { scores_.settle(); }
  bool settled() const { return scores_.settled(); }
  std::uint64_t histories() const { return scores_.histories(); }

  // --- reading --------------------------------------------------------------
  //
  // Every reader here refuses an unsettled tally, through the accumulator.

  // Mean per-history score in this voxel, per unit volume — exactly the
  // normalisation TrackLengthTally uses per cell. In mode A with the null
  // response that is the track-length flux in 1/cm^2 per source particle; with
  // a dose response it is the response-weighted quantity per source particle;
  // in mode B it is the flux in energy bin `bin`.
  double voxel_flux(std::size_t voxel, std::size_t bin = 0) const
  {
    return voxel_results(voxel, bin).mean() / grid_.voxel_volume();
  }

  double voxel_relative_error(std::size_t voxel, std::size_t bin = 0) const
  {
    return voxel_results(voxel, bin).relative_error();
  }

  const MomentAccumulator &voxel_results(std::size_t voxel,
                                         std::size_t bin = 0) const
  {
    return scores_.results(flat(voxel, bin));
  }

  // A whole voxel's spectrum, per bin, in the same units voxel_flux gives.
  // Mode B only — a mode-A tally has no spectrum to report, and answering with
  // its single response-weighted number under a spectrum's name is exactly the
  // kind of quiet type change G3-D11 keeps out of the CSV too.
  std::vector<double> voxel_spectrum(std::size_t voxel) const
  {
    if(mode_ != MeshMode::EnergyBinned)
      throw std::logic_error(
          "MeshTally::voxel_spectrum: this is a response-weighted (mode A) "
          "tally, which holds one number per voxel and no spectrum. Build it "
          "with energy edges (mode B) if a per-voxel spectrum is wanted.");
    std::vector<double> out(bins_);
    for(std::size_t b = 0; b < bins_; ++b)
      out[b] = voxel_flux(voxel, b);
    return out;
  }

  // --- the merge chain (G2-D4) ----------------------------------------------

  // A tally of the same shape with no histories in it. Carries the cap over
  // too, so a pooled clone cannot be built with a budget its master would have
  // refused.
  MeshTally clone_empty() const
  {
    return mode_ == MeshMode::ResponseWeighted
               ? MeshTally(grid_, response_, cap_)
               : MeshTally(grid_, edges_, cap_);
  }

  // Same grid, same mode, same response, same edges — compared EXACTLY, for
  // the reason TrackLengthTally compares its volumes exactly.
  //
  // THE CAP IS NOT PART OF THE SHAPE. It is a construction-time memory budget,
  // not a property of the numbers, and two tallies that agree on every voxel
  // and every bin are mergeable whoever built them with what budget.
  bool same_shape_as(const MeshTally &other) const
  {
    return mode_ == other.mode_ && grid_ == other.grid_ &&
           response_ == other.response_ && edges_ == other.edges_;
  }

  // Fold another tally's histories into this one. Refuses an unsettled SOURCE
  // and settles itself — see sparse_history_accumulator.hpp.
  void merge(const MeshTally &other)
  {
    require_not_self(this, &other, "MeshTally::merge");
    if(!same_shape_as(other))
      throw std::invalid_argument(
          "MeshTally::merge: the two tallies have different shapes (grid, "
          "mode, response or energy edges)");
    scores_.merge(other.scores_);
  }

  void clear() { scores_.clear(); }

private:
  static constexpr std::size_t kNoBin = static_cast<std::size_t>(-1);

  std::size_t flat(std::size_t voxel, std::size_t bin) const
  {
    if(voxel >= grid_.voxels() || bin >= bins_)
      throw std::out_of_range("MeshTally: voxel " + std::to_string(voxel) +
                              " / bin " + std::to_string(bin) +
                              " is outside this mesh (" +
                              std::to_string(grid_.voxels()) + " voxels, " +
                              std::to_string(bins_) + " bins)");
    return voxel * bins_ + bin;
  }

  std::size_t bin_of(double energy) const
  {
    // NEGATED COMPARISONS, so a NaN energy falls OUT of the grid rather than
    // through it. `energy < front || energy > back` is false on both counts
    // for a NaN, which lets it reach the upper_bound below — and upper_bound
    // compares false against everything, returns end(), and the clamp lands it
    // in the LAST bin. That is the one arrangement this stage cannot tolerate:
    // MeshResponse::coefficient_for already spells the test this way and
    // returns 0 for a NaN, so a mode-A mesh would score nothing where a mode-B
    // mesh scored the top of the spectrum, and V-P9c's voxel-by-voxel identity
    // between the two - the whole reason the response is a step function over
    // these same bins (G3-D5) - would be false for that segment.
    if(!(energy >= edges_.front()) || !(energy <= edges_.back()))
      return kNoBin; // outside the tallied spectrum, and NaN with it
    const auto it = std::upper_bound(edges_.begin(), edges_.end(), energy);
    std::size_t b = static_cast<std::size_t>(it - edges_.begin());
    // ONLY THE TOP CLAMP FIRES, and saying which is which matters right here:
    // an energy exactly ON the last edge sends upper_bound to end(), one past
    // the last bin, and that clamp is what the NaN defect above rode in on.
    // The bottom one CANNOT fire - the range test has already established
    // energy >= front, so upper_bound never returns begin() - and it is kept
    // as depth on the same footing as sample_variance()'s negative-variance
    // clamp: one predictable branch, and a bug report if it ever fires.
    if(b == 0)
      b = 1;
    if(b > bins_)
      b = bins_;
    return b - 1;
  }

  // Both constructors funnel their cap check through here, so the message and
  // the arithmetic have one home (G3-D6). It returns the accumulator count so
  // it can sit in the member initialiser for `scores_` — the cap has to be
  // checked BEFORE the array it is a cap on is allocated, which rules out a
  // check in the constructor body.
  static std::size_t checked_size(const MeshGrid &grid, std::size_t bins,
                                  std::size_t cap);

  // Mode B's edge grid, validated on the way past. Same reason for the shape:
  // bins_ and scores_ are sized from it in the initialiser list.
  static std::vector<double> checked_edges(std::vector<double> edges);

  MeshGrid grid_;
  MeshMode mode_;
  MeshResponse response_;     // mode A; empty in mode B
  std::vector<double> edges_; // mode B; empty in mode A
  std::size_t bins_;
  std::size_t cap_;
  // voxels x bins, bin fastest — so a voxel's spectrum is contiguous.
  // Declared last: sized from the members above.
  SparseHistoryAccumulator scores_;
};

} // namespace nse::tally
