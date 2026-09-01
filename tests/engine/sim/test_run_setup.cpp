// compile() -> RunSetup (Phase 9 G1-D5) and nse::sim::TallySet (D8).
//
// Two things are pinned here, and they are the load-bearing half of V-P9g:
//
//  1. STRUCTURE. A cask scenario compiles to the geometry, material set,
//     volumes and importances the pre-G1 hand-wiring built - asserted field by
//     field, not by eye.
//  2. INERTNESS OF DE-DUPLICATION (G1-O2). compile() shares ONE bound Material
//     between cells that name the same composition; the cask names Air twice
//     and Steel twice. This file runs the SAME cask both ways - hand-wired
//     with one Material per shell (de-duplication off, exactly what Phase 8
//     did) and compiled (de-duplication on) - and requires bit-identical
//     tallies and RunResult. If that ever fails it is a shared-state bug worth
//     finding now rather than in G2's threading.

#include "nse/sim/report.hpp"
#include "nse/sim/run_setup.hpp"
#include "nse/sim/scenario_io.hpp"

#include "nse/data/errors.hpp"
#include "nse/data/presets.hpp"
#include "nse/geometry/csg.hpp"
#include "nse/physics/electron_process_manager.hpp"
#include "nse/physics/neutron_process_manager.hpp"
#include "nse/physics/process_manager.hpp"
#include "nse/tally/dose.hpp"
#include "nse/tally/dose_tables.hpp"
#include "nse/tally/energy_deposition_tally.hpp"
#include "nse/tally/mesh_tally.hpp"
#include "nse/tally/track_length_tally.hpp"
#include "nse/transport/source.hpp"
#include "nse/transport/track_recorder.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <locale>
#include <memory>
#include <numbers>
#include <sstream>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

using nse::data::DataSet;
using nse::sim::compile;
using nse::sim::CouplingMode;
using nse::sim::make_simulation;
using nse::sim::RunSetup;
using nse::sim::Scenario;
using nse::sim::ShellSpec;
using nse::sim::SourceKind;
using nse::sim::SpectrumKind;
using nse::sim::TallySet;
using nse::transport::ParticleType;

namespace
{

const DataSet &repo_data()
{
  static const DataSet data{std::filesystem::path(NSE_TEST_DATA_DIR)};
  return data;
}

// Two accumulators hold the SAME state, bit for bit. Compares what is
// STORED - (count, mean, M2, max) - and not a summary derived from it: with
// the Welford form (G2-D2) a comparison of means alone would pass a check
// that had lost the whole spread, which is the half of the accumulator the
// last-ulp arguments are actually about.
void require_same_moments(const nse::tally::MomentAccumulator &a,
                          const nse::tally::MomentAccumulator &b)
{
  REQUIRE(a.count() == b.count());
  REQUIRE(a.mean() == b.mean());
  REQUIRE(a.m2() == b.m2());
  REQUIRE(a.max_score() == b.max_score());
}

// The Phase 8 cask, as a Scenario. Dimensions, materials, importances, source
// and VR settings are exactly the pre-G1 harness's (cask_harness.hpp before
// the rewire); this is the reference the structural assertions compare to.
constexpr std::uint64_t kSeed = 0x4E35CA5Bull;

struct Shell
{
  const char *label;
  const char *material;
  double r, hh, importance;
};
constexpr Shell kCask[] = {
    {"Source cavity", "Air", 40.0, 90.0, 1.0},
    {"Steel liner", "Steel", 45.0, 95.0, 1.0},
    {"Lead gamma shield", "Lead", 55.0, 105.0, 2.0},
    {"Borated resin", "Borated resin", 70.0, 120.0, 4.0},
    {"Steel outer shell", "Steel", 73.0, 123.0, 8.0},
    {"Detector shell", "Air", 100.0, 150.0, 16.0},
};

// A logarithmic bin grid. The edges committed in examples/cask.nse came from
// this function, so it is the independent re-derivation the drift check below
// compares against.
//
// NOT bit-comparable across platforms, and that is a property of std::pow, not
// of this code: pow is not required to be correctly rounded, and the three
// libms we ship against disagree in the last place (glibc's is correctly
// rounded; Apple's and the MSVC UCRT's are accurate to ~1 ulp). Committed
// literals are therefore compared to a pow() result WITHIN A FEW ULP - see
// kEdgeUlps and the note in docs/edge_cases.txt.
std::vector<double> log_edges(double lo, double hi, int n)
{
  std::vector<double> e;
  for(int i = 0; i <= n; ++i)
    e.push_back(lo * std::pow(hi / lo, double(i) / n));
  return e;
}

// Slack for one pow() rounding, and nowhere near enough to hide a real edit:
// any actual change to a grid moves an edge by orders of magnitude, not bits.
constexpr std::uint64_t kEdgeUlps = 4;

// Bin edges agree to within kEdgeUlps, element by element.
void require_edges_match(const std::vector<double> &actual,
                         const std::vector<double> &expected)
{
  REQUIRE(actual.size() == expected.size());
  for(std::size_t i = 0; i < expected.size(); ++i)
  {
    INFO("edge " << i);
    REQUIRE_THAT(actual[i], Catch::Matchers::WithinULP(expected[i], kEdgeUlps));
  }
}

Scenario cask_scenario(std::uint64_t histories)
{
  Scenario s;
  s.name = "Storage cask";
  s.seed = kSeed;
  s.histories = histories;
  for(const Shell &shell : kCask)
    s.shells.push_back({shell.label,
                        {shell.material, {}},
                        shell.r,
                        shell.hh,
                        shell.importance});

  s.source.kind = SourceKind::point_isotropic;
  s.source.species = ParticleType::neutron;
  s.source.spectrum = SpectrumKind::watt;
  s.source.energy_MeV = 1.0;
  s.source.watt_a_MeV = nse::transport::kCf252WattA;
  s.source.watt_b_per_MeV = nse::transport::kCf252WattB;
  s.source.watt_e_max_MeV = 20.0;

  s.physics.photon_cascade = true;
  s.physics.coupling = CouplingMode::kerma;
  s.physics.neutrons = true;
  s.physics.energy_cutoff_MeV = 1e-3;
  s.physics.production_cutoff_MeV = 1e-3;
  s.physics.electrons.w_cut_MeV = 0.05;
  s.physics.electrons.k_cut_MeV = 0.05;

  s.vr.implicit_capture = true;
  s.vr.roulette = true;
  s.vr.roulette_weight = 1e-3;
  s.vr.roulette_survival = 0.5;

  s.tallies.deposition = true;
  s.tallies.neutron.enabled = true;
  s.tallies.neutron.edges_MeV = log_edges(1.0e-8, 2.0e1, 20);
  s.tallies.neutron.dose_table = "icrp74_neutron";
  s.tallies.photon.enabled = true;
  s.tallies.photon.edges_MeV = log_edges(1.0e-2, 1.0e1, 14);
  s.tallies.photon.dose_table = "icru95_photon";

  // The committed cask's 8 x 8 x 8 photon dose map (G3-D12). INSCRIBED in the
  // outermost cell rather than circumscribing it: that cell is a CYLINDER of
  // r = 100, half height 150, so the corners of any box containing it lie in
  // unclaimed space where a flight crosses with no cell to score from and the
  // corner voxels would read exactly zero forever. 70 * sqrt(2) = 99.0 < 100
  // and 145 < 150, so every voxel of every slice is inside a cell and no voxel
  // face is coincident with a geometry face.
  s.tallies.mesh.enabled = true;
  s.tallies.mesh.species = nse::sim::MeshSpecies::photon;
  s.tallies.mesh.mode = nse::tally::MeshMode::ResponseWeighted;
  s.tallies.mesh.lo_cm = {-70.0, -70.0, -145.0};
  s.tallies.mesh.hi_cm = {70.0, 70.0, 145.0};
  s.tallies.mesh.nx = 8;
  s.tallies.mesh.ny = 8;
  s.tallies.mesh.nz = 8;
  s.tallies.mesh.edges_MeV = s.tallies.photon.edges_MeV;
  s.tallies.mesh.dose_table = "icru95_photon";
  return s;
}

// A one-shell photon/electron scenario for the rules that are about a bound
// MATERIAL's window rather than about the cask: one water shell binds in a
// fraction of the time six cask shells do, and the window is a property of the
// material either way.
Scenario water_shell_scenario()
{
  Scenario s;
  s.name = "water shell";
  s.seed = 24680;
  s.histories = 4;
  s.shells.push_back({"water", {"Water", {}}, 5.0, 5.0, 1.0});
  s.source.kind = SourceKind::point_isotropic;
  s.source.species = ParticleType::photon;
  s.source.spectrum = SpectrumKind::mono;
  s.source.energy_MeV = 1.0;
  s.tallies.deposition = true;
  return s;
}

// Water, photon- and electron-bound: the material whose windows every
// data-window case below is stated in terms of.
const nse::data::Material &bound_water()
{
  static const nse::data::Material water = [] {
    nse::data::Material m =
        nse::data::make_material(*nse::data::find_preset("Water"));
    nse::data::BindRequest request;
    request.photon = true;
    request.electron = true;
    repo_data().bind(m, request);
    return m;
  }();
  return water;
}

// The shortest decimal that parses back to `v` - the spelling a message has
// to use for the value it names to survive being copied out of it.
std::string shortest(double v)
{
  char buffer[40];
  const std::to_chars_result result =
      std::to_chars(buffer, buffer + sizeof(buffer), v);
  return std::string(buffer, result.ptr);
}

// The number the message quotes immediately after `after`, as the user would
// read it off and type it back in.
double number_after(const std::string &message, const std::string &after)
{
  const std::size_t at = message.find(after);
  REQUIRE(at != std::string::npos);
  return std::strtod(message.c_str() + at + after.size(), nullptr);
}

} // namespace

