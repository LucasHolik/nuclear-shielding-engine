// nse::sim::validate (Phase 9 G1-D6): one test per semantic rule.
//
// The rules are numbered R1-R31 in scenario_validate.cpp and their current
// statement is docs/scenario_format.md's key table; R15 was RETIRED by the G1
// review's P4 (the two rules that remain say the whole of what it said, and
// one half of it was wrong), so the numbering has a hole rather than being
// renumbered - a rule number in a findings log or a commit message has to keep
// meaning what it meant.
//
// validate() is pure, total and the ONLY semantic rule set - the GUI lists what
// it returns and compile() throws on the first message - so every rule gets its
// own case here. The pattern is: start from a scenario that validates clean,
// break exactly one thing, and require a message that names it.
//
// Syntax errors (unknown keys, line numbers) are the reader's business and are
// tested in test_scenario_io.cpp.

#include "nse/sim/scenario.hpp"

#include "nse/core/vec3.hpp"
#include "nse/data/data_set.hpp"
#include "nse/data/presets.hpp"
#include "nse/sim/run_setup.hpp"
#include "nse/sim/scenario_io.hpp"
#include "nse/tally/dose.hpp"
#include "nse/tally/dose_tables.hpp"
#include "nse/tally/mesh_tally.hpp"
#include "nse/transport/source.hpp"
#include "nse/transport/track_recorder.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <filesystem>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using nse::sim::CouplingMode;
using nse::sim::FluxTallySpec;
using nse::sim::Scenario;
using nse::sim::ShellSpec;
using nse::sim::SourceKind;
using nse::sim::SpectrumKind;
using nse::sim::transports_electrons;
using nse::sim::validate;
using nse::transport::ParticleType;

namespace
{

const nse::data::DataSet &repo_data()
{
  // One DataSet for the whole file: opening five mmaps per assertion would
  // dominate the runtime, and validate() only ever reads availability.
  static const nse::data::DataSet data{
      std::filesystem::path(NSE_TEST_DATA_DIR)};
  return data;
}

// A scratch data directory holding a CHOSEN SUBSET of the committed
// libraries, so a rule about "this file did not load" can be driven against a
// DataSet that really is missing one (test_data_set.cpp's ScratchDir, cut down
// to the two operations wanted here). Removed when the guard dies, so a failing
// REQUIRE leaves no litter.
class ScratchDataDir
{
public:
  explicit ScratchDataDir(const char *tag)
  {
    path_ =
        std::filesystem::temp_directory_path() /
        ("nse_scenario_" + std::string(tag) + "_" + std::to_string(::rand()));
    std::filesystem::create_directories(path_ / "processed");
  }
  ~ScratchDataDir()
  {
    std::error_code ec;
    std::filesystem::remove_all(path_, ec);
  }
  ScratchDataDir(const ScratchDataDir &) = delete;
  ScratchDataDir &operator=(const ScratchDataDir &) = delete;

  const std::filesystem::path &path() const { return path_; }
  void copy_from_repo(const char *name) const
  {
    std::filesystem::copy_file(
        std::filesystem::path(NSE_TEST_DATA_DIR) / "processed" / name,
        path_ / "processed" / name,
        std::filesystem::copy_options::overwrite_existing);
  }

private:
  std::filesystem::path path_;
};

// A small photon scenario that validates clean against the committed data:
// two shells, a point source at the origin, kerma, no neutrons, one flux
// tally folded to ambient dose.
Scenario clean()
{
  Scenario s;
  s.name = "test";
  s.seed = 12345;
  s.histories = 10;
  s.shells.push_back({"inner", {"Water", {}}, 10.0, 12.0, 1.0});
  s.shells.push_back({"outer", {"Lead", {}}, 20.0, 22.0, 2.0});
  s.source.kind = SourceKind::point_isotropic;
  s.source.species = ParticleType::photon;
  s.source.spectrum = SpectrumKind::mono;
  s.source.energy_MeV = 1.0;
  s.physics.photon_cascade = true;
  s.physics.coupling = CouplingMode::kerma;
  s.physics.neutrons = false;
  s.tallies.deposition = true;
  s.tallies.photon.enabled = true;
  s.tallies.photon.edges_MeV = {0.01, 0.1, 1.0, 10.0};
  s.tallies.photon.dose_table = "icru95_photon";
  return s;
}

// Does any message mention `needle`?
bool mentions(const std::vector<std::string> &problems,
              const std::string &needle)
{
  for(const std::string &p : problems)
    if(p.find(needle) != std::string::npos)
      return true;
  return false;
}

// Break one thing and require that validate() says so.
void expect_problem(const Scenario &s, const std::string &needle)
{
  const std::vector<std::string> problems = validate(s, repo_data());
  INFO("problems: " << [&] {
    std::string all;
    for(const std::string &p : problems)
      all += "\n  " + p;
    return all;
  }());
  REQUIRE_FALSE(problems.empty());
  REQUIRE(mentions(problems, needle));
}

} // namespace

TEST_CASE("validate: a well-formed scenario has no problems", "[sim][scenario]")
{
  const std::vector<std::string> problems = validate(clean(), repo_data());
  INFO(
      "problems: " << (problems.empty() ? std::string("<none>") : problems[0]));
  REQUIRE(problems.empty());
}

TEST_CASE("validate R1: name and history count", "[sim][scenario]")
{
  Scenario s = clean();
  s.name.clear();
  expect_problem(s, "name");

  s = clean();
  s.name = "tab\there";
  expect_problem(s, "ASCII");

  s = clean();
  s.histories = 0;
  expect_problem(s, "histories");
}

TEST_CASE("validate R2: at least one shell", "[sim][scenario]")
{
  Scenario s = clean();
  s.shells.clear();
  expect_problem(s, "at least one shell");
}

TEST_CASE("validate R3: radii and half heights increase strictly outward",
          "[sim][scenario]")
{
  Scenario s = clean();
  s.shells[1].outer_radius_cm = 10.0; // equal to shell 1's, not greater
  expect_problem(s, "outer radius");

  s = clean();
  s.shells[1].half_height_cm = 5.0;
  expect_problem(s, "half height");

  s = clean();
  s.shells[0].outer_radius_cm = 0.0;
  expect_problem(s, "greater than 0");

  s = clean();
  s.shells[0].half_height_cm = -1.0;
  expect_problem(s, "half height");
}

TEST_CASE("validate R23: every shell must have a usable volume",
          "[sim][scenario]")
{
  // R3's stated purpose is "so every shell has a positive volume", and strict
  // increase does not deliver it in binary64 at either end. Both ends are
  // probed from BOTH sides, and the thresholds are the arithmetic's, not
  // round numbers: pi*r^2*2h overflows just above r = 1e102, and underflows
  // through the denormal band into 0 below about r = 1e-108.
  Scenario s = clean();
  s.shells.resize(1);

  // UNDERFLOW, the innermost shell: its own volume rounds to zero. 6.3e-330
  // is below half of denorm_min, so this is 0 on every IEEE platform and
  // under flush-to-zero alike.
  s.shells[0].outer_radius_cm = 1e-110;
  s.shells[0].half_height_cm = 1e-110;
  s.source.position = {0.0, 0.0, 0.0};
  expect_problem(s, "has a volume of 0 cm^3");
  // ... and ten decades up the volume is 6.3e-300, a NORMAL double, so it is
  // accepted everywhere: the rule is "greater than 0", not "big enough to be
  // comfortable".
  s.shells[0].outer_radius_cm = 1e-100;
  s.shells[0].half_height_cm = 1e-100;
  REQUIRE(validate(s, repo_data()).empty());

  // Between those two lies the DENORMAL band, where whether the volume is 0
  // or 4.9e-324 is a property of the platform's flush-to-zero mode and not of
  // the scenario - so asserting an outcome here would pin the host rather
  // than the rule (R2's lesson, one layer down). What must hold either way is
  // that validate() and the run agree, since R23 asks shell_volumes() exactly
  // as compile() does.
  s.shells[0].outer_radius_cm = 1e-108;
  s.shells[0].half_height_cm = 1e-108;
  const bool has_volume = nse::sim::shell_volumes(s)[0] > 0.0;
  REQUIRE(validate(s, repo_data()).empty() == has_volume);

  // OVERFLOW: pi*r^2*2h is +inf.
  s.shells[0].outer_radius_cm = 1e103;
  s.shells[0].half_height_cm = 1e103;
  expect_problem(s, "past what pi*r^2*2h can represent");
  // ... and one decade down it is enormous but finite, so it is accepted.
  s.shells[0].outer_radius_cm = 1e102;
  s.shells[0].half_height_cm = 1e102;
  REQUIRE(validate(s, repo_data()).empty());

  // The DIFFERENCE arm: two shells that R3 is happy with - strictly
  // increasing in both dimensions - whose volumes are denormal and one ULP
  // apart, so the outer shell has no volume left. R3 alone cannot see this.
  const double r = 5e-108;
  const double up = std::numeric_limits<double>::infinity();
  Scenario d = clean();
  d.shells[0] = {"inner", {"Water", {}}, r, r, 1.0};
  d.shells[1] = {
      "outer", {"Lead", {}}, std::nextafter(r, up), std::nextafter(r, up), 1.0};
  d.source.position = {0.0, 0.0, 0.0};
  REQUIRE(d.shells[1].outer_radius_cm > d.shells[0].outer_radius_cm);
  REQUIRE(d.shells[1].half_height_cm > d.shells[0].half_height_cm);
  const std::vector<std::string> problems = validate(d, repo_data());
  REQUIRE(mentions(problems, "shell 2: has a volume of 0 cm^3"));
  REQUIRE(mentions(problems, "too close to shell 1's"));

  // A geometry R3 already refused earns ONE message, not a derived second
  // one about the volume it cannot have.
  Scenario bad = clean();
  bad.shells[0].outer_radius_cm = std::numeric_limits<double>::quiet_NaN();
  REQUIRE_FALSE(mentions(validate(bad, repo_data()), "volume"));

  // And the ordinary case is untouched.
  REQUIRE(validate(clean(), repo_data()).empty());
}

