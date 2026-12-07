// The results view-model (Phase 9 G5c A7), and the identity that is the whole
// reason this part exists.
//
// THE FAILURE G5c EXISTS TO CATCH IS A GUI THAT DISAGREES WITH ITS OWN CLI.
// The app cannot be A/B'd against itself the way every earlier stage's feature
// could - it scores nothing and samples nothing - so the claim it has to
// defend instead is that THE NUMBERS THE APP DISPLAYS ARE THE NUMBERS THE CLI
// PRINTS, produced by the same engine writers over the same run. That is a
// comparison rather than a fresh derivation, and it is exact rather than
// within a tolerance: the CSV writers print at seventeen significant digits,
// which round-trips a binary64, so the case below PARSES the writer's own
// field back and requires `==`.
//
// THE REFERENCE IS NAMED PER FIELD (G5c-D2), and there are three of them
// because the engine's writers are three:
//   * THE CSV WRITERS, for everything they carry - the per-bin and integrated
//     flux, every relative error, the folded doses, the deposited energy, the
//     cell volumes and materials, the energy audit and its residual, and the
//     run's own parameters;
//   * THE ACCUMULATOR ITSELF, for the figure of merit and the largest single
//     history score, because NO CSV carries either. What the case pins there
//     is that the view-model is handed the RIGHT accumulator and the RIGHT
//     seconds rather than an arithmetic it re-spells;
//   * `write_cell_table`'s SIX-DIGIT rendering, for the FOM a second time and
//     as a weaker check BY CONSTRUCTION - six digits cannot distinguish two
//     accumulators that differ, which is the entire failure this part exists
//     to catch. It is worth having because it is the only thing that pins the
//     panel's FOM to the one a user reads in `nse_cli`'s report, and worth
//     saying out loud that it is weaker so nobody later mistakes it for the
//     identity.
//
// AND THE DEGENERATE ARMS ARE CASES OF THEIR OWN, because they are the ones a
// panel gets wrong: a run of no histories (every accumulator says mean 0 and
// R 0, which is a pair of numbers no history produced), a switched-off species
// (the committed cask's electron tally, so this arm needs no fixture of its
// own), a cell index past the last, a relative error of +inf, and a failed
// run's partial frame.

#include "results_view.hpp"

#include "app_run_fixture.hpp"

#include "nse/data/data_set.hpp"
#include "nse/sim/report.hpp"
#include "nse/sim/run_setup.hpp"
#include "nse/tally/energy_deposition_tally.hpp"
#include "nse/tally/moment_accumulator.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iomanip>
#include <limits>
#include <locale>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

using nse::app::CellRow;
using nse::app::read_invariants;
using nse::app::results_view;
using nse::app::ResultsView;
using nse::app::RunController;
using nse::app::RunInvariants;
using nse::app::RunSnapshot;
using nse::app::RunState;
using nse::app::SnapshotRequest;
using nse::app::SpectrumView;
using nse::app::Value;
using nse::transport::ParticleType;