TEST_CASE("RunSetup is neither copyable nor movable", "[sim][compile]")
{
  // WattSpectrumSource holds its inner source by reference, CompiledCell holds
  // a Material pointer, and a bound Material views the DataSet's libraries. A
  // move would dangle all three (O3).
  STATIC_REQUIRE_FALSE(std::is_copy_constructible_v<RunSetup>);
  STATIC_REQUIRE_FALSE(std::is_move_constructible_v<RunSetup>);
  STATIC_REQUIRE_FALSE(std::is_copy_assignable_v<RunSetup>);
  STATIC_REQUIRE_FALSE(std::is_move_assignable_v<RunSetup>);
  STATIC_REQUIRE_FALSE(std::is_move_constructible_v<TallySet>);
}

TEST_CASE("compile: the cask scenario reproduces the hand-wired geometry",
          "[sim][compile][validation][committed]")
{
  const std::unique_ptr<RunSetup> setup =
      compile(cask_scenario(1), repo_data());

  // Six cells, in shell order.
  REQUIRE(setup->navigator().num_cells() == 6);
  REQUIRE(setup->cell_volumes().size() == 6);

  // Volumes: pi r^2 * 2h differences, the same closed form the harness used.
  double previous = 0.0;
  for(std::size_t i = 0; i < 6; ++i)
  {
    const double v =
        std::numbers::pi * kCask[i].r * kCask[i].r * 2.0 * kCask[i].hh;
    REQUIRE(setup->cell_volumes()[i] == v - previous);
    previous = v;
  }

  // The formula has exactly one home: R23 refuses a geometry by asking
  // shell_volumes(), and compile() fills cell_volumes() from the same call,
  // so the rule and the run cannot disagree about a shell's volume.
  REQUIRE(nse::sim::shell_volumes(cask_scenario(1)) == setup->cell_volumes());

  // Importances land on WeightControl in shell order.
  REQUIRE(setup->config().vr.importances.size() == 6);
  for(std::size_t i = 0; i < 6; ++i)
    REQUIRE(setup->config().vr.importances[i] == kCask[i].importance);

  // De-duplication: six shells, FOUR distinct materials (Air and Steel twice),
  // and the cells that share a composition share one bound Material object.
  REQUIRE(setup->material_count() == 4);
  REQUIRE(&setup->cell_material(0) == &setup->cell_material(5)); // Air
  REQUIRE(&setup->cell_material(1) == &setup->cell_material(4)); // Steel
  REQUIRE(setup->cell_material(0).name() == "Air");
  REQUIRE(setup->cell_material(1).name() == "Steel");
  REQUIRE(setup->cell_material(2).name() == "Lead");
  REQUIRE(setup->cell_material(3).name() == "Borated resin");

  // Every material is photon- and neutron-bound; the resin carries its
  // declared thermal law. Kerma coupling means no electron binding.
  for(std::size_t i = 0; i < setup->material_count(); ++i)
  {
    INFO("material " << i);
    REQUIRE(setup->material(i).is_bound());
    REQUIRE(setup->material(i).is_neutron_bound());
    REQUIRE_FALSE(setup->material(i).is_electron_bound());
  }
  REQUIRE(setup->cell_material(3).neutron_thermal_law() ==
          nse::data::neutron::ThermalLaw::h_in_ch2);
  REQUIRE(setup->cell_material(0).neutron_thermal_law() ==
          nse::data::neutron::ThermalLaw::none);

  // The geometry's cell materials are the shared objects, not copies.
  const nse::geometry::CompiledGeometry &g = setup->geometry();
  for(std::size_t i = 0; i < 6; ++i)
    REQUIRE(g.cells[i].material == &setup->cell_material(i));

  // LoopConfig mirrors the VrSpec, and the electron switches stay at their
  // engine defaults because a kerma neutron run transports no electrons.
  REQUIRE(setup->config().energy_cutoff == 1e-3);
  REQUIRE(setup->config().vr.implicit_capture);
  REQUIRE(setup->config().vr.roulette);
  REQUIRE(setup->config().vr.roulette_weight == 1e-3);
  REQUIRE(setup->config().vr.roulette_survival == 0.5);
  REQUIRE(std::isinf(setup->config().electron_w_cut));
  REQUIRE(std::isinf(setup->config().electron_k_cut));

  // Process sets: photon always, neutron because the scenario asks, electron
  // not at all under kerma.
  REQUIRE(setup->neutron_processes() != nullptr);
  REQUIRE(setup->electron_processes() == nullptr);

  // Tallies: two per-cell species fluxes plus deposition, no blind flux.
  const TallySet &tallies = setup->tallies();
  REQUIRE(tallies.flux_neutron() != nullptr);
  REQUIRE(tallies.flux_photon() != nullptr);
  REQUIRE(tallies.flux_electron() == nullptr);
  REQUIRE(tallies.deposition() != nullptr);
  REQUIRE(tallies.flux_neutron()->regions() == 6);
  REQUIRE(tallies.flux_neutron()->bins() == 20);
  REQUIRE(tallies.flux_photon()->bins() == 14);
}

TEST_CASE("compile: the coupled arm binds electrons and wires the switches",
          "[sim][compile]")
{
  Scenario s = cask_scenario(1);
  s.physics.coupling = CouplingMode::coupled;
  const std::unique_ptr<RunSetup> setup = compile(s, repo_data());

  for(std::size_t i = 0; i < setup->material_count(); ++i)
    REQUIRE(setup->material(i).is_electron_bound());
  REQUIRE(setup->electron_processes() != nullptr);
  REQUIRE(setup->config().electron_w_cut == 0.05);
  REQUIRE(setup->config().electron_k_cut == 0.05);
}

TEST_CASE("compile: an invalid scenario throws the first validate message",
          "[sim][compile]")
{
  Scenario s = cask_scenario(1);
  s.shells[2].outer_radius_cm = 1.0; // no longer increasing outward
  REQUIRE_THROWS_AS(compile(s, repo_data()), std::invalid_argument);

  Scenario nameless = cask_scenario(1);
  nameless.name.clear();
  try
  {
    compile(nameless, repo_data());
    FAIL("compile should have thrown");
  }
  catch(const std::invalid_argument &ex)
  {
    // The message is validate()'s first problem, quoted verbatim.
    REQUIRE(std::string(ex.what()).find("name") != std::string::npos);
  }
}

TEST_CASE("compile: a neutron source above the bound data window is refused",
          "[sim][compile][committed]")
{
  // The NeutronLoop throws "source out of window" the first time a neutron
  // arrives above a material's union-grid ceiling. That is a mid-FLIGHT error
  // from a run that compiled clean, and with a Watt spectrum it is the worst
  // shape there is: the tail above the ceiling is rare, so a short run passes
  // and a long one dies hours in. compile() says it up front instead.
  //
  // It cannot be a validate() rule: the ceiling is the intersection of the
  // BOUND nuclides' evaluations, so it exists only after a bind, and
  // validate() never binds.
  Scenario s = cask_scenario(1);
  s.source.spectrum = SpectrumKind::mono;
  s.source.energy_MeV = 30.0; // the committed libraries stop at 20 MeV
  REQUIRE(nse::sim::validate(s, repo_data()).empty());
  try
  {
    compile(s, repo_data());
    FAIL("compile should have refused the out-of-window source");
  }
  catch(const std::invalid_argument &ex)
  {
    const std::string message = ex.what();
    INFO("message: " << message);
    // It names the energy, the ceiling and the material, so the fix is
    // obvious without opening a data file.
    REQUIRE(message.find("30") != std::string::npos);
    REQUIRE(message.find("20") != std::string::npos);
    REQUIRE(message.find("watt_e_max_MeV") != std::string::npos);
  }

  // The Watt ceiling is the checked quantity for a Watt spectrum, because the
  // sampler resamples whole above it - this is the case a short run hides.
  Scenario watt = cask_scenario(1);
  watt.source.watt_e_max_MeV = 40.0;
  REQUIRE(nse::sim::validate(watt, repo_data()).empty());
  REQUIRE_THROWS_AS(compile(watt, repo_data()), std::invalid_argument);

  // e_max EXACTLY at the ceiling is fine: the sampler returns a draw in
  // (0, e_max), so the ceiling itself is never emitted. The committed cask
  // sits here, which is why it has always worked.
  REQUIRE_NOTHROW(compile(cask_scenario(1), repo_data()));

  // A photon run is not subject to it at all, even with neutron transport on:
  // nothing up-scatters past the window, so the source is the only way in.
  Scenario photons = cask_scenario(1);
  photons.source.species = ParticleType::photon;
  photons.source.spectrum = SpectrumKind::mono;
  photons.source.energy_MeV = 30.0;
  REQUIRE_NOTHROW(compile(photons, repo_data()));
}

