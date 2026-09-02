// Reading and writing .nse scenario files (Phase 9 G1-D7), against
// docs/scenario_format.md.
//
// Three families, and they are the other half of V-P9g:
//   * ROUND TRIPS. write(read(f)) is byte-exact on a canonical file, and
//     read(write(s)) is field-exact including bit-exact doubles.
//   * STRICTNESS. One case per syntax rule S1-S13, each requiring the
//     expected LINE NUMBER as well as the failure - a parser that hard-errors
//     without saying where is only half a parser.
//   * PORTABILITY. A comma-decimal locale imbued globally must not change a
//     single byte, and a CRLF file must still load.

#include "nse/sim/scenario_io.hpp"

#include "nse/data/data_set.hpp"
#include "nse/data/presets.hpp"
#include "nse/tally/mesh_tally.hpp"
#include "nse/transport/track_recorder.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

using nse::sim::CouplingMode;
using nse::sim::read_scenario;
using nse::sim::Scenario;
using nse::sim::ScenarioSyntaxError;
using nse::sim::SourceKind;
using nse::sim::SpectrumKind;
using nse::sim::write_scenario;
using nse::transport::ParticleType;

namespace
{

// A scenario exercising every branch the writer has: two shells, one naming a
// preset and one carrying an inline composition; a Watt source; the electron
// switches with one finite cut and one +inf; all three flux tallies, one of
// them disabled with an empty edge list and no dose table; and an enabled
// mesh tally in the mode and species that are NOT its defaults, with three
// different voxel counts, so that a writer or reader that transposed two axes
// would fail the round trip rather than pass it symmetrically.
Scenario sample()
{
  Scenario s;
  s.name = "round trip";
  s.seed = 0x4E35CA5Bull;
  s.histories = 4321;

  nse::sim::ShellSpec inner;
  inner.label = "cavity";
  inner.material.preset = "Air";
  inner.outer_radius_cm = 40.0;
  inner.half_height_cm = 90.0;
  inner.importance = 1.0;
  s.shells.push_back(inner);

  nse::sim::ShellSpec outer;
  outer.label = "custom shield";
  outer.material.preset.clear();
  outer.material.inline_spec = {
      "Odd mix",
      nse::data::FractionKind::weight,
      {{1, 0.1234567890123456}, {8, 0.8765432109876544}},
      1.0009999999999999,
      nse::data::neutron::ThermalLaw::h_in_h2o};
  outer.outer_radius_cm = 100.0;
  outer.half_height_cm = 150.0;
  outer.importance = 16.0;
  s.shells.push_back(outer);

  s.source.kind = SourceKind::pencil_beam;
  s.source.species = ParticleType::neutron;
  s.source.spectrum = SpectrumKind::watt;
  s.source.energy_MeV = 1.0;
  s.source.watt_a_MeV = 1.025;
  s.source.watt_b_per_MeV = 2.926;
  s.source.watt_e_max_MeV = 20.0;
  s.source.position = {1.5, -2.25, 0.125};
  s.source.direction = {0.0, 0.0, -1.0};

  s.physics.photon_cascade = true;
  s.physics.coupling = CouplingMode::coupled;
  s.physics.neutrons = true;
  s.physics.energy_cutoff_MeV = 1e-3;
  s.physics.production_cutoff_MeV = 1e-3;
  s.physics.electrons.w_cut_MeV = 0.01;
  s.physics.electrons.k_cut_MeV = std::numeric_limits<double>::infinity();
  s.physics.electrons.f_max = 0.05;
  s.physics.electrons.ms = true;
  // highland is the non-default enum, so the writer's ms_model branch is
  // exercised; mu_cut therefore stays at -1, because R21 forbids the SPLIT
  // under the full-sphere model. The pairing matters: this fixture must keep
  // validating clean, since the round-trip SCOPE cases below assert against
  // it, and a fixture that quietly stopped validating would make every
  // REQUIRE_FALSE(validate(...).empty()) pass for the wrong reason.
  s.physics.electrons.ms_model = nse::transport::MsModel::highland;
  s.physics.electrons.s_max = 0.3;
  s.physics.electrons.mu_cut = -1.0;
  s.physics.electrons.exact_boundaries = true;
  s.physics.electrons.straggling = true;
  s.physics.electrons.in_flight_annihilation = true;

  s.vr.implicit_capture = true;
  s.vr.roulette = true;
  s.vr.roulette_weight = 1e-3;
  s.vr.roulette_survival = 0.5;
  s.vr.weight_cutoff = 1e-12;

  s.tallies.deposition = true;
  s.tallies.neutron.enabled = true;
  s.tallies.neutron.edges_MeV = {1e-8, 1.0 / 3.0, 20.0};
  s.tallies.neutron.dose_table = "icrp74_neutron";
  s.tallies.photon.enabled = true;
  s.tallies.photon.edges_MeV = {0.01, 10.0};
  s.tallies.photon.dose_table = "icru95_photon";
  s.tallies.electron.enabled = false;

  nse::sim::MeshTallySpec &mesh = s.tallies.mesh;
  mesh.enabled = true;
  mesh.species = nse::sim::MeshSpecies::neutron;
  mesh.mode = nse::tally::MeshMode::EnergyBinned;
  mesh.lo_cm = {-50.0, -50.0, -50.0};
  mesh.hi_cm = {50.0, 50.0, 50.0};
  mesh.nx = 2;
  mesh.ny = 3;
  mesh.nz = 4;
  mesh.edges_MeV = {1e-8, 1.0 / 3.0, 20.0};
  mesh.dose_table = "icrp74_neutron";
  // Deliberately NOT the default: a cap read back as
  // tally::kDefaultMeshAccumulatorCap because the reader dropped the key
  // would look identical to one read correctly.
  mesh.max_accumulators = 4096;

  // Recording on, with THREE DIFFERENT non-default caps, for the reason the
  // mesh's three voxel counts differ: a reader or writer that paired
  // max_vertices with max_vertices_per_track would round-trip symmetrically
  // and pass. All three are also distinct from their defaults, so a dropped
  // key comes back as a default rather than as the value written.
  s.tracks.enabled = true;
  s.tracks.caps.max_histories = 3;
  s.tracks.caps.max_vertices_per_track = 5;
  s.tracks.caps.max_vertices = 7;
  return s;
}

// The smallest file that parses, used as the base for the strictness cases.
const char *kMinimal = R"(format_version = 1

[scenario]
name = tiny
seed = 1
histories = 1

[shell]
label = only
material = Water
outer_radius_cm = 1
half_height_cm = 1
importance = 1

[source]
kind = point_isotropic
species = photon
spectrum = mono
energy_MeV = 1
watt_a_MeV = 1
watt_b_per_MeV = 1
watt_e_max_MeV = 20
position_cm = 0, 0, 0
direction = 0, 0, 1

[physics]
photon_cascade = true
coupling = kerma
neutrons = false
energy_cutoff_MeV = 0.001
production_cutoff_MeV = 0.001
electron_w_cut_MeV = inf
electron_k_cut_MeV = inf
electron_f_max = 0.05
electron_ms = false
electron_ms_model = goudsmit_saunderson
electron_s_max = 0.3
electron_mu_cut = -1
electron_exact_boundaries = false
electron_straggling = false
electron_in_flight_annihilation = false

[vr]
implicit_capture = false
roulette = false
roulette_weight = 0.0001
roulette_survival = 0.25
weight_cutoff = 1e-12

[tally]
deposition = false

[tally.flux.photon]
enabled = false
edges_MeV =
dose_table =

[tally.flux.neutron]
enabled = false
edges_MeV =
dose_table =

[tally.flux.electron]
enabled = false
edges_MeV =
dose_table =
)";