namespace
{

// --- reading the writers back ----------------------------------------------

// One CSV row, split on RFC 4180's rules rather than on commas: two of the
// columns are USER TEXT (a shell's label and an inline material's name), and
// the writer quotes either when it carries a reserved byte. Splitting on bare
// commas would read a quoted label as two fields and compare the wrong column
// - a case that fails saying the wrong thing.
std::vector<std::string> split_row(const std::string &line)
{
  std::vector<std::string> fields;
  std::string current;
  bool quoted = false;
  for(std::size_t i = 0; i < line.size(); ++i)
  {
    const char c = line[i];
    if(quoted)
    {
      if(c != '"')
        current += c;
      else if(i + 1 < line.size() && line[i + 1] == '"')
      {
        current += '"';
        ++i;
      }
      else
        quoted = false;
    }
    else if(c == '"')
      quoted = true;
    else if(c == ',')
    {
      fields.push_back(current);
      current.clear();
    }
    else
      current += c;
  }
  fields.push_back(current);
  return fields;
}

// Every row of a CSV but its header.
std::vector<std::vector<std::string>> csv_rows(const std::string &text)
{
  std::vector<std::vector<std::string>> rows;
  std::istringstream in(text);
  std::string line;
  bool header = true;
  while(std::getline(in, line))
  {
    if(!line.empty() && line.back() == '\r')
      line.pop_back();
    if(header)
    {
      header = false;
      continue;
    }
    if(!line.empty())
      rows.push_back(split_row(line));
  }
  return rows;
}

// A `quantity,value` file as a lookup. The summary's rows are unique by
// construction (the dose rows carry the cell index in the name), which is what
// makes a map the right shape rather than a lossy one.
std::map<std::string, std::string> summary_rows(const std::string &text)
{
  std::map<std::string, std::string> out;
  for(const std::vector<std::string> &row : csv_rows(text))
    if(row.size() >= 2)
      out.emplace(row[0], row[1]);
  return out;
}

// PARSED THE WAY THE WRITER PRINTED IT: seventeen significant digits through a
// CLASSIC-locale stream round-trips a binary64 exactly, which is what turns
// "equal, not within a tolerance" into an assertion a case can make.
double parse_double(const std::string &text)
{
  std::istringstream in(text);
  in.imbue(std::locale::classic());
  double v = std::numeric_limits<double>::quiet_NaN();
  in >> v;
  return v;
}

std::uint64_t parse_u64(const std::string &text)
{
  std::istringstream in(text);
  in.imbue(std::locale::classic());
  std::uint64_t v = 0;
  in >> v;
  return v;
}

// `write_cell_table`'s own rendering of a double: six significant digits
// through the classic locale, which is `brief()` in report.cpp. Spelled here
// so the weaker FOM check compares TEXT with text rather than re-rounding by
// eye.
std::string brief(double v)
{
  std::ostringstream out;
  out.imbue(std::locale::classic());
  out << std::setprecision(6) << v;
  return out.str();
}

// --- the runs the cases are written against --------------------------------

// One real run driven exactly as the frame loop drives it, with the FINAL
// snapshot kept. That snapshot is the result (G5c-D1): the engine's last
// callback is made after every worker has joined and is handed the run's own
// `seconds`, so the master tallies behind it are complete.
struct FinishedRun
{
  std::unique_ptr<RunController> controller;
  ResultsView view;
};

FinishedRun finished_run(std::uint64_t histories = 24)
{
  FinishedRun run;
  run.controller =
      std::make_unique<RunController>(nse_test_app::repo_data_handle());
  // THE CLI's OWN DEFAULTS, and that is the point rather than a convenience:
  // one thread and the engine's chunk are what `nse_cli run` uses, which is
  // the pair the byte-identity at this part's close compares.
  run.controller->parameters().chunk = 8;
  REQUIRE(run.controller->start(nse_test_app::cask_scenario(histories)));
  REQUIRE(nse_test_app::drain(*run.controller));
  REQUIRE(run.controller->state() == RunState::finished);
  REQUIRE(run.controller->frame() != nullptr);
  REQUIRE(run.controller->invariants() != nullptr);
  run.view = results_view(run.controller->invariants(), run.controller->frame(),
                          run.controller->state(), run.controller->result());
  return run;
}

} // namespace

