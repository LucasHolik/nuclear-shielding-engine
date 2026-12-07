#pragma once

// ResultsView (Phase 9 G5c-D1, A7): what the Results panel draws, as plain
// data produced by pure functions with no window anywhere near them.
//
// WHY IT IS A VIEW-MODEL AND NOT A PANEL. G5-D2 is the SRP line for this
// stage: a panel may format, lay out and call, and may NOT derive. A number a
// panel computes can only be exercised with a window open, and this project's
// standing convention forbids a test that opens one - so every number the
// Results panel shows is a field below, filled by `results_view()`, with a
// case in `tests/app/`. The panel that follows is ImPlot calls and table rows.
//
// THE LAST SNAPSHOT IS THE RESULT (G5c-D1), which is what removes the second
// code path a "the run has stopped" branch would have been. The engine's final
// callback is made after every worker has joined, unthrottled, and it is
// HANDED the run's own `seconds` rather than left to read a clock again
// (simulation.cpp says so at the cadence) - so the master tallies behind that
// last snapshot are complete and `progress.seconds` IS `RunResult::seconds` to
// the bit. Every per-cell and per-spectrum number here therefore comes off
// `RunController::frame()`, live and final alike.
//
// THE ENERGY AUDIT IS THE ONE EXCEPTION AND ALWAYS WAS. `mean_source_energy`
// and its three siblings are the DRIVER's numbers, not any tally's; no
// observer is ever handed them, and they reach the app on the `RunResult`. So
// they arrive here through the fourth parameter and are marked unavailable
// whenever there is no result - which includes a run that threw, because a run
// that threw makes no final callback at all and its last frame is a FRAGMENT.
//
// FOUR THINGS MEAN "EMPTY" AND THEY ARE NOT THE SAME THING (G5c-D8). All four
// are answered here, none of them in the panel:
//   * NO RUN YET - `available == false`. There is no frame and no invariants;
//     the panel says so and draws no table;
//   * A TALLY SWITCHED OFF - `enabled == false` / `deposition_available ==
//     false` / `dose_available == false`. The snapshot already carries these
//     for exactly this purpose, and the row says "off" rather than 0;
//   * A RUN OF NO HISTORIES - `measured == false`. Every accumulator reports a
//     mean of 0 and an R of 0, which is a pair of numbers no history produced
//     and is indistinguishable from a measurement. Every `Value` below is then
//     unmeasured and the panel draws a dash. This is the one nothing in the
//     tree already flagged;
//   * A RELATIVE ERROR OF +INF - a zero mean with a real spread, which
//     `MomentAccumulator::relative_error` returns deliberately and says so.
//     That is a REAL answer ("this estimate is untrustworthy"), not a missing
//     one, so it is kept as the number it is and rendered "inf"; what it may
//     never do is reach a plot's error bar, which is what `Value::plottable`
//     and the zeroed `flux_error` below are for.
//
// NOTHING HERE DERIVES WHAT THE ENGINE ALREADY COMPUTES (G5c-D2). The FOM is
// `MomentAccumulator::figure_of_merit` called by the snapshot, not `1/(R^2 T)`
// re-spelled; the folded dose is `tally::fold_flux_to_dose` called by the
// snapshot, over the same edges the engine's own fold uses. What this file
// does compute is arithmetic no engine function owns: an integrated flux
// (summed over the bins in the CSV's own order, so a case can parse that file
// and require `==`) and an absolute error bar (`flux * R`, which is the
// spectrum's standard error in flux units and has no accessor of its own).

#include "live_run_view.hpp"
#include "run_snapshot.hpp"
#include "run_state.hpp"

