#pragma once

// Scenario (Phase 9 D1 / G1-D4): a run, as a VALUE.
//
// Before Phase 9 "a run" was ~80 lines of hand-wiring written out three times
// (the cask harness, the app's startup model, and — had the GUI grown one — an
// editor). This header answers the question those copies dodged: a run is a
// Scenario (this file, plain data), a pure function (compile(), scenario
// _compile.cpp), and an owning bundle (RunSetup). Nothing else assembles a run.
//
// PLAIN DATA, and the containment rules that keep it that way (the review test
// for every later change):
//   * Scenario has NO member functions. Anything that DOES something is a free
//     function over it — validate(), compile(), read/write, report.
//   * Adding a physics Process requires NO edit here: process sets come from
//     the existing make_*_processes factories.
//   * Adding a source kind or a tally kind is one new enum value plus one
//     branch in scenario_compile.cpp. That TU is the designated place where
//     variability concentrates; nothing else grows.
//   * Scenario never holds engine objects, pointers or handles. If a field
//     cannot be written to a text file (docs/scenario_format.md), it does not
//     belong here.
//
// Geometry in v1 is the parametric nested-shell stack: coaxial z-cylinders
// centred on the origin, shell i being cylinder i minus cylinder i-1. General
// CSG editing is deliberately deferred (Phase 9 D11); compile() already goes
// through the general CsgGeometryBuilder path, so a tree editor is a later
// ADDITIVE change rather than a rewrite.

#include "nse/core/vec3.hpp"
#include "nse/data/presets.hpp"
#include "nse/tally/mesh_tally.hpp"
#include "nse/transport/particle.hpp"
#include "nse/transport/source.hpp"
#include "nse/transport/track_recorder.hpp"
#include "nse/transport/transport_loop.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace nse::data
{
class DataSet;
}

namespace nse::sim
{

// A shell's material: either a name from the preset catalogue, or an inline
// composition. `preset` empty means inline — exactly one of the two is in
// force, which is also how the file format spells it (S13).
struct MaterialSpec
{
  std::string preset;
  data::MaterialComposition inline_spec;

  friend bool operator==(const MaterialSpec &, const MaterialSpec &) = default;
};

struct ShellSpec
{
  std::string label;
  MaterialSpec material;
  double outer_radius_cm = 0.0;
  double half_height_cm = 0.0;
  // Cell importance for geometry splitting / roulette. It lives HERE, not in
  // VrSpec, because a user edits it where they think about it — per shell.
  // compile() flattens the column into WeightControl::importances.
  double importance = 1.0;

  friend bool operator==(const ShellSpec &, const ShellSpec &) = default;
};

enum class SourceKind
{
  point_isotropic,
  pencil_beam,
};

enum class SpectrumKind
{
  mono,
  watt,
};

struct SourceSpec
{
  SourceKind kind = SourceKind::point_isotropic;
  transport::ParticleType species = transport::ParticleType::photon;
  SpectrumKind spectrum = SpectrumKind::mono;
  double energy_MeV = 1.0;
  // Watt parameters; consumed only when spectrum == watt.
  double watt_a_MeV = transport::kCf252WattA;
  double watt_b_per_MeV = transport::kCf252WattB;
  double watt_e_max_MeV = 20.0;
  core::Vec3 position{0.0, 0.0, 0.0};
  core::Vec3 direction{0.0, 0.0, 1.0}; // consumed only by pencil_beam

  friend bool operator==(const SourceSpec &, const SourceSpec &) = default;
};

// Whether charged secondaries deposit locally (kerma) or are transported.
enum class CouplingMode
{
  kerma,
  coupled,
};

// The Phase 7 electron switch set. Consumed only when the run actually
// transports charged particles — coupling == coupled, or an electron/positron
// source (docs/scenario_format.md 3.5). The defaults are the ENGINE defaults,
// deliberately: the Phase 7 close-out decided that the recommended production
// set becomes a named, discoverable preset rather than a silent default flip,
// so every committed regression keeps its meaning (D13).
struct ElectronSwitches
{
  double w_cut_MeV = std::numeric_limits<double>::infinity();
  double k_cut_MeV = std::numeric_limits<double>::infinity();
  double f_max = 0.05;
  bool ms = false;
  transport::MsModel ms_model = transport::MsModel::goudsmit_saunderson;
  double s_max = 0.3;
  // Mixed / class-II elastic split cosine; -1 is the documented "off".
  double mu_cut = -1.0;
  bool exact_boundaries = false;
  bool straggling = false;
  bool in_flight_annihilation = false;