// Parse and require a syntax error on `line` mentioning `needle`.
void expect_error(const std::string &text, std::size_t line,
                  const std::string &needle)
{
  try
  {
    read_scenario(text, "<memory>");
    FAIL("expected a ScenarioSyntaxError");
  }
  catch(const ScenarioSyntaxError &ex)
  {
    INFO("message: " << ex.what());
    CHECK(ex.line() == line);
    CHECK_THAT(ex.detail(), Catch::Matchers::ContainsSubstring(needle));
  }
}

// Replace the first occurrence of `from` with `to` in the minimal file.
std::string tweak(const std::string &from, const std::string &to)
{
  std::string text = kMinimal;
  const std::size_t at = text.find(from);
  REQUIRE(at != std::string::npos);
  return text.replace(at, from.size(), to);
}

} // namespace

// ===========================================================================
// Round trips
// ===========================================================================

TEST_CASE("scenario round trip: read(write(s)) is field-exact",
          "[sim][scenario_io][validation][committed]")
{
  const Scenario original = sample();
  const Scenario back = read_scenario(write_scenario(original), "<memory>");
  REQUIRE(back == original);

  // Field equality above already implies it, but state the double-precision
  // claim explicitly: 1/3 and a 17-digit fraction survive intact.
  REQUIRE(back.tallies.neutron.edges_MeV[1] == 1.0 / 3.0);
  REQUIRE(back.shells[1].material.inline_spec.fractions[0].second ==
          0.1234567890123456);
  REQUIRE(back.shells[1].material.inline_spec.density_g_cm3 ==
          1.0009999999999999);
  REQUIRE(std::isinf(back.physics.electrons.k_cut_MeV));
  REQUIRE(back.physics.electrons.w_cut_MeV == 0.01);
}

TEST_CASE(
    "scenario round trip: write(read(f)) is byte-exact on canonical files",
    "[sim][scenario_io][validation][committed]")
{
  const std::string canonical = write_scenario(sample());
  REQUIRE(write_scenario(read_scenario(canonical, "<memory>")) == canonical);

  // The minimal hand-written file only has to satisfy the weaker claim:
  // writing normalises it, and writing again changes nothing.
  const std::string normalised = write_scenario(read_scenario(kMinimal, "<a>"));
  REQUIRE(write_scenario(read_scenario(normalised, "<b>")) == normalised);
}

TEST_CASE("everything validate() accepts survives read(write(s))",
          "[sim][scenario_io][validation][committed]")
{
  // The reverse round-trip guarantee is SCOPED to scenarios validate()
  // accepts (docs/scenario_format.md 5), and the FOUR rules that earn the
  // scope are the things a file cannot express. Every one of them is checked
  // here from the I/O side, so the coupling between the two rule sets is
  // pinned in one place: if any of these validate() rules is ever relaxed,
  // this fails.
  const nse::data::DataSet data{std::filesystem::path(NSE_TEST_DATA_DIR)};

  // The fixture itself must validate, ASSERTED rather than assumed: every
  // case below breaks one thing and requires validate() to object, and a
  // fixture that had quietly stopped validating would satisfy all of them
  // without testing anything.
  {
    const std::vector<std::string> problems =
        nse::sim::validate(sample(), data);
    INFO("sample() problems: " << (problems.empty() ? std::string("<none>")
                                                    : problems[0]));
    REQUIRE(problems.empty());
    REQUIRE(read_scenario(write_scenario(sample()), "<memory>") == sample());
  }

  // (a) surrounding whitespace: rejected, and would not have round-tripped.
  Scenario spaced = sample();
  spaced.name = "round trip ";
  REQUIRE_FALSE(nse::sim::validate(spaced, data).empty());
  CHECK(read_scenario(write_scenario(spaced), "<memory>").name == "round trip");

  // (b) a non-finite double outside the three keys that admit `inf`:
  // rejected, and the writer's `inf` would not have parsed back.
  Scenario infinite = sample();
  infinite.physics.energy_cutoff_MeV = std::numeric_limits<double>::infinity();
  REQUIRE_FALSE(nse::sim::validate(infinite, data).empty());
  CHECK_THROWS_AS(read_scenario(write_scenario(infinite), "<memory>"),
                  ScenarioSyntaxError);

  // (b2) the other side of the same coin: electron_s_max IS one of the three,
  // because +inf is the engine's documented "no step cap" mode. It validates
  // AND round-trips, which is how the scope stays a statement about what a
  // file can carry rather than a licence to forbid engine modes.
  Scenario uncapped = sample();
  uncapped.physics.electrons.s_max = std::numeric_limits<double>::infinity();
  REQUIRE(nse::sim::validate(uncapped, data).empty());
  CHECK(read_scenario(write_scenario(uncapped), "<memory>") == uncapped);

  // (b3) a SUBNORMAL is finite, so validate() accepts it and the writer emits
  // it at full precision - which means the reader owes it back, bit for bit,
  // on every platform. It did not: the host stream refuses subnormals under
  // libc++ (glibc and Darwin set ERANGE for them), so this scenario's own
  // canonical file could not be read on macOS.
  Scenario subnormal = sample();
  subnormal.vr.weight_cutoff = std::numeric_limits<double>::denorm_min();
  REQUIRE(nse::sim::validate(subnormal, data).empty());
  CHECK(read_scenario(write_scenario(subnormal), "<memory>") == subnormal);
  CHECK(read_scenario(write_scenario(subnormal), "<memory>").vr.weight_cutoff ==
        std::numeric_limits<double>::denorm_min());

  // (c) the same, for the source doubles this kind/spectrum does NOT consume.
  // They are written regardless, so "unused" never means "unchecked" - the
  // hole that let `energy_MeV = inf` under watt save to an unloadable file.
  const double inf = std::numeric_limits<double>::infinity();
  const auto rejected_and_unwritable = [&](const Scenario &s) {
    REQUIRE_FALSE(nse::sim::validate(s, data).empty());
    CHECK_THROWS_AS(read_scenario(write_scenario(s), "<memory>"),
                    ScenarioSyntaxError);
  };
  Scenario watt_energy = sample();
  watt_energy.source.spectrum = SpectrumKind::watt;
  watt_energy.source.energy_MeV = inf;
  rejected_and_unwritable(watt_energy);

  Scenario mono_watt_a = sample();
  mono_watt_a.source.spectrum = SpectrumKind::mono;
  mono_watt_a.source.watt_a_MeV = inf;
  rejected_and_unwritable(mono_watt_a);

  Scenario isotropic_direction = sample();
  isotropic_direction.source.kind = SourceKind::point_isotropic;
  isotropic_direction.source.direction = {
      std::numeric_limits<double>::quiet_NaN(), 0.0, 1.0};
  rejected_and_unwritable(isotropic_direction);

  // (c2) the same, for a flux tally that is switched OFF. `enabled` scopes the
  // tally's MEANING; the writer emits its edges and its table name either way,
  // so "not scored" never means "not written". The dose-table name is a text
  // field, so it fails the quiet way - trimmed on read-back - while a
  // non-finite edge fails loudly.
  Scenario disabled_inf = sample();
  disabled_inf.tallies.electron.enabled = false;
  disabled_inf.tallies.electron.edges_MeV = {1e-3, inf};
  rejected_and_unwritable(disabled_inf);

  Scenario disabled_table = sample();
  disabled_table.tallies.electron.enabled = false;
  disabled_table.tallies.electron.dose_table = "icru95_photon ";
  REQUIRE_FALSE(nse::sim::validate(disabled_table, data).empty());
  CHECK(read_scenario(write_scenario(disabled_table), "<memory>")
            .tallies.electron.dose_table == "icru95_photon");

  // (d) a shell holding BOTH material forms. This one does not throw on
  // read-back - the writer emits only the preset, so it parses fine and comes
  // back a DIFFERENT scenario, which is the quieter failure of the two.
  Scenario both_forms = sample();
  both_forms.shells[0].material.preset = "Water";
  both_forms.shells[0].material.inline_spec = {
      "leftover",
      nse::data::FractionKind::atom,
      {{1, 1.0}},
      1.0,
      nse::data::neutron::ThermalLaw::none};
  REQUIRE_FALSE(nse::sim::validate(both_forms, data).empty());
  CHECK_FALSE(read_scenario(write_scenario(both_forms), "<memory>") ==
              both_forms);

  // (e) an enum value the format has no spelling for. A Scenario is plain
  // data, and ParticleType has a fixed underlying type, so this cast is well
  // defined and the field really can hold it. This one fails on the WRITE -
  // the writer has no token to emit and refuses rather than inventing one -
  // which is a third failure shape beside (b)'s throw on read-back and (d)'s
  // quiet difference. The exhaustive form of the rule lives in
  // test_scenario.cpp with R24.
  Scenario alien = sample();
  alien.source.species = static_cast<ParticleType>(5);
  REQUIRE_FALSE(nse::sim::validate(alien, data).empty());
  CHECK_THROWS_AS(write_scenario(alien), std::invalid_argument);

  // The sample itself is valid, so it round trips - which is the guarantee.
  REQUIRE(nse::sim::validate(sample(), data).empty());
  REQUIRE(read_scenario(write_scenario(sample()), "<memory>") == sample());
}