TEST_CASE("validate R4: every shell importance is positive", "[sim][scenario]")
{
  Scenario s = clean();
  s.shells[1].importance = 0.0;
  expect_problem(s, "importance");
  for(double importance : {1024.5, 1e12, 1.0 / 1024.5})
  {
    s = clean();
    for(auto &shell : s.shells)
      shell.importance = 1.0;
    s.shells[1].importance = importance;
    expect_problem(s, "supported factor");
  }
  // The bound is local. Many supported neighbouring jumps may span a much
  // larger overall ratio without any excessive allocation at a crossing.
  s = clean();
  s.shells.push_back({"third", {"Water", {}}, 30.0, 32.0, 1.0});
  double importance = 1.0;
  REQUIRE(s.shells.size() >= 3);
  for(auto &shell : s.shells)
  {
    shell.importance = importance;
    importance *= 1024.0;
  }
  REQUIRE(validate(s, repo_data()).empty());
}

TEST_CASE("validate R5: the material resolves", "[sim][scenario]")
{
  Scenario s = clean();
  s.shells[0].material.preset = "Unobtainium";
  expect_problem(s, "unknown preset material");

  // The inline form is validated on its own terms.
  s = clean();
  s.shells[0].material.preset.clear();
  s.shells[0].material.inline_spec = {"mix",
                                      nse::data::FractionKind::weight,
                                      {{1, 0.5}, {8, 0.5}},
                                      1.0,
                                      nse::data::neutron::ThermalLaw::none};
  REQUIRE(validate(s, repo_data()).empty());

  s.shells[0].material.inline_spec.fractions.clear();
  expect_problem(s, "no elements");

  s = clean();
  s.shells[0].material.preset.clear();
  s.shells[0].material.inline_spec = {"mix",
                                      nse::data::FractionKind::atom,
                                      {{0, 1.0}},
                                      1.0,
                                      nse::data::neutron::ThermalLaw::none};
  expect_problem(s, "Z = 0");

  s.shells[0].material.inline_spec.fractions = {{1, 1.0}, {1, 2.0}};
  expect_problem(s, "more than once");

  s.shells[0].material.inline_spec.fractions = {{1, -1.0}};
  expect_problem(s, "fraction");

  s.shells[0].material.inline_spec.fractions = {{1, 1.0}};
  s.shells[0].material.inline_spec.density_g_cm3 = 0.0;
  expect_problem(s, "density");
}

TEST_CASE("validate R5: inline fractions must sum to a finite value",
          "[sim][scenario]")
{
  // "Need not normalise" (docs/scenario_format.md 3.3) is only true because
  // Material normalises them, and BOTH factories divide every entry by the
  // sum - so the sum has a precondition the per-entry rules do not state.
  // Every entry below is finite, positive and writable; the sum is not.
  Scenario s = clean();
  s.shells[0].material.preset.clear();
  s.shells[0].material.inline_spec = {"overflow",
                                      nse::data::FractionKind::atom,
                                      {{1, 1e308}, {8, 1e308}},
                                      1.0,
                                      nse::data::neutron::ThermalLaw::none};
  expect_problem(s, "sum to");

  s.shells[0].material.inline_spec.kind = nse::data::FractionKind::weight;
  expect_problem(s, "sum to");

  // WHAT THE RULE PREVENTS, pinned rather than asserted in a comment: the
  // atom form divides 0 by 0 and hands back a Material whose number densities
  // are NaN - which is not an exception but a shell that behaves as vacuum,
  // and a run that reports numbers with error bars.
  s.shells[0].material.inline_spec.kind = nse::data::FractionKind::atom;
  const nse::data::Material poisoned =
      nse::data::make_material(s.shells[0].material.inline_spec);
  REQUIRE_FALSE(std::isfinite(poisoned.number_density(1)));

  // The boundary from the OTHER side: a sum that is merely enormous is fine,
  // and so is the ordinary un-normalised case the format promises.
  s.shells[0].material.inline_spec.fractions = {{1, 1e308}, {8, 1.0}};
  REQUIRE(validate(s, repo_data()).empty());
  s.shells[0].material.inline_spec.fractions = {{1, 2.0}, {8, 1.0}};
  REQUIRE(validate(s, repo_data()).empty());

  // A fraction that is itself bad is reported once, as itself - the sum rule
  // does not pile a second sentence on top of it.
  s.shells[0].material.inline_spec.fractions = {
      {1, std::numeric_limits<double>::infinity()}, {8, 1.0}};
  const std::vector<std::string> problems = validate(s, repo_data());
  REQUIRE(mentions(problems, "must be finite and greater than 0"));
  REQUIRE_FALSE(mentions(problems, "sum to"));
}

TEST_CASE("validate R6: the source sits inside the outermost shell",
          "[sim][scenario]")
{
  Scenario s = clean();
  s.source.position = {21.0, 0.0, 0.0}; // past the 20 cm outer radius
  expect_problem(s, "strictly inside");

  s = clean();
  s.source.position = {0.0, 0.0, 22.0}; // exactly on the end cap
  expect_problem(s, "strictly inside");

  s = clean();
  s.source.position = {0.0, 0.0, 21.9};
  REQUIRE(validate(s, repo_data()).empty());
}

TEST_CASE("validate R6: the containment test does not overflow",
          "[sim][scenario]")
{
  // rho was sqrt(x*x + y*y), whose squares overflow for |x| above ~1.3e154.
  // The coordinate below is finite and round-trips through a file, so "source
  // position is not finite" was a false statement about it.
  //
  // A geometry large enough to CONTAIN such a point is refused by R23 - x*x
  // and r*r overflow at the same 1.3e154, so an outer radius that could hold
  // this position has no finite volume. That is the honest outcome, and the
  // point of this arm is that the position is no longer among the reasons.
  Scenario s = clean();
  s.shells[0] = {"inner", {"Water", {}}, 1e299, 1e299, 1.0};
  s.shells[1] = {"outer", {"Lead", {}}, 1e300, 1e300, 1.0};
  s.source.position = {1e200, 0.0, 0.0};
  const std::vector<std::string> huge = validate(s, repo_data());
  REQUIRE_FALSE(huge.empty());
  REQUIRE(mentions(huge, "volume"));
  REQUIRE_FALSE(mentions(huge, "position"));

  // The same point in the ordinary 20 cm geometry is still refused - and now
  // for the true reason, in the words the rule of record uses.
  Scenario t = clean();
  t.source.position = {1e200, 0.0, 0.0};
  expect_problem(t, "strictly inside");
  REQUIRE_FALSE(mentions(validate(t, repo_data()), "not finite"));

  // Representability is unchanged: a non-finite COMPONENT is still exactly
  // what "source position is not finite" reports.
  t.source.position = {std::numeric_limits<double>::quiet_NaN(), 0.0, 0.0};
  expect_problem(t, "source position is not finite");

  // And the boundary the rule turns on is untouched: rho = 20 exactly, from
  // (12, 16), is not strictly inside a 20 cm radius.
  t.source.position = {12.0, 16.0, 0.0};
  expect_problem(t, "strictly inside");
  t.source.position = {std::nextafter(20.0, 0.0), 0.0, 0.0};
  REQUIRE(validate(t, repo_data()).empty());
}

TEST_CASE("validate R7: a pencil beam needs a direction", "[sim][scenario]")
{
  Scenario s = clean();
  s.source.kind = SourceKind::pencil_beam;
  s.source.direction = {0.0, 0.0, 0.0};
  expect_problem(s, "direction");

  // An isotropic source does not care.
  s.source.kind = SourceKind::point_isotropic;
  REQUIRE(validate(s, repo_data()).empty());
}

TEST_CASE("validate R8: mono energy and Watt parameters", "[sim][scenario]")
{
  Scenario s = clean();
  s.source.energy_MeV = 0.0;
  expect_problem(s, "source energy");

  // The Watt parameters are checked BEFORE WattSpectrumSource's own ctor
  // would throw, so the GUI never sees the exception.
  s = clean();
  s.source.spectrum = SpectrumKind::watt;
  s.source.watt_a_MeV = 0.0;
  expect_problem(s, "Watt parameter a");

  s = clean();
  s.source.spectrum = SpectrumKind::watt;
  s.source.watt_b_per_MeV = -1.0;
  expect_problem(s, "Watt parameter b");

  // b = 0 is ACCEPTED, and the boundary is probed rather than bracketed
  // (R13's rule). WattSpectrumSource demands b >= 0 while demanding a > 0 and
  // e_max > 0, and that asymmetry is deliberate: at b = 0 the closed-form draw
  // collapses to its Maxwellian term, which is a standard fission source. This
  // rule used to say `> 0` and refused it - a mirrored precondition one
  // comparison operator away from the engine's, failing closed.
  s = clean();
  s.source.spectrum = SpectrumKind::watt;
  s.source.watt_b_per_MeV = 0.0;
  REQUIRE(validate(s, repo_data()).empty());
  // ... and the engine really does accept what validate() now passes through.
  {
    const nse::transport::PointIsotropic inner(
        1.0, {0.0, 0.0, 0.0}, nse::transport::ParticleType::neutron);
    REQUIRE_NOTHROW(
        nse::transport::WattSpectrumSource(inner, 1.025, 0.0, 20.0));
  }

  s = clean();
  s.source.spectrum = SpectrumKind::watt;
  s.source.watt_e_max_MeV = 0.0;
  expect_problem(s, "e_max");

  s = clean();
  s.source.spectrum = SpectrumKind::watt;
  s.source.watt_a_MeV = 1e200;
  s.source.watt_b_per_MeV = 0.0;
  expect_problem(s, "Watt parameters overflow");
}