TEST_CASE("compile: the run must fit every bound data window",
          "[sim][compile][committed]")
{
  // 2b asks two questions - is the transport cutoff below some grid's floor,
  // is the source above some grid's ceiling - over every library the run
  // binds, and answers with the TIGHTEST bound, naming the library that set
  // it. What is pinned here is that each question fires, that the boundary is
  // inclusive on both sides, and WHICH library wins for the committed data,
  // because that last fact is what decides whether the electron arm is live.
  //
  // THE FLOOR, and it is unconditional: this is a kerma photon scenario that
  // transports no electrons at all. Without the rule the failure is a
  // RangeError deep in a lookup, and a RARE one - a 20-history probe at a
  // cutoff of 5e-324 never reached it, because absorption dominates long
  // before 100 eV - so a short run passes and a long one dies.
  Scenario low = water_shell_scenario();
  low.physics.energy_cutoff_MeV = 1e-5;
  REQUIRE(nse::sim::validate(low, repo_data()).empty());
  try
  {
    compile(low, repo_data());
    FAIL("compile should have refused the cutoff below the data window");
  }
  catch(const std::invalid_argument &ex)
  {
    const std::string message = ex.what();
    INFO("message: " << message);
    REQUIRE(message.find("1e-05") != std::string::npos); // the cutoff
    // The floor is the LIBRARY's number, not a round one, so it is derived
    // rather than spelled out - see the round-trip case below for why the
    // exact digits matter.
    REQUIRE(message.find(shortest(bound_water().photon_e_min())) !=
            std::string::npos);
    REQUIRE(message.find("energy_cutoff_MeV") != std::string::npos);
    REQUIRE(message.find("photon data") != std::string::npos); // which library
    REQUIRE(message.find("Water") != std::string::npos);       // which material
  }

  // Equality is inside the window: the committed libraries floor at 1e-4.
  low.physics.energy_cutoff_MeV = 1e-4;
  REQUIRE_NOTHROW(compile(low, repo_data()));

  // THE CEILING, asked of the source whatever its species, because a photon
  // can be born carrying as much energy as its parent.
  Scenario hot = water_shell_scenario();
  hot.source.energy_MeV = 500.0;
  REQUIRE(nse::sim::validate(hot, repo_data()).empty());
  try
  {
    compile(hot, repo_data());
    FAIL("compile should have refused the source above the data window");
  }
  catch(const std::invalid_argument &ex)
  {
    const std::string message = ex.what();
    INFO("message: " << message);
    REQUIRE(message.find("500") != std::string::npos);
    REQUIRE(message.find("101") != std::string::npos); // water's photon ceiling
    REQUIRE(message.find("photon data") != std::string::npos);
    REQUIRE(message.find("watt_e_max_MeV") != std::string::npos);
  }
  hot.source.energy_MeV = 100.0; // just under it
  REQUIRE_NOTHROW(compile(hot, repo_data()));

  // AN ELECTRON PRIMARY between the two windows is the case that makes the
  // ceiling a rule about every species rather than about photon sources: it
  // passes the electron window (106.4 MeV in water) and its hard
  // bremsstrahlung photon does not pass the photon one (101.2). Measured
  // hand-wired at a finite k_cut: "xs table (z=1, table=1): energy 104.321903
  // MeV outside table coverage".
  Scenario beta = water_shell_scenario();
  beta.source.species = ParticleType::electron;
  beta.source.energy_MeV = 105.0;
  beta.physics.electrons.k_cut_MeV = 0.01;
  beta.physics.electrons.w_cut_MeV = 0.01;
  REQUIRE(nse::sim::validate(beta, repo_data()).empty());
  try
  {
    compile(beta, repo_data());
    FAIL("compile should have refused the electron source above the photon "
         "window");
  }
  catch(const std::invalid_argument &ex)
  {
    const std::string message = ex.what();
    INFO("message: " << message);
    REQUIRE(message.find("photon data") != std::string::npos);
  }

  // WHICH LIBRARY WINS, pinned rather than assumed. For the committed data the
  // photon window is the tighter one at BOTH ends, which is why the messages
  // above all name it and why the electron arm of the rule - correct, and kept
  // - cannot currently fire. If a regenerated library moves either end, this
  // is the assertion that says so rather than a message test quietly changing
  // meaning.
  nse::data::Material water =
      nse::data::make_material(*nse::data::find_preset("Water"));
  nse::data::BindRequest request;
  request.photon = true;
  request.electron = true;
  repo_data().bind(water, request);
  REQUIRE(water.photon_e_max() < water.electron_e_max());
  REQUIRE(water.photon_e_min() <= water.electron_e_min());

  // THE NEUTRON CEILING is the one that bites today: 20 MeV against the photon
  // window's 100, so a neutron source names the neutron library. (The cask's
  // own out-of-window cases are the test above this one.)
  Scenario neutrons = cask_scenario(1);
  neutrons.source.spectrum = SpectrumKind::mono;
  neutrons.source.energy_MeV = 30.0;
  try
  {
    compile(neutrons, repo_data());
    FAIL("compile should have refused the neutron source above the window");
  }
  catch(const std::invalid_argument &ex)
  {
    const std::string message = ex.what();
    INFO("message: " << message);
    REQUIRE(message.find("neutron data") != std::string::npos);
  }

  // And the committed cask sits inside every window it binds.
  REQUIRE_NOTHROW(compile(cask_scenario(1), repo_data()));
}

TEST_CASE("compile: a data-window refusal names a value that is then accepted",
          "[sim][compile][committed]")
{
  // The 2b sentences do not merely REPORT a bound, they instruct: "lower the
  // source energy ... to that value or below", "raise energy_cutoff_MeV to
  // that value or above". So the number they print is not decoration - it is
  // the fix, and it has to be a value compile() then accepts.
  //
  // It was not. At the stream default of six significant digits water's
  // photon ceiling of 101.1579 MeV printed as "101.158", which is ABOVE the
  // ceiling: a user who did exactly what the message said got back a refusal
  // identical to the first one, character for character, with nothing to say
  // what had changed. Nothing caught it because every case here used a round
  // number (30, 500, 1e-5) whose six-digit form is exact, and because the
  // floor end rounded the safe way by luck rather than by rule.
  //
  // The property, stated so it survives a data regeneration: read the bound
  // back OUT of the message, put it in the scenario, and require the run to
  // compile.
  const double ceiling = bound_water().photon_e_max();
  const double floor = bound_water().photon_e_min();
  // The precondition that makes the two sections below mean anything, stated
  // as the defect itself: rendered the way the old helper rendered it - a
  // default-precision stream, six significant digits - the ceiling comes back
  // ABOVE the ceiling. Any source energy in that gap reproduces the bug, so
  // this is not an ULP game. If a regenerated library ever lands on a ceiling
  // whose six-digit form is exact, this goes red rather than going quiet, and
  // whoever sees it should pick a probe that still has a gap.
  std::ostringstream six_digits;
  six_digits.imbue(std::locale::classic());
  six_digits << ceiling;
  REQUIRE(std::strtod(six_digits.str().c_str(), nullptr) > ceiling);

  SECTION("the ceiling it names is inside the window")
  {
    Scenario s = water_shell_scenario();
    s.source.energy_MeV = std::nextafter(ceiling, 1e300);
    std::string first;
    try
    {
      compile(s, repo_data());
      FAIL("compile should have refused the source above the ceiling");
    }
    catch(const std::invalid_argument &ex)
    {
      first = ex.what();
    }
    INFO("message: " << first);
    REQUIRE(first.find(shortest(ceiling)) != std::string::npos);

    // Do exactly what it says.
    s.source.energy_MeV = number_after(first, "above the ");
    REQUIRE(s.source.energy_MeV <= ceiling);
    REQUIRE_NOTHROW(compile(s, repo_data()));
  }

  SECTION("the floor it names is inside the window")
  {
    Scenario s = water_shell_scenario();
    s.physics.energy_cutoff_MeV = std::nextafter(floor, 0.0);
    std::string first;
    try
    {
      compile(s, repo_data());
      FAIL("compile should have refused the cutoff below the floor");
    }
    catch(const std::invalid_argument &ex)
    {
      first = ex.what();
    }
    INFO("message: " << first);
    REQUIRE(first.find(shortest(floor)) != std::string::npos);

    s.physics.energy_cutoff_MeV = number_after(first, "below the ");
    REQUIRE(s.physics.energy_cutoff_MeV >= floor);
    REQUIRE_NOTHROW(compile(s, repo_data()));
  }

  SECTION("and the numbers are locale-proof, like every other emitter")
  {
    // std::to_chars is locale-independent by construction, which is what
    // replaced the classic-locale imbue this helper used to need. Pin it the
    // way test_report.cpp and test_scenario_io.cpp pin theirs - and note that
    // BOTH halves of how this was written before were wrong:
    //
    //   * it asked for the NAMED locale "de_DE.UTF-8" and treated the
    //     runtime_error from a host that has not generated it as a pass. The
    //     Ubuntu CI image carries C, C.utf8 and POSIX and nothing else, so on
    //     every Linux leg the check did not run - it reported success without
    //     compiling a single scenario. A synthetic numpunct facet on the
    //     classic locale needs no host support and cannot skip, which is why
    //     it is what the other two locale tests here use.
    //   * it asserted on the whole MESSAGE, `message.find(',') == npos`, which
    //     can never hold: the sentence itself says "MeV, above the". Only
    //     macOS - the one host with de_DE.UTF-8 - ever executed that line, and
    //     there it failed, correctly.
    //
    // What "the locale did not reach the numbers" actually means is
    // byte-identity with the classic-locale rendering, which is the assertion
    // test_scenario_io.cpp makes about the writer. It is also strictly
    // stronger: a thousands separator injected into 101.1579 would be caught,
    // where a comma scan of a comma-bearing sentence catches nothing.
    struct CommaDecimal : std::numpunct<char>
    {
      char do_decimal_point() const override { return ','; }
      char do_thousands_sep() const override { return '.'; }
      std::string do_grouping() const override { return "\3"; }
    };

    Scenario s = water_shell_scenario();
    s.source.energy_MeV = std::nextafter(ceiling, 1e300);
    const auto refusal = [&s] {
      try
      {
        compile(s, repo_data());
      }
      catch(const std::invalid_argument &ex)
      {
        return std::string(ex.what());
      }
      return std::string();
    };

    const std::string classic = refusal();
    const std::locale saved = std::locale::global(
        std::locale(std::locale::classic(), new CommaDecimal));
    std::string hostile;
    try
    {
      hostile = refusal();
    }
    catch(...)
    {
      std::locale::global(saved);
      throw;
    }
    std::locale::global(saved);

    INFO("classic: " << classic);
    INFO("hostile: " << hostile);
    REQUIRE_FALSE(classic.empty()); // it refused at all, under both
    REQUIRE(hostile == classic);
    // And the bound is still spelled the way the user has to type it back.
    REQUIRE(hostile.find(shortest(ceiling)) != std::string::npos);
  }
}