TEST_CASE("results: every number the panel draws is the engine writer's own",
          "[app][results][committed]")
{
  const FinishedRun run = finished_run();
  const ResultsView &view = run.view;
  const nse::sim::RunSetup &setup = *run.controller->setup();
  const nse::sim::RunResult &result = *run.controller->result();

  REQUIRE(view.available);
  CHECK_FALSE(view.partial);
  REQUIRE(view.measured);
  CHECK(view.scenario_name == setup.scenario().name);

  SECTION("the cell table is deposition.csv, column for column")
  {
    std::ostringstream csv;
    nse::sim::write_deposition_csv(csv, setup);
    const std::vector<std::vector<std::string>> rows = csv_rows(csv.str());
    REQUIRE(rows.size() == view.cells.size());

    for(std::size_t c = 0; c < rows.size(); ++c)
    {
      INFO("cell " << c);
      const std::vector<std::string> &row = rows[c];
      REQUIRE(row.size() == 6);
      const CellRow &cell = view.cells[c];
      CHECK(parse_u64(row[0]) == cell.index);
      CHECK(row[1] == cell.label);
      CHECK(row[2] == cell.material);
      CHECK(parse_double(row[3]) == cell.volume_cm3);
      REQUIRE(cell.deposition_available);
      // THE SAME ACCUMULATOR READ TWICE, literally: `==` and not Approx.
      CHECK(parse_double(row[4]) == cell.deposited_MeV.value);
      CHECK(parse_double(row[5]) == cell.relative_error.value);
      CHECK(cell.deposited_MeV.measured);
      CHECK(cell.relative_error.measured);
    }
  }

  SECTION("the FOM and the largest score are the accumulator's own")
  {
    // NO CSV CARRIES EITHER (G5c-D2), so the reference here is the tally the
    // writers themselves read. What this pins is that the view-model is handed
    // the RIGHT accumulator and the RIGHT seconds - `result.seconds`, which
    // the final callback makes the same number as `progress.seconds` - rather
    // than an arithmetic it re-spelled.
    const nse::tally::EnergyDepositionTally *dep = setup.tallies().deposition();
    REQUIRE(dep != nullptr);
    REQUIRE(view.progress.seconds == result.seconds);
    for(std::size_t c = 0; c < view.cells.size(); ++c)
    {
      INFO("cell " << c);
      const nse::tally::MomentAccumulator &scores = dep->results(c);
      CHECK(view.cells[c].figure_of_merit.value ==
            scores.figure_of_merit(result.seconds));
      CHECK(view.cells[c].max_score.value == scores.max_score());
      CHECK(view.cells[c].figure_of_merit.measured);
      CHECK(view.cells[c].max_score.measured);
    }
  }

  SECTION("the FOM also reads as the one nse_cli's report prints")
  {
    // A WEAKER CHECK BY CONSTRUCTION and said so at the top of this file: six
    // significant digits cannot distinguish two accumulators that differ. It
    // is here because it is the only thing tying the panel's FOM to the number
    // a user reads in the human report, which is where most people meet it.
    std::ostringstream report;
    nse::sim::write_cell_table(report, setup, result);
    const std::string text = report.str();
    for(const CellRow &cell : view.cells)
    {
      INFO("cell " << cell.index);
      CHECK(text.find("FOM = " + brief(cell.figure_of_merit.value)) !=
            std::string::npos);
    }
  }

  SECTION("each spectrum is <species>_spectrum.csv, bin for bin")
  {
    for(const ParticleType species :
        {ParticleType::photon, ParticleType::neutron, ParticleType::electron})
    {
      INFO("species " << static_cast<int>(species));
      std::ostringstream csv;
      nse::sim::write_spectrum_csv(csv, setup, species);
      const std::vector<std::vector<std::string>> rows = csv_rows(csv.str());
      const SpectrumView &spectrum = view.spectrum(species);
      if(!spectrum.enabled)
      {
        // A SWITCHED-OFF TALLY WRITES THE HEADER AND NO ROWS, and the view
        // says "off" rather than drawing a spectrum of zeros. Both halves of
        // that pairing are asserted here rather than only one.
        CHECK(rows.empty());
        CHECK(spectrum.cells.empty());
        continue;
      }
      REQUIRE_FALSE(rows.empty());
      REQUIRE(spectrum.binned);

      std::size_t at = 0;
      for(const nse::app::SpectrumSeries &series : spectrum.cells)
      {
        REQUIRE(series.flux.size() == spectrum.bins);
        REQUIRE(series.edges_MeV.size() == spectrum.bins + 1);
        REQUIRE(series.stair_flux.size() == spectrum.bins + 1);
        for(std::size_t b = 0; b < spectrum.bins; ++b)
        {
          INFO("cell " << series.cell << " bin " << b);
          REQUIRE(at < rows.size());
          const std::vector<std::string> &row = rows[at++];
          REQUIRE(row.size() == 7);
          CHECK(parse_u64(row[0]) == series.cell);
          CHECK(row[1] == series.label);
          CHECK(parse_u64(row[2]) == b);
          CHECK(parse_double(row[3]) == series.edges_MeV[b]);
          CHECK(parse_double(row[4]) == series.edges_MeV[b + 1]);
          CHECK(parse_double(row[5]) == series.flux[b]);
          CHECK(parse_double(row[6]) == series.relative_error[b]);
          // The staircase is the same numbers, arranged so a post-step plot
          // holds each bin's value across its own interval.
          CHECK(series.stair_flux[b] == series.flux[b]);
        }
        CHECK(series.stair_flux.back() == series.flux.back());
      }
      CHECK(at == rows.size());
    }
  }

  SECTION("an integrated flux is the CSV column added up the same way")
  {
    // A SUM IS AN ORDER, and this is the one place the view-model does
    // arithmetic no engine function owns. Summing the parsed column in the
    // writer's own ascending-bin order is what makes `==` the right assertion
    // rather than a tolerance: a different order is a different last ulp.
    for(const ParticleType species :
        {ParticleType::photon, ParticleType::neutron})
    {
      INFO("species " << static_cast<int>(species));
      std::ostringstream csv;
      nse::sim::write_spectrum_csv(csv, setup, species);
      const std::vector<std::vector<std::string>> rows = csv_rows(csv.str());
      std::map<std::size_t, double> integrated;
      for(const std::vector<std::string> &row : rows)
        integrated[static_cast<std::size_t>(parse_u64(row[0]))] +=
            parse_double(row[5]);
      for(const CellRow &cell : view.cells)
      {
        INFO("cell " << cell.index);
        REQUIRE(cell.species(species).enabled);
        CHECK(cell.species(species).integrated_flux.value ==
              integrated[cell.index]);
      }
    }
  }

  SECTION("the folded doses are summary.csv's own rows")
  {
    std::ostringstream csv;
    nse::sim::write_summary_csv(csv, setup, result);
    const std::map<std::string, std::string> rows = summary_rows(csv.str());

    std::size_t folded = 0;
    for(const CellRow &cell : view.cells)
      for(const auto &[species, name] :
          {std::pair{ParticleType::photon, "photon"},
           std::pair{ParticleType::neutron, "neutron"},
           std::pair{ParticleType::electron, "electron"}})
      {
        const std::string key =
            "dose_" + std::string(name) + "_cell" + std::to_string(cell.index);
        const auto found = rows.find(key);
        const nse::app::CellSpecies &here = cell.species(species);
        INFO(key);
        // THE PAIRING IN BOTH DIRECTIONS: a dose the writer emitted is a dose
        // the view has, and a dose the view says it does not have is one the
        // writer did not emit. One direction alone would pass for a view-model
        // that reported nothing folded at all.
        CHECK((found != rows.end()) == here.dose_available);
        if(found == rows.end())
          continue;
        CHECK(parse_double(found->second) == here.dose.value);
        CHECK(here.dose.measured);
        CHECK_FALSE(here.dose_table.empty()); // a fold names its table
        ++folded;
      }
    // The committed cask folds photon and neutron in every cell and has its
    // electron tally off, so a view that quietly folded nothing would not pass
    // the pairing above by having nothing to pair.
    CHECK(folded == 2 * view.cells.size());
  }

  SECTION("the audit and the run's parameters are summary.csv's fixed prefix")
  {
    std::ostringstream csv;
    nse::sim::write_summary_csv(csv, setup, result);
    const std::map<std::string, std::string> rows = summary_rows(csv.str());
    const nse::app::RunSummary &s = view.summary;
    REQUIRE(s.available);

    CHECK(parse_u64(rows.at("histories")) == s.histories);
    CHECK(parse_u64(rows.at("histories_requested")) == s.histories_requested);
    CHECK((rows.at("cancelled") == "1") == s.cancelled);
    CHECK(parse_u64(rows.at("chunk")) == s.chunk);
    CHECK(parse_u64(rows.at("threads")) == s.threads);
    CHECK(parse_double(rows.at("seconds")) == s.seconds);
    // THE ENERGY AUDIT IS THE DRIVER'S AND REACHES THE APP ON THE RunResult -
    // no observer is ever handed it, which is why it is the one thing here
    // that does not come off the frame.
    CHECK(parse_double(rows.at("mean_source_energy_MeV")) ==
          s.mean_source_energy);
    CHECK(parse_double(rows.at("mean_q_released_MeV")) == s.mean_q_released);
    CHECK(parse_double(rows.at("mean_deposited_energy_MeV")) ==
          s.mean_deposited_energy);
    CHECK(parse_double(rows.at("mean_escaped_energy_MeV")) ==
          s.mean_escaped_energy);
    CHECK(parse_double(rows.at("energy_balance_residual_MeV")) ==
          s.energy_balance_residual);
    // The chunk and the thread count are what make the run reproducible from
    // its own contents (G2-D10), so the view carries the ones it RAN at.
    CHECK(s.chunk == 8);
    CHECK(s.threads == result.threads);
  }
}