TEST_CASE("validate R8: the source doubles are checked whether or not this "
          "kind and spectrum consume them",
          "[sim][scenario][scenario_io]")
{
  // The canonical form emits EVERY source key always, so a value the run
  // ignores is still written - and a non-finite one is written as a token the
  // reader rejects, which breaks the reverse round trip for a scenario
  // validate() accepted (docs/scenario_format.md 5). Consumption and
  // representability are different questions, so the range checks do not sit
  // inside the branch that reads the value.
  const double inf = std::numeric_limits<double>::infinity();

  // energy_MeV is "read but unused" under watt - and still written.
  Scenario s = clean();
  s.source.spectrum = SpectrumKind::watt;
  s.source.energy_MeV = inf;
  expect_problem(s, "source energy");

  // ... and symmetrically, the Watt parameters under mono.
  s = clean();
  s.source.spectrum = SpectrumKind::mono;
  s.source.watt_a_MeV = inf;
  expect_problem(s, "Watt parameter a");

  s = clean();
  s.source.spectrum = SpectrumKind::mono;
  s.source.watt_b_per_MeV = inf;
  expect_problem(s, "Watt parameter b");

  s = clean();
  s.source.spectrum = SpectrumKind::mono;
  s.source.watt_e_max_MeV = -inf;
  expect_problem(s, "e_max");
}

TEST_CASE("validate R7: the source direction is finite for every source kind",
          "[sim][scenario][scenario_io]")
{
  const double inf = std::numeric_limits<double>::infinity();
  const double nan = std::numeric_limits<double>::quiet_NaN();

  // `direction` is unused by an isotropic source, and still written.
  Scenario s = clean();
  s.source.kind = SourceKind::point_isotropic;
  s.source.direction = {nan, 0.0, 1.0};
  expect_problem(s, "direction is not finite");

  // For a pencil beam, finiteness is checked BEFORE the non-zero rule:
  // norm2() of an infinite direction is +inf, which passes "> 0" while being
  // unwritable, so the order is what makes the rule bite.
  s = clean();
  s.source.kind = SourceKind::pencil_beam;
  s.source.direction = {inf, 0.0, 0.0};
  expect_problem(s, "direction is not finite");

  // A zero direction is finite, so an isotropic source still does not care -
  // the R7 rule is unchanged, not widened.
  s = clean();
  s.source.kind = SourceKind::point_isotropic;
  s.source.direction = {0.0, 0.0, 0.0};
  REQUIRE(validate(s, repo_data()).empty());
}

TEST_CASE("validate R7: a pencil beam direction must survive normalising",
          "[sim][scenario]")
{
  // PencilBeam normalises in its constructor, so the precondition is on the
  // LENGTH. norm2() > 0 - the rule that used to stand here - is not that
  // precondition at either end, and the overflow end is the dangerous one:
  // it fails SILENTLY rather than throwing.
  Scenario s = clean();
  s.source.kind = SourceKind::pencil_beam;
  s.source.direction = {1e200, 0.0, 0.0};
  expect_problem(s, "too large to normalise");

  // The engine's side of the same statement: this is what the run would have
  // been given - a primary with no direction at all.
  REQUIRE(nse::core::Vec3{1e200, 0.0, 0.0}.norm2() >
          0.0); // the old rule passed it
  const nse::core::Vec3 lost = nse::core::Vec3{1e200, 0.0, 0.0}.normalised();
  REQUIRE(lost == nse::core::Vec3{0.0, 0.0, 0.0});

  // The underflow end: a direction that is not zero but has no length left.
  s.source.direction = {1e-200, 0.0, 0.0};
  expect_problem(s, "zero length");
  REQUIRE_FALSE(std::isfinite(
      nse::core::Vec3{1e-200, 0.0, 0.0}.normalised().x)); // (inf, nan, nan)

  s.source.direction = {0.0, 0.0, 0.0};
  expect_problem(s, "zero length");

  // Both sides of the boundary: components far too small to square, whose
  // LENGTH is still an ordinary number, normalise perfectly and are accepted.
  s.source.direction = {1e-160, 1e-160, 1e-160};
  REQUIRE(nse::core::Vec3{1e-160, 1e-160, 1e-160}.normalised().x ==
          Catch::Approx(0.5773502691896258));
  REQUIRE(validate(s, repo_data()).empty());
  s.source.direction = {0.0, 0.0, 1.0};
  REQUIRE(validate(s, repo_data()).empty());

  // An isotropic source does not consume the direction, so the rule stays
  // where it belongs: representability only, exactly as before.
  s.source.kind = SourceKind::point_isotropic;
  s.source.direction = {1e200, 0.0, 0.0};
  REQUIRE(validate(s, repo_data()).empty());
}

TEST_CASE("validate R9: the source species needs its library",
          "[sim][scenario]")
{
  // A DataSet over a directory with nothing in it: every availability rule
  // fires, and each message quotes the per-file reason.
  const nse::data::DataSet empty{std::filesystem::path("does-not-exist")};

  Scenario s = clean();
  s.source.species = ParticleType::neutron;
  s.physics.neutrons = true;
  const std::vector<std::string> problems = validate(s, empty);
  REQUIRE(mentions(problems, "neutron.bin"));
  REQUIRE(mentions(problems, "photon.bin"));

  Scenario e = clean();
  e.source.species = ParticleType::electron;
  REQUIRE(mentions(validate(e, empty), "electron.bin"));
}

TEST_CASE("validate R10: transport cutoffs are positive", "[sim][scenario]")
{
  Scenario s = clean();
  s.physics.energy_cutoff_MeV = 0.0;
  expect_problem(s, "energy cutoff");

  s = clean();
  s.physics.production_cutoff_MeV = -1.0;
  expect_problem(s, "production cutoff");
}

TEST_CASE("validate R11: electron thresholds exceed the cutoff and need "
          "relaxation data",
          "[sim][scenario]")
{
  Scenario s = clean();
  s.physics.coupling = CouplingMode::coupled;
  s.physics.electrons.w_cut_MeV = 0.05;
  s.physics.electrons.k_cut_MeV = 0.05;
  REQUIRE(validate(s, repo_data()).empty());

  // Below the transport cutoff: the ElectronLoop's own precondition, said
  // first and in the user's terms.
  s.physics.energy_cutoff_MeV = 0.1;
  expect_problem(s, "w_cut");

  // Inert while the run is kerma with a neutral source - the switches are
  // not consumed, so the pairing is not asserted.
  Scenario k = clean();
  k.physics.electrons.w_cut_MeV = 1e-6; // below the 1e-3 cutoff
  REQUIRE(validate(k, repo_data()).empty());
}

TEST_CASE("validate R21: mu_cut splits the elastic channel only with MS on "
          "and the Goudsmit-Saunderson model",
          "[sim][scenario]")
{
  // compile() carries mu_cut in the MsConfig it hands bind_electron, and it
  // builds an MsConfig at all only when electron_ms is on - so mu_cut with MS
  // off configures nothing and the run silently behaves as if it were -1.
  Scenario s = clean();
  s.physics.coupling = CouplingMode::coupled;
  s.physics.electrons.mu_cut = 0.9;
  s.physics.electrons.ms = false;
  expect_problem(s, "mu_cut");

  // With MS on it is a live knob.
  s.physics.electrons.ms = true;
  REQUIRE(validate(s, repo_data()).empty());

  // The ElectronLoop's precondition is a conjunction of three, and this is
  // the second: a mixed-bound material run under the full-sphere Highland
  // model drops the large-angle tail, so the loop refuses it - mid-flight,
  // with a std::logic_error, after compile() reported success. Said here
  // instead, in the user's terms, which is R11/R12's whole point.
  s.physics.electrons.ms_model = nse::transport::MsModel::highland;
  expect_problem(s, "goudsmit_saunderson");

  // Highland is perfectly fine on its own - it is the SPLIT that needs GS.
  s.physics.electrons.mu_cut = -1.0;
  REQUIRE(validate(s, repo_data()).empty());

  s.physics.electrons.mu_cut = 0.9;
  s.physics.electrons.ms_model = nse::transport::MsModel::goudsmit_saunderson;
  REQUIRE(validate(s, repo_data()).empty());

  // -1 is the documented "off" and needs nothing.
  s = clean();
  s.physics.coupling = CouplingMode::coupled;
  s.physics.electrons.mu_cut = -1.0;
  s.physics.electrons.ms = false;
  REQUIRE(validate(s, repo_data()).empty());

  // Inert under kerma with a neutral source, like every other electron switch
  // (R12's precedent - the rule lives inside transports_electrons()).
  s = clean();
  s.physics.electrons.mu_cut = 0.9;
  s.physics.electrons.ms = false;
  REQUIRE(validate(s, repo_data()).empty());
}

