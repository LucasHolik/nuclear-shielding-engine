#include "nse/sim/run_setup.hpp"

#include "nse/data/presets.hpp"

#include <charconv>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <string>
#include <utility>

namespace nse::sim
{

namespace
{

using data::MaterialComposition;
using geometry::Axis;
using geometry::CsgGeometryBuilder;
using geometry::Shape;
using geometry::ShapeHandle;

// What one shell's material needs from the DataSet, given the run's physics.
// Photon binding is unconditional: secondary photons ride the shared stack
// from every species, so a run without photon cross sections cannot transport
// what it produces.
data::BindRequest bind_request(const Scenario &s, const MaterialComposition &m,
                               const data::MsConfig *ms)
{
  data::BindRequest request;
  request.photon = true;
  request.neutron = s.physics.neutrons;
  request.electron = transports_electrons(s);
  if(request.electron)
  {
    request.thresholds = data::ElectronThresholds{
        s.physics.electrons.w_cut_MeV, s.physics.electrons.k_cut_MeV};
    request.ms = ms;
  }
  if(request.neutron)
    request.thermal_law = m.thermal_law;
  return request;
}

transport::LoopConfig make_config(const Scenario &s,
                                  std::vector<double> importances)
{
  transport::LoopConfig cfg;
  cfg.energy_cutoff = s.physics.energy_cutoff_MeV;
  cfg.vr.implicit_capture = s.vr.implicit_capture;
  cfg.vr.roulette = s.vr.roulette;
  cfg.vr.roulette_weight = s.vr.roulette_weight;
  cfg.vr.roulette_survival = s.vr.roulette_survival;
  cfg.vr.weight_cutoff = s.vr.weight_cutoff;
  // The importance column is always wired. An all-ones column is bit-for-bit
  // identical to leaving it empty: the loop's crossing block computes a ratio
  // of exactly 1 and takes neither the split nor the roulette branch, so no
  // RNG is drawn (flight_loop.hpp). "Importances off" is therefore spelled as
  // "every importance is 1", with no second representation.
  cfg.vr.importances = std::move(importances);

  // The electron switches reach LoopConfig only when the run transports
  // charged particles (docs/scenario_format.md 3.5). Under kerma with a
  // neutral source they are inert, and leaving the engine defaults in place
  // keeps such a run identical to a pre-Phase-9 hand-wired one.
  if(transports_electrons(s))
  {
    const ElectronSwitches &e = s.physics.electrons;
    cfg.electron_w_cut = e.w_cut_MeV;
    cfg.electron_k_cut = e.k_cut_MeV;
    cfg.electron_f_max = e.f_max;
    cfg.electron_ms = e.ms;
    cfg.electron_ms_model = e.ms_model;
    cfg.electron_s_max = e.s_max;
    cfg.electron_exact_boundaries = e.exact_boundaries;
    cfg.electron_straggling = e.straggling;
  }
  return cfg;
}

// The highest energy this source can emit. `mono` emits exactly its energy;
// the Watt sampler resamples whole above its ceiling and returns a draw in
// (0, e_max), so e_max is the supremum and is itself never emitted.
//
// A SWITCH, not the ternary this was, and for the same reason make_inner_source
// below is one: -Wall's -Wswitch plus NSE_WERROR makes a new SpectrumKind a
// BUILD failure here rather than a silent fallthrough. That matters more here
// than anywhere else in the file, because the value feeds the 2b data-window
// ceiling - a new spectrum quietly answering with `energy_MeV` would not fail
// to build or fail to run, it would pass a safety check it had never been
// measured against. The containment rule ("one new enum value plus one branch
// in this TU") is only a rule if the compiler is the one asking.
double max_source_energy(const SourceSpec &spec)
{
  switch(spec.spectrum)
  {
  case SpectrumKind::mono:
    return spec.energy_MeV;
  case SpectrumKind::watt:
    return spec.watt_e_max_MeV;
  }
  throw std::invalid_argument("compile: unknown source spectrum");
}

// Numbers inside a message, in the SHORTEST form that parses back to the same
// double. Two things ride on that, and only the first is shared with
// scenario_validate.cpp's num():
//
//   * LOCALE. std::to_chars is locale-independent by definition, so a GUI
//     process that imbued a comma-decimal global locale cannot turn "20 MeV"
//     into "20,0 MeV" here (D-E). It needs no imbue to say so.
//   * ROUND TRIP, which is this message's alone. The 2b sentences below do
//     not merely REPORT a bound, they tell the user to set a key TO it - so
//     the printed bound has to be a value that is then accepted. At the
//     stream default of six significant digits water's photon ceiling of
//     101.1579 MeV prints as "101.158", which is ABOVE the ceiling: a user
//     who does exactly what the message says gets the same refusal back, word
//     for word, with no indication of what changed. The floor end was correct
//     only by luck (its rounding happened to go the safe way). Shortest
//     round-trip removes the luck from both ends.
//
// It is deliberately NOT the writer's format_double (precision 17): that one
// is a byte-exactness contract for a file, and "9.9999999999999991e-05" in a
// sentence is a digit longer than the truth needs.
std::string num(double v)
{
  char buffer[40];
  const std::to_chars_result result =
      std::to_chars(buffer, buffer + sizeof(buffer), v);
  return std::string(buffer, result.ptr);
}

// The one branch point for source kinds and spectra (the containment rule):
// a new kind is a new enum value plus a case here.
std::unique_ptr<transport::Source> make_inner_source(const SourceSpec &spec)
{
  switch(spec.kind)
  {
  case SourceKind::point_isotropic:
    return std::make_unique<transport::PointIsotropic>(
        spec.energy_MeV, spec.position, spec.species);
  case SourceKind::pencil_beam:
    return std::make_unique<transport::PencilBeam>(
        spec.energy_MeV, spec.position, spec.direction, spec.species);
  }
  throw std::invalid_argument("compile: unknown source kind");
}

} // namespace

RunSetup::~RunSetup() = default;

std::vector<double> shell_volumes(const Scenario &scenario)
{
  // pi r^2 * 2h differences. Exact for this parametric geometry; a general
  // CSG tree would need a user-supplied or stochastic volume (edge_cases).
  std::vector<double> volumes;
  volumes.reserve(scenario.shells.size());
  double previous = 0.0;
  for(const ShellSpec &shell : scenario.shells)
  {
    const double v = std::numbers::pi * shell.outer_radius_cm *
                     shell.outer_radius_cm * 2.0 * shell.half_height_cm;
    volumes.push_back(v - previous);
    previous = v;
  }
  return volumes;
}

std::unique_ptr<RunSetup> compile(const Scenario &scenario,
                                  const data::DataSet &data)
{
  // One rule set, two consumers: the GUI lists every message, compile()
  // throws on the first (D1).
  const std::vector<std::string> problems = validate(scenario, data);
  if(!problems.empty())
    throw std::invalid_argument("scenario is not valid: " + problems.front());

  std::unique_ptr<RunSetup> setup(new RunSetup());
  setup->scenario_ = scenario;

  // --- 1. de-duplicate materials by composition --------------------------
  // The cask names Air twice and Steel twice, and a neutron bind rebuilds a
  // union grid, so this is the difference between one and two expensive binds
  // each. Sharing one Material across cells is numerically identical to
  // per-shell copies: a bound Material is const during transport and the
  // engine has no mutable state (verified by sweep, G1-O2 pins it by test).
  std::vector<MaterialComposition> distinct;
  setup->cell_material_.reserve(scenario.shells.size());
  for(const ShellSpec &shell : scenario.shells)
  {
    const MaterialComposition *m = resolve_material(shell.material);
    if(m == nullptr) // validate() ruled this out; belt and braces
      throw std::invalid_argument("compile: unresolved material '" +
                                  shell.material.preset + "'");
    std::size_t index = distinct.size();
    for(std::size_t i = 0; i < distinct.size(); ++i)
      if(distinct[i] == *m)
      {
        index = i;
        break;
      }
    if(index == distinct.size())
      distinct.push_back(*m);
    setup->cell_material_.push_back(index);
  }

  // --- 2. bind each distinct material ------------------------------------
  data::MsConfig ms;
  ms.mu_cut = scenario.physics.electrons.mu_cut;
  const data::MsConfig *ms_ptr =
      transports_electrons(scenario) && scenario.physics.electrons.ms ? &ms
                                                                      : nullptr;
  setup->materials_.reserve(distinct.size());
  for(const MaterialComposition &m : distinct)
  {
    auto material = std::make_unique<data::Material>(data::make_material(m));
    data.bind(*material, bind_request(scenario, m, ms_ptr));
    setup->materials_.push_back(std::move(material));
  }

  // --- 2b. the run must fit the bound data windows ------------------------
  // TWO questions - is the transport cutoff below some grid's floor, is the
  // source above some grid's ceiling - each asked ONCE, over every library
  // this run binds, and answered by the TIGHTEST bound. Three separate checks
  // in source order would race: the photon window is tighter than the electron
  // one at both ends in the committed libraries, so an electron-window check
  // that ran second could never fire, and a test for it would pass on the
  // photon message. One question, one sentence, naming the library that
  // actually stops the run.
  //
  // None of this can be a validate() rule, and that is the load-bearing
  // reason it lives here: a window is the union/intersection of the BOUND
  // evaluations, so it exists only once a Material has been bound, and
  // validate() consults the DataSet for availability and never for physics.
  // It is the same bucket as a bind failure, which every caller of compile()
  // already handles: nse_cli exits 1 and the app reports the sentence beside
  // the geometry.
  //
  // WHICH LIBRARY APPLIES:
  //   * PHOTON, unconditionally and at both ends. Every run photon-binds,
  //     because secondary photons ride the shared stack from every species.
  //     The ceiling is therefore asked of the source whatever its species: a
  //     photon can be born carrying as much energy as its parent. That is not
  //     hypothetical - water's electron window tops out at 106.4 MeV and its
  //     photon window at 101.2, and a 105 MeV electron source with a finite
  //     electron_k_cut (the Class II mode, where radiative loss becomes a
  //     discrete photon) dies on "xs table (z=1, table=1): energy 104.321903
  //     MeV outside table coverage [0.000098, 103.216709]" - a hard
  //     bremsstrahlung photon just below its parent's energy. The floor is
  //     asked of the transport cutoff: the flight loop terminates a photon at
  //     or below the cutoff and looks its cross sections up otherwise, so a
  //     lower cutoff leaves a band where a photon is alive and unlookupable.
  //     That band is entered RARELY - a 20-history probe at a cutoff of
  //     5e-324 never reached it, because absorption dominates long before
  //     100 eV - which makes it the worst shape rather than a harmless one:
  //     a short run passes and a long one dies on an unlucky fluorescence
  //     photon.
  //   * ELECTRON, when the run transports charged particles (under kerma with
  //     a neutral source no electron table is ever consulted). Floor: the
  //     ElectronLoop walks the restricted range table from the cutoff up, so
  //     a cutoff below the grid is a RangeError on the first electron
  //     ("electron energy 1e-05 MeV outside stopping-table coverage"), naming
  //     neither the knob nor the value to use. Ceiling: an electron/positron
  //     primary. Both are correct and both are currently SHADOWED by the
  //     photon window for the committed libraries; they are kept because the
  //     window is a property of the data, not of this code, and a regenerated
  //     library can move either end (test_run_setup.cpp pins which one is
  //     tighter, so the shadowing cannot change unnoticed).
  //   * NEUTRON, ceiling only, and only for a neutron source: the NeutronLoop
  //     has no E_cut (thermal neutrons ARE the signal, so it floors on the
  //     data window itself), and nothing up-scatters past the top. This is the
  //     one that bites today - 20 MeV against the photon window's 100 - and
  //     with a Watt spectrum it is the worst shape there is, because the tail
  //     above the ceiling is rare: a short run passes and a long one dies
  //     hours in.
  //
  // Equality is inside the window at both ends: the lookups are inclusive,
  // and the Watt sampler returns a draw in (0, e_max), so e_max itself is
  // never emitted - which is what the committed cask relies on.
  {
    const bool charged_source =
        scenario.source.species == transport::ParticleType::electron ||
        scenario.source.species == transport::ParticleType::positron;
    const bool neutron_source =
        scenario.physics.neutrons &&
        scenario.source.species == transport::ParticleType::neutron;
    const double e_source = max_source_energy(scenario.source);

    // The tightest bound of each kind, and which library and material set it.
    double floor = 0.0;
    double ceiling = std::numeric_limits<double>::infinity();
    const char *floor_library = "";
    const char *ceiling_library = "";
    const std::string *floor_material = nullptr;
    const std::string *ceiling_material = nullptr;
    for(const std::unique_ptr<data::Material> &m : setup->materials_)
    {
      const auto lowest = [&](double value, const char *library) {
        if(value < ceiling)
        {
          ceiling = value;
          ceiling_library = library;
          ceiling_material = &m->name();
        }
      };
      const auto highest = [&](double value, const char *library) {
        if(value > floor)
        {
          floor = value;
          floor_library = library;
          floor_material = &m->name();
        }
      };
      highest(m->photon_e_min(), "photon");
      lowest(m->photon_e_max(), "photon");
      if(transports_electrons(scenario))
      {
        highest(m->electron_e_min(), "electron");
        if(charged_source)
          lowest(m->electron_e_max(), "electron");
      }
      if(neutron_source)
        lowest(m->neutron_e_max(), "neutron");
    }

    if(e_source > ceiling)
      throw std::invalid_argument(
          "compile: the source reaches " + num(e_source) + " MeV, above the " +
          num(ceiling) + " MeV ceiling of the " + ceiling_library +
          " data bound for material '" + *ceiling_material +
          "'; lower the source energy (watt_e_max_MeV for a Watt spectrum) to "
          "that value or below.");
    if(scenario.physics.energy_cutoff_MeV < floor)
      throw std::invalid_argument(
          "compile: the transport cutoff is " +
          num(scenario.physics.energy_cutoff_MeV) + " MeV, below the " +
          num(floor) + " MeV floor of the " + floor_library +
          " data bound for material '" + *floor_material +
          "'; raise energy_cutoff_MeV to that value or above (a particle "
          "between the two is alive and has no cross section to look up).");
  }

  // --- 3. geometry: nested shells, each cylinder_i minus cylinder_{i-1} ---
  CsgGeometryBuilder builder;
  ShapeHandle previous;
  for(std::size_t i = 0; i < scenario.shells.size(); ++i)
  {
    const ShellSpec &shell = scenario.shells[i];
    ShapeHandle cylinder = Shape::cylinder(
        Axis::z, {0.0, 0.0, 0.0}, shell.outer_radius_cm, shell.half_height_cm);
    builder.add_cell(previous ? Shape::difference_of(cylinder, previous)
                              : cylinder,
                     setup->materials_[setup->cell_material_[i]].get());
    previous = std::move(cylinder);
  }
  setup->navigator_ =
      std::make_unique<geometry::CsgNavigator>(builder.compile());

  // --- 4. per-cell volumes, analytically ---------------------------------
  // Through the shared formula, so what R23 validated is what the run tallies
  // with. Every volume here is finite and > 0: R23 said so before compile()
  // got past validate().
  setup->volumes_ = shell_volumes(scenario);
  std::vector<double> importances;
  importances.reserve(scenario.shells.size());
  for(const ShellSpec &shell : scenario.shells)
    importances.push_back(shell.importance);

  // --- 5. tallies, source, config, process sets --------------------------
  setup->tallies_ =
      std::make_unique<TallySet>(scenario.tallies, setup->volumes_);

  // The recorder is built HERE and not in the TallySet (G4-D11): a track sink
  // scores nothing, so it is a sibling of the tallies rather than one of them,
  // the same line the Scenario and the file format both draw. Off is
  // std::nullopt, which reaches the loops as the all-null Instrumentation they
  // have accepted and ignored since G4a - so a scenario that does not ask for
  // tracks compiles to the run it compiled to before this stage, branch for
  // branch.
  //
  // The caps go over WHOLE. There is no field-by-field transcription here to
  // get wrong, which is the whole reason TrackSpec holds a TrackCaps rather
  // than three integers of its own (scenario.hpp). R31 has already refused a
  // zero cap, so the constructor's own refusal cannot fire on a scenario that
  // reached this line.
  if(scenario.tracks.enabled)
    setup->recorder_.emplace(scenario.tracks.caps);

  setup->inner_source_ = make_inner_source(scenario.source);
  if(scenario.source.spectrum == SpectrumKind::watt)
    setup->watt_source_ = std::make_unique<transport::WattSpectrumSource>(
        *setup->inner_source_, scenario.source.watt_a_MeV,
        scenario.source.watt_b_per_MeV, scenario.source.watt_e_max_MeV);

  setup->config_ = make_config(scenario, std::move(importances));

  // Process sets come from the existing factories; adding a Process never
  // touches this file (Open/Closed).
  const data::RelaxationData *relaxation =
      scenario.physics.photon_cascade ? data.relaxation() : nullptr;
  setup->photon_processes_ = physics::make_photon_processes(
      relaxation, scenario.physics.production_cutoff_MeV,
      scenario.physics.coupling == CouplingMode::coupled);
  // NOT gated on photon_cascade, deliberately: make_electron_processes'
  // relaxation pointer must MATCH the one bind_electron was given (its
  // contract), and DataSet::bind always passes the DataSet's. photon_cascade
  // switches the PHOTOELECTRIC cascade; gating this on it would leave a
  // manager without relaxation reading a Material bound with it.
  if(transports_electrons(scenario))
    setup->electron_processes_ = physics::make_electron_processes(
        data.relaxation(), scenario.physics.production_cutoff_MeV,
        scenario.physics.electrons.in_flight_annihilation);
  if(scenario.physics.neutrons)
  {
    physics::NeutronPhysicsOptions options;
    options.production_cutoff = scenario.physics.production_cutoff_MeV;
    setup->neutron_processes_ = physics::make_neutron_processes(options);
  }

  return setup;
}

Simulation make_simulation(RunSetup &setup)
{
  return Simulation(setup.navigator(), setup.photon_processes(), setup.source(),
                    setup.config(), setup.tallies().view(),
                    setup.scenario().seed, setup.electron_processes(),
                    setup.neutron_processes(), setup.instrumentation());
}

} // namespace nse::sim