#include "nse/sim/run_options.hpp"
#include "nse/sim/simulation.hpp"
#include "nse/transport/particle.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace nse::app
{

// One number, and whether a run actually measured it.
struct Value
{
  double value = 0.0;
  bool measured = false;

  // A measured, finite number - the only kind a plot's error bar or a log axis
  // may be handed. An unmeasured value is a dash; a measured infinity is the
  // word "inf".
  bool plottable() const;
};

// One species' contribution to one cell's row.
struct CellSpecies
{
  transport::ParticleType species = transport::ParticleType::photon;
  bool enabled = false;
  // Summed over the bins in ascending order, which is the order
  // `write_spectrum_csv` writes them in - so the identity case sums the
  // parsed column and requires `==` rather than a tolerance.
  Value integrated_flux;
  // Exact relative error for single-bin tallies, or maximum contributing bin
  // relative error for energy-binned spectra.
  Value worst_relative_error;
  // False when the tally is off or names no dose table. "not folded" is a
  // state a panel draws; a dose of zero is a measurement it must not invent.
  bool dose_available = false;
  std::string dose_table;
  Value dose;
};

// One cell, as the results table lists it.
struct CellRow
{
  std::size_t index = 0;
  std::string label;
  std::string material;
  double volume_cm3 = 0.0;

  bool deposition_available = false;
  Value deposited_MeV;
  Value relative_error;
  // The two the CSVs do not carry (G5c-D3): `1/(R^2 T)` from the accumulator
  // itself, and the largest single-history score - the "no one history
  // dominates this answer" diagnostic, which is printed and exported nowhere
  // else in the project.
  Value figure_of_merit;
  Value max_score;

  CellSpecies photon, neutron, electron;

  const CellSpecies &species(transport::ParticleType s) const;
};

// One cell's spectrum for one species, in the shape a staircase plot takes.
//
// A SPECTRUM IS A STAIRCASE OVER THE BIN EDGES, NOT A LINE THROUGH THE
// CENTRES (G5-D2's half of A8): a bin is a measurement over an interval, and a
// line between centres draws a slope nothing measured. So `edges_MeV` and
// `stair_flux` are bins+1 long, the last flux repeated, which is exactly what
// a post-step staircase takes; `centre_MeV` is where a marker and its error
// bar sit.
struct SpectrumSeries
{
  std::size_t cell = 0;
  std::string label;

  std::vector<double> edges_MeV;  // bins + 1, ascending
  std::vector<double> stair_flux; // bins + 1, the last value repeated

  std::vector<double> centre_MeV;     // bins
  std::vector<double> flux;           // bins
  std::vector<double> relative_error; // bins, +inf included and kept
  // The ABSOLUTE error an error bar takes: flux * R, and ZERO wherever R is
  // not finite. A +inf R is a real answer and is reported as one in
  // `relative_error` above; what it must never become is a bar of infinite
  // length, which is a plot that draws nothing at all.
  std::vector<double> flux_error;
};

// BUILD ONE, FROM THE THREE ARRAYS A SPECTRUM IS (Phase 9 G6e). The per-cell
// spectra above and the heatmap's selected-voxel spectrum are the same object
// drawn the same way, so the staircase, the bin centre and the +inf rule below
// are ONE definition and not two - the drift every other shared rule in this
// app was written once to avoid.
//
// `edges_MeV` may be empty (a tally with no energy axis, which is a legitimate
// one-bin total-flux tally) or `flux.size() + 1` long; anything else leaves the
// staircase and the centres empty rather than indexing past an array. `cell`
// and `label` belong to the caller and are not set here.
SpectrumSeries make_spectrum_series(std::span<const double> edges_MeV,
                                    std::span<const double> flux,
                                    std::span<const double> relative_error);

// One species' spectrum across every cell.
struct SpectrumView
{
  transport::ParticleType species = transport::ParticleType::photon;
  bool enabled = false;
  // Is there an energy AXIS to draw against? A `TrackLengthTally` built with
  // no edges is a legitimate one-bin total-flux tally (its own documented
  // mode), and its number is real; what it has no version of is a spectrum.
  // False leaves `edges_MeV`, `stair_flux` and `centre_MeV` empty, and a panel
  // asks this rather than inferring it from a length.
  bool binned = false;
  // Did any history merge (see `ResultsView::measured`)? Carried here too so a
  // series can be handed to a plot on its own.
  bool measured = false;
  std::size_t bins = 0;
  std::string dose_table; // empty: reported, not folded
  std::vector<SpectrumSeries> cells;
};

// The ensemble energy audit - the DRIVER's numbers, which no observer is ever
// handed - and the run's own parameters beside them, which is the fixed prefix
// of `summary.csv` row for row.
struct RunSummary
{
  // A finished run's result exists. False before the first run, while one is
  // in flight, and after one that threw.
  bool available = false;
  std::uint64_t histories = 0;
  std::uint64_t histories_requested = 0;
  bool cancelled = false;
  std::uint64_t chunk = 0;
  unsigned threads = 0;
  double seconds = 0.0;

  double mean_source_energy = 0.0;
  double mean_q_released = 0.0;
  double mean_deposited_energy = 0.0;
  double mean_escaped_energy = 0.0;
  double energy_balance_residual = 0.0;
};

// What one frame of the Results panel draws.
struct ResultsView
{
  // Is there anything to show? False before the first Run - no frame, no
  // invariants - which is G5c-D8's first sense of empty.
  bool available = false;
  // The run threw, so there is no result and the frame is however far the
  // merge got. Not a result, and not nothing either: it is the only account of
  // how far the run got, so it is shown and LABELLED partial.
  bool partial = false;
  // Did any history merge? When false every `Value` here is unmeasured, and a
  // panel draws dashes rather than an accumulator's zeros.
  bool measured = false;

  // Live in-flight & staleness state (from LiveRunView / results_stale).
  bool in_flight = false;
  bool awaiting_first_chunk = false;
  std::uint64_t histories_simulated = 0;
  unsigned active_workers = 0;
  double live_elapsed_seconds = 0.0;
  bool stale = false;

  RunState state = RunState::idle;
  const char *state_name = "idle";
  std::string scenario_name;
  sim::RunProgress progress;

  std::vector<CellRow> cells;
  SpectrumView photon, neutron, electron;
  RunSummary summary;

  // ANSWERED, NOT DIAGNOSED - `fold_cell_dose`'s own precedent for a stale
  // selection in a panel. A cell index past the last is null, not a throw.
  const CellRow *cell(std::size_t index) const;
  const SpectrumView &spectrum(transport::ParticleType s) const;
};

// Build the view from one frame.
//
// THE FOUR INPUTS ARE THE FOUR THINGS A RESULT IS MADE OF (G5c-D1):
// `invariants` says what the numbers MEAN, `frame` carries them, `state` says
// whether they are a result or a fragment, and `result` carries the energy
// audit no observer is handed. `invariants` and `frame` are a PAIR - the
// controller resets them together, which is what `RunController::invariants()`
// says at length - and either being null is "no run yet".
ResultsView results_view(const RunInvariants *invariants,
                         const RunSnapshot *frame, RunState state,
                         const std::optional<sim::RunResult> &result);

// Overload that also populates live in-flight, worker, elapsed, and staleness
// flags from `live` (typically `controller.live_view(model.scenario())`).
ResultsView results_view(const RunInvariants *invariants,
                         const RunSnapshot *frame, RunState state,
                         const std::optional<sim::RunResult> &result,
                         const LiveRunView &live);

// A value as a table cell shows it: "-" when nothing measured it, "inf" or
// "-inf" for the deliberate infinity, "nan" for a number that is none, and
// otherwise `precision` significant digits.
//
// HERE RATHER THAN IN THE PANEL, on `format_duration`'s precedent one file
// over: the non-finite rule is the half of "format" that can be wrong, and
// "inf" printed as a number is exactly the thing G5c-D8 refuses. Through the
// CLASSIC locale for the reason every number this project prints is - a GUI
// process may have imbued a comma-decimal global locale, and a readout beside
// a CSV export that disagrees with it about the decimal point is a readout
// nobody can check.
std::string format_value(const Value &value, int precision = 4);

} // namespace nse::app