TEST_CASE("the canonical form is LF-only with one trailing newline",
          "[sim][scenario_io]")
{
  const std::string canonical = write_scenario(sample());
  REQUIRE(canonical.find('\r') == std::string::npos);
  REQUIRE(canonical.back() == '\n');
  REQUIRE(canonical.rfind("format_version = 1\n", 0) == 0);
  // Every byte is ASCII.
  for(unsigned char c : canonical)
    REQUIRE(c <= 0x7f);
}

TEST_CASE("no line of a canonical file ends in whitespace",
          "[sim][scenario_io][committed]")
{
  // An empty value is written `key =`, not `key = `. The reader trims either
  // way, so this is not about what the file MEANS - it is about everything
  // else that touches it. `git apply --whitespace=fix` is what `git am`
  // does by default, `git diff --check` calls a trailing space an error, and
  // editors strip them on save; any of those silently rewrites a canonical
  // file, and the byte-exact guarantee (docs/scenario_format.md 5) then fails
  // on a file nobody knowingly edited.
  const std::string canonical = write_scenario(sample());
  std::size_t start = 0;
  while(start < canonical.size())
  {
    const std::size_t nl = canonical.find('\n', start);
    REQUIRE(nl != std::string::npos);
    const std::string line = canonical.substr(start, nl - start);
    INFO("line: '" << line << "'");
    REQUIRE_FALSE(line.ends_with(' '));
    REQUIRE_FALSE(line.ends_with('\t'));
    start = nl + 1;
  }
  // The empty values of the disabled electron tally are what makes that
  // non-vacuous: sample() leaves its edge list and dose table empty.
  REQUIRE(canonical.find("edges_MeV =\n") != std::string::npos);
  REQUIRE(canonical.find("dose_table =\n") != std::string::npos);

  // The older spelling still READS - a file written before this rule, or one
  // a user padded by hand, is not rejected; writing it back normalises it.
  std::string padded = canonical;
  const std::size_t at = padded.find("dose_table =\n");
  padded.replace(at, std::string("dose_table =\n").size(), "dose_table = \n");
  REQUIRE(read_scenario(padded, "<padded>") == sample());
  REQUIRE(write_scenario(read_scenario(padded, "<padded>")) == canonical);
}

TEST_CASE("examples/cask.nse is a byte-exact fixed point of the writer",
          "[sim][scenario_io][validation][committed]")
{
  // Guarantee 1 of docs/scenario_format.md 5, on the one file that has to keep
  // meeting it: the committed reference scenario. CI checks the same thing
  // through `nse_cli print | diff` (G1-D10), which is a check on the CLI as
  // much as on the writer - this pins the writer itself, so a canonical-form
  // change fails in the unit suite rather than three jobs later.
  const std::filesystem::path path =
      std::filesystem::path(NSE_EXAMPLES_DIR) / "cask.nse";
  std::ifstream in(path, std::ios::binary);
  REQUIRE(in);
  std::ostringstream buffer;
  buffer << in.rdbuf();
  const std::string bytes = buffer.str();

  REQUIRE(write_scenario(read_scenario(bytes, path.string())) == bytes);
  REQUIRE(bytes.find('\r') == std::string::npos);
}

TEST_CASE("scenario I/O is locale independent", "[sim][scenario_io][committed]")
{
  // A GUI process can imbue a comma-decimal locale globally. Neither the
  // writer nor the reader may notice.
  struct CommaDecimal : std::numpunct<char>
  {
    char do_decimal_point() const override { return ','; }
    char do_thousands_sep() const override { return '.'; }
    std::string do_grouping() const override { return "\3"; }
  };
  const std::locale saved = std::locale::global(
      std::locale(std::locale::classic(), new CommaDecimal));

  std::string written;
  Scenario back;
  try
  {
    written = write_scenario(sample());
    back = read_scenario(written, "<memory>");
  }
  catch(...)
  {
    std::locale::global(saved);
    throw;
  }
  std::locale::global(saved);

  // Byte-identical to what the classic locale produces, and still parses.
  REQUIRE(written == write_scenario(sample()));
  REQUIRE(written.find(',') != std::string::npos); // list separators survive
  REQUIRE(back == sample());
}