TEST_CASE("results: the dose table a row names is the scenario's",
          "[app][results][committed]")
{
  const FinishedRun run = finished_run(8);
  const nse::sim::TallySpec &spec = run.controller->setup()->scenario().tallies;
  for(const CellRow &cell : run.view.cells)
  {
    CHECK(cell.species(ParticleType::photon).dose_table ==
          spec.photon.dose_table);
    CHECK(cell.species(ParticleType::neutron).dose_table ==
          spec.neutron.dose_table);
    // Off in the committed cask, and a tally that is off names no table.
    CHECK(cell.species(ParticleType::electron).dose_table.empty());
  }
  CHECK(run.view.spectrum(ParticleType::photon).dose_table ==
        spec.photon.dose_table);
}

TEST_CASE("results: no run yet is empty rather than zero", "[app][results]")
{
  // G5c-D8's FIRST sense. The panel says so and draws no table; what it must
  // not do is draw a table of zeros, which is what a view built from a
  // default-constructed snapshot would have given it.
  const ResultsView view =
      results_view(nullptr, nullptr, RunState::idle, std::nullopt);
  CHECK_FALSE(view.available);
  CHECK_FALSE(view.measured);
  CHECK_FALSE(view.partial);
  CHECK(view.cells.empty());
  CHECK(view.cell(0) == nullptr);
  CHECK_FALSE(view.summary.available);
  CHECK(std::string(view.state_name) == "idle");

  // And the controller before its first Run is exactly that pair of nulls.
  RunController controller(nse_test_app::repo_data_handle());
  CHECK(controller.frame() == nullptr);
  CHECK(controller.invariants() == nullptr);
}