TEST_CASE("Material: the photon window is the range a lookup cannot leave",
          "[data][material][committed]")
{
  // The accessor compile() reads. Its two halves are asymmetric on purpose,
  // and the asymmetry is this class's own threshold-below-coverage policy:
  //   * the FLOOR excludes the threshold tables (pair production starts at
  //     ~2.09 MeV in the committed libraries and is 0 below, not an error), so
  //     a window that included them would claim water is unusable below 2 MeV;
  //   * the CEILING includes them, because above a table's top there is no
  //     such exemption.
  nse::data::Material water =
      nse::data::make_material(*nse::data::find_preset("Water"));
  nse::data::BindRequest request;
  request.photon = true;
  repo_data().bind(water, request);

  // The committed libraries floor at 100 eV and run out around 100 MeV. Not
  // pinned to a literal: the value is the library's, and a data regeneration
  // may move it - what must hold is the PROPERTY below, and that the window is
  // where the documentation says it is to within a factor.
  REQUIRE_THAT(water.photon_e_min(), Catch::Matchers::WithinRel(1e-4, 1e-6));
  REQUIRE(water.photon_e_max() > 100.0);
  REQUIRE(water.photon_e_max() < 102.0);

  // The window is exactly where the lookups stop throwing, which is the whole
  // claim: one ULP inside each end works, and outside it is a RangeError.
  REQUIRE_NOTHROW(water.mu_rho_total(water.photon_e_min()));
  REQUIRE_NOTHROW(water.mu_rho_total(water.photon_e_max()));
  REQUIRE_THROWS_AS(
      water.mu_rho_total(std::nextafter(water.photon_e_min(), 0.0)),
      nse::data::RangeError);
  REQUIRE_THROWS_AS(
      water.mu_rho_total(std::nextafter(
          water.photon_e_max(), std::numeric_limits<double>::infinity())),
      nse::data::RangeError);

  // Below the pair threshold the total is still fine - the arm the floor's
  // exclusion of the threshold tables exists to keep open.
  REQUIRE_NOTHROW(water.mu_rho_total(0.5));

  // A multi-element material takes the tightest end of each: Concrete's
  // ceiling is set by whichever element runs out first, and is below water's.
  nse::data::Material concrete =
      nse::data::make_material(*nse::data::find_preset("Concrete"));
  repo_data().bind(concrete, request);
  REQUIRE(concrete.photon_e_max() <= water.photon_e_max());
  REQUIRE(concrete.photon_e_min() >= water.photon_e_min());
  REQUIRE_NOTHROW(concrete.mu_rho_total(concrete.photon_e_max()));
  REQUIRE_THROWS_AS(
      concrete.mu_rho_total(std::nextafter(
          concrete.photon_e_max(), std::numeric_limits<double>::infinity())),
      nse::data::RangeError);

  // Before bind() it is a logic error, like every other bound-data accessor.
  nse::data::Material unbound =
      nse::data::make_material(*nse::data::find_preset("Water"));
  REQUIRE_THROWS_AS(unbound.photon_e_min(), std::logic_error);
  REQUIRE_THROWS_AS(unbound.photon_e_max(), std::logic_error);
}

TEST_CASE("compile: the electron switches are inert under kerma with a "
          "neutral source",
          "[sim][compile][committed]")
{
  // docs/scenario_format.md 3.5 promises the electron_* keys are consumed only
  // when the run transports charged particles, and examples/cask.nse leans on
  // it: the committed cask is kerma and carries w_cut/k_cut = 0.05, which must
  // configure NOTHING. The rule set says so in three places (R11, R12 and R21
  // all live inside transports_electrons()), and until now nothing checked
  // that the RUN agrees - only that validate() stays quiet.
  Scenario base = water_shell_scenario();
  base.histories = 200;
  base.shells.push_back({"lead", {"Lead", {}}, 10.0, 10.0, 1.0});
  base.tallies.photon.enabled = true;
  base.tallies.photon.edges_MeV = {0.01, 0.1, 1.0, 10.0};
  base.tallies.photon.dose_table = "icru95_photon";

  Scenario wild = base;
  wild.physics.electrons.w_cut_MeV = 0.01;
  wild.physics.electrons.k_cut_MeV = 0.02;
  wild.physics.electrons.f_max = 0.5;
  wild.physics.electrons.ms = true;
  wild.physics.electrons.ms_model = nse::transport::MsModel::highland;
  wild.physics.electrons.s_max = std::numeric_limits<double>::infinity();
  wild.physics.electrons.exact_boundaries = true;
  wild.physics.electrons.straggling = true;
  wild.physics.electrons.in_flight_annihilation = true;
  REQUIRE(nse::sim::validate(wild, repo_data()).empty());

  const std::unique_ptr<RunSetup> a = compile(base, repo_data());
  const std::unique_ptr<RunSetup> b = compile(wild, repo_data());

  // Nothing electron-shaped reaches the run: LoopConfig keeps the ENGINE
  // defaults (not zeros), no ElectronProcessManager is built, and no material
  // is electron-bound.
  REQUIRE(b->electron_processes() == nullptr);
  REQUIRE_FALSE(b->material(0).is_electron_bound());
  REQUIRE(b->config().electron_f_max == a->config().electron_f_max);
  REQUIRE(b->config().electron_ms == a->config().electron_ms);
  REQUIRE(b->config().electron_s_max == a->config().electron_s_max);
  REQUIRE(b->config().electron_w_cut == a->config().electron_w_cut);
  REQUIRE(b->config().electron_k_cut == a->config().electron_k_cut);
  REQUIRE(b->config().electron_exact_boundaries ==
          a->config().electron_exact_boundaries);
  REQUIRE(b->config().electron_straggling == a->config().electron_straggling);
  REQUIRE(b->config().electron_ms_model == a->config().electron_ms_model);

  // And the numbers are bit-identical, which is the claim the format spec
  // actually makes.
  const nse::sim::RunResult ra = make_simulation(*a).run(base.histories);
  const nse::sim::RunResult rb = make_simulation(*b).run(wild.histories);
  REQUIRE(ra.mean_source_energy == rb.mean_source_energy);
  REQUIRE(ra.mean_deposited_energy == rb.mean_deposited_energy);
  REQUIRE(ra.mean_escaped_energy == rb.mean_escaped_energy);
  for(std::size_t cell = 0; cell < base.shells.size(); ++cell)
  {
    INFO("cell " << cell);
    require_same_moments(a->tallies().deposition()->results(cell),
                         b->tallies().deposition()->results(cell));
    for(std::size_t bin = 0; bin < a->tallies().flux_photon()->bins(); ++bin)
    {
      INFO("bin " << bin);
      require_same_moments(
          a->tallies().flux_photon()->region_results(cell, bin),
          b->tallies().flux_photon()->region_results(cell, bin));
    }
  }
}

TEST_CASE("compile: two setups stay alive and independent (O3)",
          "[sim][compile]")
{
  // The non-movability guard exists so RunSetup's internal self-references
  // cannot dangle. Prove that two of them coexist and interleave: build both,
  // run a history through each, and require both to have scored.
  const std::unique_ptr<RunSetup> a = compile(cask_scenario(1), repo_data());
  Scenario second = cask_scenario(1);
  second.name = "Storage cask (photon)";
  second.source.species = ParticleType::photon;
  second.source.spectrum = SpectrumKind::mono;
  second.source.energy_MeV = 2.0;
  second.physics.neutrons = false;
  second.tallies.neutron.enabled = false;
  second.tallies.neutron.edges_MeV.clear();
  second.tallies.neutron.dose_table.clear();
  const std::unique_ptr<RunSetup> b = compile(second, repo_data());

  REQUIRE(a->neutron_processes() != nullptr);
  REQUIRE(b->neutron_processes() == nullptr);
  // Different scenarios, different bound material sets, both live.
  REQUIRE(a->material_count() == 4);
  REQUIRE(b->material_count() == 4);
  REQUIRE(&a->cell_material(0) != &b->cell_material(0));

  make_simulation(*a).run(1);
  make_simulation(*b).run(1);
  make_simulation(*a).run(1);
  REQUIRE(b->tallies().flux_photon()->region_results(0, 0).count() > 0);
  REQUIRE(a->tallies().flux_neutron()->region_results(0, 0).count() > 0);
}