TEST_CASE("the writer imbues the stream it is given, and puts it back",
          "[sim][scenario_io]")
{
  // The ostream overload enforces its own locale independence rather than
  // relying on every value happening to go through a locale-proof helper - and
  // it restores what the caller had, because imbuing someone else's stream and
  // walking away is a side effect nobody asked for.
  struct CommaDecimal : std::numpunct<char>
  {
    char do_decimal_point() const override { return ','; }
  };
  const std::locale comma(std::locale::classic(), new CommaDecimal);

  std::ostringstream out;
  out.imbue(comma);
  write_scenario(out, sample());

  CHECK(out.str() == write_scenario(sample()));
  // Decimal points are '.' and list separators are ', ', both in one line.
  CHECK_THAT(out.str(), Catch::Matchers::ContainsSubstring(
                            "position_cm = 1.5, -2.25, 0.125"));
  // The caller's locale survives the call.
  CHECK(std::use_facet<std::numpunct<char>>(out.getloc()).decimal_point() ==
        ',');
}

TEST_CASE("the writer puts the caller's locale back on the THROW path too",
          "[sim][scenario_io]")
{
  // Restoring only on the way out through the bottom would be a guard that
  // works right up to the first time it matters. The scenario below cannot be
  // written (R24 - an enum the format has no spelling for), so the writer
  // unwinds from the middle of the document.
  struct CommaDecimal : std::numpunct<char>
  {
    char do_decimal_point() const override { return ','; }
  };
  Scenario unwritable = sample();
  unwritable.source.species = static_cast<ParticleType>(7);

  std::ostringstream out;
  out.imbue(std::locale(std::locale::classic(), new CommaDecimal));
  CHECK_THROWS_AS(write_scenario(out, unwritable), std::invalid_argument);
  CHECK(std::use_facet<std::numpunct<char>>(out.getloc()).decimal_point() ==
        ',');
}

TEST_CASE("a scenario the writer refuses does not destroy the target file",
          "[sim][scenario_io]")
{
  // ofstream truncates on open, so serialising THEN opening is the difference
  // between a refusal and a refusal that empties the file it refused to
  // replace. The GUI's Save is the caller that makes this matter.
  const std::filesystem::path path =
      std::filesystem::temp_directory_path() /
      ("nse_write_refusal_" + std::to_string(::rand()) + ".nse");
  nse::sim::write_scenario_file(path, sample());
  const std::string before = [&] {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream buf;
    buf << in.rdbuf();
    return buf.str();
  }();
  REQUIRE(before == write_scenario(sample()));

  Scenario unwritable = sample();
  unwritable.source.species = static_cast<ParticleType>(9);
  CHECK_THROWS_AS(nse::sim::write_scenario_file(path, unwritable),
                  std::invalid_argument);

  const std::string after = [&] {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream buf;
    buf << in.rdbuf();
    return buf.str();
  }();
  CHECK(after == before);
  std::error_code ec;
  std::filesystem::remove(path, ec);
}

TEST_CASE("the reader tolerates one trailing CR per line",
          "[sim][scenario_io][committed]")
{
  // A file that has been through a Windows editor still loads; byte-exact
  // round-tripping is defined on LF files only (edge_cases).
  std::string crlf;
  for(char c : std::string(kMinimal))
  {
    if(c == '\n')
      crlf += '\r';
    crlf += c;
  }
  const Scenario from_crlf = read_scenario(crlf, "<crlf>");
  REQUIRE(from_crlf == read_scenario(kMinimal, "<lf>"));
  // Writing it back produces LF.
  REQUIRE(write_scenario(from_crlf).find('\r') == std::string::npos);
}

TEST_CASE("comments, blank lines and surrounding space are ignored",
          "[sim][scenario_io]")
{
  std::string text = "# leading comment\n\n";
  text += kMinimal;
  // Indentation and padding around '=' are trimmed; a '#' inside a value is
  // part of the value, not a comment.
  const std::size_t at = text.find("name = tiny");
  text = text.replace(at, std::string("name = tiny").size(),
                      "\t  name   =   tiny # not a comment  ");
  const Scenario s = read_scenario(text, "<memory>");
  REQUIRE(s.name == "tiny # not a comment");
}

// ===========================================================================
// Strictness: one case per rule, each pinning the line number
// ===========================================================================

TEST_CASE("S1: a non-ASCII byte is rejected with its line",
          "[sim][scenario_io]")
{
  const std::string text = tweak("name = tiny", "name = t\xc3\xa9st");
  expect_error(text, 4, "non-ASCII");
}

TEST_CASE("S2: a line that is not a comment, header or assignment",
          "[sim][scenario_io]")
{
  expect_error(tweak("name = tiny", "this is not an assignment"), 4,
               "expected 'key = value'");
  expect_error(tweak("[vr]", "[vr"), 43, "malformed section header");
}

TEST_CASE("S3: an unknown section", "[sim][scenario_io]")
{
  expect_error(tweak("[vr]", "[vrr]"), 43, "unknown section");
}

TEST_CASE("S4: an unknown key, and a key before any section",
          "[sim][scenario_io]")
{
  expect_error(tweak("roulette = false", "rouletteish = false"), 45,
               "unknown key 'rouletteish'");
  // A key between format_version and the first header has no section to
  // belong to.
  expect_error(tweak("[scenario]", "stray = 1\n\n[scenario]"), 3,
               "before any [section]");
}

TEST_CASE("S5: a duplicate scalar key names both lines", "[sim][scenario_io]")
{
  expect_error(tweak("seed = 1", "seed = 1\nseed = 2"), 6, "duplicate key");
}

TEST_CASE("S6: a repeated one-shot section", "[sim][scenario_io]")
{
  std::string text = kMinimal;
  text += "\n[vr]\nimplicit_capture = false\nroulette = false\n"
          "roulette_weight = 1\nroulette_survival = 1\nweight_cutoff = 0\n";
  expect_error(text, 68, "more than once");
}

TEST_CASE("S7: a missing required key", "[sim][scenario_io]")
{
  expect_error(tweak("histories = 1\n", ""), 3, "missing required key");
}