TEST_CASE("validate R5: a shell carries exactly one material form",
          "[sim][scenario][scenario_io]")
{
  // The reader rejects a FILE that spells both (S13), but a Scenario built in
  // code can hold both, and the writer emits only the preset - so the inline
  // composition would vanish on save, silently. An editor that lets a user
  // compose a mixture and then pick a preset is exactly how that arises.
  Scenario s = clean();
  s.shells[0].material.preset = "Water";
  s.shells[0].material.inline_spec = {"leftover",
                                      nse::data::FractionKind::atom,
                                      {{1, 1.0}},
                                      1.0,
                                      nse::data::neutron::ThermalLaw::none};
  expect_problem(s, "exactly one material form");

  // Either form ALONE is fine: clearing the inline composition ...
  s.shells[0].material.inline_spec = {};
  REQUIRE(validate(s, repo_data()).empty());

  // ... or clearing the preset name, which is how a Scenario spells "inline".
  s.shells[0].material.inline_spec = {"leftover",
                                      nse::data::FractionKind::atom,
                                      {{1, 1.0}},
                                      1.0,
                                      nse::data::neutron::ThermalLaw::none};
  s.shells[0].material.preset.clear();
  REQUIRE(validate(s, repo_data()).empty());
}

TEST_CASE("validate R12: exact boundaries require multiple scattering",
          "[sim][scenario]")
{
  Scenario s = clean();
  s.physics.coupling = CouplingMode::coupled;
  s.physics.electrons.exact_boundaries = true;
  s.physics.electrons.ms = false;
  expect_problem(s, "exact_boundaries");

  s.physics.electrons.ms = true;
  REQUIRE(validate(s, repo_data()).empty());
}

TEST_CASE("validate R13: the electron step knobs stay in range",
          "[sim][scenario]")
{
  Scenario s = clean();
  s.physics.electrons.f_max = 0.0;
  expect_problem(s, "f_max");

  s = clean();
  s.physics.electrons.f_max = 1.5;
  expect_problem(s, "f_max");

  // The interval is OPEN at 1, exactly as the ElectronLoop constructor has it
  // ("must be in (0, 1)"). This is the value the rule used to admit and the
  // loop then rejected, so it belongs in the suite by name: probing 0 and 1.5
  // brackets the interval without ever touching the endpoint that was wrong.
  s = clean();
  s.physics.electrons.f_max = 1.0;
  expect_problem(s, "f_max");

  // Just inside is still clean, so the fix is a boundary move and not a
  // blanket tightening.
  s = clean();
  s.physics.electrons.f_max = 0.999;
  REQUIRE(validate(s, repo_data()).empty());

  s = clean();
  s.physics.electrons.s_max = 0.0;
  expect_problem(s, "s_max");

  s = clean();
  s.physics.electrons.s_max = -1.0;
  expect_problem(s, "s_max");

  // +inf is the THIRD key the format spells as `inf`: it is the engine's
  // documented "no step cap" mode (transport_loop.hpp), so validate() accepts
  // it and the file carries it. -inf and nan are neither a mode nor writable.
  s = clean();
  s.physics.electrons.s_max = std::numeric_limits<double>::infinity();
  REQUIRE(validate(s, repo_data()).empty());

  s = clean();
  s.physics.electrons.s_max = -std::numeric_limits<double>::infinity();
  expect_problem(s, "s_max");

  s = clean();
  s.physics.electrons.s_max = std::numeric_limits<double>::quiet_NaN();
  expect_problem(s, "s_max");

  s = clean();
  s.physics.electrons.mu_cut = 1.0; // the open end of [-1, 1)
  expect_problem(s, "mu_cut");

  s = clean();
  s.physics.electrons.mu_cut = -1.5;
  expect_problem(s, "mu_cut");

  // -1 is the documented "off" sentinel, not an out-of-range value.
  s = clean();
  s.physics.electrons.mu_cut = -1.0;
  REQUIRE(validate(s, repo_data()).empty());
}

TEST_CASE("validate R14: a declared thermal law needs the thermal library",
          "[sim][scenario]")
{
  // Borated resin declares H-in-CH2.
  Scenario s = clean();
  s.physics.neutrons = true;
  s.shells[0].material.preset = "Borated resin";
  REQUIRE(validate(s, repo_data()).empty());

  const nse::data::DataSet empty{std::filesystem::path("does-not-exist")};
  REQUIRE(mentions(validate(s, empty), "neutron_thermal.bin"));

  // With neutrons off the declared law is inert and never asked about.
  Scenario off = s;
  off.physics.neutrons = false;
  REQUIRE_FALSE(mentions(validate(off, empty), "neutron_thermal.bin"));
}

TEST_CASE("validate: relaxation data is a THRESHOLD question, not a coupling "
          "one",
          "[sim][scenario][committed]")
{
  // What used to be R15 said `coupling = coupled` needs electron.bin AND
  // relaxation.bin. Both halves were wrong, in opposite directions.
  //
  // THE FALSE REFUSAL. Relaxation data is read by the photoelectric cascade
  // (its own rule) and by the Class II hard-ionisation channel, which exists
  // only under RESTRICTED thresholds - at the default +inf, bind_electron
  // ignores relaxation and the hard-ionisation cross section is 0 everywhere,
  // so its null pointer is never dereferenced. A coupled run with the cascade
  // off therefore needs nothing from relaxation.bin, and refusing it made an
  // engine mode unreachable whenever that one file failed to load.
  ScratchDataDir partial("photon_electron");
  partial.copy_from_repo("photon.bin");
  partial.copy_from_repo("electron.bin");
  const nse::data::DataSet no_relaxation{partial.path()};
  REQUIRE(no_relaxation.has_photon());
  REQUIRE(no_relaxation.has_electron());
  REQUIRE_FALSE(no_relaxation.has_relaxation());

  Scenario s = clean();
  s.physics.coupling = CouplingMode::coupled;
  s.physics.photon_cascade = false;
  REQUIRE(validate(s, no_relaxation).empty());
  // Not just "validates": it BINDS and RUNS, which is the claim.
  REQUIRE_NOTHROW(nse::sim::compile(s, no_relaxation));

  // The rule that is genuinely there mirrors DataSet::bind's own availability
  // question (thresholds.restricted() && !relaxation_), and still fires.
  s.physics.electrons.w_cut_MeV = 0.01;
  REQUIRE(mentions(validate(s, no_relaxation), "relaxation.bin"));
  s.physics.electrons.w_cut_MeV = std::numeric_limits<double>::infinity();
  s.physics.electrons.k_cut_MeV = 0.01;
  REQUIRE(mentions(validate(s, no_relaxation), "relaxation.bin"));

  // The cascade is the other consumer, and its rule is independent of the
  // coupling.
  s.physics.electrons.k_cut_MeV = std::numeric_limits<double>::infinity();
  s.physics.photon_cascade = true;
  REQUIRE(mentions(validate(s, no_relaxation), "relaxation.bin"));

  // THE DUPLICATE. Every predicate that implies transports_electrons() -
  // coupled, an electron source, a positron source - used to add its own
  // sentence about electron.bin on top of the electron-transport rule's. One
  // missing file is one message.
  const nse::data::DataSet empty{std::filesystem::path("does-not-exist")};
  const auto electron_bin_messages = [&](const Scenario &scenario) {
    int n = 0;
    for(const std::string &p : validate(scenario, empty))
      if(p.find("electron.bin") != std::string::npos)
        ++n;
    return n;
  };
  Scenario coupled = clean();
  coupled.physics.coupling = CouplingMode::coupled;
  REQUIRE(electron_bin_messages(coupled) == 1);
  Scenario beta = clean();
  beta.source.species = ParticleType::electron;
  REQUIRE(electron_bin_messages(beta) == 1);
  Scenario positron = clean();
  positron.source.species = ParticleType::positron;
  REQUIRE(electron_bin_messages(positron) == 1);
  // ... and it is still SAID, which is the half that matters.
  REQUIRE(mentions(validate(coupled, empty), "electron.bin"));
}

TEST_CASE("validate R16: the variance-reduction knobs stay in range",
          "[sim][scenario]")
{
  Scenario s = clean();
  s.vr.roulette_weight = 0.0;
  expect_problem(s, "roulette weight");

  s = clean();
  s.vr.roulette_survival = 0.0;
  expect_problem(s, "survival");

  s = clean();
  s.vr.roulette_survival = 1.5;
  expect_problem(s, "survival");

  // The CLOSED end, probed from the ACCEPTING side. The two cases above
  // BRACKET the interval, which is exactly how a mirrored precondition drifts
  // unnoticed (R5's electron_f_max, R6's watt_b): neither of them touches 1.0,
  // so nothing would have failed if the rule tightened to (0, 1). It is the
  // endpoint transport_loop.hpp's WeightControl comment was reconciled against
  // (R6 moved the comment, not the rule, because p = 1 is inert - the particle
  // always survives with its weight unchanged - rather than invalid), and it
  // is what R22's refusal to accept roulette as a substitute for a weight
  // floor rests on. 0.999 is here too so this reads as a boundary rather than
  // a tightening.
  s = clean();
  s.vr.roulette = true;
  s.vr.roulette_survival = 1.0;
  REQUIRE(validate(s, repo_data()).empty());
  s.vr.roulette_survival = 0.999;
  REQUIRE(validate(s, repo_data()).empty());

  s = clean();
  s.vr.weight_cutoff = -1.0;
  expect_problem(s, "weight cutoff");
}