TEST_CASE("a second run on the same RunSetup replays and accumulates",
          "[sim][compile][tally]")
{
  // Not an assertion that this is RIGHT - an assertion that it is what
  // happens, so G2 and G5 change it on purpose rather than discover it.
  //
  // The TallySet lives in the RunSetup and is never cleared, and run(n) is
  // deterministic from history 0 (the per-history substream rule), so a second
  // run transports the SAME n histories into the SAME accumulators. The means
  // therefore do not move at all while the counts grow - which means the
  // relative error falls by 1/sqrt(passes) on no new information. A GUI Run
  // button wired to one long-lived RunSetup is exactly that shape.
  Scenario s;
  s.name = "rerun";
  s.seed = 99;
  s.histories = 200;
  s.shells.push_back({"water", {"Water", {}}, 5.0, 5.0, 1.0});
  s.shells.push_back({"lead", {"Lead", {}}, 9.0, 9.0, 1.0});
  s.source.energy_MeV = 1.0;
  s.tallies.deposition = true;
  s.tallies.photon.enabled = true;
  s.tallies.photon.edges_MeV = {0.01, 0.1, 1.0, 10.0};
  s.tallies.photon.dose_table = "icru95_photon";

  const std::unique_ptr<RunSetup> setup = compile(s, repo_data());
  const nse::tally::TrackLengthTally &flux = *setup->tallies().flux_photon();

  const nse::sim::RunResult first = make_simulation(*setup).run(s.histories);
  const double mean = flux.region_flux(1, 2);
  const double error = flux.region_relative_error(1, 2);
  const double dose =
      nse::sim::fold_cell_dose(*setup, ParticleType::photon, 1).value;
  REQUIRE(flux.region_results(1, 2).count() == s.histories);
  REQUIRE(error > 0.0);

  const nse::sim::RunResult second = make_simulation(*setup).run(s.histories);

  // The RunResult is per-CALL and identical, because the histories are.
  REQUIRE(second.histories == first.histories);
  REQUIRE(second.mean_deposited_energy == first.mean_deposited_energy);

  // The tally is CUMULATIVE, and it accumulated a replay.
  REQUIRE(flux.region_results(1, 2).count() == 2 * s.histories);
  REQUIRE_THAT(flux.region_flux(1, 2), Catch::Matchers::WithinRel(mean, 1e-12));
  REQUIRE_THAT(nse::sim::fold_cell_dose(*setup, ParticleType::photon, 1).value,
               Catch::Matchers::WithinRel(dose, 1e-12));

  // ... and the error bar improved by sqrt(2) for nothing. THIS is the line
  // that has to be edited when G2 decides what a second run means.
  //
  // "About" sqrt(2), not exactly: the sample variance divides by n-1 while
  // the standard error divides by n, so doubling n moves the ratio by O(1/n)
  // (0.13% at n = 200, measured). The 1% window is that correction with room
  // to spare, and is nowhere near wide enough to hide the alternative - a
  // second run that CLEARED the tallies would leave R unchanged, a 41% miss.
  REQUIRE_THAT(flux.region_relative_error(1, 2),
               Catch::Matchers::WithinRel(error / std::sqrt(2.0), 0.01));
}

// ===========================================================================
// G1-O2 - material de-duplication is numerically inert
// ===========================================================================

#ifdef NDEBUG
constexpr std::uint64_t kDedupHistories = 60;
#else
constexpr std::uint64_t kDedupHistories = 8;
#endif

TEST_CASE("G1-O2: sharing one Material between cells changes no number",
          "[sim][compile][validation][committed]")
{
  const Scenario scenario = cask_scenario(kDedupHistories);

  // --- Arm A: de-duplication OFF, hand-wired exactly as Phase 8 did. ------
  // One Material per shell (six objects, two pairs of identical
  // compositions), bound in the same photon -> neutron order.
  std::vector<std::unique_ptr<nse::data::Material>> mats;
  for(const Shell &shell : kCask)
  {
    auto m = std::make_unique<nse::data::Material>(
        nse::data::make_material(*nse::data::find_preset(shell.material)));
    nse::data::BindRequest request;
    request.photon = true;
    request.neutron = true;
    request.thermal_law = nse::data::find_preset(shell.material)->thermal_law;
    repo_data().bind(*m, request);
    mats.push_back(std::move(m));
  }

  nse::geometry::CsgGeometryBuilder builder;
  nse::geometry::ShapeHandle previous;
  std::vector<double> volumes, importances;
  double previous_volume = 0.0;
  for(std::size_t i = 0; i < std::size(kCask); ++i)
  {
    auto cylinder = nse::geometry::Shape::cylinder(
        nse::geometry::Axis::z, {0, 0, 0}, kCask[i].r, kCask[i].hh);
    builder.add_cell(
        previous ? nse::geometry::Shape::difference_of(cylinder, previous)
                 : cylinder,
        mats[i].get());
    previous = std::move(cylinder);
    const double v =
        std::numbers::pi * kCask[i].r * kCask[i].r * 2.0 * kCask[i].hh;
    volumes.push_back(v - previous_volume);
    previous_volume = v;
    importances.push_back(kCask[i].importance);
  }
  const nse::geometry::CsgNavigator nav(builder.compile());

  nse::tally::TrackLengthTally flux_n(volumes,
                                      scenario.tallies.neutron.edges_MeV);
  nse::tally::TrackLengthTally flux_p(volumes,
                                      scenario.tallies.photon.edges_MeV);
  nse::tally::EnergyDepositionTally dep(volumes.size());
  nse::transport::Tallies wired;
  wired.flux_neutron = &flux_n;
  wired.flux_photon = &flux_p;
  wired.deposition = &dep;

  nse::transport::PointIsotropic inner(1.0, {0, 0, 0}, ParticleType::neutron);
  nse::transport::WattSpectrumSource src(inner, nse::transport::kCf252WattA,
                                         nse::transport::kCf252WattB, 20.0);

  nse::transport::LoopConfig cfg;
  cfg.vr.implicit_capture = true;
  cfg.vr.roulette = true;
  cfg.vr.roulette_weight = 1e-3;
  cfg.vr.roulette_survival = 0.5;
  cfg.vr.importances = importances;

  nse::physics::NeutronProcessManager npm =
      nse::physics::make_neutron_processes();
  nse::physics::ProcessManager pm = nse::physics::make_photon_processes(
      repo_data().relaxation(), 1e-3, false);

  const nse::sim::RunResult hand =
      nse::sim::Simulation(nav, pm, src, cfg, wired, kSeed, nullptr, &npm)
          .run(kDedupHistories);

  // --- Arm B: de-duplication ON, through compile(). ----------------------
  const std::unique_ptr<RunSetup> setup = compile(scenario, repo_data());
  REQUIRE(setup->material_count() == 4); // the whole point of the arm
  const nse::sim::RunResult compiled =
      make_simulation(*setup).run(kDedupHistories);

  // --- The two must agree bit for bit. -----------------------------------
  REQUIRE(compiled.histories == hand.histories);
  REQUIRE(compiled.mean_source_energy == hand.mean_source_energy);
  REQUIRE(compiled.mean_deposited_energy == hand.mean_deposited_energy);
  REQUIRE(compiled.mean_escaped_energy == hand.mean_escaped_energy);
  REQUIRE(compiled.mean_q_released == hand.mean_q_released);

  const nse::tally::TrackLengthTally &cn = *setup->tallies().flux_neutron();
  const nse::tally::TrackLengthTally &cp = *setup->tallies().flux_photon();
  const nse::tally::EnergyDepositionTally &cd = *setup->tallies().deposition();
  for(std::size_t cell = 0; cell < volumes.size(); ++cell)
  {
    INFO("cell " << cell);
    require_same_moments(cd.results(cell), dep.results(cell));
    for(std::size_t b = 0; b < flux_n.bins(); ++b)
    {
      INFO("neutron bin " << b);
      require_same_moments(cn.region_results(cell, b),
                           flux_n.region_results(cell, b));
    }
    for(std::size_t b = 0; b < flux_p.bins(); ++b)
    {
      INFO("photon bin " << b);
      require_same_moments(cp.region_results(cell, b),
                           flux_p.region_results(cell, b));
    }
  }
}

TEST_CASE("compile: an all-ones importance column is inert", "[sim][compile]")
{
  // "Importances off" is spelled as "every importance is 1" - the loop's
  // crossing block computes a ratio of exactly 1 and draws no RNG, so this
  // must reproduce a run with no importance map at all, bit for bit.
  Scenario s = cask_scenario(kDedupHistories);
  s.physics.neutrons = false;
  s.source.species = ParticleType::photon;
  s.source.spectrum = SpectrumKind::mono;
  s.source.energy_MeV = 2.0;
  s.tallies.neutron.enabled = false;
  s.tallies.neutron.edges_MeV.clear();
  s.tallies.neutron.dose_table.clear();
  for(ShellSpec &shell : s.shells)
    shell.importance = 1.0;

  const std::unique_ptr<RunSetup> setup = compile(s, repo_data());
  const nse::sim::RunResult with_ones =
      make_simulation(*setup).run(kDedupHistories);

  // The same run with the column removed from LoopConfig entirely.
  const std::unique_ptr<RunSetup> other = compile(s, repo_data());
  nse::transport::LoopConfig bare = other->config();
  bare.vr.importances.clear();
  const nse::sim::RunResult without =
      nse::sim::Simulation(other->navigator(), other->photon_processes(),
                           other->source(), bare, other->tallies().view(),
                           s.seed, other->electron_processes(),
                           other->neutron_processes())
          .run(kDedupHistories);

  REQUIRE(with_ones.mean_deposited_energy == without.mean_deposited_energy);
  REQUIRE(with_ones.mean_escaped_energy == without.mean_escaped_energy);
  for(std::size_t cell = 0; cell < s.shells.size(); ++cell)
    for(std::size_t b = 0; b < setup->tallies().flux_photon()->bins(); ++b)
    {
      INFO("cell " << cell << " bin " << b);
      require_same_moments(
          setup->tallies().flux_photon()->region_results(cell, b),
          other->tallies().flux_photon()->region_results(cell, b));
    }
}