TEST_CASE("S8: malformed numbers, bools, enums, vectors and lists",
          "[sim][scenario_io]")
{
  expect_error(tweak("energy_MeV = 1", "energy_MeV = one"), 19,
               "expected a number");
  expect_error(tweak("neutrons = false", "neutrons = yes"), 29,
               "expected 'true' or 'false'");
  expect_error(tweak("species = photon", "species = muon"), 17,
               "expected one of");
  expect_error(tweak("position_cm = 0, 0, 0", "position_cm = 0, 0"), 23,
               "three comma-separated");
  expect_error(
      tweak("edges_MeV =\ndose_table =\n\n[tally.flux.neutron]",
            "edges_MeV = 1, two\ndose_table =\n\n[tally.flux.neutron]"),
      55, "expected a number");

  // `inf` is legal for exactly three keys; `nan` and `-inf` are legal nowhere.
  expect_error(tweak("energy_MeV = 1", "energy_MeV = inf"), 19,
               "legal only for");
  expect_error(tweak("electron_w_cut_MeV = inf", "electron_w_cut_MeV = nan"),
               32, "not a finite number");
  expect_error(tweak("electron_w_cut_MeV = inf", "electron_w_cut_MeV = -inf"),
               32, "not a finite number");
  // electron_s_max is the third, so `inf` parses there and -inf/nan still do
  // not. The reader's message lists all three, so a user who spells `inf` in
  // the wrong place is told where it IS legal.
  expect_error(tweak("electron_s_max = 0.3", "electron_s_max = -inf"), 37,
               "not a finite number");
  expect_error(tweak("electron_s_max = 0.3", "electron_s_max = nan"), 37,
               "not a finite number");
  REQUIRE(read_scenario(tweak("electron_s_max = 0.3", "electron_s_max = inf"),
                        "<m>")
              .physics.electrons.s_max ==
          std::numeric_limits<double>::infinity());
}

TEST_CASE("S8: a real's grammar is the format's, not the host's",
          "[sim][scenario_io][committed]")
{
  // The reader used to let `istringstream >> double` decide what a number
  // looks like, and num_get's grammar is NOT the same across standard
  // libraries: libc++'s accepts a C99 hex float, so `energy_MeV = 0x10` read
  // as 16 MeV on macOS and was refused on Linux - the same file meaning two
  // things. docs/scenario_format.md 1.1 states one grammar; this pins it.
  //
  // On a libstdc++ host these cases pass with or without the fix, because
  // libstdc++'s num_get happens to reject hex too. The mac CI leg is what
  // gives them teeth, which is the point: the assertion is portable, the
  // enforcement is the platform where the behaviour differed.
  for(const char *hex : {"0x10", "0X10", "0x1p3", "-0x1", "0xA"})
    expect_error(tweak("energy_MeV = 1", std::string("energy_MeV = ") + hex),
                 19, "expected a number");

  // Everything the documented grammar DOES admit, on every platform.
  for(const char *good :
      {"1", "1.", ".5", "+1", "-1", "1e3", "1E3", "1e+3", "1.5e-3", "0", "-0"})
    REQUIRE_NOTHROW(read_scenario(
        tweak("energy_MeV = 1", std::string("energy_MeV = ") + good), "<m>"));
  // ... and the near-misses it does not.
  for(const char *bad :
      {"1e", "1e+", "e5", ".", "-", "1 0", "1_000", "1.0abc", "1.2.3", "--1"})
    expect_error(tweak("energy_MeV = 1", std::string("energy_MeV = ") + bad),
                 19, "expected a number");
}

TEST_CASE("S8: a real too large for a double says so, and a subnormal loads",
          "[sim][scenario_io][committed]")
{
  // The RANGE half of the same seam. Which magnitudes the host stream refuses
  // is under-specified: libc++ forwards every strtod ERANGE as failbit, and
  // glibc and Darwin both set ERANGE for a SUBNORMAL result, so
  // `weight_cutoff = 1e-320` - a value validate() accepts and the writer emits
  // verbatim - was a hard error on macOS and a subnormal on Linux, breaking
  // section 5's round trip on one platform only. The reader decides now:
  // too large is a hard error, too small is the correctly rounded value.
  expect_error(tweak("energy_MeV = 1", "energy_MeV = 1e999"), 19,
               "too large for a double");
  expect_error(tweak("energy_MeV = 1", "energy_MeV = -1e999"), 19,
               "too large for a double");
  // A number, not a typo: the message may not say "expected a number".
  expect_error(tweak("energy_MeV = 1", "energy_MeV = 1e309"), 19,
               "too large for a double");
  // DBL_MAX itself is in range.
  REQUIRE(
      read_scenario(
          tweak("energy_MeV = 1", "energy_MeV = 1.7976931348623157e308"), "<m>")
          .source.energy_MeV == std::numeric_limits<double>::max());

  // WHICH side of the range a failed conversion was on is read off the TEXT,
  // not off the value the host's stream left behind (that is
  // numeric_limits::max() under one standard library and +-inf under another).
  // So the boundary has to survive every spelling that makes a magnitude hard
  // to read off - leading zeros, no integer part, an exponent no `long` holds.
  // These are host-independent and fail everywhere if that scan is wrong.
  for(const char *big : {"1.7976931348623159e308", "1e309", "0.00000001e320",
                         ".1e310", "000000001e309", "1e99999999999999999999"})
    expect_error(tweak("energy_MeV = 1", std::string("energy_MeV = ") + big),
                 19, "too large for a double");
  for(const char *fits :
      {"1e308", "17976931348623157e292", "0.00000001e316", ".1e309"})
    REQUIRE(
        read_scenario(
            tweak("energy_MeV = 1", std::string("energy_MeV = ") + fits), "<m>")
            .source.energy_MeV > 0.0);
  // A zero is a zero however large its exponent: the magnitude scan must not
  // mistake `0e999999` for something enormous.
  for(const char *zero : {"0e999999", "0.0e400"})
    REQUIRE(read_scenario(tweak("weight_cutoff = 1e-12",
                                std::string("weight_cutoff = ") + zero),
                          "<m>")
                .vr.weight_cutoff == 0.0);

  // Subnormals load, bit-exactly, on every platform.
  const double tiny = std::numeric_limits<double>::denorm_min();
  REQUIRE(read_scenario(tweak("weight_cutoff = 1e-12",
                              "weight_cutoff = 4.9406564584124654e-324"),
                        "<m>")
              .vr.weight_cutoff == tiny);
  REQUIRE(read_scenario(
              tweak("weight_cutoff = 1e-12", "weight_cutoff = 1e-320"), "<m>")
              .vr.weight_cutoff > 0.0);
}