TEST_CASE("validate R22: implicit capture needs a weight floor",
          "[sim][scenario]")
{
  // Survival biasing shrinks the weight at every collision and never absorbs
  // the particle, so the weight floor is what ends the history. At 0 the
  // comparison never fires - not even once the weight has underflowed to
  // exactly zero - and a particle in a medium with a channel that does not
  // lower its energy (coherent scattering in lead) walks forever. Verified:
  // a SINGLE history of the two-shell scenario below does not finish.
  Scenario s = clean();
  s.vr.implicit_capture = true;
  s.vr.weight_cutoff = 0.0;
  expect_problem(s, "weight_cutoff must be greater than 0");

  // Any floor at all is enough - the rule is about zero, not about taste.
  s.vr.weight_cutoff = 1e-30;
  REQUIRE(validate(s, repo_data()).empty());

  // Roulette is deliberately NOT a substitute: it is a second switch that may
  // be off, and roulette_survival = 1 - which R16 permits - never kills.
  s.vr.weight_cutoff = 0.0;
  s.vr.roulette = true;
  s.vr.roulette_survival = 1.0;
  expect_problem(s, "weight_cutoff must be greater than 0");

  // Analog transport keeps weight 1, the floor never fires, and 0 is a
  // legitimate "no floor".
  s = clean();
  s.vr.implicit_capture = false;
  s.vr.weight_cutoff = 0.0;
  REQUIRE(validate(s, repo_data()).empty());

  // A negative floor is still R16's problem, not R22's, and only one message
  // fires so the user is not told two things about one field.
  s.vr.implicit_capture = true;
  s.vr.weight_cutoff = -1.0;
  const std::vector<std::string> problems = validate(s, repo_data());
  REQUIRE(problems.size() == 1);
  REQUIRE(mentions(problems, "weight cutoff is -1"));
}

TEST_CASE("validate R17: flux tally edges are at least two and ascending",
          "[sim][scenario]")
{
  Scenario s = clean();
  s.tallies.photon.edges_MeV = {1.0};
  expect_problem(s, "at least 2 energy edges");

  s = clean();
  s.tallies.photon.edges_MeV = {1.0, 0.5, 2.0};
  expect_problem(s, "is not above edge");

  s = clean();
  s.tallies.photon.edges_MeV = {0.0, 1.0};
  expect_problem(s, "greater than 0");

  // A disabled tally's GRID is not inspected: it carries no edges, or a grid
  // nothing will score into, and either is fine.
  s = clean();
  s.tallies.photon.enabled = false;
  s.tallies.photon.edges_MeV.clear();
  s.tallies.photon.dose_table.clear();
  REQUIRE(validate(s, repo_data()).empty());

  s = clean();
  s.tallies.photon.enabled = false;
  s.tallies.photon.edges_MeV = {5.0, 1.0}; // descending, and one edge
  s.tallies.photon.dose_table = "no_such_table";
  REQUIRE(validate(s, repo_data()).empty());
}

TEST_CASE("validate R17: a disabled flux tally is still WRITTEN, so it must be "
          "representable",
          "[sim][scenario][scenario_io]")
{
  // `enabled` scopes what a tally MEANS, never what a scenario file can carry:
  // the canonical form emits edges_MeV and dose_table always
  // (docs/scenario_format.md 3.4). The same rule as the source doubles - a
  // value the run ignores is still written, and a non-finite edge goes out as
  // a token the reader rejects. Skipping the whole tally when it is switched
  // off is how a disabled tally holding `inf` used to validate clean and then
  // save to a file that could never be loaded again.
  const double inf = std::numeric_limits<double>::infinity();
  const double nan = std::numeric_limits<double>::quiet_NaN();

  Scenario s = clean();
  s.tallies.electron.enabled = false;
  s.tallies.electron.edges_MeV = {1e-3, inf};
  expect_problem(s, "no scenario file can carry");

  s = clean();
  s.tallies.electron.enabled = false;
  s.tallies.electron.edges_MeV = {nan, 1.0};
  expect_problem(s, "no scenario file can carry");

  // ... and the same for an ENABLED tally, which must not lose the message to
  // the grid rules.
  s = clean();
  s.tallies.photon.edges_MeV = {0.01, inf};
  expect_problem(s, "no scenario file can carry");

  // A disabled tally's dose-table name is a text field like any other: it is
  // written verbatim and read back trimmed, so whitespace loses bytes and a
  // non-ASCII byte makes the file unreadable.
  s = clean();
  s.tallies.electron.enabled = false;
  s.tallies.electron.dose_table = "icru95_photon ";
  expect_problem(s, "whitespace");

  s = clean();
  s.tallies.electron.enabled = false;
  s.tallies.electron.dose_table = "caf\xc3\xa9";
  expect_problem(s, "printable ASCII");

  s = clean();
  s.tallies.electron.enabled = false;
  s.tallies.electron.dose_table = "a\nb";
  expect_problem(s, "printable ASCII");

  // An UNKNOWN but representable name on a disabled tally is not a problem:
  // nothing folds, and the file carries it back unchanged.
  s = clean();
  s.tallies.electron.enabled = false;
  s.tallies.electron.dose_table = "no_such_table";
  REQUIRE(validate(s, repo_data()).empty());
}

TEST_CASE("validate R18: a dose table exists and covers every bin",
          "[sim][scenario]")
{
  Scenario s = clean();
  s.tallies.photon.dose_table = "no_such_table";
  expect_problem(s, "unknown dose table");

  // The ICRU-95 photon table covers 0.01-50 MeV; a bin below that would make
  // fold_flux_to_dose throw after minutes of transport.
  s = clean();
  s.tallies.photon.edges_MeV = {1e-6, 1e-4, 1.0};
  expect_problem(s, "outside the coverage");

  // No table named means no folding, and then coverage is not a question.
  s = clean();
  s.tallies.photon.edges_MeV = {1e-6, 1e-4, 1.0};
  s.tallies.photon.dose_table.clear();
  REQUIRE(validate(s, repo_data()).empty());
}

// Added by the G1 review's P2 (dose tables), not by the phase that owns this
// file. It lives here rather than in tests/engine/tally/test_dose.cpp because
// it has to drive validate(), and clean() / repo_data() are here; moving it
// would mean a second scenario fixture, which is worse. P3 and P4 own the rest
// of the R1-R22 cases below and above it.
TEST_CASE("validate R18 and fold_flux_to_dose agree on coverage exactly",
          "[sim][scenario][tally]")
{
  // R18 exists for one reason: to stop fold_flux_to_dose throwing after
  // minutes of transport. That makes it a MIRRORED PRECONDITION, and a mirror
  // is only worth having if it is exact - a midpoint R18 accepts that the fold
  // then refuses is a defect in the pair, not in either half. So the two are
  // checked here as a biconditional over the same grids rather than rule by
  // rule, with the endpoints (which a bracketing test never touches) probed
  // from both sides.
  //
  // Both halves take the bin's geometric midpoint sqrt(lo*hi); R18 accepts the
  // closed interval [e_min, e_max] and FluxToDoseTable::coefficient accepts
  // the same. R18 is species-blind about the table NAME, so both catalogue
  // tables are driven through the photon tally, which isolates the rule.

  // Does validate() refuse this grid on coverage grounds?
  const auto coverage_refused = [](const std::vector<double> &edges,
                                   const std::string &table) {
    Scenario s = clean();
    s.tallies.photon.edges_MeV = edges;
    s.tallies.photon.dose_table = table;
    const std::vector<std::string> problems = validate(s, repo_data());
    // Nothing else about the grid may be wrong, or the biconditional below
    // would be comparing a coverage verdict against an unrelated refusal.
    for(const std::string &p : problems)
    {
      INFO("unexpected problem: " << p);
      REQUIRE(p.find("outside the coverage") != std::string::npos);
    }
    return !problems.empty();
  };

  // ... and does the fold actually throw on it?
  const auto fold_throws = [](const std::vector<double> &edges,
                              const nse::tally::FluxToDoseTable &t) {
    const std::vector<double> flux(edges.size() - 1, 1.0);
    try
    {
      nse::tally::fold_flux_to_dose(edges, flux, t);
      return false;
    }
    catch(const std::out_of_range &)
    {
      return true;
    }
  };

  for(std::string_view name : nse::tally::dose_table_names())
  {
    const nse::tally::FluxToDoseTable *t = nse::tally::find_dose_table(name);
    REQUIRE(t != nullptr);
    const std::string table(name);
    INFO("table " << table);

    for(const double endpoint : {t->e_min(), t->e_max()})
    {
      INFO("endpoint " << endpoint << " MeV");

      // A bin bracketing the endpoint geometrically. Halving and doubling are
      // exact in binary, and the midpoint lands bit-exactly ON the endpoint -
      // asserted, not assumed, so the case cannot quietly stop being the
      // boundary case it is named for.
      const std::vector<double> on = {endpoint * 0.5, endpoint * 2.0};
      REQUIRE(std::sqrt(on[0] * on[1]) == endpoint);
      REQUIRE_FALSE(coverage_refused(on, table));
      REQUIRE_FALSE(fold_throws(on, *t));

      // One ULP outside, found by walking the upper edge until the midpoint
      // leaves the interval - the tightest refusal there is, rather than a
      // comfortable one a drifted rule would still catch.
      const bool low = (endpoint == t->e_min());
      std::vector<double> off = on;
      int steps = 0;
      while(steps < 64)
      {
        const double mid = std::sqrt(off[0] * off[1]);
        if(low ? (mid < endpoint) : (mid > endpoint))
          break;
        off[1] = std::nextafter(
            off[1], low ? 0.0 : std::numeric_limits<double>::infinity());
        ++steps;
      }
      REQUIRE(steps < 64); // the walk terminated
      REQUIRE(steps > 0);  // ... and it actually moved off the endpoint
      REQUIRE(coverage_refused(off, table));
      REQUIRE(fold_throws(off, *t));
    }

    // The general property, over a spread of grids that straddle, sit inside
    // and sit wholly outside both tables' coverage.
    for(const double lo :
        {1e-12, 1e-9, 1e-6, 1e-3, 1e-2, 0.5, 1.0, 30.0, 50.0, 201.0, 400.0})
      for(const double span : {1.5, 10.0, 1e3, 1e6})
      {
        const std::vector<double> edges = {lo, lo * span, lo * span * span};
        INFO("grid lo " << lo << " span " << span);
        REQUIRE(coverage_refused(edges, table) == fold_throws(edges, *t));
      }
  }
}

