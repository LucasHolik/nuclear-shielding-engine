#include "results_view.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <locale>
#include <sstream>

namespace nse::app
{

namespace
{

using transport::ParticleType;

Value value_of(double v, bool measured)
{
  Value out;
  out.value = v;
  out.measured = measured;
  return out;
}

// WHERE A BIN'S MARKER AND ITS ERROR BAR SIT. Geometric when both edges are
// positive, arithmetic otherwise - because a shielding spectrum is read on a
// log axis, where the arithmetic mid-point of a decade-wide bin sits at 55% of
// the way across and looks like a mistake. Both answers are inside the bin,
// which is the only property anything downstream depends on.
double bin_centre(double lo, double hi)
{
  if(lo > 0.0 && hi > 0.0)
    return std::sqrt(lo * hi);
  return 0.5 * (lo + hi);
}

// One species' contribution to one cell's row.
//
// THE LENGTHS ARE TAKEN FROM THE ARRAY BEING READ, never from the invariants
// beside it - the rule the snapshot's own sweep settled on one file over. The
// two agree for every run this can be handed; where they did not, an index off
// the other one is an out-of-range read producing a plausible-looking number
// with no error bar, which is worse than a crash because it looks like a
// result.
CellSpecies read_species(const SpeciesAxis &axis,
                         const SpeciesSnapshot &snapshot, std::size_t cell,
                         bool measured)
{
  CellSpecies out;
  out.species = axis.species;
  out.dose_table = axis.dose_table;
  out.enabled = snapshot.enabled && cell < snapshot.cells;
  if(!out.enabled)
    return out;

  const std::size_t bins = snapshot.bins;
  const std::size_t first = cell * bins;
  if(first + bins > snapshot.flux.size())
  {
    out.enabled = false;
    return out;
  }
  // SUMMED IN THE CSV's OWN ORDER, ascending bin, which is what lets the
  // identity case parse `<species>_spectrum.csv`, add the column up the same
  // way, and require `==`. A different order is a different last ulp.
  double total = 0.0;
  double worst_r = 0.0;
  bool any_contributing = false;
  for(std::size_t b = 0; b < bins; ++b)
  {
    const double flux = snapshot.flux[first + b];
    total += flux;
    if(flux > 0.0 && first + b < snapshot.relative_error.size())
    {
      const double r = snapshot.relative_error[first + b];
      worst_r = any_contributing ? std::max(worst_r, r) : r;
      any_contributing = true;
    }
  }
  if(!any_contributing && bins == 1 && first < snapshot.relative_error.size())
    worst_r = snapshot.relative_error[first];
  out.integrated_flux = value_of(total, measured);
  out.worst_relative_error = value_of(worst_r, measured);

  out.dose_available = snapshot.dose_available && cell < snapshot.dose.size();
  if(out.dose_available)
    out.dose = value_of(snapshot.dose[cell], measured);
  return out;
}

SpectrumView read_spectrum(const SpeciesAxis &axis,
                           const SpeciesSnapshot &snapshot,
                           const std::vector<std::string> &labels,
                           bool measured)
{
  SpectrumView out;
  out.species = axis.species;
  out.dose_table = axis.dose_table;
  out.enabled = snapshot.enabled;
  if(!out.enabled)
    return out;

  out.bins = snapshot.bins;
  // A TALLY WITH NO EDGES IS A LEGITIMATE ONE-BIN TALLY - TrackLengthTally's
  // own documented mode - and it has no energy axis to draw against. The
  // numbers are still real and still shown; what a panel must not do is invent
  // an x-axis for them, so it asks this rather than inferring it from a length.
  const bool binned = axis.edges_MeV.size() == out.bins + 1;
  out.binned = binned;

  for(std::size_t cell = 0; cell < snapshot.cells; ++cell)
  {
    const std::size_t first = cell * out.bins;
    if(first + out.bins > snapshot.flux.size() ||
       first + out.bins > snapshot.relative_error.size())
      break;

    // THROUGH THE ONE BUILDER (G6e), which is also what the heatmap's
    // selected-voxel spectrum goes through: the staircase, the bin centre and
    // the +inf rule are said once.
    SpectrumSeries series = make_spectrum_series(
        binned ? std::span<const double>(axis.edges_MeV)
               : std::span<const double>(),
        std::span<const double>(snapshot.flux.data() + first, out.bins),
        std::span<const double>(snapshot.relative_error.data() + first,
                                out.bins));
    series.cell = cell;
    series.label = cell < labels.size() ? labels[cell] : std::string();
    out.cells.push_back(std::move(series));
  }

  out.measured = measured;
  return out;
}

} // namespace

SpectrumSeries make_spectrum_series(std::span<const double> edges_MeV,
                                    std::span<const double> flux,
                                    std::span<const double> relative_error)
{
  SpectrumSeries series;
  const std::size_t bins = std::min(flux.size(), relative_error.size());
  // AN ENERGY AXIS OR NONE, AND NOTHING IN BETWEEN. A tally with no edges is a
  // legitimate one-bin total-flux tally whose numbers are real and whose x-axis
  // does not exist; a mismatched edge array is a caller error that must not
  // become an out-of-range read.
  const bool binned = edges_MeV.size() == bins + 1;
  series.flux.reserve(bins);
  series.relative_error.reserve(bins);
  series.flux_error.reserve(bins);
  if(binned)
  {
    series.centre_MeV.reserve(bins);
    series.edges_MeV.assign(edges_MeV.begin(), edges_MeV.end());
    series.stair_flux.reserve(bins + 1);
  }
  for(std::size_t b = 0; b < bins; ++b)
  {
    const double value = flux[b];
    const double r = relative_error[b];
    series.flux.push_back(value);
    series.relative_error.push_back(r);
    // A +INF R IS A REAL ANSWER AND A ZERO-LENGTH BAR IS THE HONEST DRAWING OF
    // IT (G5c-D8). `relative_error` above keeps the infinity, so a table says
    // "inf"; an error bar of infinite length is a plot that draws nothing at
    // all, and one of NaN is worse.
    series.flux_error.push_back(std::isfinite(r) ? value * r : 0.0);
    if(binned)
    {
      series.centre_MeV.push_back(bin_centre(edges_MeV[b], edges_MeV[b + 1]));
      series.stair_flux.push_back(value);
    }
  }
  // THE REPEATED LAST VALUE IS WHAT MAKES IT A STAIRCASE: a post-step plot
  // holds y[i] across [x[i], x[i+1]), so the top edge needs a value of its own
  // or the last bin is not drawn.
  if(binned && !series.flux.empty())
    series.stair_flux.push_back(series.flux.back());
  return series;
}

bool Value::plottable() const { return measured && std::isfinite(value); }

std::string format_value(const Value &value, int precision)
{
  if(!value.measured)
    return "-";
  if(std::isnan(value.value))
    return "nan";
  if(std::isinf(value.value))
    return value.value > 0.0 ? "inf" : "-inf";
  std::ostringstream out;
  out.imbue(std::locale::classic());
  out << std::setprecision(precision) << value.value;
  return out.str();
}

const CellSpecies &CellRow::species(ParticleType s) const
{
  switch(s)
  {
  case ParticleType::neutron:
    return neutron;
  case ParticleType::electron:
  case ParticleType::positron:
    return electron;
  case ParticleType::photon:
    break;
  }
  return photon;
}

const CellRow *ResultsView::cell(std::size_t index) const
{
  return index < cells.size() ? &cells[index] : nullptr;
}

const SpectrumView &ResultsView::spectrum(ParticleType s) const
{
  switch(s)
  {
  case ParticleType::neutron:
    return neutron;
  case ParticleType::electron:
  case ParticleType::positron:
    return electron;
  case ParticleType::photon:
    break;
  }
  return photon;
}

ResultsView results_view(const RunInvariants *invariants,
                         const RunSnapshot *frame, RunState state,
                         const std::optional<sim::RunResult> &result)
{
  ResultsView view;
  view.state = state;
  view.state_name = run_state_name(state);

  const bool active = state == RunState::compiling ||
                      state == RunState::running ||
                      state == RunState::cancelling;
  view.in_flight = active;

  // NO RUN YET, which is G5c-D8's first sense of empty. The two travel
  // together by construction (RunController::invariants() says why), so either
  // being null is the same state; asking about both is what keeps this
  // function honest about a caller that is not the controller.
  if(invariants == nullptr || frame == nullptr)
  {
    view.awaiting_first_chunk = active;
    return view;
  }

  view.available = true;
  view.scenario_name = invariants->scenario_name;
  view.progress = frame->progress;

  // A RUN OF NO HISTORIES IS NOT A MEASUREMENT OF ZERO. Every accumulator
  // reports a mean of 0 and an R of 0 with nothing in it, which is
  // indistinguishable from a real all-zero tally - so nothing below is marked
  // measured, and the panel draws dashes.
  view.measured = frame->progress.histories_done > 0;
  view.awaiting_first_chunk = active && !view.measured;
  view.histories_simulated = frame->progress.histories_done;
  view.live_elapsed_seconds = frame->progress.seconds;

  // A FRAGMENT RATHER THAN A RESULT, and the test for it is the RESULT rather
  // than the state. A run that threw makes no final callback and leaves no
  // RunResult, so its last frame is however far the merge got. `failed` also
  // covers a press the controller REFUSED (a parameter box that read a minus
  // sign), and that press did not touch the previous run's numbers - which is
  // exactly why the refusal asks before it clears. So a failed state with a
  // result still standing is a finished run, and this says so.
  view.partial = state == RunState::failed && !result.has_value();

  if(result.has_value())
  {
    view.summary.available = true;
    view.summary.histories = result->histories;
    view.summary.histories_requested = result->histories_requested;
    view.summary.cancelled = result->cancelled;
    view.summary.chunk = result->chunk;
    view.summary.threads = result->threads;
    view.summary.seconds = result->seconds;
    // THE AUDIT IS THE DRIVER'S, NOT ANY TALLY'S (A3 said so before this file
    // existed): no observer is handed these four, so they cannot come off the
    // frame and there is no version of them for a run still going.
    view.summary.mean_source_energy = result->mean_source_energy;
    view.summary.mean_q_released = result->mean_q_released;
    view.summary.mean_deposited_energy = result->mean_deposited_energy;
    view.summary.mean_escaped_energy = result->mean_escaped_energy;
    view.summary.energy_balance_residual = result->energy_balance_residual();
  }

  const std::size_t cells = invariants->cell_labels.size();
  view.cells.reserve(cells);
  for(std::size_t c = 0; c < cells; ++c)
  {
    CellRow row;
    row.index = c;
    row.label = invariants->cell_labels[c];
    row.material = c < invariants->cell_materials.size()
                       ? invariants->cell_materials[c]
                       : std::string();
    row.volume_cm3 =
        c < invariants->cell_volumes.size() ? invariants->cell_volumes[c] : 0.0;

    row.deposition_available = frame->deposition_available &&
                               c < frame->deposited_MeV.size() &&
                               c < frame->deposited_relative_error.size() &&
                               c < frame->deposited_fom.size() &&
                               c < frame->deposited_max_score.size();
    if(row.deposition_available)
    {
      row.deposited_MeV = value_of(frame->deposited_MeV[c], view.measured);
      row.relative_error =
          value_of(frame->deposited_relative_error[c], view.measured);
      // NEITHER OF THESE IS COMPUTED HERE (G5c-D3). The snapshot called
      // `MomentAccumulator::figure_of_merit(progress.seconds)` and
      // `max_score()` on the accumulator behind this cell; re-spelling
      // `1/(R^2 T)` in the app would be a second definition of the engine's
      // own, which is the drift G3c-D11 exists to prevent.
      row.figure_of_merit = value_of(frame->deposited_fom[c], view.measured);
      row.max_score = value_of(frame->deposited_max_score[c], view.measured);
    }

    row.photon =
        read_species(invariants->photon, frame->photon, c, view.measured);
    row.neutron =
        read_species(invariants->neutron, frame->neutron, c, view.measured);
    row.electron =
        read_species(invariants->electron, frame->electron, c, view.measured);
    view.cells.push_back(std::move(row));
  }

  view.photon = read_spectrum(invariants->photon, frame->photon,
                              invariants->cell_labels, view.measured);
  view.neutron = read_spectrum(invariants->neutron, frame->neutron,
                               invariants->cell_labels, view.measured);
  view.electron = read_spectrum(invariants->electron, frame->electron,
                                invariants->cell_labels, view.measured);
  return view;
}

ResultsView results_view(const RunInvariants *invariants,
                         const RunSnapshot *frame, RunState state,
                         const std::optional<sim::RunResult> &result,
                         const LiveRunView &live)
{
  ResultsView view = results_view(invariants, frame, state, result);
  const bool active = state == RunState::compiling ||
                      state == RunState::running ||
                      state == RunState::cancelling;
  view.in_flight = active;
  view.awaiting_first_chunk = active && (!view.available || !view.measured);
  view.histories_simulated = live.counts.histories_simulated;
  view.active_workers = live.counts.active_workers;
  view.live_elapsed_seconds = live.live_elapsed_seconds;
  view.stale = live.stale;
  return view;
}

} // namespace nse::app
