#pragma once

#include "run_state.hpp"

#include "nse/sim/run_options.hpp"

namespace nse::app
{

// What a progress line says beyond the raw counters. Every field is derived
// here and none of it in a panel (G5-D2), including the two degenerate inputs
// a live run really does present: nothing merged yet, and a run whose clock has
// not moved.
struct RunRates
{
  // 0..1, clamped. A run of NO histories reads 1.0: it is complete the moment
  // it starts, and a bar sitting at zero would say the opposite.
  double fraction = 0.0;
  // False until something has merged AND the clock has moved - a rate over
  // zero histories or zero seconds is not a slow run, it is no measurement.
  bool rate_available = false;
  double histories_per_second = 0.0;
  // False when there is no rate, when the run is already done, and when a
  // cancel has landed: claiming has stopped, so the histories still outstanding
  // are never going to run and a time to their completion is a number nothing
  // produced.
  bool eta_available = false;
  double eta_seconds = 0.0;
};

// NOT A TIME BASE (G2-O7): this reads `progress.seconds`, which is the run's
// own wall clock, and never counts callbacks or treats two of them as an
// interval.
RunRates run_rates(const sim::RunProgress &progress);

// Live intra-chunk rate and ETA computed from `histories_simulated` and the
// live wall clock so UI progress updates smoothly before chunk 0 merges.
RunRates run_rates(const sim::LiveProgress &live, double elapsed_seconds,
                   bool cancelled);

// Unified UI readout of a run's live state, wall clock, intra-chunk vs merged
// progress counts, derived rates, and staleness against the working scenario.
struct LiveRunView
{
  RunState state = RunState::idle;
  bool compiling = false;
  bool apply_pending = false;
  // True while stopping (`RunState::cancelling`) or when a finished run
  // stopped short (`result->cancelled` / `progress.cancelled`).
  bool cancelled = false;
  double live_elapsed_seconds = 0.0;
  sim::LiveProgress counts;
  RunRates simulated_rates;
  RunRates merged_rates;
  bool stale = false;
};

} // namespace nse::app