TEST_CASE("a compiled flux tally has bins+1 edges", "[sim][compile][tally]")
{
  // The invariant fold_cell_dose folds on. It reads spec.edges_MeV alongside
  // the tally's own bins(), and fold_flux_to_dose demands bins+1 edges - so if
  // those two ever disagree, a function report.hpp promises cannot throw
  // throws std::invalid_argument in the middle of writing a report.
  //
  // Nothing structural enforces the pairing. TrackLengthTally documents an
  // empty edge list as ONE total-flux bin, so a tally built without edges has
  // bins() == 1 and edges.size() == 0, which is the mismatch. The only thing
  // standing in the way is R17 refusing an ENABLED tally with fewer than two
  // edges, three seams away in scenario_validate.cpp.
  //
  // Note what pins what, because it is not what it first looks like: the
  // pairing assertions below hold for any scenario that HAS a decent grid, so
  // they stay green even with R17 gutted (driven - it was written that way
  // first and the poison did not redden it). What actually pins the
  // dependency is the refusal section, which requires the sub-two-edge
  // scenario not to compile at all.
  const auto require_paired = [](const RunSetup &setup, ParticleType species) {
    const nse::tally::TrackLengthTally *flux = setup.tallies().flux(species);
    if(flux == nullptr)
      return; // disabled: fold_cell_dose exits on the null tally first
    const auto &t = setup.scenario().tallies;
    const nse::sim::FluxTallySpec &spec =
        species == ParticleType::neutron  ? t.neutron
        : species == ParticleType::photon ? t.photon
                                          : t.electron;
    INFO("bins " << flux->bins() << ", edges " << spec.edges_MeV.size());
    REQUIRE(spec.edges_MeV.size() == flux->bins() + 1);
    REQUIRE(flux->bins() >= 1);
  };

  SECTION("the cask, both species tallied")
  {
    const std::unique_ptr<RunSetup> setup =
        compile(cask_scenario(4), repo_data());
    require_paired(*setup, ParticleType::neutron);
    require_paired(*setup, ParticleType::photon);
    require_paired(*setup, ParticleType::electron);
  }

  SECTION("R17 is the only thing standing between the fold and a mismatch")
  {
    // The section that gives this case its teeth. TrackLengthTally documents
    // an empty edge list as ONE total-flux bin, so an enabled tally with no
    // edges compiles to bins() == 1 against 0 edges - exactly the pairing
    // fold_flux_to_dose refuses. Nothing structural prevents it; R17 does, by
    // refusing the scenario outright. Assert the REFUSAL, because that is what
    // relaxing R17 changes: the pairing assertions above hold for any scenario
    // that has decent edges to begin with, and stay green while R17 is gutted.
    Scenario s = cask_scenario(4);
    s.tallies.neutron.edges_MeV.clear();
    REQUIRE_THROWS_AS(compile(s, repo_data()), std::invalid_argument);

    s = cask_scenario(4);
    s.tallies.neutron.edges_MeV = {1.0e-8}; // one edge is one too few
    REQUIRE_THROWS_AS(compile(s, repo_data()), std::invalid_argument);
  }

  SECTION("R17's own boundary: the smallest grid it admits is two edges")
  {
    // One bin, which is as close to the empty-edge mismatch as a validated
    // scenario is allowed to get.
    Scenario s = cask_scenario(4);
    s.tallies.neutron.edges_MeV = {1.0e-8, 2.0e1};
    s.tallies.photon.edges_MeV = {1.0e-2, 1.0e1};
    const std::unique_ptr<RunSetup> setup = compile(s, repo_data());
    require_paired(*setup, ParticleType::neutron);
    require_paired(*setup, ParticleType::photon);
    REQUIRE(setup->tallies().flux_neutron()->bins() == 1);

    // ... and it still folds, rather than throwing, at that minimum.
    REQUIRE_NOTHROW(nse::sim::fold_cell_dose(*setup, ParticleType::neutron, 0));
  }

  SECTION("a disabled tally has no tally at all, so nothing to pair")
  {
    Scenario s = cask_scenario(4);
    s.tallies.neutron.enabled = false;
    s.tallies.photon.enabled = false;
    const std::unique_ptr<RunSetup> setup = compile(s, repo_data());
    REQUIRE(setup->tallies().flux(ParticleType::neutron) == nullptr);
    REQUIRE(setup->tallies().flux(ParticleType::photon) == nullptr);
    REQUIRE_FALSE(
        nse::sim::fold_cell_dose(*setup, ParticleType::neutron, 0).available);
  }
}

// ===========================================================================
// G1-D11 - examples/cask.nse IS the cask
// ===========================================================================

TEST_CASE("examples/cask.nse is the cask this file describes",
          "[sim][compile][scenario_io][validation][committed]")
{
  // The committed reference scenario and the in-code cask above must be the
  // same run. If they ever drift, one of them is lying about what Phase 8
  // validated - so compare the whole value, not a few fields.
  const Scenario from_file = nse::sim::read_scenario_file(
      std::filesystem::path(NSE_EXAMPLES_DIR) / "cask.nse");
  Scenario expected = cask_scenario(from_file.histories);

  // The tally edges are the one exception to "compare the whole value", and it
  // is a portability rule rather than a weakening: they are pow()-derived, the
  // file carries the digits THIS machine's libm produced, and pow is not
  // required to be correctly rounded. Comparing them bit-exactly would fail on
  // macOS or Windows over a last-place difference that means nothing. So check
  // them numerically to a few ulp, then adopt the file's values so the
  // field-for-field comparison below still covers every other field exactly -
  // including that the edge COUNT and every other double are what they were.
  require_edges_match(from_file.tallies.neutron.edges_MeV,
                      expected.tallies.neutron.edges_MeV);
  require_edges_match(from_file.tallies.photon.edges_MeV,
                      expected.tallies.photon.edges_MeV);
  // The mesh's grid is the photon grid, so it is the same pow()-derived
  // column and gets the same treatment - checked numerically, then adopted, so
  // that every other field of the mesh section is still compared exactly.
  require_edges_match(from_file.tallies.mesh.edges_MeV,
                      expected.tallies.mesh.edges_MeV);
  expected.tallies.neutron.edges_MeV = from_file.tallies.neutron.edges_MeV;
  expected.tallies.photon.edges_MeV = from_file.tallies.photon.edges_MeV;
  expected.tallies.mesh.edges_MeV = from_file.tallies.mesh.edges_MeV;

  REQUIRE(from_file == expected);

  // ... and it compiles clean against the committed data.
  REQUIRE(nse::sim::validate(from_file, repo_data()).empty());
  Scenario one_history = from_file;
  one_history.histories = 1;
  const std::unique_ptr<RunSetup> setup = compile(one_history, repo_data());
  REQUIRE(setup->navigator().num_cells() == 6);
  REQUIRE(setup->material_count() == 4);
}

// ===========================================================================
// G3c M11 - the mesh reaches the loops through TallySet::view()
// ===========================================================================

namespace
{

// A small photon scenario with a mesh, small enough to run in a test: one
// water shell, a point source at the origin, an 8-voxel mesh well inside the
// shell so no voxel corner lands in unclaimed space.
Scenario meshed_scenario(nse::sim::MeshSpecies species,
                         nse::tally::MeshMode mode)
{
  Scenario s;
  s.name = "meshed";
  s.seed = 20260824;
  s.histories = 64;
  s.shells.push_back({"water", {"Water", {}}, 6.0, 6.0, 1.0});
  s.source.kind = SourceKind::point_isotropic;
  s.source.species = ParticleType::photon;
  s.source.spectrum = SpectrumKind::mono;
  s.source.energy_MeV = 2.0;
  s.tallies.deposition = true;

  nse::sim::MeshTallySpec &m = s.tallies.mesh;
  m.enabled = true;
  m.species = species;
  m.mode = mode;
  m.lo_cm = {-3.0, -3.0, -3.0};
  m.hi_cm = {3.0, 3.0, 3.0};
  m.nx = 2;
  m.ny = 2;
  m.nz = 2;
  m.edges_MeV = {0.01, 0.1, 0.5, 2.0};
  m.dose_table = "icru95_photon";
  return s;
}

} // namespace

TEST_CASE("compile: a scenario with no mesh wires four null slots",
          "[sim][compile][mesh]")
{
  const std::unique_ptr<RunSetup> setup =
      compile(water_shell_scenario(), repo_data());
  REQUIRE(setup->tallies().mesh() == nullptr);

  // The view is what the loops actually see, and "off" costs four null
  // pointers and one null check per flight segment.
  TallySet set(setup->scenario().tallies, setup->cell_volumes());
  const nse::transport::Tallies view = set.view();
  CHECK(view.mesh == nullptr);
  CHECK(view.mesh_photon == nullptr);
  CHECK(view.mesh_neutron == nullptr);
  CHECK(view.mesh_electron == nullptr);
}

TEST_CASE("compile: `species` picks the slot, and only that slot",
          "[sim][compile][mesh]")
{
  struct Case
  {
    nse::sim::MeshSpecies species;
    nse::tally::MeshTally *nse::transport::Tallies::*slot;
  };
  const Case cases[] = {
      {nse::sim::MeshSpecies::any, &nse::transport::Tallies::mesh},
      {nse::sim::MeshSpecies::photon, &nse::transport::Tallies::mesh_photon},
      {nse::sim::MeshSpecies::neutron, &nse::transport::Tallies::mesh_neutron},
      {nse::sim::MeshSpecies::electron,
       &nse::transport::Tallies::mesh_electron},
  };
  for(const Case &c : cases)
  {
    const Scenario s =
        meshed_scenario(c.species, nse::tally::MeshMode::ResponseWeighted);
    TallySet set(s.tallies, {1.0});
    const nse::transport::Tallies view = set.view();
    REQUIRE(set.mesh() != nullptr);
    // ONE mesh in ONE slot: the chosen one holds it and the other three stay
    // null. A `t.mesh = &*mesh_` that forgot to be a switch would put it in
    // every slot and double-count nothing visibly - the totals would balance.
    int wired = 0;
    for(nse::tally::MeshTally *nse::transport::Tallies::*slot :
        {&nse::transport::Tallies::mesh, &nse::transport::Tallies::mesh_photon,
         &nse::transport::Tallies::mesh_neutron,
         &nse::transport::Tallies::mesh_electron})
      if(view.*slot != nullptr)
        ++wired;
    CHECK(wired == 1);
    CHECK(view.*(c.slot) == set.mesh());
  }
}