TEST_CASE("results: a run of no histories draws dashes, not zeros",
          "[app][results][committed]")
{
  // G5c-D8's THIRD sense, and the one nothing in the tree already flagged. An
  // accumulator with no scores reports a mean of 0 and an R of 0, and those
  // are indistinguishable from a measurement of an all-zero tally.
  //
  // DRIVEN FROM THE ENGINE RATHER THAN FROM HAND-WRITTEN NUMBERS: the cask is
  // COMPILED and not run, so the snapshot below is a real snapshot of real
  // accumulators with nothing in them. (A run of zero histories cannot be
  // started - validate() refuses `histories < 1` - so this is the state, not a
  // contrivance.)
  const nse::sim::Scenario scenario = nse_test_app::cask_scenario(4);
  const std::unique_ptr<nse::sim::RunSetup> setup =
      nse_test_app::compile_cask(scenario);
  const RunInvariants inv = read_invariants(*setup, 4, 1024);
  RunSnapshot frame;
  nse::sim::RunProgress progress;
  progress.histories_requested = 4;
  nse::app::MeshFillWorkspace work;
  nse::app::fill_snapshot(frame, inv, progress, setup->tallies().view(),
                          SnapshotRequest{}, work);

  const ResultsView view =
      results_view(&inv, &frame, RunState::running, std::nullopt);
  REQUIRE(view.available);
  CHECK_FALSE(view.measured);
  REQUIRE_FALSE(view.cells.empty());
  for(const CellRow &cell : view.cells)
  {
    INFO("cell " << cell.index);
    // The tally is ON - the row is not "off" - and every NUMBER in it is
    // unmeasured. Those are different sentences and the panel draws them
    // differently.
    CHECK(cell.deposition_available);
    CHECK(cell.deposited_MeV.value == 0.0);
    CHECK_FALSE(cell.deposited_MeV.measured);
    CHECK_FALSE(cell.relative_error.measured);
    CHECK_FALSE(cell.figure_of_merit.measured);
    CHECK_FALSE(cell.max_score.measured);
    CHECK_FALSE(cell.species(ParticleType::photon).integrated_flux.measured);
    CHECK_FALSE(cell.species(ParticleType::photon).dose.measured);
    CHECK_FALSE(cell.deposited_MeV.plottable());
  }
  CHECK_FALSE(view.spectrum(ParticleType::photon).measured);
  // The LABELS are still there: what is missing is the measurement, not the
  // scenario.
  CHECK(view.cells.front().label == scenario.shells.front().label);
  CHECK(view.cells.front().volume_cm3 == setup->cell_volumes().front());
}

TEST_CASE("results: a switched-off tally says off rather than zero",
          "[app][results][committed]")
{
  // G5c-D8's SECOND sense, and the committed cask supplies it: its electron
  // flux tally is off, which is the arm G4-D13 and G3c-D7 each keep alive one
  // seam over.
  const FinishedRun run = finished_run(8);
  const SpectrumView &electron = run.view.spectrum(ParticleType::electron);
  CHECK_FALSE(electron.enabled);
  CHECK(electron.cells.empty());
  for(const CellRow &cell : run.view.cells)
  {
    const nse::app::CellSpecies &off = cell.species(ParticleType::electron);
    CHECK_FALSE(off.enabled);
    CHECK_FALSE(off.dose_available);
    CHECK_FALSE(off.integrated_flux.measured);
    // ... while the two that ARE on in the same run are measured, so "off" is
    // being read off the tally rather than reported for everything.
    CHECK(cell.species(ParticleType::photon).enabled);
    CHECK(cell.species(ParticleType::photon).integrated_flux.measured);
  }
}