TEST_CASE("S8: a real too small for a double is an error, not a silent zero",
          "[sim][scenario_io][committed]")
{
  // The small end mirrors the large one, and for the reason a file gives
  // itself: a scenario that means zero spells it `0`, so a number that comes
  // back as zero having been written as something else lost every digit it
  // had. There is no threshold to argue about here - the boundary is exactly
  // where the value stops existing.
  for(const char *gone :
      {"1e-999", "-1e-999", "1e-324", "0.00000000000000000001e-400",
       "1e-99999999999999999999"})
    expect_error(
        tweak("weight_cutoff = 1e-12", std::string("weight_cutoff = ") + gone),
        48, "too small for a double");

  // Ordinary rounding is untouched, and the boundary is exact: half the
  // smallest subnormal rounds UP to it and loads, one ulp less rounds to zero
  // and is refused. Both are host-independent, so unlike the hex and subnormal
  // arms above these fail everywhere if the rule is wrong.
  REQUIRE(read_scenario(tweak("weight_cutoff = 1e-12",
                              "weight_cutoff = 2.4703282292062328e-324"),
                        "<m>")
              .vr.weight_cutoff == std::numeric_limits<double>::denorm_min());
  expect_error(
      tweak("weight_cutoff = 1e-12", "weight_cutoff = 2.4703282292062327e-324"),
      48, "too small for a double");

  // A zero is a zero however it is spelled, and however large its exponent -
  // the rule is about losing digits, and a zero has none to lose.
  for(const char *zero : {"0", "0.0", "-0", "0e999999", "0.0e400"})
    REQUIRE(read_scenario(tweak("weight_cutoff = 1e-12",
                                std::string("weight_cutoff = ") + zero),
                          "<m>")
                .vr.weight_cutoff == 0.0);
}

TEST_CASE("S9: an integer that does not fit or carries a sign",
          "[sim][scenario_io]")
{
  expect_error(tweak("seed = 1", "seed = -1"), 5, "decimal integer");
  expect_error(tweak("seed = 1", "seed = 18446744073709551616"), 5,
               "does not fit");
  // The maximum u64 does fit.
  const Scenario s =
      read_scenario(tweak("seed = 1", "seed = 18446744073709551615"), "<m>");
  REQUIRE(s.seed == std::numeric_limits<std::uint64_t>::max());
}

TEST_CASE("S10: format_version must be present, first, and implemented",
          "[sim][scenario_io][committed]")
{
  // A file with no version line at all: the failure is reported against the
  // file, not a line.
  expect_error("# only a comment\n", 0, "no 'format_version'");
  expect_error(tweak("format_version = 1", "name = early"), 1,
               "must be 'format_version = 1'");
  // Dropping the line leaves the first SECTION as the first non-comment line,
  // which is the same rule seen from the other side.
  expect_error(tweak("format_version = 1\n", ""), 2,
               "must be the first non-comment line");
  // The message quotes the version it got and the one it implements, so the
  // first real break cannot be argued about later (O8).
  expect_error(tweak("format_version = 1", "format_version = 2"), 1,
               "unsupported format_version 2");
  expect_error(tweak("format_version = 1", "[scenario]"), 1,
               "first non-comment line");
}

TEST_CASE("S11: a missing required section, and no shells at all",
          "[sim][scenario_io]")
{
  expect_error(tweak("[vr]\nimplicit_capture = false\nroulette = false\n"
                     "roulette_weight = 0.0001\nroulette_survival = 0.25\n"
                     "weight_cutoff = 1e-12\n\n",
                     ""),
               0, "missing required section [vr]");
  expect_error(tweak("[shell]\nlabel = only\nmaterial = Water\n"
                     "outer_radius_cm = 1\nhalf_height_cm = 1\n"
                     "importance = 1\n\n",
                     ""),
               0, "at least one [shell]");
}

TEST_CASE("S12: [shell.material] must immediately follow a [shell]",
          "[sim][scenario_io]")
{
  std::string text = kMinimal;
  text +=
      "\n[shell.material]\nname = orphan\nfraction_kind = atom\n"
      "elements = 1\nfractions = 1\ndensity_g_cm3 = 1\nthermal_law = none\n";
  expect_error(text, 68, "immediately follow");
}

TEST_CASE("S13: a shell names exactly one material form", "[sim][scenario_io]")
{
  // Both forms at once.
  const std::string both = tweak(
      "importance = 1\n", "importance = 1\n\n[shell.material]\nname = mix\n"
                          "fraction_kind = atom\nelements = 1\nfractions = 1\n"
                          "density_g_cm3 = 1\nthermal_law = none\n");
  expect_error(both, 15, "AND carries an inline");

  // Neither form.
  expect_error(tweak("material = Water\n", ""), 8, "neither a 'material' key");

  // An EMPTY `material` is neither form too, and it must say so where it is
  // typed. The value model spells "inline" as an empty preset name, so without
  // this rule the shell silently becomes an inline material the user never
  // wrote and validate() reports three problems about a section that is not in
  // the file.
  expect_error(tweak("material = Water", "material ="), 10, "cannot be empty");
}

TEST_CASE("inline material: elements and fractions must be parallel",
          "[sim][scenario_io]")
{
  const std::string text = tweak("material = Water\n",
                                 "") // drop the preset...
      ;
  const std::string with_inline = [&] {
    std::string t = text;
    const std::size_t at = t.find("importance = 1\n");
    return t.replace(at, std::string("importance = 1\n").size(),
                     "importance = 1\n\n[shell.material]\nname = mix\n"
                     "fraction_kind = atom\nelements = 1, 8\n"
                     "fractions = 2\ndensity_g_cm3 = 1\n"
                     "thermal_law = none\n");
  }();
  expect_error(with_inline, 18, "'elements' has 2");
}

TEST_CASE("the writer emits both material forms and the reader takes them back",
          "[sim][scenario_io]")
{
  const std::string canonical = write_scenario(sample());
  // Shell 0 names a preset and carries no inline section; shell 1 is inline
  // and carries no `material` key.
  CHECK_THAT(canonical, Catch::Matchers::ContainsSubstring("material = Air"));
  CHECK_THAT(canonical, Catch::Matchers::ContainsSubstring("[shell.material]"));
  CHECK_THAT(canonical, Catch::Matchers::ContainsSubstring("name = Odd mix"));
  CHECK_THAT(canonical,
             Catch::Matchers::ContainsSubstring("thermal_law = h_in_h2o"));
  CHECK_THAT(canonical, Catch::Matchers::ContainsSubstring("elements = 1, 8"));

  const Scenario back = read_scenario(canonical, "<memory>");
  CHECK(back.shells[0].material.preset == "Air");
  CHECK(back.shells[1].material.preset.empty());
  CHECK(back.shells[1].material.inline_spec.name == "Odd mix");
}

TEST_CASE("a missing scenario file is a syntax error with line 0",
          "[sim][scenario_io]")
{
  REQUIRE_THROWS_AS(nse::sim::read_scenario_file("no/such/file.nse"),
                    ScenarioSyntaxError);
}

TEST_CASE("a directory is refused as a directory", "[sim][scenario_io]")
{
  // A directory OPENS on POSIX and reads as nothing, so it used to arrive at
  // the parser as an empty document and come back "no 'format_version' line;
  // this is not a scenario file" - true, and not what the user needs told.
  // "." is a directory on every platform the suite runs on and needs no
  // fixture written to disk.
  try
  {
    nse::sim::read_scenario_file(".");
    FAIL("expected a ScenarioSyntaxError");
  }
  catch(const ScenarioSyntaxError &ex)
  {
    INFO("message: " << ex.what());
    CHECK(ex.line() == 0);
    CHECK_THAT(ex.detail(),
               Catch::Matchers::ContainsSubstring("is a directory"));
  }
}