  friend bool operator==(const ElectronSwitches &,
                         const ElectronSwitches &) = default;
};

struct PhysicsSpec
{
  bool photon_cascade = true;
  CouplingMode coupling = CouplingMode::kerma;
  bool neutrons = false;
  double energy_cutoff_MeV = 1e-3;
  double production_cutoff_MeV = 1e-3;
  ElectronSwitches electrons;

  friend bool operator==(const PhysicsSpec &, const PhysicsSpec &) = default;
};

// Variance reduction. Per-cell importances are NOT here — see ShellSpec.
struct VrSpec
{
  bool implicit_capture = false;
  bool roulette = false;
  double roulette_weight = 1e-4;
  double roulette_survival = 0.25;
  double weight_cutoff = 1e-12;

  friend bool operator==(const VrSpec &, const VrSpec &) = default;
};

// One per-cell track-length flux tally over the shells. `dose_table` is a name
// from nse::tally::dose_table_names(); empty means the spectrum is reported
// but not folded.
struct FluxTallySpec
{
  bool enabled = false;
  std::vector<double> edges_MeV;
  std::string dose_table;

  friend bool operator==(const FluxTallySpec &,
                         const FluxTallySpec &) = default;
};

// Which of the engine's four mesh slots a scenario's one mesh occupies
// (G3-D9). NOT transport::ParticleType, and the reason is `any`: it is not a
// particle, and inventing an "any" species in the transport layer for a
// tally's convenience would be the worse of the two arrangements.
//
// `electron` means electrons AND positrons — the electron loop transports both
// and resolves one slot for them, the same collapse TallySet::flux already
// makes.
enum class MeshSpecies
{
  any,
  photon,
  neutron,
  electron,
};

// The one spatial tally a scenario may ask for (G3-D9), as plain data.
//
// THE DEFAULTS ARE CONSTRUCTIBLE ON PURPOSE. A one-voxel unit box is useless
// and VALID, so flipping `enabled` on a defaulted section yields a mesh rather
// than a refusal; a default of zero counts or a zero-extent box would make the
// one edit a user is most likely to make by hand the one that fails. It costs
// nothing — this is never constructed while disabled.
//
// `edges_MeV` SERVES BOTH MODES (G3c-D2), which is the one thing here that is
// not obvious from the mode names. A response_weighted mesh with a dose table
// weights each score by tally::MeshResponse — a step function over BINS, one
// coefficient per bin at its geometric midpoint — so it needs an edge grid
// exactly as an energy_binned one does. That is what makes the cross-mode
// identity a flip of one key rather than an approximation.
struct MeshTallySpec
{
  bool enabled = false;
  MeshSpecies species = MeshSpecies::any;
  tally::MeshMode mode = tally::MeshMode::ResponseWeighted;
  core::Vec3 lo_cm{-1.0, -1.0, -1.0};
  core::Vec3 hi_cm{1.0, 1.0, 1.0};
  std::size_t nx = 1;
  std::size_t ny = 1;
  std::size_t nz = 1;
  std::vector<double> edges_MeV;
  std::string dose_table;
  // TAKEN, NOT COPIED (G3c-D4). A literal 2000000 here would be a second
  // definition of the number MeshTally's own refusal message is the first of —
  // in a decision (G3-D6) that exists BECAUSE a prose figure drifted from its
  // own arithmetic. Moving the default later then moves no committed file: the
  // .nse file carries the NUMBER, not the word "default".
  std::size_t max_accumulators = tally::kDefaultMeshAccumulatorCap;

  friend bool operator==(const MeshTallySpec &,
                         const MeshTallySpec &) = default;
};

struct TallySpec
{
  FluxTallySpec photon;
  FluxTallySpec neutron;
  FluxTallySpec electron;
  bool deposition = false;
  MeshTallySpec mesh;

