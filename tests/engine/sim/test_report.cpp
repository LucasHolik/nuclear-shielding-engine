// nse::sim::report (Phase 9 G1-D9): the CSV interchange format and the text
// report.
//
// The CSV headers, their column order and their units are a CONTRACT - the CLI
// writes them today and the Results panel's export will write the same bytes in
// G5 - so they are pinned as golden strings here. Changing one should require
// changing this file, deliberately.

#include "nse/sim/report.hpp"

#include "nse/data/data_set.hpp"
#include "nse/sim/run_setup.hpp"
#include "nse/sim/scenario_io.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <filesystem>
#include <iomanip>
#include <locale>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

using nse::data::DataSet;
using nse::sim::compile;
using nse::sim::make_simulation;
using nse::sim::RunResult;
using nse::sim::RunSetup;
using nse::sim::Scenario;
using nse::transport::ParticleType;

namespace
{

const DataSet &repo_data()
{
  static const DataSet data{std::filesystem::path(NSE_TEST_DATA_DIR)};
  return data;
}

// One tiny run, shared by every case here: the committed example scenario cut
// down to a handful of histories. Using the example rather than a bespoke
// scenario means this file also proves the reporters cope with the real one.
struct Run
{
  std::unique_ptr<RunSetup> setup;
  RunResult result;
};

const Run &tiny_run()
{
  static const Run run = [] {
    Scenario scenario = nse::sim::read_scenario_file(
        std::filesystem::path(NSE_EXAMPLES_DIR) / "cask.nse");
    scenario.histories = 4;
    Run r;
    r.setup = compile(scenario, repo_data());
    r.result = make_simulation(*r.setup).run(scenario.histories);
    return r;
  }();
  return run;
}

std::string first_line(const std::string &text)
{
  const std::size_t newline = text.find('\n');
  return newline == std::string::npos ? text : text.substr(0, newline);
}

std::size_t count_lines(const std::string &text)
{
  std::size_t n = 0;
  for(char c : text)
    if(c == '\n')
      ++n;
  return n;
}

} // namespace

TEST_CASE("CSV headers are the pinned interchange contract",
          "[sim][report][committed]")
{
  const Run &run = tiny_run();

  std::ostringstream spectrum;
  nse::sim::write_spectrum_csv(spectrum, *run.setup, ParticleType::neutron);
  REQUIRE(first_line(spectrum.str()) ==
          "cell,label,bin,e_lo_MeV,e_hi_MeV,flux_per_cm2_per_history,rel_error");

  std::ostringstream deposition;
  nse::sim::write_deposition_csv(deposition, *run.setup);
  REQUIRE(first_line(deposition.str()) ==
          "cell,label,material,volume_cm3,deposited_MeV_per_history,rel_error");

  std::ostringstream summary;
  nse::sim::write_summary_csv(summary, *run.setup, run.result);
  REQUIRE(first_line(summary.str()) == "quantity,value");
}

TEST_CASE("CSV bodies have one row per cell and per bin", "[sim][report]")
{
  const Run &run = tiny_run();
  const std::size_t cells = run.setup->cell_volumes().size();

  std::ostringstream spectrum;
  nse::sim::write_spectrum_csv(spectrum, *run.setup, ParticleType::neutron);
  const std::size_t bins = run.setup->tallies().flux_neutron()->bins();
  REQUIRE(count_lines(spectrum.str()) == 1 + cells * bins);

  std::ostringstream deposition;
  nse::sim::write_deposition_csv(deposition, *run.setup);
  REQUIRE(count_lines(deposition.str()) == 1 + cells);

  // A tally the scenario switched off writes its header and nothing else, so a
  // consumer never has to special-case a missing file.
  std::ostringstream electron;
  nse::sim::write_spectrum_csv(electron, *run.setup, ParticleType::electron);
  REQUIRE(count_lines(electron.str()) == 1);
}

