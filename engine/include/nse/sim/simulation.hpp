#pragma once

// Simulation (driver; the engine/GUI boundary) — owns the geometry,
// processes, source, config and RNG seed, and runs N histories (plan
// section 2). For each history it seeds a deterministic per-history RNG
// substream, emits the source particle(s), drives the TransportLoop over the
// shared stack, commits ONE score per tally, and (in Debug, roulette off)
// asserts the strict per-history energy balance. It reduces to results with
// error bars + FOM + a largest-score diagnostic.
//
// This is the narrow run/read/report interface the GUI consumes — it exposes
// no engine internals, only RunResult and the caller-owned tallies.

#include "nse/geometry/navigator.hpp"
#include "nse/physics/electron_process_manager.hpp"
#include "nse/physics/neutron_process_manager.hpp"
#include "nse/physics/process_manager.hpp"
#include "nse/transport/source.hpp"
#include "nse/transport/transport_loop.hpp"

#include <cstdint>

namespace nse::sim
{

struct RunResult
{
  std::uint64_t histories = 0;
  double seconds = 0.0;
  // Ensemble energy audit (per-history means): in analog / implicit-capture
  // mode these balance exactly; with roulette they balance within
  // statistics (V4).
  double mean_source_energy = 0.0;
  double mean_deposited_energy = 0.0;
  double mean_escaped_energy = 0.0;
  // Ensemble mean of the nuclear Q ledger (Phase 8 N2, D10): the weighted
  // energy neutron collisions released (+) or absorbed (-) per history.
  // Identically 0 for photon/electron runs. Lets Release-mode tests check
  // the grown identity source + vr_delta + q_released = deposited + escaped.
  double mean_q_released = 0.0;

  double energy_balance_residual() const
  {
    return mean_source_energy + mean_q_released - mean_deposited_energy -
           mean_escaped_energy;
  }
};

class Simulation
{
public:
  // `epm` (optional, Phase 7 E2) is the Class II electron hard-event set the
  // driver hands the ElectronLoop; nullptr keeps electrons on pure E1 CSDA.
  // When present it must be paired with Materials bound at the matching
  // thresholds (LoopConfig::electron_w_cut/k_cut). Photon coupling (Compton /
  // photoelectric / pair pushing real electrons) is selected independently
  // through the ProcessManager factory, so the two halves of the E2 coupling
  // are wired together by the caller.
  // `npm` (optional, Phase 8 N2) is the neutron process set the driver hands
  // the NeutronLoop; nullptr means neutron primaries are a hard error (no loop
  // for them). Independent of `epm` — a run may transport photons, electrons
  // and neutrons together, each through its own loop.
  //
  // REFUSES A WIRING WITH TWO SLOTS ON ONE TALLY (std::invalid_argument), here
  // rather than deeper in, because this is where a run is BUILT and nothing
  // has been transported yet. Such a run commits that object twice per history
  // and reports a mean half what it should be under a confident error bar, and
  // nothing downstream can tell - see require_distinct_tally_slots for the
  // whole argument. Checked in Release as well as Debug and for every caller,
  // compiled or hand-wired, because it is the hand-wired ones that can make
  // the mistake.
  Simulation(const geometry::Navigator &nav, const physics::ProcessManager &pm,
             const transport::Source &source, transport::LoopConfig cfg,
             transport::Tallies tallies, std::uint64_t run_seed,
             const physics::ElectronProcessManager *epm = nullptr,
             const physics::NeutronProcessManager *npm = nullptr)
      : nav_(nav), pm_(pm), source_(source), cfg_(cfg), tallies_(tallies),
        run_seed_(run_seed), epm_(epm), npm_(npm)
  {
    transport::require_distinct_tally_slots(tallies_, "Simulation");
  }

  // Run `n_histories`, committing tallies per history and reducing.
  RunResult run(std::uint64_t n_histories) const;

private:
  const geometry::Navigator &nav_;
  const physics::ProcessManager &pm_;
  const transport::Source &source_;
  transport::LoopConfig cfg_;
  transport::Tallies tallies_;
  std::uint64_t run_seed_;
  const physics::ElectronProcessManager *epm_ = nullptr;
  const physics::NeutronProcessManager *npm_ = nullptr;
};

} // namespace nse::sim