TEST_CASE("validate R19: a neutron source with neutrons off is a contradiction",
          "[sim][scenario]")
{
  Scenario s = clean();
  s.source.species = ParticleType::neutron;
  s.physics.neutrons = false;
  expect_problem(s, "neutron transport is off");

  s.physics.neutrons = true;
  REQUIRE(validate(s, repo_data()).empty());
}

TEST_CASE("validate R20: no field carries a non-representable value",
          "[sim][scenario]")
{
  // Seeds and history counts are u64, so nothing there can be
  // unrepresentable; the doubles are where NaN and stray infinities get in.
  // The doubles a given kind/spectrum does NOT consume are the easy ones to
  // miss and have their own cases above (R7 direction, R8 source doubles).
  const double nan = std::numeric_limits<double>::quiet_NaN();
  const double inf = std::numeric_limits<double>::infinity();

  Scenario s = clean();
  s.shells[0].outer_radius_cm = nan;
  expect_problem(s, "outer radius");

  s = clean();
  s.source.energy_MeV = inf;
  expect_problem(s, "source energy");

  s = clean();
  s.vr.weight_cutoff = nan;
  expect_problem(s, "weight cutoff");

  // +inf IS the documented "off" state of the two electron cuts, and only
  // of those two.
  s = clean();
  s.physics.electrons.w_cut_MeV = inf;
  s.physics.electrons.k_cut_MeV = inf;
  REQUIRE(validate(s, repo_data()).empty());

  s.physics.electrons.w_cut_MeV = -inf;
  expect_problem(s, "w_cut");

  s = clean();
  s.physics.electrons.k_cut_MeV = nan;
  expect_problem(s, "k_cut");
}

TEST_CASE("validate R24: an enum value the format cannot spell is refused",
          "[sim][scenario][scenario_io]")
{
  // R20's question, one type-system layer down. The canonical form writes
  // every key, so an enum value the writer has no name for goes out as a token
  // no reader accepts - and nothing else here notices, because the rules that
  // read an enum only ever ask `== <a known value>`.
  //
  // The two enums driven here are the two whose out-of-set values are
  // WELL-DEFINED, which is what makes this reachable rather than theoretical:
  // ParticleType has a fixed underlying type (uint8_t), so all 256 values are
  // values of it, and ThermalLaw's three laws sit in a two-bit value range
  // that holds four. The other five enum fields get the same rule in
  // scenario_validate.cpp, but a test cannot construct one without undefined
  // behaviour, so none is written here; their rule earns its keep against the
  // day an enumerator is ADDED, where -Wswitch makes it a compile error.
  Scenario s = clean();
  s.source.species = static_cast<ParticleType>(4);
  expect_problem(s, "source species is not a value this build knows (4)");
  // ... and the writer refuses it too, rather than inventing a spelling.
  CHECK_THROWS_AS(nse::sim::write_scenario(s), std::invalid_argument);

  s = clean();
  s.shells[0].material.preset.clear();
  s.shells[0].material.inline_spec = {
      "mix",
      nse::data::FractionKind::atom,
      {{1, 1.0}},
      1.0,
      static_cast<nse::data::neutron::ThermalLaw>(3)};
  expect_problem(s, "inline material thermal law is not a value this build "
                    "knows (3)");
  CHECK_THROWS_AS(nse::sim::write_scenario(s), std::invalid_argument);

  // The invariant behind the rule, over every value those two fields can hold:
  // either validate() objects, or the scenario survives the round trip. This
  // is what keeps the rule and scenario_io.cpp's spelling tables from drifting
  // apart in either direction - including the direction no `switch` can catch,
  // a table row missing for an enumerator the rule accepts.
  // The accepted arms are COUNTED as well as checked: a loop whose body is
  // skipped every time passes just as quietly as one that works, and this one
  // would be skipped entirely if clean() ever stopped validating.
  int accepted = 0;
  for(int v = 0; v < 256; ++v)
  {
    Scenario probe = clean();
    probe.source.species = static_cast<ParticleType>(v);
    INFO("species = " << v);
    if(!validate(probe, repo_data()).empty())
      continue;
    ++accepted;
    REQUIRE(nse::sim::read_scenario(nse::sim::write_scenario(probe),
                                    "<memory>") == probe);
  }
  // photon, electron and positron: a neutron source with `neutrons = false` is
  // R19's contradiction, so it is the one spellable species clean() refuses.
  REQUIRE(accepted == 3);

  accepted = 0;
  for(int v = 0; v < 4; ++v)
  {
    Scenario probe = clean();
    probe.shells[0].material.preset.clear();
    probe.shells[0].material.inline_spec = {
        "mix",
        nse::data::FractionKind::atom,
        {{1, 1.0}},
        1.0,
        static_cast<nse::data::neutron::ThermalLaw>(v)};
    INFO("thermal_law = " << v);
    if(!validate(probe, repo_data()).empty())
      continue;
    ++accepted;
    REQUIRE(nse::sim::read_scenario(nse::sim::write_scenario(probe),
                                    "<memory>") == probe);
  }
  REQUIRE(accepted == 3); // the three laws, and not the fourth spelling
}

TEST_CASE("validate: a text field cannot carry surrounding whitespace",
          "[sim][scenario][scenario_io]")
{
  // Values are trimmed when read, so a field with a leading or trailing space
  // comes back SHORTER - which would break the reverse round-trip guarantee
  // (docs/scenario_format.md 5) silently, and, for the exact-match catalogues,
  // shows up as a baffling "unknown preset material 'Air'". Every text field
  // gets the rule.
  Scenario s = clean();
  s.name = "cask ";
  expect_problem(s, "whitespace");

  s = clean();
  s.shells[0].label = " inner";
  expect_problem(s, "whitespace");

  s = clean();
  s.shells[0].material.preset = "Water ";
  expect_problem(s, "whitespace");
  // ... and it says WHITESPACE, not "unknown preset material".
  REQUIRE_FALSE(mentions(validate(s, repo_data()), "unknown preset material"));

  s = clean();
  s.shells[0].material.preset.clear();
  s.shells[0].material.inline_spec = {" mix",
                                      nse::data::FractionKind::atom,
                                      {{1, 1.0}},
                                      1.0,
                                      nse::data::neutron::ThermalLaw::none};
  expect_problem(s, "whitespace");

  s = clean();
  s.tallies.photon.dose_table = "icru95_photon ";
  expect_problem(s, "whitespace");
  REQUIRE_FALSE(mentions(validate(s, repo_data()), "unknown dose table"));

  // Interior spaces are ordinary - "Borated resin" is a preset name.
  s = clean();
  s.shells[0].material.preset = "Borated resin";
  s.name = "storage cask";
  s.shells[0].label = "source cavity";
  REQUIRE(validate(s, repo_data()).empty());
}

TEST_CASE("validate reports every problem, not just the first",
          "[sim][scenario]")
{
  Scenario s = clean();
  s.name.clear();
  s.histories = 0;
  s.shells[1].importance = -1.0;
  s.vr.roulette_survival = 2.0;
  const std::vector<std::string> problems = validate(s, repo_data());
  REQUIRE(problems.size() >= 4);
}

TEST_CASE("transports_electrons is the one predicate", "[sim][scenario]")
{
  Scenario s = clean();
  REQUIRE_FALSE(transports_electrons(s));

  s.physics.coupling = CouplingMode::coupled;
  REQUIRE(transports_electrons(s));

  s = clean();
  s.source.species = ParticleType::electron;
  REQUIRE(transports_electrons(s));
  s.source.species = ParticleType::positron;
  REQUIRE(transports_electrons(s));
  s.source.species = ParticleType::neutron;
  REQUIRE_FALSE(transports_electrons(s));
}

TEST_CASE("Scenario compares by value", "[sim][scenario]")
{
  const Scenario a = clean();
  Scenario b = clean();
  REQUIRE(a == b);
  b.shells[1].outer_radius_cm = 20.5;
  REQUIRE_FALSE(a == b);
  b = a;
  b.tallies.photon.edges_MeV.push_back(20.0);
  REQUIRE_FALSE(a == b);
  b = a;
  b.physics.electrons.ms = true;
  REQUIRE_FALSE(a == b);
}

// ===========================================================================
// R25 - R30: the mesh tally (stage G3c)
// ===========================================================================

namespace
{

// clean(), plus a mesh that validates: a small response-weighted photon dose
// map inside the outer shell, with the edge grid its response steps over.
Scenario meshed()
{
  Scenario s = clean();
  nse::sim::MeshTallySpec &m = s.tallies.mesh;
  m.enabled = true;
  m.species = nse::sim::MeshSpecies::photon;
  m.mode = nse::tally::MeshMode::ResponseWeighted;
  m.lo_cm = {-10.0, -10.0, -10.0};
  m.hi_cm = {10.0, 10.0, 10.0};
  m.nx = 4;
  m.ny = 4;
  m.nz = 4;
  m.edges_MeV = {0.01, 0.1, 1.0, 10.0};
  m.dose_table = "icru95_photon";
  return s;
}

} // namespace