TEST_CASE("compile: a compiled meshed run equals a hand-wired one bit for bit",
          "[sim][compile][mesh][validation]")
{
  // The A/B this file exists for, extended to the mesh: the tally the seam
  // builds from a spec must be the tally someone would have written by hand,
  // voxel by voxel and moment by moment. A wrong grid, a wrong mode or a
  // response built at the wrong energies would all show here, and none of them
  // would show in a total.
  const Scenario s = meshed_scenario(nse::sim::MeshSpecies::photon,
                                     nse::tally::MeshMode::ResponseWeighted);
  const std::unique_ptr<RunSetup> setup = compile(s, repo_data());
  const nse::sim::RunResult compiled_result =
      make_simulation(*setup).run(s.histories);
  const nse::tally::MeshTally *compiled = setup->tallies().mesh();
  REQUIRE(compiled != nullptr);

  // Arm B: the same mesh, built by hand from the same numbers, scored by the
  // same loops through a hand-filled Tallies.
  const nse::tally::FluxToDoseTable *table =
      nse::tally::find_dose_table("icru95_photon");
  REQUIRE(table != nullptr);
  nse::tally::MeshTally by_hand(
      nse::tally::MeshGrid({-3.0, -3.0, -3.0}, {3.0, 3.0, 3.0}, 2, 2, 2),
      nse::tally::MeshResponse::from_flux_to_dose(s.tallies.mesh.edges_MeV,
                                                  *table));
  //
  // EVERYTHING BUT THE MESH COMES FROM THE SAME COMPILED SETUP, deliberately:
  // that is what makes a difference here attributable to the seam under test
  // rather than to a re-derived geometry or a re-bound material. The compiled
  // mesh is left unwired in this arm, so it stays empty and the slot check
  // still sees one pointer per slot.
  std::unique_ptr<RunSetup> setup_b = compile(s, repo_data());
  nse::transport::Tallies wired = setup_b->tallies().view();
  wired.mesh_photon = &by_hand;
  const nse::sim::RunResult hand_result =
      nse::sim::Simulation(
          setup_b->navigator(), setup_b->photon_processes(), setup_b->source(),
          setup_b->config(), wired, setup_b->scenario().seed,
          setup_b->electron_processes(), setup_b->neutron_processes())
          .run(s.histories);
  REQUIRE(hand_result.histories == compiled_result.histories);

  REQUIRE(by_hand.same_shape_as(*compiled));
  REQUIRE(by_hand.voxels() == 8);
  REQUIRE(by_hand.histories() == compiled->histories());
  int non_zero = 0;
  for(std::size_t v = 0; v < compiled->voxels(); ++v)
  {
    INFO("voxel " << v);
    require_same_moments(compiled->voxel_results(v), by_hand.voxel_results(v));
    if(compiled->voxel_flux(v) > 0.0)
      ++non_zero;
  }
  // An all-zero mesh would satisfy every assertion above without testing one.
  REQUIRE(non_zero == 8);
}

TEST_CASE("V-P9c at run level: the same file with `mode` flipped",
          "[sim][compile][mesh][validation]")
{
  // The gate's own words are "same seed, same scenario", and from M11 that is
  // literally one key: the mode-A dose map and the mode-B spectrum folded
  // afterwards are two arrangements of the same arithmetic over the same
  // segments, so they must agree voxel by voxel to round-off.
  //
  // What makes it one key is that `edges_MeV` serves both modes (G3c-D2). A
  // format in which mode A took a table and mode B took edges could not
  // express this comparison at all without changing two things at once.
  const Scenario a = meshed_scenario(nse::sim::MeshSpecies::photon,
                                     nse::tally::MeshMode::ResponseWeighted);
  Scenario b = a;
  b.tallies.mesh.mode = nse::tally::MeshMode::EnergyBinned;

  const std::unique_ptr<RunSetup> setup_a = compile(a, repo_data());
  const std::unique_ptr<RunSetup> setup_b = compile(b, repo_data());
  make_simulation(*setup_a).run(a.histories);
  make_simulation(*setup_b).run(b.histories);

  const nse::tally::MeshTally *mode_a = setup_a->tallies().mesh();
  const nse::tally::MeshTally *mode_b = setup_b->tallies().mesh();
  REQUIRE(mode_a != nullptr);
  REQUIRE(mode_b != nullptr);
  REQUIRE(mode_a->bins() == 1);
  REQUIRE(mode_b->bins() == a.tallies.mesh.edges_MeV.size() - 1);

  const nse::tally::FluxToDoseTable *table =
      nse::tally::find_dose_table("icru95_photon");
  REQUIRE(table != nullptr);
  int non_zero = 0;
  for(std::size_t v = 0; v < mode_a->voxels(); ++v)
  {
    INFO("voxel " << v);
    const double dose_a = mode_a->voxel_flux(v);
    const double dose_b = nse::tally::fold_flux_to_dose(
        a.tallies.mesh.edges_MeV, mode_b->voxel_spectrum(v), *table);
    REQUIRE_THAT(dose_a, Catch::Matchers::WithinRel(dose_b, 1e-12));
    if(dose_a > 0.0)
      ++non_zero;
  }
  REQUIRE(non_zero == 8);
}

TEST_CASE("compile: a mesh validate() accepts never throws out of compile()",
          "[sim][compile][mesh]")
{
  // THE CONTRACT BETWEEN THE TWO FUNCTIONS, driven at the shapes that are
  // closest to a constructor's own refusal. Each of these is a scenario
  // validate() passes; each would throw out of MeshGrid, MeshTally or
  // MeshResponse::from_flux_to_dose if the rule beside it were dropped.
  const auto accepts_and_compiles = [](const Scenario &s) {
    INFO("problems: " << (nse::sim::validate(s, repo_data()).empty()
                              ? std::string("<none>")
                              : nse::sim::validate(s, repo_data())[0]));
    REQUIRE(nse::sim::validate(s, repo_data()).empty());
    REQUIRE_NOTHROW(compile(s, repo_data()));
  };

  // The defaults, switched on: a one-voxel unit box, which is useless and
  // valid. This is the edit a user is most likely to make by hand.
  Scenario s = water_shell_scenario();
  s.tallies.mesh.enabled = true;
  accepts_and_compiles(s);

  // Mode A with no table: the null response, R = 1, and no edge grid at all.
  s = meshed_scenario(nse::sim::MeshSpecies::any,
                      nse::tally::MeshMode::ResponseWeighted);
  s.tallies.mesh.dose_table.clear();
  s.tallies.mesh.edges_MeV.clear();
  accepts_and_compiles(s);
  REQUIRE(compile(s, repo_data())->tallies().mesh()->response().empty());

  // The budget at its exact boundary, in both modes: R27 accepts equality, so
  // MeshTally::checked_size must too.
  s = meshed_scenario(nse::sim::MeshSpecies::any,
                      nse::tally::MeshMode::ResponseWeighted);
  s.tallies.mesh.max_accumulators = 8;
  accepts_and_compiles(s);
  s.tallies.mesh.mode = nse::tally::MeshMode::EnergyBinned;
  s.tallies.mesh.max_accumulators = 8 * 3;
  accepts_and_compiles(s);

  // A grid whose bin midpoints sit exactly on the table's own ends - R30's
  // boundary, and from_flux_to_dose's.
  const nse::tally::FluxToDoseTable *table =
      nse::tally::find_dose_table("icru95_photon");
  REQUIRE(table != nullptr);
  s = meshed_scenario(nse::sim::MeshSpecies::any,
                      nse::tally::MeshMode::ResponseWeighted);
  // (Strictly ascending is R28's, so the duplicated edges that would put a
  // midpoint exactly ON each end are nudged apart, which keeps the midpoints
  // at the ends to within a rounding.)
  s.tallies.mesh.edges_MeV = {table->e_min(), table->e_min() * 1.0000001,
                              table->e_max() * 0.9999999, table->e_max()};
  accepts_and_compiles(s);

  // A box whose voxel VOLUME is extreme but still finite and positive, at both
  // ends. R25's third clause refuses the product that overflows or underflows,
  // and MeshGrid refuses the same product - so what has to be pinned from this
  // side is that neither of them refuses a box that merely LOOKS extreme.
  s = meshed_scenario(nse::sim::MeshSpecies::any,
                      nse::tally::MeshMode::ResponseWeighted);
  s.tallies.mesh.lo_cm.x = -1e150;
  s.tallies.mesh.hi_cm.x = 1e150;
  accepts_and_compiles(s);
  s.tallies.mesh.lo_cm.x = 0.0;
  s.tallies.mesh.hi_cm.x = 1e-120;
  accepts_and_compiles(s);
}

// ===========================================================================
// G4d T11 - the recorder reaches the loops through RunSetup::instrumentation()
// ===========================================================================