TEST_CASE("CSV values are full precision and locale independent",
          "[sim][report][committed]")
{
  const Run &run = tiny_run();

  // A hostile locale: comma decimal point AND digit grouping. The grouping
  // half is what catches the INTEGER columns - history counts, cell and bin
  // indices - which do not go through the double helpers and so are covered
  // only by each writer's ImbueClassic guard. write_deposition_csv alone does
  // not exercise it: its one bare integer is a cell index below 1000.
  struct CommaDecimal : std::numpunct<char>
  {
    char do_decimal_point() const override { return ','; }
    char do_thousands_sep() const override { return '.'; }
    std::string do_grouping() const override { return "\3"; }
  };

  // A history count big enough for grouping to bite. Only the REPORTED number
  // changes; re-running the transport would prove nothing extra.
  RunResult big = run.result;
  big.histories = 1234567;

  const auto emit_all = [&] {
    std::ostringstream out;
    nse::sim::write_summary_csv(out, *run.setup, big);
    nse::sim::write_deposition_csv(out, *run.setup);
    nse::sim::write_spectrum_csv(out, *run.setup, ParticleType::photon);
    nse::sim::write_run_summary(out, *run.setup, big);
    return out.str();
  };

  const std::string classic_all = emit_all();
  const std::locale saved = std::locale::global(
      std::locale(std::locale::classic(), new CommaDecimal));
  std::string comma_all;
  try
  {
    comma_all = emit_all();
  }
  catch(...)
  {
    std::locale::global(saved);
    throw;
  }
  std::locale::global(saved);
  REQUIRE(comma_all == classic_all);

  // Belt and braces: name the failure mode rather than relying on the two
  // strings differing somewhere. A separator inside a CSV integer field is not
  // a cosmetic difference - it splits the field.
  CHECK_THAT(classic_all,
             Catch::Matchers::ContainsSubstring("histories,1234567"));
  CHECK_THAT(classic_all, !Catch::Matchers::ContainsSubstring("1.234.567"));

  std::ostringstream classic_out;
  nse::sim::write_deposition_csv(classic_out, *run.setup);

  // Full precision, not display precision: the cavity volume is
  // pi * 40^2 * 180, an irrational number, and the CSV must carry enough
  // digits to reproduce the double exactly.
  std::ostringstream expected;
  expected.imbue(std::locale::classic());
  expected << std::setprecision(17) << run.setup->cell_volumes().front();
  CHECK_THAT(classic_out.str(),
             Catch::Matchers::ContainsSubstring(expected.str()));
  CHECK(expected.str().size() > 8); // i.e. not the 6-digit brief form
}

TEST_CASE("a shell label containing a comma is quoted", "[sim][report]")
{
  Scenario scenario = nse::sim::read_scenario_file(
      std::filesystem::path(NSE_EXAMPLES_DIR) / "cask.nse");
  scenario.histories = 1;
  scenario.shells[0].label = "cavity, inner";
  const std::unique_ptr<RunSetup> setup = compile(scenario, repo_data());

  std::ostringstream out;
  nse::sim::write_deposition_csv(out, *setup);
  CHECK_THAT(out.str(),
             Catch::Matchers::ContainsSubstring("\"cavity, inner\""));
}

TEST_CASE("the text report names the run and closes the energy books",
          "[sim][report]")
{
  const Run &run = tiny_run();
  std::ostringstream out;
  nse::sim::write_report(out, *run.setup, run.result);
  const std::string text = out.str();

  CHECK_THAT(text, Catch::Matchers::ContainsSubstring("scenario   : Storage cask"));
  CHECK_THAT(text, Catch::Matchers::ContainsSubstring("energy audit"));
  CHECK_THAT(text, Catch::Matchers::ContainsSubstring("residual"));
  // Every cell is listed, with its material and volume.
  for(const nse::sim::ShellSpec &shell : run.setup->scenario().shells)
    CHECK_THAT(text, Catch::Matchers::ContainsSubstring(shell.label));
  // Both enabled species report a spectrum; the disabled one does not.
  CHECK_THAT(text, Catch::Matchers::ContainsSubstring("neutron spectrum"));
  CHECK_THAT(text, Catch::Matchers::ContainsSubstring("photon spectrum"));
  CHECK(text.find("electron spectrum") == std::string::npos);
}

TEST_CASE("fold_cell_dose uses the table the scenario names", "[sim][report]")
{
  const Run &run = tiny_run();
  const std::size_t detector = run.setup->cell_volumes().size() - 1;

  const nse::sim::DoseResult neutron =
      nse::sim::fold_cell_dose(*run.setup, ParticleType::neutron, detector);
  REQUIRE(neutron.available);
  CHECK(neutron.table == "icrp74_neutron");
  CHECK(neutron.value >= 0.0);

  const nse::sim::DoseResult photon =
      nse::sim::fold_cell_dose(*run.setup, ParticleType::photon, detector);
  REQUIRE(photon.available);
  CHECK(photon.table == "icru95_photon");

  // A species with no tally folds to nothing rather than throwing.
  const nse::sim::DoseResult electron =
      nse::sim::fold_cell_dose(*run.setup, ParticleType::electron, detector);
  CHECK_FALSE(electron.available);
}
