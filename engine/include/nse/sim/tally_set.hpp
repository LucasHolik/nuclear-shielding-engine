#pragma once

// TallySet (Phase 9 D8): the owning bundle of the tally objects a run scores
// into, plus the `transport::Tallies` view that wires them to the loops.
//
// Before this, every caller declared its tally objects as locals and filled a
// Tallies struct by hand — fine for one call site, three copies for three. A
// TallySet is built from a TallySpec and a per-cell volume column and knows
// which tallies exist; view() hands out the pointer struct the loops take.
//
// SRP: it OWNS and it VIEWS. It does not score (the loops do), it does not
// reduce (the tallies do), and it does not know what a Scenario is beyond the
// TallySpec it was handed.
//
// Stage G2 grows clone_empty() and merge() here — the chunked reduction needs
// a private TallySet per chunk and an ordered merge into the master (D4). The
// spec and volumes are stored for exactly that reason, so both are a few lines
// when they land. They are deliberately NOT written now: nothing merges yet,
// and an untested merge is worse than no merge.
//
// A TallySet ACCUMULATES, and it is never cleared. Running the same RunSetup
// twice therefore scores into these same objects a second time — and because
// run(n) is deterministic from history 0 (the per-history substream rule),
// the second pass transports the SAME n histories: the means do not move and
// the relative error falls by 1/sqrt(passes) on no new information. Nothing
// in the engine, the CLI or the app does this today; G2's clone_empty() and
// G5's Run button are the two that will want to, and one of them has to say
// what a second run means. Measured and written up in docs/edge_cases.txt,
// pinned by test in tests/engine/sim/test_run_setup.cpp.
//
// Non-copyable AND non-movable: view() hands out raw pointers into this
// object, so relocating one would dangle every wired loop. G2's partial pool
// holds unique_ptr<TallySet>.

#include "nse/sim/scenario.hpp"
#include "nse/tally/energy_deposition_tally.hpp"
#include "nse/tally/track_length_tally.hpp"
#include "nse/transport/transport_loop.hpp"

#include <cstddef>
#include <optional>
#include <vector>

namespace nse::sim
{

class TallySet
{
public:
  // `cell_volumes[c]` is cell c's volume in cm^3 (compile() computes them
  // analytically from the shell parameters). Throws std::invalid_argument on
  // an empty volume column; the tallies themselves reject non-positive
  // volumes and malformed edges, which validate() has already ruled out.
  TallySet(const TallySpec &spec, std::vector<double> cell_volumes);

  TallySet(const TallySet &) = delete;
  TallySet &operator=(const TallySet &) = delete;
  TallySet(TallySet &&) = delete;
  TallySet &operator=(TallySet &&) = delete;

  const TallySpec &spec() const { return spec_; }
  const std::vector<double> &cell_volumes() const { return volumes_; }
  std::size_t cells() const { return volumes_.size(); }

  // The wiring struct the loops take. Slots the spec did not ask for stay
  // null, which is exactly how the loops spell "off" (one null check per
  // flight segment, no work).
  transport::Tallies view();

  // Readers. Null when that tally is not part of the spec.
  const tally::TrackLengthTally *flux(transport::ParticleType species) const;
  const tally::TrackLengthTally *flux_photon() const
  {
    return flux_photon_ ? &*flux_photon_ : nullptr;
  }
  const tally::TrackLengthTally *flux_neutron() const
  {
    return flux_neutron_ ? &*flux_neutron_ : nullptr;
  }
  const tally::TrackLengthTally *flux_electron() const
  {
    return flux_electron_ ? &*flux_electron_ : nullptr;
  }
  const tally::EnergyDepositionTally *deposition() const
  {
    return deposition_ ? &*deposition_ : nullptr;
  }

private:
  TallySpec spec_;
  std::vector<double> volumes_;
  std::optional<tally::TrackLengthTally> flux_photon_;
  std::optional<tally::TrackLengthTally> flux_neutron_;
  std::optional<tally::TrackLengthTally> flux_electron_;
  std::optional<tally::EnergyDepositionTally> deposition_;
};

} // namespace nse::sim
