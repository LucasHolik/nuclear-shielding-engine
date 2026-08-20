#pragma once

// Simulation (driver; the engine/GUI boundary) — owns the geometry,
// processes, source, config and RNG seed, and runs N histories (plan
// section 2). For each history it seeds a deterministic per-history RNG
// substream, emits the source particle(s), drives the TransportLoop over the
// shared stack, commits ONE score per tally, and (in Debug, roulette off)
// asserts the strict per-history energy balance. It reduces to results with
// error bars + FOM + a largest-score diagnostic.
//
// SINCE G2b IT DOES THAT IN CHUNKS (G2-D3, G2-D4). Histories are cut into
// blocks of `RunOptions::chunk`; each block is transported into a PRIVATE
// clone of the wired tallies and folded into the caller's in ascending chunk
// index. The visible half is that the blocks may run on several threads; the
// invisible half is that the one summation order is now written down in code,
// because from here on every later stage (mesh voxels, track partials, a GUI
// progress read) hangs off it.
//
// This is the narrow run/read/report interface the GUI consumes — it exposes
// no engine internals, only RunResult and the caller-owned tallies.

#include "nse/geometry/navigator.hpp"
#include "nse/physics/electron_process_manager.hpp"
#include "nse/physics/neutron_process_manager.hpp"
#include "nse/physics/process_manager.hpp"
#include "nse/sim/run_options.hpp"
#include "nse/transport/source.hpp"
#include "nse/transport/transport_loop.hpp"

#include <cstdint>

namespace nse::sim
{

struct RunResult
{
  // What the run actually completed. Below `histories_requested` only when a
  // cancel landed between two claims (G2-D8).
  std::uint64_t histories = 0;
  // WALL CLOCK, not summed CPU (G2-D11) - which is what makes FOM = 1/(R^2 T)
  // mean what it is supposed to mean (compare variance-reduction settings at
  // fixed cost to the user) and which is why a FOM is NOT comparable across
  // thread counts: R is unchanged by construction, so an 8-thread FOM is ~8x
  // a 1-thread FOM for the identical sample. Hold `threads` fixed when
  // comparing. That is why it is printed beside the FOM.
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

  // THE PARAMETERS THAT SHAPED THE RESULT (G2-D10), carried so that a report
  // can be reproduced from its own contents. `chunk` is here because it
  // SELECTS THE SUMMATION ORDER (G2-D3) - two runs of the same scenario at
  // different chunk sizes differ in their last ulps and nothing else about
  // them says so. `threads` explains `seconds` and nothing else: it does not
  // enter the arithmetic (V-P9a).
  std::uint64_t histories_requested = 0;
  bool cancelled = false;  // stopped short: histories < histories_requested
  std::uint64_t chunk = 0; // histories per chunk, as run
  unsigned threads = 0;    // workers INCLUDING the calling thread, as run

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

  // Run `n_histories` with the default options: chunk 1024, one thread, no
  // cancellation and no observer. Kept because most callers want exactly that
  // and should not have to say so - it DELEGATES (G2-D6's argument one level
  // up: a second entry point would be a second summation order).
  RunResult run(std::uint64_t n_histories) const;

  // Run `n_histories` as `ceil(n / opts.chunk)` chunks, each transported into
  // a private set of accumulators and folded into the caller's tallies in
  // ASCENDING CHUNK INDEX - on one thread or on sixty-four, with the same bits
  // out either way (V-P9a). What that costs and what it buys is in
  // run_options.hpp; what it refuses is here:
  //
  //   * `opts.chunk == 0` is std::invalid_argument (G2-D6);
  //   * `n_histories == 0` is a legal run: zero chunks, no partials, a
  //     RunResult with histories = 0, and one final observer callback;
  //   * A WIRING WITH TWO SLOTS ON ONE TALLY is refused at construction, not
  //     here - see the constructor.
  //
  // AN EXCEPTION IS A RUN-LEVEL FAILURE (G2-D9). The loops can still throw
  // mid-flight; a worker that throws stops the run, and run() rethrows the
  // exception belonging to the LOWEST CHUNK INDEX - so a run that throws
  // throws the SAME thing at 1 thread and at 8, which is the determinism
  // argument applied to failures. SUCH A RUN HAS NO RESULTS: run() throws and
  // the master tallies are left holding however many chunks had already
  // merged. Said out loud because "the exception propagated and the tallies
  // are half a run" is a trap for a GUI that catches and then draws.
  RunResult run(std::uint64_t n_histories, const RunOptions &opts) const;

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