namespace
{

// water_shell_scenario() with recording on, at caps small enough to be read
// assertion by assertion and DISTINCT from each other, so that a compile() or
// a RunSetup that paired two of them would fail rather than pass symmetrically.
//
// COUPLED, and that is the point rather than a detail: under kerma a photon run
// records photon primaries and nothing else, so the instrument would reach ONE
// of the three loops and the A/B below would still be green. Coupled, the same
// eight histories produce electron secondaries too, so the recorder RunSetup
// owns is asked for by two loops rather than one. It costs an electron bind and
// milliseconds.
Scenario recording_scenario()
{
  Scenario s = water_shell_scenario();
  s.name = "recording water shell";
  s.physics.coupling = CouplingMode::coupled;
  s.histories = 8;
  s.tracks.enabled = true;
  s.tracks.caps.max_histories = 3;
  s.tracks.caps.max_vertices_per_track = 64;
  s.tracks.caps.max_vertices = 4096;
  return s;
}

// Two recorders hold the same picture: the same tracks in the same order, each
// with the same vertices in the same order, and the same drop counters.
void require_same_tracks(const nse::transport::TrackRecorder &a,
                         const nse::transport::TrackRecorder &b)
{
  REQUIRE(a.tracks().size() == b.tracks().size());
  REQUIRE(a.vertices().size() == b.vertices().size());
  CHECK(a.tracks_dropped() == b.tracks_dropped());
  CHECK(a.vertices_dropped() == b.vertices_dropped());
  for(std::size_t t = 0; t < a.tracks().size(); ++t)
  {
    INFO("track " << t);
    const nse::transport::Track &x = a.tracks()[t];
    const nse::transport::Track &y = b.tracks()[t];
    CHECK(x.history == y.history);
    CHECK(x.species == y.species);
    CHECK(x.end == y.end);
    CHECK(x.truncated == y.truncated);
    CHECK(x.start_energy == y.start_energy);
    CHECK(x.start_weight == y.start_weight);
    REQUIRE(x.vertex_count == y.vertex_count);
    for(std::size_t v = 0; v < x.vertex_count; ++v)
    {
      INFO("vertex " << v);
      // BIT-EXACT, not within a tolerance: a track is a RECORD rather than a
      // sample, so the polyline either is where the particle went or it is not.
      CHECK(a.vertices()[x.first_vertex + v].position ==
            b.vertices()[y.first_vertex + v].position);
      CHECK(a.vertices()[x.first_vertex + v].energy ==
            b.vertices()[y.first_vertex + v].energy);
    }
  }
}

} // namespace

TEST_CASE("compile: a scenario that does not ask for tracks wires no recorder",
          "[sim][compile][tracks]")
{
  // OFF IS A NULL POINTER, which is what makes every pre-G4 scenario compile to
  // the run it compiled to before the stage: the loops take the all-null
  // Instrumentation they have accepted and ignored since G4a.
  const std::unique_ptr<RunSetup> setup =
      compile(water_shell_scenario(), repo_data());
  REQUIRE_FALSE(setup->scenario().tracks.enabled);
  CHECK(setup->recorder() == nullptr);
  CHECK(setup->instrumentation().tracks == nullptr);
}

TEST_CASE("compile: `[tracks]` builds the recorder, caps and all",
          "[sim][compile][tracks]")
{
  const Scenario s = recording_scenario();
  const std::unique_ptr<RunSetup> setup = compile(s, repo_data());
  REQUIRE(setup->recorder() != nullptr);
  CHECK(setup->instrumentation().tracks == setup->recorder());

  // The caps arrive whole and unpermuted - the property TrackSpec holds a
  // TrackCaps rather than three integers of its own in order to get for free,
  // asserted anyway because "for free" is a claim about code that could change.
  CHECK(setup->recorder()->caps() == s.tracks.caps);
  CHECK(setup->recorder()->caps().max_histories == 3);
  CHECK(setup->recorder()->caps().max_vertices_per_track == 64);
  CHECK(setup->recorder()->caps().max_vertices == 4096);

  // Nothing has run, so the picture is empty and closed - which is also what
  // the merge door demands of anything folded into it.
  CHECK(setup->recorder()->tracks().empty());
  CHECK_FALSE(setup->recorder()->open());
}

TEST_CASE("compile: a compiled recording run equals a hand-wired one",
          "[sim][compile][tracks][validation]")
{
  // THE A/B THIS FILE EXISTS FOR, extended to the recorder the way it already
  // reaches the mesh: the instrument the seam builds from a spec must record
  // what someone wiring it by hand would have recorded - track for track and
  // vertex for vertex, not to a tolerance.
  const Scenario s = recording_scenario();
  const std::unique_ptr<RunSetup> setup = compile(s, repo_data());
  const nse::sim::RunResult compiled_result =
      make_simulation(*setup).run(s.histories);
  const nse::transport::TrackRecorder *compiled = setup->recorder();
  REQUIRE(compiled != nullptr);

  // Arm B: the same caps, wired by hand into the Simulation's trailing
  // argument. EVERYTHING ELSE COMES FROM A COMPILED SETUP, deliberately, so a
  // difference here is attributable to the seam under test rather than to a
  // re-derived geometry or a re-bound material. Arm B's own compiled recorder
  // is left unwired and therefore stays empty.
  std::unique_ptr<RunSetup> setup_b = compile(s, repo_data());
  nse::transport::TrackRecorder by_hand(s.tracks.caps);
  const nse::sim::RunResult hand_result =
      nse::sim::Simulation(setup_b->navigator(), setup_b->photon_processes(),
                           setup_b->source(), setup_b->config(),
                           setup_b->tallies().view(), setup_b->scenario().seed,
                           setup_b->electron_processes(),
                           setup_b->neutron_processes(),
                           nse::transport::Instrumentation{&by_hand})
          .run(s.histories);
  REQUIRE(hand_result.histories == compiled_result.histories);
  REQUIRE(setup_b->recorder()->tracks().empty());

  // An empty picture would satisfy every comparison below without testing one,
  // and a photon-only one would leave two of the three loops unasked. MORE
  // tracks than in-scope histories means secondaries were recorded, and more
  // than one species means the electron loop reached the same recorder.
  REQUIRE(compiled->tracks().size() > s.tracks.caps.max_histories);
  REQUIRE(compiled->vertices().size() > compiled->tracks().size());
  bool photon = false, electron = false;
  for(const nse::transport::Track &t : compiled->tracks())
  {
    photon = photon || t.species == ParticleType::photon;
    electron = electron || t.species == ParticleType::electron;
  }
  REQUIRE(photon);
  REQUIRE(electron);
  require_same_tracks(*compiled, by_hand);

  // And the history gate did what it says: only histories below the cap, and
  // the cap is BELOW the run's history count, so the gate is being exercised
  // rather than merely satisfied.
  REQUIRE(s.tracks.caps.max_histories < s.histories);
  for(const nse::transport::Track &t : compiled->tracks())
    CHECK(t.history < s.tracks.caps.max_histories);
}

TEST_CASE("compile: recording changes no number a tally reports",
          "[sim][compile][tracks][validation]")
{
  // The scenario seam's half of the claim G4c pinned at loop level: a recorder
  // scores into no tally and draws no random number, so turning it ON in the
  // FILE must move nothing. Same scenario twice, one key apart.
  Scenario on = recording_scenario();
  Scenario off = on;
  off.tracks.enabled = false;

  const std::unique_ptr<RunSetup> setup_on = compile(on, repo_data());
  const std::unique_ptr<RunSetup> setup_off = compile(off, repo_data());
  const nse::sim::RunResult r_on = make_simulation(*setup_on).run(on.histories);
  const nse::sim::RunResult r_off =
      make_simulation(*setup_off).run(off.histories);

  CHECK(r_on.mean_source_energy == r_off.mean_source_energy);
  CHECK(r_on.mean_deposited_energy == r_off.mean_deposited_energy);
  CHECK(r_on.mean_escaped_energy == r_off.mean_escaped_energy);
  const nse::tally::EnergyDepositionTally *dep_on =
      setup_on->tallies().deposition();
  const nse::tally::EnergyDepositionTally *dep_off =
      setup_off->tallies().deposition();
  REQUIRE(dep_on != nullptr);
  REQUIRE(dep_off != nullptr);
  require_same_moments(dep_on->results(0), dep_off->results(0));
  // A run that deposited nothing would pass the line above for the wrong
  // reason.
  REQUIRE(dep_on->results(0).mean() > 0.0);
  // And the recording arm did record.
  REQUIRE(setup_on->recorder() != nullptr);
  REQUIRE_FALSE(setup_on->recorder()->tracks().empty());
}

TEST_CASE("ONE SETUP, ONE RUN: a second run appends the same tracks again",
          "[sim][compile][tracks]")
{
  // THE RECORDER JOINS A SENTENCE THE TALLIES ALREADY CARRY, and the shape of
  // what it does there is different enough to be worth pinning rather than
  // inferring. A TallySet re-scores the identical sample into the same
  // accumulators - the means hold still and the error bars shrink. A recorder
  // has no accumulator, so the second pass APPENDS a second copy of the same
  // tracks, truncated by the total cap wherever it lands.
  //
  // It is not a defect and nothing refuses it: the master's tracks are all
  // closed, so the merge door has nothing to object to. It is invisible to
  // nse_cli, which compiles once and runs once, and it is exactly what a GUI
  // pressing Run twice would hit - which is why it is written down here, in
  // run_setup.hpp and in docs/edge_cases.txt rather than discovered in G5.
  const Scenario s = recording_scenario();
  const std::unique_ptr<RunSetup> setup = compile(s, repo_data());
  nse::sim::Simulation sim = make_simulation(*setup);

  sim.run(s.histories);
  const std::size_t tracks_once = setup->recorder()->tracks().size();
  const std::size_t vertices_once = setup->recorder()->vertices().size();
  REQUIRE(tracks_once > 0);

  sim.run(s.histories);
  CHECK(setup->recorder()->tracks().size() == 2 * tracks_once);
  CHECK(setup->recorder()->vertices().size() == 2 * vertices_once);
  // The SAME tracks, in the same order: the second half repeats the first.
  for(std::size_t t = 0; t < tracks_once; ++t)
  {
    INFO("track " << t);
    CHECK(setup->recorder()->tracks()[t].history ==
          setup->recorder()->tracks()[tracks_once + t].history);
    CHECK(setup->recorder()->tracks()[t].vertex_count ==
          setup->recorder()->tracks()[tracks_once + t].vertex_count);
  }
}
