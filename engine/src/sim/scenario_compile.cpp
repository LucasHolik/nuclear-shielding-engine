#include "nse/sim/run_setup.hpp"

#include "nse/data/presets.hpp"

#include <locale>
#include <numbers>
#include <sstream>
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
    request.thresholds =
        data::ElectronThresholds{s.physics.electrons.w_cut_MeV,
                                 s.physics.electrons.k_cut_MeV};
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
double max_source_energy(const SourceSpec &spec)
{
  return spec.spectrum == SpectrumKind::watt ? spec.watt_e_max_MeV
                                             : spec.energy_MeV;
}

// Numbers inside a message go through the classic locale, for the reason
// scenario_validate.cpp's num() gives: a GUI process may have imbued a
// comma-decimal global locale, and a message that reads "20,0 MeV" on one
// machine is a bug report waiting to happen.
std::string num(double v)
{
  std::ostringstream out;
  out.imbue(std::locale::classic());
  out << v;
  return out.str();
}

// The species in the user's terms, for the data-window messages below. Only
// the two charged primaries reach it.
const char *species_name(transport::ParticleType t)
{
  return t == transport::ParticleType::positron ? "positron" : "electron";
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
  // A neutron above a material's union-grid ceiling is a configuration error
  // the NeutronLoop throws on mid-flight ("source out of window"), and with a
  // Watt spectrum that is the worst possible shape: the tail above the ceiling
  // is rare, so a short run passes and a long one dies hours in. Said here and
  // not in validate() because the ceiling is the intersection of the BOUND
  // nuclides' evaluations - it exists only once a Material has been bound, and
  // validate() never binds (it consults the DataSet for availability, never
  // for physics). This is the same bucket as a bind failure, which every
  // caller of compile() already handles: nse_cli exits 1 and the app reports
  // the sentence beside the geometry.
  if(scenario.physics.neutrons &&
     scenario.source.species == transport::ParticleType::neutron)
  {
    const double e_source = max_source_energy(scenario.source);
    for(const std::unique_ptr<data::Material> &m : setup->materials_)
      if(e_source > m->neutron_e_max())
        throw std::invalid_argument(
            "compile: the neutron source reaches " + num(e_source) +
            " MeV, above the " + num(m->neutron_e_max()) +
            " MeV ceiling of the neutron data bound for material '" +
            m->name() +
            "'; lower the source energy (watt_e_max_MeV for a Watt spectrum) "
            "to that value or below.");
  }

  // The same question, asked of the ELECTRON window, and for the same reason:
  // the window is the union of the bound elements' grids, so it exists only
  // after a bind and validate() (which never binds) cannot state it.
  //   * the transport cutoff is a FLOOR question. The ElectronLoop walks the
  //     restricted range table from the cutoff up - its first step evaluates
  //     electron_restricted_range(energy_cutoff) - so a cutoff below the grid
  //     floor is a RangeError on the first electron, out of the Material
  //     ("electron energy 1e-05 MeV outside stopping-table coverage"), naming
  //     neither the knob that is wrong nor the value to use. Measured: the
  //     committed libraries floor at 1e-4 MeV, so `energy_cutoff_MeV = 1e-5`
  //     with coupling = coupled - a plausible "be more accurate" edit - dies
  //     on history 1. Only asked when the run transports charged particles:
  //     under kerma no electron table is ever consulted.
  //   * an electron/positron PRIMARY is the ceiling question, exactly the
  //     neutron source's above.
  // Equality is inside the window on both ends (the lookups are inclusive).
  if(transports_electrons(scenario))
  {
    const bool charged_source =
        scenario.source.species == transport::ParticleType::electron ||
        scenario.source.species == transport::ParticleType::positron;
    const double e_source = max_source_energy(scenario.source);
    const std::string species = species_name(scenario.source.species);
    for(const std::unique_ptr<data::Material> &m : setup->materials_)
    {
      const std::string bound =
          " of the electron data bound for material '" + m->name() + "'; ";
      if(scenario.physics.energy_cutoff_MeV < m->electron_e_min())
        throw std::invalid_argument(
            "compile: the transport cutoff is " +
            num(scenario.physics.energy_cutoff_MeV) + " MeV, below the " +
            num(m->electron_e_min()) + " MeV floor" + bound +
            "raise energy_cutoff_MeV to that value or above (electron "
            "transport walks the stopping-power tables from the cutoff up).");
      if(charged_source && e_source > m->electron_e_max())
        throw std::invalid_argument(
            "compile: the " + species + " source reaches " + num(e_source) +
            " MeV, above the " + num(m->electron_e_max()) + " MeV ceiling" +
            bound +
            "lower the source energy (watt_e_max_MeV for a Watt spectrum) to "
            "that value or below.");
    }
  }

  // --- 3. geometry: nested shells, each cylinder_i minus cylinder_{i-1} ---
  CsgGeometryBuilder builder;
  ShapeHandle previous;
  for(std::size_t i = 0; i < scenario.shells.size(); ++i)
  {
    const ShellSpec &shell = scenario.shells[i];
    ShapeHandle cylinder = Shape::cylinder(Axis::z, {0.0, 0.0, 0.0},
                                           shell.outer_radius_cm,
                                           shell.half_height_cm);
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
  return Simulation(setup.navigator(), setup.photon_processes(),
                    setup.source(), setup.config(), setup.tallies().view(),
                    setup.scenario().seed, setup.electron_processes(),
                    setup.neutron_processes());
}

} // namespace nse::sim