TEST_CASE("validate: a well-formed mesh tally has no problems",
          "[sim][scenario][mesh]")
{
  // Asserted rather than assumed, for the reason clean()'s own case is: every
  // case below breaks exactly one thing, and a fixture that had quietly
  // stopped validating would satisfy all of them without testing anything.
  const std::vector<std::string> problems = validate(meshed(), repo_data());
  INFO(
      "problems: " << (problems.empty() ? std::string("<none>") : problems[0]));
  REQUIRE(problems.empty());

  // The defaults are constructible ON PURPOSE (docs/scenario_format.md 3.9):
  // flipping `enabled` on an otherwise untouched section yields a mesh - a
  // useless one-voxel unit box, and a VALID one - rather than the refusal that
  // would greet the single edit a user is most likely to make by hand.
  Scenario s = clean();
  s.tallies.mesh.enabled = true;
  REQUIRE(validate(s, repo_data()).empty());
}

TEST_CASE("validate R25: the mesh box is finite and ordered",
          "[sim][scenario][mesh]")
{
  Scenario s = meshed();
  s.tallies.mesh.hi_cm.y = -10.0;
  expect_problem(s, "box high corner y");
  // NAMING THE AXIS is the whole argument for three scalar keys over one
  // triple: a rule that spoke about `counts[2]` would leave the reader to
  // work out which axis it meant.
  REQUIRE_FALSE(mentions(validate(s, repo_data()), "corner x"));

  s = meshed();
  s.tallies.mesh.hi_cm.z = s.tallies.mesh.lo_cm.z;
  expect_problem(s, "box high corner z");

  // Finiteness is REPRESENTABILITY, so it holds whether the mesh is on or off:
  // the canonical form writes lo_cm and hi_cm either way, and a non-finite
  // component goes out as a token the reader rejects.
  for(bool enabled : {true, false})
  {
    s = meshed();
    s.tallies.mesh.enabled = enabled;
    s.tallies.mesh.lo_cm.x = std::numeric_limits<double>::infinity();
    INFO("enabled = " << enabled);
    expect_problem(s, "box low corner x");
    CHECK_THROWS_AS(
        nse::sim::read_scenario(nse::sim::write_scenario(s), "<memory>"),
        nse::sim::ScenarioSyntaxError);
  }
}

TEST_CASE("validate R25: a box too small to divide is refused, not rounded",
          "[sim][scenario][mesh]")
{
  // MeshGrid computes each voxel edge as extent/count and refuses one that
  // underflowed to zero - a zero-volume voxel is the division by zero the
  // extent check exists to stop. The box below has a POSITIVE extent, so the
  // ordering rule above passes it; only the division catches it. Without this
  // rule a scenario validate() accepted throws out of compile().
  Scenario s = meshed();
  s.tallies.mesh.lo_cm = {0.0, 0.0, 0.0};
  s.tallies.mesh.hi_cm = {5e-324, 1.0, 1.0}; // one denormal wide
  s.tallies.mesh.nx = 4;
  expect_problem(s, "underflows to a zero-width voxel");
}

TEST_CASE("validate R25: a box too large to divide is refused, not scored",
          "[sim][scenario][mesh]")
{
  // THE OTHER END OF THE RULE ABOVE, and the one the finiteness check on the
  // CORNERS does not reach: both corners below are finite, hi > lo on every
  // axis, and the EXTENT still overflows to +inf, so every voxel edge is
  // infinite. Accepted, that is the silent failure - voxel_volume() is +inf,
  // so every voxel reports exactly 0.0 however much was scored into it, with a
  // real error bar beside the zero, and every voxel centre in the CSV is `inf`
  // so no row can be placed. MeshGrid refuses it; without the matching rule
  // here a scenario validate() accepted throws out of compile().
  const double big = std::numeric_limits<double>::max();
  for(int axis = 0; axis < 3; ++axis)
  {
    Scenario s = meshed();
    (axis == 0   ? s.tallies.mesh.lo_cm.x
     : axis == 1 ? s.tallies.mesh.lo_cm.y
                 : s.tallies.mesh.lo_cm.z) = -big;
    (axis == 0   ? s.tallies.mesh.hi_cm.x
     : axis == 1 ? s.tallies.mesh.hi_cm.y
                 : s.tallies.mesh.hi_cm.z) = big;
    INFO("axis = " << axis);
    expect_problem(s, "extent overflows to infinity");
  }

  // And the rule really is the DIVISION's, not the corners': bring the box
  // back inside the range its own arithmetic survives and the same two corner
  // KINDS are fine.
  Scenario ok = meshed();
  ok.tallies.mesh.lo_cm.x = -big / 1024.0;
  ok.tallies.mesh.hi_cm.x = big / 1024.0;
  REQUIRE(validate(ok, repo_data()).empty());
}

TEST_CASE("validate R25: a voxel whose VOLUME is not finite is refused too",
          "[sim][scenario][mesh]")
{
  // THE THIRD END OF THE SAME RULE, and the one the two above do not reach.
  // voxel_flux() divides by cell.x * cell.y * cell.z, so the number that has
  // to be a finite positive is the PRODUCT - and three edges that are each
  // finite and strictly positive can still multiply to +inf or to 0. Both
  // shapes below passed validate() before this clause existed, compiled, ran
  // to exit 0, and wrote a slice of nonsense:
  //
  //   * the 1e150 box overflowed the volume to +inf, so every voxel read
  //     exactly 0.0 however much was scored into it, beside a real error bar -
  //     a heatmap of zeros looks like a well-shielded cask;
  //   * the 1e-120 box underflowed it to 0, so every voxel read NaN, which
  //     propagates into whatever reads the CSV.
  //
  // Neither is the edge rule in disguise, which is what the two legal boxes at
  // the foot of this case establish: stretch ONE axis to the same place and
  // the product stays in range.
  Scenario s = meshed();
  s.tallies.mesh.lo_cm = {-1e150, -1e150, -1e150};
  s.tallies.mesh.hi_cm = {1e150, 1e150, 1e150};
  expect_problem(s, "whose volume is not a finite positive number");

  s = meshed();
  s.tallies.mesh.lo_cm = {0.0, 0.0, 0.0};
  s.tallies.mesh.hi_cm = {1e-120, 1e-120, 1e-120};
  expect_problem(s, "whose volume is not a finite positive number");

  Scenario wide = meshed();
  wide.tallies.mesh.lo_cm.x = -1e150;
  wide.tallies.mesh.hi_cm.x = 1e150;
  REQUIRE(validate(wide, repo_data()).empty());

  Scenario thin = meshed();
  thin.tallies.mesh.lo_cm.x = 0.0;
  thin.tallies.mesh.hi_cm.x = 1e-120;
  REQUIRE(validate(thin, repo_data()).empty());
}

TEST_CASE("validate R26: every voxel count is at least one",
          "[sim][scenario][mesh]")
{
  for(int axis = 0; axis < 3; ++axis)
  {
    Scenario s = meshed();
    (axis == 0   ? s.tallies.mesh.nx
     : axis == 1 ? s.tallies.mesh.ny
                 : s.tallies.mesh.nz) = 0;
    INFO("axis = " << axis);
    expect_problem(s, std::string("n") +
                          (axis == 0   ? "x"
                           : axis == 1 ? "y"
                                       : "z") +
                          " is 0");
  }

  // A disabled mesh is never constructed, so a zero count is only a semantic
  // problem - an `int` key cannot be unwritable the way a double can.
  Scenario off = meshed();
  off.tallies.mesh.enabled = false;
  off.tallies.mesh.nx = 0;
  REQUIRE(validate(off, repo_data()).empty());
}

TEST_CASE("validate R27: the accumulator budget, through the same arithmetic",
          "[sim][scenario][mesh]")
{
  // The cap is a KEY, so its own range is representability and holds either
  // way: a 0 in the file is wrong in the file.
  for(bool enabled : {true, false})
  {
    Scenario s = meshed();
    s.tallies.mesh.enabled = enabled;
    s.tallies.mesh.max_accumulators = 0;
    INFO("enabled = " << enabled);
    expect_problem(s, "max_accumulators is 0");
  }

  // 4 x 4 x 4 = 64 voxels, one accumulator each in mode A.
  Scenario s = meshed();
  s.tallies.mesh.max_accumulators = 64;
  REQUIRE(validate(s, repo_data()).empty());
  s.tallies.mesh.max_accumulators = 63;
  expect_problem(s, "64 accumulators");

  // MODE A HOLDS ONE ACCUMULATOR PER VOXEL HOWEVER MANY BINS ITS RESPONSE
  // STEPS OVER - the response is a weighting, not a dimension. Mode B on the
  // same grid and the same edges holds one per bin, so the identical file
  // costs three times as much with one key changed.
  s = meshed();
  s.tallies.mesh.mode = nse::tally::MeshMode::EnergyBinned;
  s.tallies.mesh.max_accumulators = 192; // 64 voxels x 3 bins
  REQUIRE(validate(s, repo_data()).empty());
  s.tallies.mesh.max_accumulators = 191;
  expect_problem(s, "192 accumulators");

  // The overflow arm, which is the reason this rule goes through MeshGrid's
  // and MeshTally::checked_size's OWN arithmetic rather than a paraphrase: a
  // product that wraps would be accepted by any rule written as a plain
  // multiply-and-compare.
  s = meshed();
  s.tallies.mesh.nx = static_cast<std::size_t>(1) << 30;
  s.tallies.mesh.ny = static_cast<std::size_t>(1) << 30;
  s.tallies.mesh.nz = static_cast<std::size_t>(1) << 30;
  expect_problem(s, "more than this machine can index");
}