TEST_CASE("results: a cell index past the last is answered, not diagnosed",
          "[app][results][committed]")
{
  // `fold_cell_dose`'s own precedent for a stale selection in a panel: a loop
  // bound off by one, or a selection left over from a scenario with more
  // shells, is the caller's index rather than a scenario problem.
  const FinishedRun run = finished_run(8);
  REQUIRE_FALSE(run.view.cells.empty());
  CHECK(run.view.cell(run.view.cells.size() - 1) != nullptr);
  CHECK(run.view.cell(run.view.cells.size()) == nullptr);
  CHECK(run.view.cell(9999) == nullptr);
}

TEST_CASE("results: a failed run's frame is a fragment, not a result",
          "[app][results][committed]")
{
  // A run that threw makes NO final callback ("it has no results to report,
  // and it never reaches here") and the controller clears its result, so the
  // last frame is however far the merge got. It is not a result - and not
  // nothing either, since it is the only account of how far the run got.
  //
  // Driven through the pure function with a REAL frame, because the state and
  // the result are two of its four inputs and this is exactly the pair a
  // thrown run leaves behind.
  const FinishedRun run = finished_run(8);
  const RunInvariants &inv = *run.controller->invariants();
  const RunSnapshot &frame = *run.controller->frame();

  const ResultsView fragment =
      results_view(&inv, &frame, RunState::failed, std::nullopt);
  CHECK(fragment.available);
  CHECK(fragment.partial);
  CHECK(fragment.measured);
  CHECK_FALSE(fragment.summary.available); // the audit is the RunResult's
  CHECK(fragment.cells.size() == run.view.cells.size());
  CHECK(fragment.cells.front().deposited_MeV.value ==
        run.view.cells.front().deposited_MeV.value);

  // AND `failed` ALONE IS NOT THE TEST. The controller also lands in `failed`
  // when it REFUSES a press (a parameter box that read a minus sign), and that
  // press never touched the previous run's numbers - which is why the refusal
  // asks before it clears. A failed state with a result still standing is a
  // finished run, and the view says so rather than labelling good numbers
  // partial.
  const ResultsView refused =
      results_view(&inv, &frame, RunState::failed, run.controller->result());
  CHECK_FALSE(refused.partial);
  CHECK(refused.summary.available);
}

TEST_CASE("results: an infinite relative error is reported, never plotted",
          "[app][results]")
{
  // G5c-D8's FOURTH sense. `MomentAccumulator::relative_error` returns +inf
  // for a zero mean with a real spread, deliberately and with a comment saying
  // so: it is a REAL answer ("this estimate is untrustworthy"), not a missing
  // one. So it is kept as the number it is - a table prints "inf" - and it
  // never becomes an error bar, because a bar of infinite length is a plot
  // that draws nothing at all.
  //
  // Synthetic, because an accumulator that produces it needs a sample nothing
  // in the committed cask makes: this is about what the VIEW does with the
  // number, and the number is the engine's own documented return.
  RunInvariants inv;
  inv.cell_labels = {"shell"};
  inv.cell_materials = {"Air"};
  inv.cell_volumes = {1.0};
  inv.photon.species = ParticleType::photon;
  inv.photon.enabled = true;
  inv.photon.bins = 2;
  inv.photon.edges_MeV = {0.1, 1.0, 10.0};

  RunSnapshot frame;
  frame.progress.histories_done = 4;
  frame.photon.enabled = true;
  frame.photon.cells = 1;
  frame.photon.bins = 2;
  frame.photon.flux = {0.0, 2.0};
  frame.photon.relative_error = {std::numeric_limits<double>::infinity(), 0.25};

  const ResultsView view =
      results_view(&inv, &frame, RunState::finished, std::nullopt);
  const SpectrumView &spectrum = view.spectrum(ParticleType::photon);
  REQUIRE(spectrum.cells.size() == 1);
  const nse::app::SpectrumSeries &series = spectrum.cells.front();

  // Reported as what it is ...
  CHECK(std::isinf(series.relative_error[0]));
  // ... and never as a bar.
  CHECK(series.flux_error[0] == 0.0);
  // The finite bin is the ordinary case beside it, so the rule is being
  // applied per bin rather than to the whole series.
  CHECK(series.relative_error[1] == 0.25);
  CHECK(series.flux_error[1] == 0.5);

  Value infinite;
  infinite.value = std::numeric_limits<double>::infinity();
  infinite.measured = true;
  CHECK_FALSE(infinite.plottable());
  Value finite;
  finite.value = 1.0;
  finite.measured = true;
  CHECK(finite.plottable());
}