// ===========================================================================
// [tally.mesh] (stage G3c): the optional section, and the additive promise
// ===========================================================================

TEST_CASE("[tally.mesh] is optional on read: a file without it still loads",
          "[sim][scenario_io][mesh]")
{
  // THE ADDITIVE PROMISE, driven rather than asserted in prose
  // (docs/scenario_format.md 6). kMinimal has no [tally.mesh] and MUST NOT
  // GAIN ONE - it is this fixture precisely because it is a version-1 file
  // written before the section existed.
  REQUIRE(std::string(kMinimal).find("[tally.mesh]") == std::string::npos);

  const Scenario back = read_scenario(kMinimal, "<memory>");
  const nse::sim::MeshTallySpec &m = back.tallies.mesh;
  CHECK_FALSE(m.enabled);
  CHECK(m.species == nse::sim::MeshSpecies::any);
  CHECK(m.mode == nse::tally::MeshMode::ResponseWeighted);
  CHECK(m.nx == 1);
  CHECK(m.ny == 1);
  CHECK(m.nz == 1);
  CHECK(m.edges_MeV.empty());
  CHECK(m.dose_table.empty());
  CHECK(m.max_accumulators == nse::tally::kDefaultMeshAccumulatorCap);
  // Whole-struct, so a field added later without a default here is caught by
  // this case rather than by the first run that reads it.
  CHECK(m == nse::sim::MeshTallySpec{});
}

TEST_CASE("[tally.mesh] is written ALWAYS, after the flux sections",
          "[sim][scenario_io][mesh]")
{
  // Always, because a section that appeared only when the mesh was on would be
  // a file whose SHAPE depends on a switch - which is what section 5 exists to
  // rule out, and what every consumer downstream would then have to
  // special-case.
  //
  // IT USED TO BE THE TAIL OF THE FILE, and this case used to say so
  // ("[tally.mesh] is written ALWAYS, and last", with nothing after it but its
  // own keys). G4d T10 made that false ON PURPOSE: `[tracks]` is appended after
  // it, which is what keeps the writer's change to every committed file a pure
  // append. What the mesh still owes is its POSITION RELATIVE TO WHAT CAME
  // BEFORE IT, which is what a pure append means and is what is checked here;
  // that it is now followed by exactly one section, and which, is the
  // `[tracks]` case's to say.
  Scenario off = sample();
  off.tallies.mesh = nse::sim::MeshTallySpec{};
  const std::string text = write_scenario(off);
  REQUIRE_THAT(text, Catch::Matchers::ContainsSubstring("[tally.mesh]"));
  REQUIRE_THAT(text, Catch::Matchers::ContainsSubstring("enabled = false"));
  CHECK(text.find("[tally.mesh]") > text.find("[tally.flux.electron]"));
  CHECK(text.find("[tally.mesh]") < text.find("[tracks]"));

  // And a defaulted section survives the trip, so `nse_cli print` on a file
  // that never had one is idempotent from the second write on.
  CHECK(read_scenario(text, "<memory>").tallies.mesh ==
        nse::sim::MeshTallySpec{});
  CHECK(write_scenario(read_scenario(text, "<memory>")) == text);
}

TEST_CASE("[tally.mesh] round-trips every key", "[sim][scenario_io][mesh]")
{
  const std::string text = write_scenario(sample());
  CHECK_THAT(text, Catch::Matchers::ContainsSubstring("species = neutron"));
  CHECK_THAT(text, Catch::Matchers::ContainsSubstring("mode = energy_binned"));
  CHECK_THAT(text, Catch::Matchers::ContainsSubstring("nx = 2"));
  CHECK_THAT(text, Catch::Matchers::ContainsSubstring("ny = 3"));
  CHECK_THAT(text, Catch::Matchers::ContainsSubstring("nz = 4"));
  CHECK_THAT(text,
             Catch::Matchers::ContainsSubstring("max_accumulators = 4096"));

  const nse::sim::MeshTallySpec &back =
      read_scenario(text, "<memory>").tallies.mesh;
  CHECK(back == sample().tallies.mesh);
  // The bit-exact claim, stated for the one list this section carries.
  CHECK(back.edges_MeV[1] == 1.0 / 3.0);
}

TEST_CASE("[tally.mesh] is complete when present", "[sim][scenario_io][mesh]")
{
  // OPTIONAL ON READ, COMPLETE WHEN PRESENT. The asymmetry is the whole of the
  // additive promise; a half-specified mesh would be a second, weaker shape of
  // the format for no gain, so a section that IS there is held to the same
  // "every key required" rule as the rest of the file.
  const std::string base = write_scenario(sample());
  const std::size_t at = base.find("nz = 4\n");
  REQUIRE(at != std::string::npos);
  std::string missing = base;
  missing.erase(at, std::string("nz = 4\n").size());
  try
  {
    read_scenario(missing, "<memory>");
    FAIL("expected a ScenarioSyntaxError");
  }
  catch(const ScenarioSyntaxError &ex)
  {
    CHECK_THAT(ex.detail(),
               Catch::Matchers::ContainsSubstring("missing required key 'nz'"));
  }

  // S4 and S6 reach it like any other section: an unknown key, and a repeat.
  std::string unknown = base;
  unknown.replace(unknown.find("nz = 4"), 6, "nzz = 4");
  try
  {
    read_scenario(unknown, "<memory>");
    FAIL("expected a ScenarioSyntaxError");
  }
  catch(const ScenarioSyntaxError &ex)
  {
    CHECK_THAT(ex.detail(),
               Catch::Matchers::ContainsSubstring("unknown key 'nzz'"));
  }

  try
  {
    read_scenario(base + "\n[tally.mesh]\n", "<memory>");
    FAIL("expected a ScenarioSyntaxError");
  }
  catch(const ScenarioSyntaxError &ex)
  {
    CHECK_THAT(ex.detail(),
               Catch::Matchers::ContainsSubstring("appears more than once"));
  }
}

TEST_CASE("[tally.mesh]'s enums list what they accept",
          "[sim][scenario_io][mesh]")
{
  const std::string base = write_scenario(sample());
  std::string bad_species = base;
  bad_species.replace(bad_species.find("species = neutron\nmode"), 17,
                      "species = muon   ");
  try
  {
    read_scenario(bad_species, "<memory>");
    FAIL("expected a ScenarioSyntaxError");
  }
  catch(const ScenarioSyntaxError &ex)
  {
    CHECK_THAT(ex.detail(), Catch::Matchers::ContainsSubstring(
                                "any, photon, neutron, electron"));
  }

  std::string bad_mode = base;
  bad_mode.replace(bad_mode.find("mode = energy_binned"), 20,
                   "mode = dose_weighted");
  try
  {
    read_scenario(bad_mode, "<memory>");
    FAIL("expected a ScenarioSyntaxError");
  }
  catch(const ScenarioSyntaxError &ex)
  {
    CHECK_THAT(ex.detail(), Catch::Matchers::ContainsSubstring(
                                "response_weighted, energy_binned"));
  }
}