  friend bool operator==(const TallySpec &, const TallySpec &) = default;
};

// What a scenario asks the track recorder for (G4-D12), as plain data.
//
// NOT PART OF TallySpec, AND THE FORMAT SAYS SO TOO (G4-D11): a TallySpec is
// the list of tallies, and a recorder scores nothing. Putting it there would
// make the scenario - and the file - assert something about the engine that the
// engine deliberately does not say. It is a sibling of `tallies` for the same
// reason `[tracks]` is a top-level section rather than a `[tally.*]` one.
//
// THE CAPS ARE TAKEN, NOT RESTATED, which is G3c-D4's argument one level up.
// The mesh spec takes the ONE number tally::MeshTally's own refusal quotes; a
// TrackSpec that spelled out three integers of its own would be a second
// definition of the whole cap set, and compile() would then transcribe them one
// by one - three chances to transpose two caps, in a struct whose fields are
// all counts. Here compile() hands `caps` over whole and cannot.
//
// The cost of that is worth writing down rather than discovering: a cap ADDED
// to transport::TrackCaps is a Scenario field with no key in the file format,
// so it would round-trip as its default and no rule here would notice. Adding
// one therefore means adding a key in scenario_io.cpp and a rule beside R31 -
// exactly the edit adding a field to this struct would have needed anyway.
// THAT IS A BUILD ERROR AND NOT A CONVENTION: two assertions in
// scenario_io.cpp - the TU holding both the reader and the writer - refuse the
// fourth cap until it has a key, on chunk_partial.hpp's precedent for the same
// class of drift. Written down here as well because this is where someone reads
// why the caps are held whole, and a cost is only paid if the reader knows what
// pays it.
//
// A FIELD ADDED TO THIS STRUCT IS REFUSED THE SAME WAY, and by the second of
// those two: the drift is identical - a scenario field the format has no key
// for - so guarding only the type one level down would have left the nearer
// half open. It is spelled as a structured binding rather than as a sizeof,
// because this struct has padding a `bool` would hide in; see the comment
// there.
//
// THE DEFAULTS ARE CONSTRUCTIBLE ON PURPOSE, the argument G3-D9 made for the
// mesh and TrackCaps repeats for itself: flipping `enabled` on a defaulted
// section yields a usable handful of tracks rather than a refusal.
struct TrackSpec
{
  bool enabled = false;
  transport::TrackCaps caps;

  friend bool operator==(const TrackSpec &, const TrackSpec &) = default;
};

struct Scenario
{
  std::string name;
  std::uint64_t seed = 0;
  std::uint64_t histories = 0;
  std::vector<ShellSpec> shells;
  SourceSpec source;
  PhysicsSpec physics;
  VrSpec vr;
  TallySpec tallies;
  TrackSpec tracks;

  friend bool operator==(const Scenario &, const Scenario &) = default;
};

// --- free functions over a Scenario ---------------------------------------

// The composition a shell's material resolves to: the named preset, or the
// inline spec. nullptr when a preset name is not in the catalogue (which
// validate() reports as R5).
const data::MaterialComposition *resolve_material(const MaterialSpec &spec);

// The per-shell volumes in cm^3, analytically: shell i is cylinder i minus
// cylinder i-1, so its volume is the DIFFERENCE of two pi r^2 2h terms.
//
// This is the ONE place that formula lives. compile() fills
// RunSetup::cell_volumes() from it and validate()'s R23 refuses what it
// cannot produce a usable number for, so the rule and the run can never
// disagree about a shell's volume. Pure arithmetic over the fields: it
// assumes nothing about them, and its answer is meaningful only for a
// geometry R3 has already accepted.
std::vector<double> shell_volumes(const Scenario &scenario);

// Does this run transport charged particles? True when the coupling is
// `coupled` or the source emits electrons/positrons. This is the predicate
// that decides whether Materials are electron-bound, whether an
// ElectronProcessManager is built, and whether the ElectronSwitches reach
// LoopConfig at all.
bool transports_electrons(const Scenario &scenario);

// SEMANTIC validation: every problem, in a stable order, as a human-readable
// message naming the offending field in the user's terms. Pure and total — it
// never throws and never touches a file.
//
// SYNTAX errors (line numbers, unknown keys) belong to the reader; this is the
// other half. One rule set, two consumers: the GUI calls it every frame to
// grey out Apply and lists what it returns; compile() calls it and throws
// std::invalid_argument carrying the FIRST message.
//
// `data` is consulted only for availability questions ("this scenario needs
// neutron.bin, which did not load, because: ..."), never for physics.
std::vector<std::string> validate(const Scenario &scenario,
                                  const data::DataSet &data);

} // namespace nse::sim