TEST_CASE("validate R28: the edge grid, and which meshes need one",
          "[sim][scenario][mesh]")
{
  // MODE A WITH NO DOSE TABLE IS PLAIN TRACK-LENGTH FLUX and needs no edges at
  // all - the response is R = 1 everywhere. This is the arm that makes the
  // rule conditional rather than universal.
  Scenario s = meshed();
  s.tallies.mesh.dose_table.clear();
  s.tallies.mesh.edges_MeV.clear();
  REQUIRE(validate(s, repo_data()).empty());

  // A NAMED TABLE NEEDS EDGES EVEN IN MODE A, because the response is a step
  // function over bins (G3c-D2). This is the half of the rule that a reader of
  // "edges_MeV is mode B's" would get wrong, and getting it wrong means
  // MeshResponse::from_flux_to_dose throwing out of compile().
  s = meshed();
  s.tallies.mesh.edges_MeV.clear();
  expect_problem(s, "needs at least 2 energy edges");
  REQUIRE(mentions(validate(s, repo_data()), "step function"));

  // Mode B's bins ARE the edges, so it needs them whatever the table says.
  s = meshed();
  s.tallies.mesh.mode = nse::tally::MeshMode::EnergyBinned;
  s.tallies.mesh.dose_table.clear();
  s.tallies.mesh.edges_MeV = {1.0};
  expect_problem(s, "needs at least 2 energy edges");
  REQUIRE(mentions(validate(s, repo_data()), "energy_binned mesh's bins"));

  s = meshed();
  s.tallies.mesh.edges_MeV = {0.01, 1.0, 0.1, 10.0};
  expect_problem(s, "is not above edge");

  s = meshed();
  s.tallies.mesh.edges_MeV = {0.0, 1.0, 10.0};
  expect_problem(s, "must be finite and greater than 0");

  // Finiteness is representability again: checked with the mesh off, and with
  // the mode that does not consume the grid at all.
  for(bool enabled : {true, false})
  {
    s = meshed();
    s.tallies.mesh.enabled = enabled;
    s.tallies.mesh.dose_table.clear(); // mode A, so the grid is unused...
    s.tallies.mesh.edges_MeV = {0.01, std::numeric_limits<double>::infinity()};
    INFO("enabled = " << enabled);
    expect_problem(s, "which no scenario file can carry"); // ... and unusable
  }
}

TEST_CASE("validate R29 and R30: the mesh's dose table exists and covers "
          "every bin",
          "[sim][scenario][mesh]")
{
  Scenario s = meshed();
  s.tallies.mesh.dose_table = "icru95_photonn";
  expect_problem(s, "unknown dose table");

  // R30 is R18's check on R18's grounds, and here it is load-bearing twice
  // over: an uncovered midpoint makes MeshResponse::from_flux_to_dose throw
  // std::out_of_range from inside compile(), where validate() has already said
  // the scenario is fine.
  const nse::tally::FluxToDoseTable *table =
      nse::tally::find_dose_table("icru95_photon");
  REQUIRE(table != nullptr);
  s = meshed();
  s.tallies.mesh.edges_MeV = {table->e_min() * 0.1, table->e_min() * 0.2, 1.0};
  expect_problem(s, "outside the coverage of dose table");

  // The table NAME is text, so it is representability and holds either way.
  for(bool enabled : {true, false})
  {
    s = meshed();
    s.tallies.mesh.enabled = enabled;
    s.tallies.mesh.dose_table = "icru95_photon ";
    INFO("enabled = " << enabled);
    expect_problem(s, "whitespace");
    REQUIRE_FALSE(mentions(validate(s, repo_data()), "unknown dose table"));
  }
}

TEST_CASE("validate R24: the mesh's two enums round-trip for every value "
          "they can hold",
          "[sim][scenario][mesh][scenario_io]")
{
  // MeshSpecies and MeshMode have no fixed underlying type, so - unlike
  // ParticleType and ThermalLaw - a value outside the enumerator set cannot be
  // CONSTRUCTED without undefined behaviour, and neither enum's range holds a
  // spare bit pattern. What is drivable, and what actually catches the mistake
  // this rule exists for, is the other direction: a name table missing a row
  // for an enumerator validate() accepts. The writer's name_of() throws for
  // that, so a sweep over every value both can hold pins the two tables
  // against the two switches.
  int accepted = 0;
  for(int v = 0; v < 4; ++v)
  {
    Scenario probe = meshed();
    probe.tallies.mesh.species = static_cast<nse::sim::MeshSpecies>(v);
    INFO("species = " << v);
    if(!validate(probe, repo_data()).empty())
      continue;
    ++accepted;
    REQUIRE(nse::sim::read_scenario(nse::sim::write_scenario(probe),
                                    "<memory>") == probe);
  }
  REQUIRE(accepted == 4); // any, photon, neutron, electron - all legal

  accepted = 0;
  for(int v = 0; v < 2; ++v)
  {
    Scenario probe = meshed();
    probe.tallies.mesh.mode = static_cast<nse::tally::MeshMode>(v);
    INFO("mode = " << v);
    if(!validate(probe, repo_data()).empty())
      continue;
    ++accepted;
    REQUIRE(nse::sim::read_scenario(nse::sim::write_scenario(probe),
                                    "<memory>") == probe);
  }
  REQUIRE(accepted == 2);
}

TEST_CASE("validate: a mesh species the run does not transport is legal",
          "[sim][scenario][mesh]")
{
  // A RULE THAT WAS CONSIDERED AND REJECTED. The flux sections have no rule
  // against an enabled neutron tally in a photon run - R19 is about the
  // SOURCE - and a mesh of zeros is a legitimate answer to a legitimate
  // question. Adding the rule for the mesh alone would make the two tally
  // families disagree about the same situation, so this case pins the absence.
  Scenario s = meshed();
  REQUIRE_FALSE(s.physics.neutrons);
  s.tallies.mesh.species = nse::sim::MeshSpecies::neutron;
  REQUIRE(validate(s, repo_data()).empty());
  s.tallies.mesh.species = nse::sim::MeshSpecies::electron;
  REQUIRE_FALSE(transports_electrons(s));
  REQUIRE(validate(s, repo_data()).empty());
}

// ===========================================================================
// R31 - the track recorder (stage G4d)
// ===========================================================================

TEST_CASE("validate R31: every track cap is at least one",
          "[sim][scenario][tracks]")
{
  // The rule exists to keep a promise the mesh rules make too: a scenario
  // validate() accepts must not throw out of compile(). TrackRecorder's
  // constructor is the recorder's ONE refusal, so it is the one throw R31 has
  // to stand in front of - asserted here rather than assumed, because a rule
  // whose engine refusal has quietly moved is a rule guarding nothing.
  CHECK_THROWS_AS(
      nse::transport::TrackRecorder(nse::transport::TrackCaps{0, 2048, 20000}),
      std::invalid_argument);
  CHECK_THROWS_AS(
      nse::transport::TrackRecorder(nse::transport::TrackCaps{8, 0, 20000}),
      std::invalid_argument);
  CHECK_THROWS_AS(
      nse::transport::TrackRecorder(nse::transport::TrackCaps{8, 2048, 0}),
      std::invalid_argument);

  // One rule, three keys - and each names ITSELF, which is the whole argument
  // for three scalar keys over one triple (R26's, for the voxel counts).
  struct Case
  {
    const char *key;
    void (*breaks)(nse::sim::TrackSpec &);
  };
  const Case cases[] = {
      {"max_histories",
       [](nse::sim::TrackSpec &t) { t.caps.max_histories = 0; }},
      {"max_vertices_per_track",
       [](nse::sim::TrackSpec &t) { t.caps.max_vertices_per_track = 0; }},
      {"max_vertices", [](nse::sim::TrackSpec &t) { t.caps.max_vertices = 0; }},
  };
  for(const Case &c : cases)
  {
    INFO("key " << c.key);
    // UNSCOPED BY `enabled`, on R27's first half: the canonical form writes
    // every key whether recording is on or off, so a 0 in the file is wrong in
    // the file - and a user who then flips `enabled` would otherwise get a
    // refusal from a value they never touched.
    for(bool enabled : {true, false})
    {
      INFO("enabled = " << enabled);
      Scenario s = clean();
      s.tracks.enabled = enabled;
      c.breaks(s.tracks);
      // ONE problem, naming the key that is wrong - stated as the whole
      // message rather than as a substring search, because `max_vertices` is a
      // prefix of `max_vertices_per_track` and a search would report the wrong
      // key as named for the right reason.
      const std::vector<std::string> problems = validate(s, repo_data());
      REQUIRE(problems.size() == 1);
      CHECK(problems[0].rfind(std::string("track recorder: ") + c.key + " is 0",
                              0) == 0);
    }
  }
}

TEST_CASE("validate: the track caps' defaults are constructible, switched on",
          "[sim][scenario][tracks]")
{
  // The mesh's argument, for the recorder (docs/scenario_format.md 3.10):
  // flipping `enabled` on an otherwise untouched section must yield a usable
  // handful of tracks rather than the refusal that would greet the single edit
  // a user is most likely to make by hand.
  Scenario s = clean();
  REQUIRE(validate(s, repo_data()).empty());
  s.tracks.enabled = true;
  REQUIRE(validate(s, repo_data()).empty());
  REQUIRE(s.tracks.caps == nse::transport::TrackCaps{});
}