// ===========================================================================
// [tracks] (stage G4d): the second optional section, and the tail of the file
// ===========================================================================

TEST_CASE("[tracks] is optional on read: a file without it still loads",
          "[sim][scenario_io][tracks]")
{
  // THE ADDITIVE PROMISE AGAIN, and kMinimal is the fixture that carries it for
  // both optional sections at once (docs/scenario_format.md 6): it is a
  // version-1 file written before either existed, so it MUST NOT GAIN EITHER.
  REQUIRE(std::string(kMinimal).find("[tracks]") == std::string::npos);

  const Scenario back = read_scenario(kMinimal, "<memory>");
  const nse::sim::TrackSpec &t = back.tracks;
  CHECK_FALSE(t.enabled);
  CHECK(t.caps.max_histories == nse::transport::TrackCaps{}.max_histories);
  CHECK(t.caps.max_vertices_per_track ==
        nse::transport::TrackCaps{}.max_vertices_per_track);
  CHECK(t.caps.max_vertices == nse::transport::TrackCaps{}.max_vertices);
  // Whole-struct, so a cap added to TrackCaps without a default here is caught
  // by this case rather than by the first run that reads it.
  CHECK(t == nse::sim::TrackSpec{});
}

TEST_CASE("[tracks] is written ALWAYS, and is now the tail of the file",
          "[sim][scenario_io][tracks]")
{
  // Always, for [tally.mesh]'s reason unchanged: a section that appeared only
  // when recording was on would be a file whose SHAPE depends on a switch.
  // LAST is the half that moved - the mesh held this position until T10, and
  // handing it over is what makes the writer's change to every committed file
  // an append rather than an insertion into the tail.
  Scenario off = sample();
  off.tracks = nse::sim::TrackSpec{};
  const std::string text = write_scenario(off);
  REQUIRE_THAT(text, Catch::Matchers::ContainsSubstring("[tracks]"));
  CHECK(text.find("[tracks]") > text.find("[tally.mesh]"));
  // Nothing after it but its own keys: it is the tail of the file.
  CHECK(text.find('[', text.find("[tracks]") + 1) == std::string::npos);

  // `enabled` is the FIRST key it writes, and that is not cosmetic: the
  // tracks-ON process fixture is derived at configure time by an asserted
  // string(REPLACE) over exactly this literal, so the coupling is pinned from
  // this side too rather than living only in a CMake substitution.
  CHECK_THAT(text,
             Catch::Matchers::ContainsSubstring("[tracks]\nenabled = false"));

  // And a defaulted section survives the trip, so `nse_cli print` on a file
  // that never had one is idempotent from the second write on.
  CHECK(read_scenario(text, "<memory>").tracks == nse::sim::TrackSpec{});
  CHECK(write_scenario(read_scenario(text, "<memory>")) == text);
}

TEST_CASE("[tracks] round-trips every key", "[sim][scenario_io][tracks]")
{
  const std::string text = write_scenario(sample());
  CHECK_THAT(text, Catch::Matchers::ContainsSubstring("enabled = true"));
  CHECK_THAT(text, Catch::Matchers::ContainsSubstring("max_histories = 3"));
  CHECK_THAT(text,
             Catch::Matchers::ContainsSubstring("max_vertices_per_track = 5"));
  CHECK_THAT(text, Catch::Matchers::ContainsSubstring("max_vertices = 7"));

  const nse::sim::TrackSpec &back = read_scenario(text, "<memory>").tracks;
  CHECK(back == sample().tracks);
  // Named one by one as well as by value, because the three caps are the one
  // place in this section where a transposition is both easy and silent.
  CHECK(back.caps.max_histories == 3);
  CHECK(back.caps.max_vertices_per_track == 5);
  CHECK(back.caps.max_vertices == 7);
}

TEST_CASE("[tracks] is complete when present", "[sim][scenario_io][tracks]")
{
  // OPTIONAL ON READ, COMPLETE WHEN PRESENT - the asymmetry the mesh case
  // states, driven for the second section that has it.
  const std::string base = write_scenario(sample());
  const std::size_t at = base.find("max_vertices_per_track = 5\n");
  REQUIRE(at != std::string::npos);
  std::string missing = base;
  missing.erase(at, std::string("max_vertices_per_track = 5\n").size());
  try
  {
    read_scenario(missing, "<memory>");
    FAIL("expected a ScenarioSyntaxError");
  }
  catch(const ScenarioSyntaxError &ex)
  {
    CHECK_THAT(ex.detail(),
               Catch::Matchers::ContainsSubstring(
                   "missing required key 'max_vertices_per_track'"));
  }

  // S4 and S6 reach it like any other section: an unknown key, and a repeat.
  std::string unknown = base;
  unknown.replace(unknown.find("max_vertices = 7"), 12, "max_vertexes");
  try
  {
    read_scenario(unknown, "<memory>");
    FAIL("expected a ScenarioSyntaxError");
  }
  catch(const ScenarioSyntaxError &ex)
  {
    CHECK_THAT(ex.detail(), Catch::Matchers::ContainsSubstring(
                                "unknown key 'max_vertexes'"));
  }

  try
  {
    read_scenario(base + "\n[tracks]\n", "<memory>");
    FAIL("expected a ScenarioSyntaxError");
  }
  catch(const ScenarioSyntaxError &ex)
  {
    CHECK_THAT(ex.detail(),
               Catch::Matchers::ContainsSubstring("appears more than once"));
  }
}

TEST_CASE("[tracks] caps are integers, and their RANGE is validate()'s",
          "[sim][scenario_io][tracks]")
{
  // The split this format keeps everywhere (docs/scenario_format.md 2): the
  // reader decides what is well FORMED and validate() what is meaningful. A
  // cap of 0 is a well-formed integer, so it parses - and R31 is what refuses
  // it. Stated from this side because the two halves are easy to confuse when
  // the same key has a rule in each.
  const std::string base = write_scenario(sample());
  std::string zero = base;
  zero.replace(zero.find("max_vertices = 7"), 16, "max_vertices = 0");
  const Scenario parsed = read_scenario(zero, "<memory>");
  CHECK(parsed.tracks.caps.max_vertices == 0);

  // What the reader DOES refuse is a value that is not an integer at all.
  std::string signed_value = base;
  signed_value.replace(signed_value.find("max_histories = 3"), 17,
                       "max_histories = -1");
  try
  {
    read_scenario(signed_value, "<memory>");
    FAIL("expected a ScenarioSyntaxError");
  }
  catch(const ScenarioSyntaxError &ex)
  {
    CHECK_THAT(ex.detail(), Catch::Matchers::ContainsSubstring(
                                "expected a decimal integer"));
  }
}