TEST_CASE("results: a value reads as a dash, a word or a number",
          "[app][results]")
{
  // The rendering half of G5c-D8, in the core on `format_duration`'s
  // precedent: the non-finite rule is the part of "format" that can be wrong,
  // and an infinity printed as a number is exactly what that decision refuses.
  const auto value = [](double v, bool measured) {
    Value out;
    out.value = v;
    out.measured = measured;
    return out;
  };
  CHECK(nse::app::format_value(value(1.5, false)) == "-");
  // Unmeasured wins over everything, including a number that looks fine.
  CHECK(nse::app::format_value(value(0.0, false)) == "-");
  CHECK(nse::app::format_value(
            value(std::numeric_limits<double>::infinity(), true)) == "inf");
  CHECK(nse::app::format_value(
            value(-std::numeric_limits<double>::infinity(), true)) == "-inf");
  CHECK(nse::app::format_value(
            value(std::numeric_limits<double>::quiet_NaN(), true)) == "nan");
  CHECK(nse::app::format_value(value(0.0, true)) == "0");
  CHECK(nse::app::format_value(value(1.5, true)) == "1.5");
  CHECK(nse::app::format_value(value(1.0 / 3.0, true)) == "0.3333");
  CHECK(nse::app::format_value(value(1.0 / 3.0, true), 6) == "0.333333");
  CHECK(nse::app::format_value(value(1.25e-9, true)) == "1.25e-09");
}

TEST_CASE("results: a spectrum's staircase spans the bin edges",
          "[app][results][committed]")
{
  // A BIN IS A MEASUREMENT OVER AN INTERVAL, so the picture is a staircase
  // over the edges and not a line through the centres - a line draws a slope
  // nothing measured. What the view hands a plot is therefore bins+1 edges and
  // bins+1 values with the last repeated, plus a centre per bin for the marker
  // and its error bar to sit at.
  const FinishedRun run = finished_run(8);
  const SpectrumView &spectrum = run.view.spectrum(ParticleType::neutron);
  REQUIRE(spectrum.enabled);
  REQUIRE(spectrum.binned);
  REQUIRE_FALSE(spectrum.cells.empty());
  for(const nse::app::SpectrumSeries &series : spectrum.cells)
  {
    REQUIRE(series.edges_MeV.size() == spectrum.bins + 1);
    REQUIRE(series.stair_flux.size() == spectrum.bins + 1);
    REQUIRE(series.centre_MeV.size() == spectrum.bins);
    for(std::size_t b = 0; b < spectrum.bins; ++b)
    {
      INFO("bin " << b);
      CHECK(series.edges_MeV[b] < series.edges_MeV[b + 1]);
      // Inside its own bin, whichever way the axis is scaled.
      CHECK(series.centre_MeV[b] > series.edges_MeV[b]);
      CHECK(series.centre_MeV[b] < series.edges_MeV[b + 1]);
    }
  }
}

TEST_CASE("results: the frame and its labels are always the same run's",
          "[app][results][committed]")
{
  // G5c-D4's pairing, asserted rather than argued - because "by construction"
  // is what the previous two parts each said about something a review then
  // found a hole in. There must be no state in which a panel holds one run's
  // numbers and another run's labels.
  RunController controller(nse_test_app::repo_data_handle());
  CHECK(controller.frame() == nullptr);
  CHECK(controller.invariants() == nullptr);

  REQUIRE(controller.start(nse_test_app::cask_scenario(8)));
  REQUIRE(nse_test_app::wait_compiling(controller));
  // From the moment the compiled run starts, the labels exist, whether or not
  // a progress callback has landed yet - so a frame without invariants is
  // unreachable in either order.
  REQUIRE(controller.invariants() != nullptr);
  REQUIRE(nse_test_app::drain(controller));
  REQUIRE(controller.frame() != nullptr);
  REQUIRE(controller.invariants() != nullptr);
  CHECK(controller.invariants()->scenario_name ==
        controller.setup()->scenario().name);
  CHECK(controller.invariants()->cell_volumes ==
        controller.setup()->cell_volumes());

  // A COMPILE THAT FAILED DROPS BOTH. The data directory is one that was never
  // created, under the repository's own data/ rather than the system temp
  // directory - /tmp is shared, so a name there is one any other process can
  // create underneath a REQUIRE.
  RunController broken(std::make_shared<const nse::data::DataSet>(
      std::filesystem::path(NSE_TEST_DATA_DIR) / "nse-no-such-data-dir"));
  CHECK_FALSE(broken.start(nse_test_app::cask_scenario(4)));
  CHECK(broken.state() == RunState::failed);
  CHECK(broken.frame() == nullptr);
  CHECK(broken.invariants() == nullptr);
}

