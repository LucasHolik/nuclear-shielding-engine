// nse::sim::report (Phase 9 G1-D9): the CSV interchange format and the text
// report.
//
// The CSV headers, their column order and their units are a CONTRACT - the CLI
// writes them today and the Results panel's export will write the same bytes in
// G5 - so they are pinned as golden strings here. Changing one should require
// changing this file, deliberately.

#include "nse/sim/report.hpp"

#include "nse/data/data_set.hpp"
#include "nse/data/presets.hpp"
#include "nse/sim/run_setup.hpp"
#include "nse/sim/scenario_io.hpp"
#include "nse/tally/mesh_tally.hpp"
#include "nse/transport/track_recorder.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iomanip>
#include <locale>
#include <memory>
#include <span>
#include <sstream>
#include <string>
#include <utility>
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

// A recording run, because tiny_run() reads the COMMITTED cask and that file's
// `[tracks]` is off - which is itself one of the two arms G4-D13 promises, so
// the off fixture is the committed one and this is the other. `caps` lets a
// case choose a picture that does not fit, which is the only way to see the
// truncation machinery from out here.
Run recording_run(nse::transport::TrackCaps caps = {},
                  std::uint64_t histories = 4)
{
  Scenario scenario = nse::sim::read_scenario_file(
      std::filesystem::path(NSE_EXAMPLES_DIR) / "cask.nse");
  scenario.histories = histories;
  scenario.tracks.enabled = true;
  scenario.tracks.caps = caps;
  Run r;
  r.setup = compile(scenario, repo_data());
  r.result = make_simulation(*r.setup).run(scenario.histories);
  return r;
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

std::vector<std::string> split_lines(const std::string &text)
{
  std::vector<std::string> out;
  std::string current;
  for(char c : text)
  {
    if(c == '\n')
    {
      out.push_back(current);
      current.clear();
    }
    else
      current += c;
  }
  if(!current.empty())
    out.push_back(current);
  return out;
}

// Every line but the header, which is what a row-shape assertion is about.
std::vector<std::string> data_rows(const std::string &text)
{
  std::vector<std::string> lines = split_lines(text);
  if(!lines.empty())
    lines.erase(lines.begin());
  return lines;
}

// A double as the CSV writes it - 17 significant figures through the classic
// locale - so an expectation can be matched against the bytes in the file
// rather than against a re-parse of them.
std::string full_string(double v)
{
  std::ostringstream out;
  out.imbue(std::locale::classic());
  out << std::setprecision(17) << v;
  return out.str();
}

// The one word each species is written as in a CSV column, spelled here
// INDEPENDENTLY of report.cpp's own `species_name` - which is in that file's
// anonymous namespace and could not be reused anyway, and should not be: a
// round-trip case that read the column back through the writer's own table
// would agree with it however wrong the table was.
std::string species_column(ParticleType species)
{
  switch(species)
  {
  case ParticleType::photon:
    return "photon";
  case ParticleType::electron:
    return "electron";
  case ParticleType::positron:
    return "positron";
  case ParticleType::neutron:
    return "neutron";
  }
  return "<unnamed>";
}

// RFC 4180 field splitting, written here rather than reused from the writer:
// the point is to read the CSV back the way a CONSUMER would, so a field that
// the writer failed to quote shows up as an extra column.
std::vector<std::string> csv_split(const std::string &row)
{
  std::vector<std::string> fields;
  std::string current;
  bool quoted = false;
  for(std::size_t i = 0; i < row.size(); ++i)
  {
    const char c = row[i];
    if(c == '"')
    {
      if(quoted && i + 1 < row.size() && row[i + 1] == '"')
      {
        current += '"';
        ++i;
      }
      else
        quoted = !quoted;
    }
    else if(c == ',' && !quoted)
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

std::size_t csv_columns(const std::string &row)
{
  return csv_split(row).size();
}

std::string unquote_field(const std::string &row, std::size_t index)
{
  const std::vector<std::string> fields = csv_split(row);
  return index < fields.size() ? fields[index] : std::string("<missing>");
}

// A comma decimal point plus digit grouping - the hostile locale a GUI process
// can impose globally. `Group` is the grouping string: "\3" is the realistic
// one (thousands), "\1" groups EVERY digit.
template <char Group> struct Grouping : std::numpunct<char>
{
  char do_decimal_point() const override { return ','; }
  char do_thousands_sep() const override { return '.'; }
  std::string do_grouping() const override { return std::string(1, Group); }
};

// Run `emit` twice - once under the caller's locale, once with `hostile`
// imbued globally - and hand back both strings. The global locale is always
// put back, including when emit throws.
template <class F>
std::pair<std::string, std::string>
under_global_locale(const std::locale &hostile, F emit)
{
  const std::string before = emit();
  const std::locale saved = std::locale::global(hostile);
  std::string during;
  try
  {
    during = emit();
  }
  catch(...)
  {
    std::locale::global(saved);
    throw;
  }
  std::locale::global(saved);
  return {before, during};
}

} // namespace

TEST_CASE("CSV headers are the pinned interchange contract",
          "[sim][report][committed]")
{
  const Run &run = tiny_run();

  std::ostringstream spectrum;
  nse::sim::write_spectrum_csv(spectrum, *run.setup, ParticleType::neutron);
  REQUIRE(
      first_line(spectrum.str()) ==
      "cell,label,bin,e_lo_MeV,e_hi_MeV,flux_per_cm2_per_history,rel_error");

  std::ostringstream deposition;
  nse::sim::write_deposition_csv(deposition, *run.setup);
  REQUIRE(first_line(deposition.str()) ==
          "cell,label,material,volume_cm3,deposited_MeV_per_history,rel_error");

  std::ostringstream summary;
  nse::sim::write_summary_csv(summary, *run.setup, run.result);
  REQUIRE(first_line(summary.str()) == "quantity,value");

  std::ostringstream mesh;
  nse::sim::write_mesh_slice_csv(mesh, *run.setup, nse::sim::MeshAxis::z, 0);
  REQUIRE(first_line(mesh.str()) ==
          "i,j,axis,slice_index,x_cm,y_cm,z_cm,value,rel_error");

  // THE TRACK EXPORT (G4-D13), and this header is the one in that decision as
  // CORRECTED rather than as first written: `truncated` and `start_weight` are
  // columns, and `start_energy` is not. Two of those three are the reason this
  // assertion is worth reading rather than skimming - the flag is how a
  // consumer learns WHICH tracks are incomplete, where the summary's two drop
  // counters only say how much went; the weight is the one field G4-D5 put on
  // the track for a named consumer, and a field exported nowhere has no reader
  // at all. `start_energy` is absent because the entry vertex already carries
  // it, and a column would be the same number twice.
  std::ostringstream tracks;
  nse::sim::write_tracks_csv(tracks, *run.setup);
  REQUIRE(first_line(tracks.str()) ==
          "track,history,species,end_reason,truncated,start_weight,vertex,"
          "x_cm,y_cm,z_cm,energy_MeV");
}

TEST_CASE("the --csv file set is one definition its readers cannot disagree on",
          "[sim][report][committed]")
{
  const Run &run = tiny_run();
  const std::span<const nse::sim::CsvFile> files = nse::sim::csv_files();

  // THE SET AND ITS ORDER, as `--csv` has written it since G4e. Pinned as a
  // literal list for the reason the CSV headers above are: it is a CONTRACT
  // two binaries and every downstream consumer read, so changing it should
  // require changing this file, deliberately.
  const std::vector<std::string> names = [&] {
    std::vector<std::string> out;
    for(const nse::sim::CsvFile file : files)
      out.emplace_back(nse::sim::csv_file_name(file));
    return out;
  }();
  CHECK(names == std::vector<std::string>{
                     "summary.csv", "deposition.csv", "photon_spectrum.csv",
                     "neutron_spectrum.csv", "electron_spectrum.csv",
                     "mesh_slice.csv", "tracks.csv"});

  // EVERY ENUMERATOR IS IN THE SET, which is the half a switch cannot check
  // for us: `-Wswitch` catches a file with no NAME and no WRITER, and nothing
  // but this catches one that was named and then left out of `csv_files()` -
  // a file the compiler forced a writer for and that no `--csv` directory ever
  // holds.
  //
  // AND IT CANNOT BE ANCHORED TO `tracks` (this asked whether the set's SIZE
  // was `tracks + 1` until the G5c review pass). That question is answered
  // `yes` by an enumerator APPENDED after `tracks` and left out of the set,
  // which is the likeliest way to add a file: the last enumerator's value
  // grows with the set and the two stay equal. It only ever caught one
  // INSERTED before it. So the scan below asks each VALUE the question
  // directly - named and not listed, or listed and not named, either way. It
  // is well defined rather than clever: `CsvFile` is scoped, so its underlying
  // type is fixed and every value below is a value of the type, and
  // `csv_file_name` answers "" for one that is not an enumerator (the
  // statement its own switch leaves it wanting). The bound is a deliberately
  // loose 64 - `CsvFile` takes the compiler's own 0..n and report.hpp assigns
  // no value of its own - so a set that grows never outruns the scan.
  for(int value = 0; value < 64; ++value)
  {
    const auto file = static_cast<nse::sim::CsvFile>(value);
    INFO("enumerator value " << value);
    const bool named = nse::sim::csv_file_name(file)[0] != '\0';
    const bool listed =
        std::find(files.begin(), files.end(), file) != files.end();
    CHECK(named == listed);
  }

  SECTION("the dispatch writes each file's own writer, byte for byte")
  {
    // WHAT A MISMATCH USED TO LOOK LIKE: a file with the right NAME and
    // another file's contents. This is the assertion that says it cannot,
    // taken one file at a time against the writer that owns it.
    const auto direct = [&](nse::sim::CsvFile file) {
      std::ostringstream out;
      switch(file)
      {
      case nse::sim::CsvFile::summary:
        nse::sim::write_summary_csv(out, *run.setup, run.result);
        break;
      case nse::sim::CsvFile::deposition:
        nse::sim::write_deposition_csv(out, *run.setup);
        break;
      case nse::sim::CsvFile::photon_spectrum:
        nse::sim::write_spectrum_csv(out, *run.setup, ParticleType::photon);
        break;
      case nse::sim::CsvFile::neutron_spectrum:
        nse::sim::write_spectrum_csv(out, *run.setup, ParticleType::neutron);
        break;
      case nse::sim::CsvFile::electron_spectrum:
        nse::sim::write_spectrum_csv(out, *run.setup, ParticleType::electron);
        break;
      case nse::sim::CsvFile::mesh_slice:
        nse::sim::write_mesh_slice_csv(out, *run.setup, nse::sim::MeshAxis::y,
                                       1);
        break;
      case nse::sim::CsvFile::tracks:
        nse::sim::write_tracks_csv(out, *run.setup);
        break;
      }
      return out.str();
    };

    for(const nse::sim::CsvFile file : files)
    {
      INFO("file: " << nse::sim::csv_file_name(file));
      std::ostringstream dispatched;
      // A NON-DEFAULT PLANE, so a mesh dispatch that ignored the axis and the
      // index and wrote the middle z plane would fail here rather than agree
      // by coincidence.
      nse::sim::write_csv(dispatched, file, *run.setup, run.result,
                          nse::sim::MeshAxis::y, 1);
      CHECK(dispatched.str() == direct(file));
      CHECK_FALSE(dispatched.str().empty());
    }
  }

  SECTION("no two files share a name")
  {
    std::vector<std::string> sorted = names;
    std::sort(sorted.begin(), sorted.end());
    CHECK(std::adjacent_find(sorted.begin(), sorted.end()) == sorted.end());
  }
}

TEST_CASE("the summary carries the parameters that shaped the run",
          "[sim][report][committed]")
{
  const Run &run = tiny_run();

  // THE SUMMARY CSV IS AN INTERCHANGE CONTRACT (G2-D10) AND ITS HEADER IS NOT
  // THE HALF THAT CARRIES IT. `quantity,value` is the same line whatever rows
  // follow, so the case above stays green with all four of G2b's rows deleted;
  // `chunk` in particular has to be there because it SELECTS THE SUMMATION
  // ORDER, and a summary without it cannot be reproduced from its own
  // contents. Pinned by row, at the tiny run's own defaults.
  std::ostringstream csv;
  nse::sim::write_summary_csv(csv, *run.setup, run.result);
  CHECK_THAT(csv.str(),
             Catch::Matchers::ContainsSubstring("\nhistories_requested,4\n"));
  CHECK_THAT(csv.str(), Catch::Matchers::ContainsSubstring("\ncancelled,0\n"));
  CHECK_THAT(csv.str(), Catch::Matchers::ContainsSubstring("\nchunk,1024\n"));
  CHECK_THAT(csv.str(), Catch::Matchers::ContainsSubstring("\nthreads,1\n"));

  // A run that was CUT SHORT says so where its history count is read, not
  // three lines down - and the CSV says it in the field a script reads.
  RunResult cut = run.result;
  cut.histories = 2;
  cut.cancelled = true;
  std::ostringstream cut_csv;
  nse::sim::write_summary_csv(cut_csv, *run.setup, cut);
  CHECK_THAT(cut_csv.str(),
             Catch::Matchers::ContainsSubstring("\ncancelled,1\n"));

  std::ostringstream text;
  nse::sim::write_run_summary(text, *run.setup, cut);
  CHECK_THAT(text.str(), Catch::Matchers::ContainsSubstring(
                             "histories  : 2 of 4 requested (cancelled)"));
  CHECK_THAT(text.str(), Catch::Matchers::ContainsSubstring(
                             "reduction  : chunk 1024, threads 1"));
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

  // THE MESH SLICE IS A PLANE, so its row count is the product of the two
  // IN-PLANE counts and not the whole mesh's - which is the one thing a writer
  // that walked the wrong two axes would get wrong while still looking right.
  // The committed cask's mesh is 8 x 8 x 8, so every axis gives 64 either way;
  // the shape is pinned from the grid rather than from the number.
  const nse::tally::MeshTally *tally = run.setup->tallies().mesh();
  REQUIRE(tally != nullptr);
  const nse::tally::MeshGrid &g = tally->grid();
  const std::pair<nse::sim::MeshAxis, std::size_t> planes[] = {
      {nse::sim::MeshAxis::x, g.ny() * g.nz()},
      {nse::sim::MeshAxis::y, g.nx() * g.nz()},
      {nse::sim::MeshAxis::z, g.nx() * g.ny()},
  };
  for(const auto &[axis, rows] : planes)
  {
    std::ostringstream slice;
    nse::sim::write_mesh_slice_csv(slice, *run.setup, axis, 1);
    REQUIRE(count_lines(slice.str()) == 1 + rows);
  }

  // An index past the axis is ANSWERED, not diagnosed: the header and no rows,
  // the same call fold_cell_dose makes for a cell past the last one. A report
  // never throws, and the CLI refuses one before the run - after the scenario
  // is read, because that is where the bound exists - so a user can act on it.
  std::ostringstream past;
  nse::sim::write_mesh_slice_csv(past, *run.setup, nse::sim::MeshAxis::z,
                                 g.nz());
  REQUIRE(count_lines(past.str()) == 1);
}

TEST_CASE("the mesh slice names the voxel it is reporting, on every axis",
          "[sim][report][mesh]")
{
  // The three centre coordinates are what make a row unambiguous whichever
  // axis was cut - `i` and `j` are the two IN-PLANE indices, so which grid
  // axis each one is depends on the slice. A writer that emitted the sliced
  // axis's own coordinate as a constant would pass every row-count check and
  // hand a consumer a plane it could not place.
  const Run &run = tiny_run();
  const nse::tally::MeshTally *tally = run.setup->tallies().mesh();
  REQUIRE(tally != nullptr);
  const nse::tally::MeshGrid &g = tally->grid();

  std::ostringstream slice;
  nse::sim::write_mesh_slice_csv(slice, *run.setup, nse::sim::MeshAxis::y, 3);
  const std::vector<std::string> rows = data_rows(slice.str());
  REQUIRE(rows.size() == g.nx() * g.nz());

  // Row 0 is (i, k) = (0, 0) at j = 3; the last is (nx-1, nz-1).
  const nse::core::Vec3 first = g.voxel_centre(0, 3, 0);
  const nse::core::Vec3 last = g.voxel_centre(g.nx() - 1, 3, g.nz() - 1);
  CHECK_THAT(rows.front(), Catch::Matchers::StartsWith("0,0,y,3,"));
  CHECK_THAT(rows.front(),
             Catch::Matchers::ContainsSubstring(full_string(first.y)));
  CHECK_THAT(rows.back(),
             Catch::Matchers::StartsWith(std::to_string(g.nx() - 1) + "," +
                                         std::to_string(g.nz() - 1) + ",y,3,"));
  CHECK_THAT(rows.back(),
             Catch::Matchers::ContainsSubstring(full_string(last.x)));
  CHECK_THAT(rows.back(),
             Catch::Matchers::ContainsSubstring(full_string(last.z)));

  // ... and the y coordinate really is the CUT one: constant down the file,
  // and equal to the plane's own centre rather than to voxel 0's.
  REQUIRE(first.y == last.y);
  REQUIRE(first.y != g.voxel_centre(0, 0, 0).y);
}

TEST_CASE("the summary says what the mesh slice's `value` column means",
          "[sim][report][mesh][committed]")
{
  // G3-D11's "quantity line", and it is a DELIBERATE addition to the summary
  // CSV's contract (G2-D10's precedent) rather than a tidy-up: the slice's
  // value is a flux in one setup and a dose in another, and a consumer that
  // had to infer which from the mode would be inferring it from a file it does
  // not have. Pinned by ROW, because the header is the same line either way.
  const Run &run = tiny_run();
  std::ostringstream csv;
  nse::sim::write_summary_csv(csv, *run.setup, run.result);
  CHECK_THAT(csv.str(),
             Catch::Matchers::ContainsSubstring(
                 "\nmesh_quantity,dose_per_history_icru95_photon\n"));
  CHECK(nse::sim::mesh_quantity(*run.setup) ==
        "dose_per_history_icru95_photon");

  // The two modes give the SAME answer for the same table - which is V-P9c's
  // identity, visible in the file - and dropping the table makes it the
  // un-weighted flux in both.
  Scenario s = run.setup->scenario();
  s.histories = 1;
  s.tallies.mesh.mode = nse::tally::MeshMode::EnergyBinned;
  CHECK(nse::sim::mesh_quantity(*compile(s, repo_data())) ==
        "dose_per_history_icru95_photon");
  s.tallies.mesh.dose_table.clear();
  CHECK(nse::sim::mesh_quantity(*compile(s, repo_data())) ==
        "flux_per_cm2_per_history");
  s.tallies.mesh.mode = nse::tally::MeshMode::ResponseWeighted;
  CHECK(nse::sim::mesh_quantity(*compile(s, repo_data())) ==
        "flux_per_cm2_per_history");

  // And "none" when the scenario asked for no mesh, so the row is always
  // there and a consumer never has to special-case its absence either.
  s.tallies.mesh.enabled = false;
  CHECK(nse::sim::mesh_quantity(*compile(s, repo_data())) == "none");
  std::ostringstream off;
  const std::unique_ptr<RunSetup> no_mesh = compile(s, repo_data());
  nse::sim::write_summary_csv(off, *no_mesh, run.result);
  CHECK_THAT(off.str(),
             Catch::Matchers::ContainsSubstring("\nmesh_quantity,none\n"));
}

TEST_CASE("the tracks CSV is one row per vertex, in the recorder's own order",
          "[sim][report][tracks][committed]")
{
  const Run run = recording_run();
  const nse::transport::TrackRecorder *recorder = run.setup->recorder();
  REQUIRE(recorder != nullptr);
  REQUIRE(recorder->tracks_recorded() > 0);

  std::ostringstream csv;
  nse::sim::write_tracks_csv(csv, *run.setup);
  const std::vector<std::string> rows = data_rows(csv.str());

  // ONE ROW PER VERTEX and not one per track: the file's length is the
  // recorder's vertex count, which is what makes a polyline reconstructable.
  std::size_t vertices = 0;
  for(const nse::transport::Track &t : recorder->tracks())
    vertices += t.vertex_count;
  REQUIRE(rows.size() == vertices);

  // Then every row against the object it came from, field by field - the
  // export is a RECORD and its correctness criterion is literal, so there is
  // nothing here to check within a tolerance.
  std::size_t row = 0;
  std::uint64_t previous_history = 0;
  for(std::size_t t = 0; t < recorder->tracks().size(); ++t)
  {
    const nse::transport::Track &track = recorder->tracks()[t];
    // Ascending history order, which the recorder's merge guarantees whatever
    // the chunk size and the thread count (G4-D6) and which a consumer reading
    // this file is entitled to.
    CHECK(track.history >= previous_history);
    previous_history = track.history;
    for(std::size_t v = 0; v < track.vertex_count; ++v)
    {
      const nse::transport::TrackVertex &vertex =
          recorder->vertices()[track.first_vertex + v];
      const std::vector<std::string> f = csv_split(rows[row++]);
      REQUIRE(f.size() == 11);
      CHECK(f[0] == std::to_string(t));
      CHECK(f[1] == std::to_string(track.history));
      // SPELLED OUT HERE rather than taken from the writer, because the writer
      // is what is under test: `species_name` lives in report.cpp's anonymous
      // namespace, so comparing this column against it would be comparing the
      // export to itself. A track that came out of the loops as a photon and
      // reached the file as a neutron is invisible to every other assertion in
      // this case, which is what makes the omission of this ONE column worth a
      // line of its own.
      CHECK(f[2] == species_column(track.species));
      CHECK(f[3] == nse::transport::track_end_name(track.end));
      // 0/1 and not "true"/"false" - the spelling `cancelled` already uses on
      // the summary, so this format has one way of saying a bool.
      CHECK(f[4] == (track.truncated ? "1" : "0"));
      CHECK(f[5] == full_string(track.start_weight));
      // The vertex index restarts at 0 on every track, so grouping on column 0
      // is all a consumer needs and the row ORDER is a convenience rather than
      // part of the contract.
      CHECK(f[6] == std::to_string(v));
      CHECK(f[7] == full_string(vertex.position.x));
      CHECK(f[8] == full_string(vertex.position.y));
      CHECK(f[9] == full_string(vertex.position.z));
      CHECK(f[10] == full_string(vertex.energy));
    }
    // `start_energy` HAS NO COLUMN AND NEEDS NONE - this is the assertion that
    // says so rather than the header case's silence: the entry vertex carries
    // it, so a column would be the same number written twice.
    CHECK(recorder->vertices()[track.first_vertex].energy ==
          track.start_energy);
  }
  CHECK(row == rows.size());
}

TEST_CASE("a run that recorded nothing writes the tracks header and no rows",
          "[sim][report][tracks][committed]")
{
  // The other arm of G4-D13's "always", and the one the committed cask is:
  // recording off changes the file's CONTENTS, never its existence. A --csv
  // directory whose file list depended on the scenario is a shape every
  // consumer downstream would have to special-case.
  const Run &run = tiny_run();
  REQUIRE(run.setup->recorder() == nullptr);

  std::ostringstream csv;
  nse::sim::write_tracks_csv(csv, *run.setup);
  CHECK(count_lines(csv.str()) == 1);
  CHECK(data_rows(csv.str()).empty());

  // And the three counters are still THERE, reading zero. 0/0/0 with no rows
  // is a complete picture of nothing, which is the same thing a recording run
  // with nothing in scope reports - so a consumer needs no fourth row to tell
  // it whether recording was on.
  std::ostringstream summary;
  nse::sim::write_summary_csv(summary, *run.setup, run.result);
  CHECK_THAT(summary.str(),
             Catch::Matchers::ContainsSubstring("\ntracks_recorded,0\n"));
  CHECK_THAT(summary.str(),
             Catch::Matchers::ContainsSubstring("\ntracks_dropped,0\n"));
  CHECK_THAT(summary.str(),
             Catch::Matchers::ContainsSubstring("\nvertices_dropped,0\n"));
}

TEST_CASE("a truncated picture says how much is missing and which tracks",
          "[sim][report][tracks][committed]")
{
  // THE TWO HALVES OF THE PROMISE, in the two files that carry them. The
  // recorder's two drop counters say HOW MUCH went and `Track::truncated` says
  // WHICH TRACKS it went from; docs/scenario_format.md 3.10 and
  // docs/edge_cases.txt each say in as many words that a consumer needs both,
  // and until G4e T12 the CLI gave it the counters alone.
  //
  // Caps chosen so that BOTH shapes of loss happen: a per-track budget small
  // enough that a real cask track runs out of it part-way (truncated, kept),
  // and a total small enough that later tracks find no room at all (dropped
  // whole, with no object to mark).
  const Run run = recording_run(nse::transport::TrackCaps{2, 3, 12});
  const nse::transport::TrackRecorder *recorder = run.setup->recorder();
  REQUIRE(recorder != nullptr);
  REQUIRE(recorder->tracks_dropped() > 0);
  REQUIRE(recorder->vertices_dropped() > 0);

  std::ostringstream summary;
  nse::sim::write_summary_csv(summary, *run.setup, run.result);
  CHECK_THAT(summary.str(),
             Catch::Matchers::ContainsSubstring(
                 "\ntracks_recorded," +
                 std::to_string(recorder->tracks_recorded()) + "\n"));
  CHECK_THAT(summary.str(),
             Catch::Matchers::ContainsSubstring(
                 "\ntracks_dropped," +
                 std::to_string(recorder->tracks_dropped()) + "\n"));
  CHECK_THAT(summary.str(),
             Catch::Matchers::ContainsSubstring(
                 "\nvertices_dropped," +
                 std::to_string(recorder->vertices_dropped()) + "\n"));

  // And the flag, in the export, on the rows of the tracks it belongs to. The
  // counters above cannot say this and the flag cannot say what they say.
  std::ostringstream csv;
  nse::sim::write_tracks_csv(csv, *run.setup);
  const std::vector<std::string> rows = data_rows(csv.str());
  REQUIRE(!rows.empty());
  std::size_t marked = 0;
  std::size_t row = 0;
  for(const nse::transport::Track &track : recorder->tracks())
  {
    if(track.truncated)
      ++marked;
    for(std::size_t v = 0; v < track.vertex_count; ++v)
      CHECK(csv_split(rows[row++])[4] == (track.truncated ? "1" : "0"));
  }
  // At least one track ran out of budget PART-WAY, which is the shape the flag
  // exists for - without this the case would pass over a run where every loss
  // was a whole dropped track and the column was `0` throughout.
  CHECK(marked > 0);
}

TEST_CASE("CSV values are full precision and locale independent",
          "[sim][report][committed]")
{
  const Run &run = tiny_run();

  // A hostile locale: comma decimal point AND thousands grouping. The grouping
  // half is what catches the INTEGER columns - history counts, cell and bin
  // indices - which do not go through the double helpers and so are covered
  // only by each writer's ImbueClassic guard. write_deposition_csv alone does
  // not exercise it: its one bare integer is a cell index below 1000. (Nor do
  // three of its neighbours, for the same reason - see "every report writer is
  // locale proof" below, which is what actually pins their guards.)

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

  const auto [classic_all, comma_all] = under_global_locale(
      std::locale(std::locale::classic(), new Grouping<'\3'>), emit_all);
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

TEST_CASE("every report writer is locale proof, integer columns included",
          "[sim][report][committed]")
{
  // The case above pins two of the six emitters' guards. It cannot pin the
  // other four: their only bare integers are cell and bin indices, and under
  // the realistic "\3" grouping the smallest index that groups is 1000 - so
  // pinning them that way would mean a thousand-cell scenario in a unit test.
  // Grouping EVERY digit is the same threat at a size the cask can reach: an
  // index of 11 comes out "1.1", which splits a CSV field exactly as
  // "1.234.567" did. Deleting any one ImbueClassic makes this case red.
  Scenario scenario = nse::sim::read_scenario_file(
      std::filesystem::path(NSE_EXAMPLES_DIR) / "cask.nse");
  scenario.histories = 2;
  // Enough cells for a two-digit cell index; the neutron grid already has 20
  // bins, so the bin column is two-digit as committed.
  const nse::sim::ShellSpec outermost = scenario.shells.back();
  for(int i = 1; i <= 6; ++i)
  {
    nse::sim::ShellSpec shell = outermost;
    shell.label = "spacer " + std::to_string(i);
    shell.outer_radius_cm = outermost.outer_radius_cm + 10.0 * i;
    shell.half_height_cm = outermost.half_height_cm + 10.0 * i;
    scenario.shells.push_back(shell);
  }
  REQUIRE(scenario.shells.size() >= 11); // a two-digit index exists
  REQUIRE(nse::sim::validate(scenario, repo_data()).empty());
  const std::unique_ptr<RunSetup> setup = compile(scenario, repo_data());
  const RunResult result = make_simulation(*setup).run(scenario.histories);
  REQUIRE(setup->tallies().flux_neutron()->bins() >= 11);

  const auto emit_everything = [&] {
    std::ostringstream out;
    nse::sim::write_report(out, *setup, result);
    nse::sim::write_run_summary(out, *setup, result);
    nse::sim::write_cell_table(out, *setup, result);
    nse::sim::write_spectrum(out, *setup, ParticleType::photon);
    nse::sim::write_spectrum(out, *setup, ParticleType::neutron);
    nse::sim::write_spectrum(out, *setup, ParticleType::electron);
    nse::sim::write_spectrum_csv(out, *setup, ParticleType::photon);
    nse::sim::write_spectrum_csv(out, *setup, ParticleType::neutron);
    nse::sim::write_spectrum_csv(out, *setup, ParticleType::electron);
    nse::sim::write_deposition_csv(out, *setup);
    nse::sim::write_summary_csv(out, *setup, result);
    return out.str();
  };

  const auto [classic, hostile] = under_global_locale(
      std::locale(std::locale::classic(), new Grouping<'\1'>), emit_everything);
  REQUIRE(hostile == classic);

  // Name the failure mode as well as comparing: an index of 11 must reach the
  // bytes ungrouped, in both a CSV column and the text report's cell heading.
  CHECK_THAT(classic, Catch::Matchers::ContainsSubstring("\n11,"));
  CHECK_THAT(classic, Catch::Matchers::ContainsSubstring(",11,"));
  CHECK_THAT(classic, Catch::Matchers::ContainsSubstring("[11]"));
  CHECK_THAT(classic, !Catch::Matchers::ContainsSubstring("1.1,"));
  CHECK_THAT(classic, !Catch::Matchers::ContainsSubstring("[1.1]"));

  // The guard restores what it found: the emitters must not leave a stream
  // imbued behind them.
  std::ostringstream probe;
  const std::locale marked(std::locale::classic(), new Grouping<'\1'>);
  probe.imbue(marked);
  nse::sim::write_summary_csv(probe, *setup, result);
  probe.str("");
  probe << std::size_t{11};
  CHECK(probe.str() == "1.1");
}

TEST_CASE("a CSV field is quoted for every byte the format reserves",
          "[sim][report]")
{
  Scenario base = nse::sim::read_scenario_file(
      std::filesystem::path(NSE_EXAMPLES_DIR) / "cask.nse");
  base.histories = 1;

  // The two user-text columns, both reachable from a scenario file: a shell's
  // label, and the name of an INLINE material (only a preset's name is
  // engine-controlled).
  SECTION("a label")
  {
    const std::string label =
        GENERATE(std::string("cavity, inner"), std::string("say \"cavity\""),
                 std::string("\"quoted, and comma'd\""), std::string("plain"));
    Scenario scenario = base;
    scenario.shells[0].label = label;
    REQUIRE(nse::sim::validate(scenario, repo_data()).empty());
    const std::unique_ptr<RunSetup> setup = compile(scenario, repo_data());
    std::ostringstream out;
    nse::sim::write_deposition_csv(out, *setup);
    const std::vector<std::string> rows = split_lines(out.str());
    REQUIRE(rows.size() == 1 + setup->cell_volumes().size());
    // Every row carries exactly the header's column count, whatever the label
    // holds - which is the property quoting exists to preserve.
    const std::size_t columns = csv_columns(rows.front());
    for(std::size_t i = 1; i < rows.size(); ++i)
      REQUIRE(csv_columns(rows[i]) == columns);
    CHECK(unquote_field(rows[1], 1) == label);
  }

  SECTION("an inline material's name")
  {
    Scenario scenario = base;
    nse::data::MaterialComposition air;
    air.name = "Air, dry (near sea level)";
    air.kind = nse::data::FractionKind::weight;
    air.fractions = {{7, 0.755268}, {8, 0.231781}, {18, 0.012827}};
    air.density_g_cm3 = 0.0012048;
    scenario.shells[0].material.preset.clear();
    scenario.shells[0].material.inline_spec = air;
    REQUIRE(nse::sim::validate(scenario, repo_data()).empty());
    const std::unique_ptr<RunSetup> setup = compile(scenario, repo_data());
    std::ostringstream out;
    nse::sim::write_deposition_csv(out, *setup);
    const std::vector<std::string> rows = split_lines(out.str());
    REQUIRE(csv_columns(rows[1]) == csv_columns(rows.front()));
    CHECK(unquote_field(rows[1], 2) == air.name);
  }

  // The other half of the pairing, pinned from the side that IS reachable.
  // csv_field also quotes CR and LF, which no committed input can produce
  // because R2 restricts both text columns to printable ASCII. If that ever
  // stops being true this section goes red, which is where the reader should
  // look before relaxing it - a label with a newline would not throw, it would
  // silently split one CSV row into two.
  SECTION("a line break cannot reach a CSV column in the first place")
  {
    for(const std::string &label :
        {std::string("two\nlines"), std::string("carriage\rreturn"),
         std::string("tab\there"), std::string("caf\xc3\xa9")})
    {
      Scenario scenario = base;
      scenario.shells[0].label = label;
      CHECK_FALSE(nse::sim::validate(scenario, repo_data()).empty());
      Scenario inline_named = base;
      inline_named.shells[0].material.preset.clear();
      inline_named.shells[0].material.inline_spec.name = label;
      CHECK_FALSE(nse::sim::validate(inline_named, repo_data()).empty());
    }
  }
}

TEST_CASE("fold_cell_dose declines a cell the run does not have",
          "[sim][report]")
{
  const Run &run = tiny_run();
  const std::size_t cells = run.setup->cell_volumes().size();
  REQUIRE(cells > 0);

  // In range, so the case cannot pass by folding nothing at all.
  const nse::sim::DoseResult last =
      nse::sim::fold_cell_dose(*run.setup, ParticleType::photon, cells - 1);
  REQUIRE(last.available);

  // `cell` is the caller's own index - a stale panel selection, a loop bound
  // off by one - and every accessor it feeds indexes an unchecked vector.
  // Without the guard these read past the tally's storage and report
  // `available = true` with a dose assembled from whatever follows it.
  for(const std::size_t cell : {cells, cells + 1})
    for(const ParticleType species :
        {ParticleType::photon, ParticleType::neutron, ParticleType::electron})
    {
      const nse::sim::DoseResult dose =
          nse::sim::fold_cell_dose(*run.setup, species, cell);
      CHECK_FALSE(dose.available);
      CHECK(dose.value == 0.0);
      CHECK(dose.table.empty());
    }
}

TEST_CASE("a run of no histories reports no per-history rate", "[sim][report]")
{
  const Run &run = tiny_run();

  RunResult none = run.result;
  none.histories = 0;
  none.seconds = 0.25;
  std::ostringstream empty_run;
  nse::sim::write_run_summary(empty_run, *run.setup, none);
  CHECK_THAT(empty_run.str(),
             Catch::Matchers::ContainsSubstring("wall clock : 0.25 s"));
  // The rate the old code printed here was 1e3 * seconds / 1 - the whole wall
  // clock, labelled as if one history had taken it.
  CHECK_THAT(empty_run.str(),
             !Catch::Matchers::ContainsSubstring("ms/history"));
  CHECK_THAT(empty_run.str(), !Catch::Matchers::ContainsSubstring("250"));

  // A run that HAS histories still reports one.
  RunResult some = run.result;
  some.histories = 4;
  some.seconds = 0.25;
  std::ostringstream real_run;
  nse::sim::write_run_summary(real_run, *run.setup, some);
  CHECK_THAT(real_run.str(),
             Catch::Matchers::ContainsSubstring("62.5 ms/history"));
}

TEST_CASE("the text report names the run and closes the energy books",
          "[sim][report]")
{
  const Run &run = tiny_run();
  std::ostringstream out;
  nse::sim::write_report(out, *run.setup, run.result);
  const std::string text = out.str();

  CHECK_THAT(text,
             Catch::Matchers::ContainsSubstring("scenario   : Storage cask"));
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