TEST_CASE("results: in-flight zero-merged state exposes live counters",
          "[app][results][committed]")
{
  nse::app::LiveRunView live;
  live.state = RunState::compiling;
  live.compiling = true;
  live.live_elapsed_seconds = 0.25;
  live.counts.histories_requested = 2000;
  live.counts.chunks_total = 2;

  const ResultsView compiling_view =
      results_view(nullptr, nullptr, RunState::compiling, std::nullopt, live);
  CHECK_FALSE(compiling_view.available);
  CHECK(compiling_view.in_flight);
  CHECK(compiling_view.awaiting_first_chunk);
  CHECK(compiling_view.histories_simulated == 0);
  CHECK(compiling_view.active_workers == 0);
  CHECK(compiling_view.live_elapsed_seconds == 0.25);
  CHECK_FALSE(compiling_view.stale);

  // Transport started, 840 simulated across 8 workers, 0 chunks merged yet.
  const nse::sim::Scenario scenario = nse_test_app::cask_scenario(2000);
  const std::unique_ptr<nse::sim::RunSetup> setup =
      nse_test_app::compile_cask(scenario);
  const RunInvariants inv = read_invariants(*setup, 2000, 1024);
  RunSnapshot frame;
  nse::sim::RunProgress progress;
  progress.histories_requested = 2000;
  progress.histories_done = 0;
  nse::app::MeshFillWorkspace work;
  nse::app::fill_snapshot(frame, inv, progress, setup->tallies().view(),
                          SnapshotRequest{}, work);

  live.state = RunState::running;
  live.compiling = false;
  live.live_elapsed_seconds = 3.5;
  live.counts.histories_simulated = 840;
  live.counts.histories_merged = 0;
  live.counts.chunks_merged = 0;
  live.counts.active_workers = 8;

  const ResultsView running_view =
      results_view(&inv, &frame, RunState::running, std::nullopt, live);
  CHECK(running_view.available);
  CHECK_FALSE(running_view.measured);
  CHECK(running_view.in_flight);
  CHECK(running_view.awaiting_first_chunk);
  CHECK(running_view.histories_simulated == 840);
  CHECK(running_view.active_workers == 8);
  CHECK(running_view.live_elapsed_seconds == 3.5);
  CHECK_FALSE(running_view.stale);
}

TEST_CASE("results: stale-results flag tracks working scenario edits",
          "[app][results][committed]")
{
  const FinishedRun run = finished_run(8);
  nse::sim::Scenario working = run.controller->setup()->scenario();

  const nse::app::LiveRunView fresh_live = run.controller->live_view(working);
  CHECK_FALSE(fresh_live.stale);
  const ResultsView fresh_view = results_view(
      run.controller->invariants(), run.controller->frame(),
      run.controller->state(), run.controller->result(), fresh_live);
  CHECK_FALSE(fresh_view.in_flight);
  CHECK_FALSE(fresh_view.awaiting_first_chunk);
  CHECK_FALSE(fresh_view.stale);

  working.histories = 16;
  const nse::app::LiveRunView stale_live = run.controller->live_view(working);
  CHECK(stale_live.stale);
  const ResultsView stale_view = results_view(
      run.controller->invariants(), run.controller->frame(),
      run.controller->state(), run.controller->result(), stale_live);
  CHECK(stale_view.stale);
  CHECK_FALSE(stale_view.in_flight);
}

TEST_CASE("results: cell species worst_relative_error tracks contributing bins",
          "[app][results][committed]")
{
  const FinishedRun run = finished_run(24);
  REQUIRE_FALSE(run.view.cells.empty());
  const CellRow &first = run.view.cells.front();
  CHECK(first.photon.enabled);
  CHECK(first.photon.worst_relative_error.measured);
  CHECK(first.photon.worst_relative_error.value >= 0.0);
  CHECK_FALSE(first.electron.enabled);
  CHECK_FALSE(first.electron.worst_relative_error.measured);
}
