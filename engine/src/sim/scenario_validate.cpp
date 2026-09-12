#include "nse/sim/scenario.hpp"

#include "nse/data/data_set.hpp"
// For `mesh_footprint` - R27's second half reads the spec-side arithmetic
// rather than spelling it a third time (G5d-D5).
#include "nse/sim/simulation.hpp"
#include "nse/tally/dose.hpp"
#include "nse/tally/dose_tables.hpp"
#include "nse/transport/source.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <locale>
#include <sstream>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace nse::sim
{

namespace
{

// Numbers inside a message go through the classic locale like every other
// number this module prints — a GUI process may have imbued a comma-decimal
// global locale, and an error message that reads "40,0 cm" on one machine and
// "40.0 cm" on another is a bug report waiting to happen.
std::string num(double v)
{
  std::ostringstream out;
  out.imbue(std::locale::classic());
  out << v;
  return out.str();
}

std::string ordinal(std::size_t index_0_based)
{
  return std::to_string(index_0_based + 1);
}

// Printable-ASCII only: the same restriction the file format places on every
// byte, checked here for a Scenario built in code.
bool printable_ascii(const std::string &s)
{
  for(unsigned char c : s)
    if(c < 0x20 || c > 0x7e)
      return false;
  return true;
}

// Leading or trailing space/tab in a TEXT field. Two reasons this is a
// problem rather than a curiosity:
//   * the writer emits a value verbatim and the reader trims it
//     (docs/scenario_format.md 1), so such a field cannot survive
//     read(write(s)) - it comes back shorter, silently;
//   * the catalogues match names EXACTLY, so an invisible trailing space is
//     what turns a correct-looking `material = Air ` into the baffling
//     report "unknown preset material 'Air'".
// Saying so directly beats either failure mode.
bool has_edge_space(const std::string &s)
{
  const auto space = [](char c) { return c == ' ' || c == '\t'; };
  return !s.empty() && (space(s.front()) || space(s.back()));
}

// The message every text field shares, so the rule reads the same wherever it
// fires.
std::string edge_space(const std::string &who, const char *field)
{
  return who + ": " + field +
         " has leading or trailing whitespace, which a scenario file cannot "
         "carry (values are trimmed when read).";
}

bool finite_or_positive_inf(double v)
{
  return std::isfinite(v) || (std::isinf(v) && v > 0.0);
}

// R24: an enum field holding a value the format has no spelling for.
//
// The same representability argument as the source doubles and the flux
// tallies below, one type-system layer down. Nothing stops a Scenario from
// holding such a value: ParticleType has a fixed underlying type, so all 256
// bytes are values OF it, and ThermalLaw's three laws occupy a two-bit range
// that holds four. The writer emits every key always, so one of those is
// written as a token no reader accepts - and no other rule here notices,
// because every branch that reads an enum simply falls through its `==` tests
// (an unknown `coupling` is not `coupled`, so transports_electrons() says no
// and the whole electron rule set goes quiet).
//
// The bigger reach is the one that needs no cast at all: ParticleType is the
// ENGINE's enum, and the day it gains a species the .nse tables do not, every
// scenario using it validates clean and saves to a file that can never be
// opened again. So these are SWITCHES rather than a second copy of
// scenario_io.cpp's spelling tables - with NSE_WERROR, -Wswitch turns that day
// into a compile error here, where someone has to decide whether a file can
// carry the new value. (scenario_io.cpp's name_of() is the runtime backstop
// for the other order of that mistake: a table row missing for an enumerator
// this rule was taught to accept.)
bool spellable(SourceKind v)
{
  switch(v)
  {
  case SourceKind::point_isotropic:
  case SourceKind::pencil_beam:
    return true;
  }
  return false;
}

bool spellable(transport::ParticleType v)
{
  switch(v)
  {
  case transport::ParticleType::photon:
  case transport::ParticleType::electron:
  case transport::ParticleType::positron:
  case transport::ParticleType::neutron:
    return true;
  }
  return false;
}

bool spellable(SpectrumKind v)
{
  switch(v)
  {
  case SpectrumKind::mono:
  case SpectrumKind::watt:
    return true;
  }
  return false;
}

bool spellable(CouplingMode v)
{
  switch(v)
  {
  case CouplingMode::kerma:
  case CouplingMode::coupled:
    return true;
  }
  return false;
}

bool spellable(transport::MsModel v)
{
  switch(v)
  {
  case transport::MsModel::goudsmit_saunderson:
  case transport::MsModel::highland:
    return true;
  }
  return false;
}

bool spellable(data::FractionKind v)
{
  switch(v)
  {
  case data::FractionKind::atom:
  case data::FractionKind::weight:
    return true;
  }
  return false;
}

bool spellable(data::neutron::ThermalLaw v)
{
  switch(v)
  {
  case data::neutron::ThermalLaw::none:
  case data::neutron::ThermalLaw::h_in_h2o:
  case data::neutron::ThermalLaw::h_in_ch2:
    return true;
  }
  return false;
}

bool spellable(MeshSpecies v)
{
  switch(v)
  {
  case MeshSpecies::any:
  case MeshSpecies::photon:
  case MeshSpecies::neutron:
  case MeshSpecies::electron:
    return true;
  }
  return false;
}

bool spellable(tally::MeshMode v)
{
  switch(v)
  {
  case tally::MeshMode::ResponseWeighted:
  case tally::MeshMode::EnergyBinned:
    return true;
  }
  return false;
}

// The one message R24 has, everywhere it fires. The numeric value is in it
// because that is the only thing a caller can act on: the field holds no name.
template <class E> std::string unspellable(const std::string &what, E value)
{
  return what + " is not a value this build knows (" +
         std::to_string(static_cast<long long>(
             static_cast<std::underlying_type_t<E>>(value))) +
         "), so the scenario cannot be written to a file.";
}

// "... because: <the DataSet's reason>", or a bare full stop when the file
// simply was not there.
std::string because(const std::string &error)
{
  return error.empty() ? std::string(".") : " (" + error + ").";
}

// The geometric bin midpoint fold_flux_to_dose uses - THROUGH its own
// definition, not a second transcription of it. dose.hpp says why that matters
// and this file is the third reader: R18 and R30 both promise that a
// coefficient they accept is one the fold can actually evaluate, and a promise
// made in a re-spelled `sqrt(lo * hi)` is one that is free to stop being true.
double bin_mid(double lo, double hi)
{
  return tally::bin_midpoint_energy(lo, hi);
}

// R17 + R18 for one species' flux tally, in two halves.
//
// REPRESENTABILITY runs whether or not the tally is enabled, because the
// WRITER is not conditional: the canonical form emits `edges_MeV` and
// `dose_table` always (docs/scenario_format.md 3.4), so a value the run
// ignores is still written - and a non-finite edge or a non-ASCII table name
// goes out as bytes the reader rejects. `enabled` scopes what the tally MEANS,
// never what a file can carry. Gating these on it is how a switched-off tally
// carrying `inf` used to validate clean and then save to a file that could
// never be loaded again, and how a trailing space on a table name came back
// silently trimmed. Same rule as the source doubles above.
//
// SEMANTICS - at least two ascending positive edges, a known table, coverage -
// is what `enabled` genuinely scopes: a tally that scores nothing needs no
// grid.
void check_flux_tally(const FluxTallySpec &spec, const char *who,
                      std::vector<std::string> &out)
{
  const std::string label = std::string(who) + " flux tally";

  // --- representability, enabled or not ----------------------------------
  bool representable = true;
  for(std::size_t i = 0; i < spec.edges_MeV.size(); ++i)
    if(!std::isfinite(spec.edges_MeV[i]))
    {
      out.push_back(label + ": energy edge " + ordinal(i) + " is " +
                    num(spec.edges_MeV[i]) +
                    " MeV, which no scenario file can carry (only the two "
                    "electron cuts and electron_s_max admit a non-finite "
                    "value).");
      representable = false;
    }
  if(!printable_ascii(spec.dose_table))
  {
    out.push_back(label +
                  ": dose table name must be printable ASCII (it is written to "
                  "the scenario file verbatim).");
    representable = false;
  }
  else if(has_edge_space(spec.dose_table))
  {
    out.push_back(edge_space(label, "dose table"));
    representable = false;
  }

  // A tally that cannot be written is already reported; piling the semantic
  // rules on top of it would only bury the sentence the user must act on.
  if(!spec.enabled || !representable)
    return;

  // R17: at least two edges, strictly ascending, all positive. Finiteness is
  // settled above, so this half is purely about the grid.
  if(spec.edges_MeV.size() < 2)
  {
    out.push_back(label + ": needs at least 2 energy edges, has " +
                  std::to_string(spec.edges_MeV.size()) + ".");
    return;
  }
  bool edges_ok = true;
  for(std::size_t i = 0; i < spec.edges_MeV.size(); ++i)
  {
    if(!(spec.edges_MeV[i] > 0.0))
    {
      out.push_back(label + ": energy edge " + ordinal(i) + " is " +
                    num(spec.edges_MeV[i]) +
                    " MeV, must be finite and greater than 0.");
      edges_ok = false;
    }
    else if(i > 0 && !(spec.edges_MeV[i] > spec.edges_MeV[i - 1]))
    {
      out.push_back(label + ": energy edge " + ordinal(i) + " (" +
                    num(spec.edges_MeV[i]) + " MeV) is not above edge " +
                    ordinal(i - 1) + " (" + num(spec.edges_MeV[i - 1]) +
                    " MeV).");
      edges_ok = false;
    }
  }
  if(!edges_ok)
    return;

  // R18: a named dose table must exist AND cover every bin midpoint.
  // FluxToDoseTable hard-errors outside its grid, and a run must not die at
  // the fold after minutes of transport. (A name with edge whitespace was
  // rejected above, so the lookup below cannot misreport one as "unknown".)
  if(spec.dose_table.empty())
    return;
  const tally::FluxToDoseTable *table = tally::find_dose_table(spec.dose_table);
  if(table == nullptr)
  {
    std::string known;
    for(std::string_view n : tally::dose_table_names())
      known += (known.empty() ? "" : ", ") + std::string(n);
    out.push_back(label + ": unknown dose table '" + spec.dose_table +
                  "'. Known tables: " + known + ".");
    return;
  }
  for(std::size_t b = 0; b + 1 < spec.edges_MeV.size(); ++b)
  {
    const double mid = bin_mid(spec.edges_MeV[b], spec.edges_MeV[b + 1]);
    if(mid < table->e_min() || mid > table->e_max())
    {
      out.push_back(label + ": bin " + ordinal(b) + " has midpoint " +
                    num(mid) + " MeV, outside the coverage of dose table '" +
                    spec.dose_table + "' (" + num(table->e_min()) + " to " +
                    num(table->e_max()) + " MeV).");
      return; // one message per tally is enough to act on
    }
  }
}

// R25 - R30: the mesh tally (G3c-D12).
//
// SAME SPLIT AS check_flux_tally ABOVE, for the same reason: the canonical form
// writes every key whether the mesh is on or off, so REPRESENTABILITY is
// checked either way and only the SEMANTICS are scoped by `enabled`.
//
// THE CONTRACT THIS FUNCTION IS HELD TO, and the reason its rules follow the
// engine's constructors so closely: a scenario validate() accepted must not
// throw out of compile(). Every throw site in MeshGrid, MeshTally and
// MeshResponse::from_flux_to_dose therefore has a rule here, checked through
// the SAME arithmetic rather than a paraphrase of it - including the four
// nobody would think to write down (the voxel product overflowing std::size_t,
// a box small enough that a voxel edge underflows to zero, one large enough
// that the extent overflows to infinity, and one whose three edges are each
// finite and positive and still multiply to a voxel VOLUME that is not).
//
// ONE THING THAT IS NOT COVERED, AND CANNOT BE: std::bad_alloc. Raise
// max_accumulators past what the machine can allocate and the accumulator
// array fails to allocate inside compile(). That is a resource failure and not
// a defect in the scenario - no rule stated over the file's own values can
// predict it, the cap is the mechanism a user has for saying how much memory
// they meant, and the CLI reports it as a run failure. The contract above is
// over the engine's own THROWN REFUSALS, which is what a rule can promise.
void check_mesh_tally(const MeshTallySpec &spec, std::vector<std::string> &out)
{
  const std::string label = "mesh tally";
  const char *const kAxes[] = {"x", "y", "z"};
  const double lo[] = {spec.lo_cm.x, spec.lo_cm.y, spec.lo_cm.z};
  const double hi[] = {spec.hi_cm.x, spec.hi_cm.y, spec.hi_cm.z};
  const std::size_t counts[] = {spec.nx, spec.ny, spec.nz};

  // --- representability, enabled or not ----------------------------------
  bool representable = true;

  // R24's half, first: every rule below reads `mode`, and a value none of them
  // matches would quietly narrow the rest of this function rather than merely
  // producing an unwritable file.
  if(!spellable(spec.species))
  {
    out.push_back(unspellable(label + ": species", spec.species));
    representable = false;
  }
  if(!spellable(spec.mode))
  {
    out.push_back(unspellable(label + ": mode", spec.mode));
    representable = false;
  }

  // R25, first half: the corners, which MeshGrid refuses non-finite.
  for(std::size_t a = 0; a < 3; ++a)
  {
    if(!std::isfinite(lo[a]))
    {
      out.push_back(label + ": box low corner " + kAxes[a] + " is " +
                    num(lo[a]) + " cm, which no scenario file can carry.");
      representable = false;
    }
    if(!std::isfinite(hi[a]))
    {
      out.push_back(label + ": box high corner " + kAxes[a] + " is " +
                    num(hi[a]) + " cm, which no scenario file can carry.");
      representable = false;
    }
  }

  // R28, first half: finiteness of the edge grid, the way R17 does it.
  for(std::size_t i = 0; i < spec.edges_MeV.size(); ++i)
    if(!std::isfinite(spec.edges_MeV[i]))
    {
      out.push_back(label + ": energy edge " + ordinal(i) + " is " +
                    num(spec.edges_MeV[i]) +
                    " MeV, which no scenario file can carry (only the two "
                    "electron cuts and electron_s_max admit a non-finite "
                    "value).");
      representable = false;
    }

  // R29, first half: the table name as TEXT, which is a file question.
  if(!printable_ascii(spec.dose_table))
  {
    out.push_back(label +
                  ": dose table name must be printable ASCII (it is written to "
                  "the scenario file verbatim).");
    representable = false;
  }
  else if(has_edge_space(spec.dose_table))
  {
    out.push_back(edge_space(label, "dose table"));
    representable = false;
  }

  // R27, first half: the cap is a key, so it is held to its range whether or
  // not the mesh is on - a 0 in the file is wrong in the file.
  if(spec.max_accumulators < 1)
  {
    out.push_back(label + ": max_accumulators is 0, must be at least 1.");
    representable = false;
  }

  // A mesh that cannot be written is already reported; piling the semantic
  // rules on top would only bury the sentence the user must act on.
  if(!spec.enabled || !representable)
    return;

  // --- semantics, only when the mesh is on -------------------------------

  // R25, second half: an ordered box, NAMING THE AXIS. This is the whole
  // argument for three scalar count keys and a per-axis message rather than a
  // rule that speaks about `counts[2]`.
  bool box_ok = true;
  for(std::size_t a = 0; a < 3; ++a)
    if(!(hi[a] > lo[a]))
    {
      out.push_back(label + ": box high corner " + kAxes[a] + " (" +
                    num(hi[a]) + " cm) is not above low corner " + kAxes[a] +
                    " (" + num(lo[a]) +
                    " cm); a mesh needs a positive extent "
                    "on every axis.");
      box_ok = false;
    }

  // R26: the counts.
  bool counts_ok = true;
  for(std::size_t a = 0; a < 3; ++a)
    if(counts[a] < 1)
    {
      out.push_back(label + ": n" + kAxes[a] +
                    " is 0, must be at least 1 voxel.");
      counts_ok = false;
    }
  if(!box_ok || !counts_ok)
    return; // every rule below divides by a count or spans the box

  // R25, third half, and the one nobody would think to write down: a box that
  // is positive but too SMALL to divide, or so large that the extent itself
  // overflows. MeshGrid computes each voxel edge as extent/count and refuses
  // both ends, because a zero-volume voxel is the division by zero the extent
  // check exists to stop and an INFINITE one is the division by infinity that
  // makes every voxel read exactly 0.0 however much was scored into it. All
  // three tests below are the SAME expressions the constructor uses, so the
  // rule and the constructor cannot disagree.
  //
  // The overflow end is not the corner check above: both corners can be finite
  // (lo = -DBL_MAX, hi = +DBL_MAX) and still be a box no arithmetic survives.
  //
  // AND THEN THE VOLUME, which is neither of the two above. The number
  // voxel_flux() divides by is the PRODUCT of the three edges, and a product of
  // three finite, strictly positive edges reaches both ends on its own - a box
  // of 1e150 cm overflows it to +inf (every voxel then reads exactly 0.0) and
  // one of 1e-120 cm underflows it to 0 (every voxel then reads NaN). Both were
  // accepted here and ran to exit 0 before this clause existed.
  double edges[3] = {0.0, 0.0, 0.0};
  for(std::size_t a = 0; a < 3; ++a)
  {
    const double edge = (hi[a] - lo[a]) / static_cast<double>(counts[a]);
    edges[a] = edge;
    if(!(edge > 0.0))
    {
      out.push_back(label + ": the box's " + kAxes[a] + " extent (" +
                    num(hi[a] - lo[a]) + " cm) divided into " +
                    std::to_string(counts[a]) +
                    " voxels underflows to a zero-width voxel; use a larger "
                    "box or fewer voxels.");
      return;
    }
    if(!std::isfinite(edge))
    {
      out.push_back(label + ": the box's " + kAxes[a] +
                    " extent overflows to infinity (low corner " + num(lo[a]) +
                    " cm to high corner " + num(hi[a]) +
                    " cm), so every voxel edge is infinite and every voxel "
                    "would report exactly zero; use a box the geometry fits "
                    "in.");
      return;
    }
  }
  // The SAME expression MeshGrid::voxel_volume() is, in the same order, so the
  // rule and the constructor cannot disagree about which boxes divide.
  const double voxel_volume = edges[0] * edges[1] * edges[2];
  if(!(voxel_volume > 0.0) || !std::isfinite(voxel_volume))
  {
    out.push_back(label + ": the box's voxels are " + num(edges[0]) + " x " +
                  num(edges[1]) + " x " + num(edges[2]) +
                  " cm, whose volume is not a finite positive number (" +
                  num(voxel_volume) +
                  " cm^3); every voxel's flux divides by it, so the mesh would "
                  "report zeros or NaNs however much was scored. Use a box the "
                  "geometry fits in.");
    return;
  }

  // R28, second half: the edge grid, when this mesh NEEDS one. Mode B's bins
  // are these edges; mode A needs them whenever a dose table is named, because
  // the response is a step function over them (G3c-D2). Mode A with no table
  // is plain track-length flux and needs none.
  const bool needs_edges =
      spec.mode == tally::MeshMode::EnergyBinned || !spec.dose_table.empty();
  if(needs_edges)
  {
    if(spec.edges_MeV.size() < 2)
    {
      out.push_back(
          label + ": needs at least 2 energy edges, has " +
          std::to_string(spec.edges_MeV.size()) +
          (spec.mode == tally::MeshMode::EnergyBinned
               ? " (they are an energy_binned mesh's bins)."
               : " (a response_weighted mesh weights each score by a step "
                 "function over these bins; clear dose_table for plain "
                 "track-length flux)."));
      return;
    }
    for(std::size_t i = 0; i < spec.edges_MeV.size(); ++i)
    {
      if(!(spec.edges_MeV[i] > 0.0))
      {
        out.push_back(label + ": energy edge " + ordinal(i) + " is " +
                      num(spec.edges_MeV[i]) +
                      " MeV, must be finite and greater than 0.");
        return;
      }
      if(i > 0 && !(spec.edges_MeV[i] > spec.edges_MeV[i - 1]))
      {
        out.push_back(label + ": energy edge " + ordinal(i) + " (" +
                      num(spec.edges_MeV[i]) + " MeV) is not above edge " +
                      ordinal(i - 1) + " (" + num(spec.edges_MeV[i - 1]) +
                      " MeV).");
        return;
      }
    }
  }

  // R27, second half: the accumulator budget, THROUGH THE SAME ARITHMETIC
  // MeshGrid and MeshTally::checked_size use - overflow tests included. A
  // paraphrase here would be a second definition of the one number whose
  // refusal message is the first, in the decision (G3-D6) that exists because
  // a prose figure drifted from its own arithmetic.
  //
  // SINCE G5d IT IS `sim::mesh_footprint` (G5d-D5, G5d-Q1) AND NOT A THIRD
  // SPELLING. The GUI has to answer "what will this cost" while the user is
  // still typing - before there is anything compiled to ask - so the spec-side
  // arithmetic became a function, and the rule that used to own it now reads
  // it. Every message below is unchanged word for word, and this rule's own
  // cases are the A/B for that: the struct hands back voxels, bins and the
  // product separately because these three messages quote all three.
  const MeshFootprint footprint = mesh_footprint(spec);
  if(!footprint.voxels_representable)
  {
    out.push_back(label + ": " + std::to_string(spec.nx) + " x " +
                  std::to_string(spec.ny) + " x " + std::to_string(spec.nz) +
                  " voxels is more than this machine can index; the "
                  "accumulator cap (" +
                  std::to_string(spec.max_accumulators) +
                  ") is far below it anyway.");
    return;
  }
  const std::size_t voxels = footprint.voxels;
  // Mode A holds ONE accumulator per voxel; mode B holds one per bin. Taken
  // from the mode rather than from whether edges are present, which is what
  // makes a mode-A mesh with a fourteen-bin response cost 1 per voxel and not
  // 14 - the response is a weighting, not a dimension. `mesh_footprint` is
  // where that sentence lives now.
  const std::size_t bins = footprint.bins;
  if(!footprint.representable)
  {
    out.push_back(label + ": " + std::to_string(voxels) + " voxels x " +
                  std::to_string(bins) +
                  " energy bins is more than this machine can index.");
    return;
  }
  if(footprint.accumulators > spec.max_accumulators)
  {
    out.push_back(label + ": " + std::to_string(footprint.accumulators) +
                  " accumulators (" + std::to_string(spec.nx) + " x " +
                  std::to_string(spec.ny) + " x " + std::to_string(spec.nz) +
                  " voxels x " + std::to_string(bins) + " energy bin" +
                  (bins == 1 ? "" : "s") + ") exceeds max_accumulators (" +
                  std::to_string(spec.max_accumulators) +
                  "). Use fewer voxels or fewer energy bins, or raise "
                  "max_accumulators deliberately - the reduction holds one "
                  "copy of this per pool slot as well as the master.");
    return;
  }

  // R29, second half, and R30: a named table must exist AND cover every bin
  // midpoint. Load-bearing twice over here: without it
  // MeshResponse::from_flux_to_dose throws std::out_of_range from inside
  // compile(), where validate() has already said the scenario is fine.
  if(spec.dose_table.empty())
    return;
  const tally::FluxToDoseTable *table = tally::find_dose_table(spec.dose_table);
  if(table == nullptr)
  {
    std::string known;
    for(std::string_view n : tally::dose_table_names())
      known += (known.empty() ? "" : ", ") + std::string(n);
    out.push_back(label + ": unknown dose table '" + spec.dose_table +
                  "'. Known tables: " + known + ".");
    return;
  }
  for(std::size_t b = 0; b + 1 < spec.edges_MeV.size(); ++b)
  {
    const double mid = bin_mid(spec.edges_MeV[b], spec.edges_MeV[b + 1]);
    if(mid < table->e_min() || mid > table->e_max())
    {
      out.push_back(label + ": bin " + ordinal(b) + " has midpoint " +
                    num(mid) + " MeV, outside the coverage of dose table '" +
                    spec.dose_table + "' (" + num(table->e_min()) + " to " +
                    num(table->e_max()) + " MeV).");
      return; // one message per tally is enough to act on
    }
  }
}

// R31: the track recorder's three caps (G4-D12).
//
// ONE RULE, THREE KEYS, and the grouping is the mesh's: R25 is "the box" over
// six components and R26 "the counts" over three, because a rule is a subject
// rather than a field. All three keys here are the same subject - what this run
// records - and all three have the same range and the same failure.
//
// UNSCOPED BY `enabled`, on R27's first half exactly: the canonical form writes
// every key whether recording is on or off, so a `0` in the file is wrong in
// the file. `enabled` scopes what the section MEANS, never what it may hold -
// and here there is nothing else to scope, because a cap carries no
// representability question of its own (no enum to spell, no double to write,
// no text to trim).
//
// WHAT IT IS FOR: TrackRecorder's constructor refuses a zero cap
// (track_recorder.hpp) with the argument that a recording run that records
// nothing is the same run as `enabled = false` under a second spelling. Without
// this rule that refusal comes out of compile() on a scenario validate() has
// already called fine - the contract check_mesh_tally is held to, applied to
// the one throw site the recorder has.
//
// AND THE ONE THAT IS NOT COVERED, for the same reason the mesh's cap paragraph
// gives: a `max_vertices` no machine can allocate. The two arrays are reserved
// from it at construction, so a large enough value fails inside compile() -
// std::bad_alloc, or std::length_error above what a vector can index at all.
// Both are resource failures rather than defects in the scenario: the number is
// the mechanism a user has for saying how much memory they meant, no rule
// stated over the file's own values can predict where a given machine gives
// out, and the length_error band sits far inside the bad_alloc one on any real
// host. The CLI reports either as a run failure.
void check_tracks(const TrackSpec &spec, std::vector<std::string> &out)
{
  const std::string label = "track recorder";
  const auto cap = [&](const char *key, std::uint64_t value) {
    if(value < 1)
      out.push_back(label + ": " + key +
                    " is 0, must be at least 1. A cap of zero is a recording "
                    "run that records nothing - switch recording off with "
                    "'enabled = false' instead.");
  };
  cap("max_histories", spec.caps.max_histories);
  cap("max_vertices_per_track", spec.caps.max_vertices_per_track);
  cap("max_vertices", spec.caps.max_vertices);
}

// R5, applied to one shell's material.
void check_material(const ShellSpec &shell, std::size_t index,
                    std::vector<std::string> &out)
{
  const std::string who = "shell " + ordinal(index);
  if(!shell.material.preset.empty())
  {
    // S13's value-side half. The reader rejects a FILE that carries both a
    // `material` key and a [shell.material] section, but a Scenario built in
    // code can hold both, and the writer then emits only the preset - so the
    // inline composition would vanish on save, silently, and read(write(s))
    // would not equal s. An editor that lets a user compose a mixture and
    // then pick a preset is exactly how that state arises.
    if(!(shell.material.inline_spec == data::MaterialComposition{}))
      out.push_back(who + ": names the preset material '" +
                    shell.material.preset +
                    "' and also carries an inline composition; a shell has "
                    "exactly one material form (clear the inline composition, "
                    "or clear the preset name to use it).");
    if(has_edge_space(shell.material.preset))
      out.push_back(edge_space(who, "material name"));
    else if(data::find_preset(shell.material.preset) == nullptr)
    {
      std::string known;
      for(const data::MaterialComposition &c : data::presets())
        known += (known.empty() ? "" : ", ") + c.name;
      out.push_back(who + ": unknown preset material '" +
                    shell.material.preset + "'. Known materials: " + known +
                    ".");
    }
    return;
  }

  const data::MaterialComposition &m = shell.material.inline_spec;
  if(m.name.empty() || !printable_ascii(m.name))
    out.push_back(who + ": inline material name must be non-empty ASCII.");
  else if(has_edge_space(m.name))
    out.push_back(edge_space(who, "inline material name"));
  // R24, for the composition's own two enums (the rule's comment is above).
  if(!spellable(m.kind))
    out.push_back(unspellable(who + ": inline material fraction kind", m.kind));
  if(!spellable(m.thermal_law))
    out.push_back(
        unspellable(who + ": inline material thermal law", m.thermal_law));
  if(m.fractions.empty())
    out.push_back(who + ": inline material has no elements.");
  if(!(m.density_g_cm3 > 0.0) || !std::isfinite(m.density_g_cm3))
    out.push_back(who + ": inline material density is " + num(m.density_g_cm3) +
                  " g/cm^3, must be finite and greater than 0.");
  bool fractions_ok = true;
  for(std::size_t i = 0; i < m.fractions.size(); ++i)
  {
    const auto [z, fraction] = m.fractions[i];
    if(z < 1 || z > 100)
      out.push_back(who + ": inline material component " + ordinal(i) +
                    " has Z = " + std::to_string(z) +
                    ", outside the supported range 1 to 100.");
    if(!(fraction > 0.0) || !std::isfinite(fraction))
    {
      out.push_back(who + ": inline material component " + ordinal(i) +
                    " has fraction " + num(fraction) +
                    ", must be finite and greater than 0.");
      fractions_ok = false;
    }
    for(std::size_t j = 0; j < i; ++j)
      if(m.fractions[j].first == z)
      {
        out.push_back(who + ": inline material lists Z = " + std::to_string(z) +
                      " more than once.");
        break;
      }
  }

  // The fractions "need not normalise" (docs/scenario_format.md 3.3) because
  // Material normalises them - and that is a precondition on the SET which no
  // per-entry rule states: BOTH factories divide every entry by the sum
  // (material.cpp), so the sum must be finite. Two entries near DBL_MAX
  // overflow it, each of them finite, positive and perfectly writable, and the
  // division that follows is silent: the atom form yields 0/0 = NaN for every
  // mass fraction and number density, the weight form yields 0. Neither
  // throws. A NaN cross section fails every comparison in the flight loop, so
  // the shell then behaves as VACUUM and the run reports plausible numbers
  // with error bars - the failure mode this rule set exists to prevent.
  if(fractions_ok && !m.fractions.empty())
  {
    double sum = 0.0;
    for(const auto &[z, fraction] : m.fractions)
      sum += fraction;
    if(!std::isfinite(sum))
      out.push_back(who + ": inline material fractions sum to " + num(sum) +
                    ", which cannot be normalised (every fraction is divided "
                    "by their sum); scale them down.");
  }
}

} // namespace

const data::MaterialComposition *resolve_material(const MaterialSpec &spec)
{
  return spec.preset.empty() ? &spec.inline_spec
                             : data::find_preset(spec.preset);
}

bool transports_electrons(const Scenario &scenario)
{
  return scenario.physics.coupling == CouplingMode::coupled ||
         scenario.source.species == transport::ParticleType::electron ||
         scenario.source.species == transport::ParticleType::positron;
}

std::vector<std::string> validate(const Scenario &s, const data::DataSet &data)
{
  std::vector<std::string> out;

  // --- R24: the enums, before anything that branches on them -------------
  // First on purpose. Every rule below reads these fields to decide which
  // questions to ask, so a value none of them matches does not merely produce
  // an unwritable file - it quietly narrows the rest of this function.
  if(!spellable(s.source.kind))
    out.push_back(unspellable("source kind", s.source.kind));
  if(!spellable(s.source.species))
    out.push_back(unspellable("source species", s.source.species));
  if(!spellable(s.source.spectrum))
    out.push_back(unspellable("source spectrum", s.source.spectrum));
  if(!spellable(s.physics.coupling))
    out.push_back(unspellable("physics coupling", s.physics.coupling));
  if(!spellable(s.physics.electrons.ms_model))
    out.push_back(unspellable("electron multiple-scattering model",
                              s.physics.electrons.ms_model));

  // --- R1: identity ------------------------------------------------------
  if(s.name.empty() || !printable_ascii(s.name))
    out.push_back("scenario name must be non-empty printable ASCII.");
  else if(has_edge_space(s.name))
    out.push_back(edge_space("scenario", "name"));
  if(s.histories < 1)
    out.push_back("histories must be at least 1.");

  // --- R2/R3/R4/R5: the geometry ----------------------------------------
  if(s.shells.empty())
    out.push_back("the geometry needs at least one shell.");
  // Tracks R3 alone, because R23 below reads the radii and half heights
  // arithmetically and a NaN radius would earn a second, derived message on
  // top of the one the user must act on.
  bool geometry_ok = !s.shells.empty();
  for(std::size_t i = 0; i < s.shells.size(); ++i)
  {
    const ShellSpec &shell = s.shells[i];
    const std::string who = "shell " + ordinal(i);
    if(shell.label.empty() || !printable_ascii(shell.label))
      out.push_back(who + ": label must be non-empty printable ASCII.");
    else if(has_edge_space(shell.label))
      out.push_back(edge_space(who, "label"));

    // R3: both dimensions positive and strictly increasing outward, so every
    // shell has a positive volume (R23 is what finishes that sentence) and
    // the ends are shielded too.
    if(!(shell.outer_radius_cm > 0.0) || !std::isfinite(shell.outer_radius_cm))
    {
      out.push_back(who + ": outer radius is " + num(shell.outer_radius_cm) +
                    " cm, must be finite and greater than 0.");
      geometry_ok = false;
    }
    else if(i > 0 && !(shell.outer_radius_cm > s.shells[i - 1].outer_radius_cm))
    {
      out.push_back(who + ": outer radius " + num(shell.outer_radius_cm) +
                    " cm is not greater than shell " + ordinal(i - 1) + "'s " +
                    num(s.shells[i - 1].outer_radius_cm) + " cm.");
      geometry_ok = false;
    }

    if(!(shell.half_height_cm > 0.0) || !std::isfinite(shell.half_height_cm))
    {
      out.push_back(who + ": half height is " + num(shell.half_height_cm) +
                    " cm, must be finite and greater than 0.");
      geometry_ok = false;
    }
    else if(i > 0 && !(shell.half_height_cm > s.shells[i - 1].half_height_cm))
    {
      out.push_back(who + ": half height " + num(shell.half_height_cm) +
                    " cm is not greater than shell " + ordinal(i - 1) + "'s " +
                    num(s.shells[i - 1].half_height_cm) + " cm.");
      geometry_ok = false;
    }

    // R4
    if(!(shell.importance > 0.0) || !std::isfinite(shell.importance))
      out.push_back(who + ": importance is " + num(shell.importance) +
                    ", must be finite and greater than 0.");
    else if(i > 0 && s.shells[i - 1].importance > 0.0 &&
            std::isfinite(s.shells[i - 1].importance) &&
            !transport::importance_ratio_supported(shell.importance /
                                                   s.shells[i - 1].importance))
      out.push_back(who + ": importance differs from shell " + ordinal(i - 1) +
                    " by more than the supported factor of " +
                    num(transport::kMaxImportanceRatio) + ".");

    // R5
    check_material(shell, i, out);
  }

  // --- R23: every shell must have a volume the run can use ---------------
  // R3's stated purpose is "so every shell has a positive volume"
  // (docs/scenario_format.md 3.2), and strict increase does not deliver that
  // in binary64 at EITHER end:
  //   * pi*r^2*2h overflows to +inf from about r ~ 1e103 - the product goes
  //     long before r^2 does - and the shell outside an infinite one then
  //     differences to inf - inf = NaN;
  //   * it underflows to 0 below about r ~ 1e-109, and so does the DIFFERENCE
  //     between two shells whose volumes are denormal and a few ULPs apart.
  // Neither was refused here before. The underflow arm threw out of
  // TrackLengthTally ("volume must be > 0"), naming no shell; the overflow arm
  // was SILENT whenever the flux tallies were off, because that is the only
  // volume check in the seam, and a NaN volume reached the report. The rule is
  // checked against shell_volumes() - the same function compile() fills
  // RunSetup::cell_volumes() from - so the rule and the run cannot disagree
  // about a shell's volume.
  if(geometry_ok)
  {
    const std::vector<double> volumes = shell_volumes(s);
    for(std::size_t i = 0; i < volumes.size(); ++i)
    {
      const std::string who = "shell " + ordinal(i);
      const ShellSpec &shell = s.shells[i];
      if(!std::isfinite(volumes[i]))
        out.push_back(who + ": has a volume of " + num(volumes[i]) +
                      " cm^3 - an outer radius of " +
                      num(shell.outer_radius_cm) + " cm with half height " +
                      num(shell.half_height_cm) +
                      " cm is past what pi*r^2*2h can represent.");
      else if(!(volumes[i] > 0.0))
        out.push_back(
            who + ": has a volume of " + num(volumes[i]) + " cm^3 - " +
            (i == 0 ? "an outer radius of " + num(shell.outer_radius_cm) +
                          " cm with half height " + num(shell.half_height_cm) +
                          " cm is too small for pi*r^2*2h to come out above 0."
                    : "its outer radius and half height are too close to "
                      "shell " +
                          ordinal(i - 1) +
                          "'s for the difference to survive double "
                          "precision."));
    }
  }

  // --- R6/R7/R8: the source ---------------------------------------------
  //
  // EVERY source double is range-checked UNCONDITIONALLY, whether or not this
  // kind/spectrum consumes it. Consumption and representability are different
  // questions: the canonical form emits every key always
  // (docs/scenario_format.md 3.4), so a value the run ignores is still WRITTEN
  // - and a non-finite one is written as a token the reader rejects, which
  // breaks the reverse round trip for a scenario validate() accepted. Checking
  // these only inside the branch that reads them is how `energy_MeV = inf`
  // under `spectrum = watt` used to validate clean and then save to a file
  // that could never be loaded again.
  const core::Vec3 &p = s.source.position;
  if(!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z))
    out.push_back("source position is not finite.");
  else if(!s.shells.empty())
  {
    // std::hypot, not sqrt(x*x + y*y): the squares overflow to +inf for |x|
    // above ~1.3e154, a coordinate a file can carry, and the old form then
    // reported a FINITE position as "source position is not finite" - a false
    // statement always, and inside a large enough geometry a false rejection.
    // Finiteness is now asked of the COMPONENTS, which is what representability
    // means; a rho that overflows for real is still larger than any finite
    // radius, so the containment test below says so in the right words.
    const double rho = std::hypot(p.x, p.y);
    const ShellSpec &outer = s.shells.back();
    if(!(rho < outer.outer_radius_cm) ||
       !(std::abs(p.z) < outer.half_height_cm))
      out.push_back("source position (" + num(p.x) + ", " + num(p.y) + ", " +
                    num(p.z) +
                    ") cm is not strictly inside the outermost shell (radius " +
                    num(outer.outer_radius_cm) + " cm, half height " +
                    num(outer.half_height_cm) + " cm).");
  }

  // Finiteness FIRST: norm2() of an infinite direction is +inf, which sails
  // past the "non-zero" test below while being unwritable.
  const core::Vec3 &d = s.source.direction;
  if(!std::isfinite(d.x) || !std::isfinite(d.y) || !std::isfinite(d.z))
    out.push_back("source direction is not finite.");
  else if(s.source.kind == SourceKind::pencil_beam)
  {
    // PencilBeam normalises in its constructor (source.hpp) and
    // Vec3::normalised() divides each component by norm(), so the precondition
    // is on the LENGTH, and BOTH ends of it bite with finite, writable
    // components:
    //   * (1e200, 0, 0) - norm2() overflows to +inf, norm() with it, and every
    //     component divides to 0. The old rule tested norm2() > 0, which +inf
    //     passes, so the beam was emitted with a ZERO direction and the run
    //     came back with plausible, meaningless numbers and error bars. That
    //     silence is why the length, not the sum of squares, is the quantity
    //     to test.
    //   * (1e-200, 0, 0) - norm2() underflows to 0 and normalised() is
    //     (inf, nan, nan). Caught before and still caught, but "must be
    //     non-zero" was the wrong sentence for a direction that is not zero.
    const double length = d.norm();
    const std::string which = "source direction (" + num(d.x) + ", " +
                              num(d.y) + ", " + num(d.z) + ")";
    if(!(length > 0.0))
      out.push_back(which +
                    " has zero length in double precision, so a pencil beam "
                    "cannot be pointed along it.");
    else if(!std::isfinite(length))
      out.push_back(which + " is too large to normalise (its length is " +
                    num(length) +
                    "); use direction components of ordinary magnitude.");
  }

  if(!(s.source.energy_MeV > 0.0) || !std::isfinite(s.source.energy_MeV))
    out.push_back("source energy is " + num(s.source.energy_MeV) +
                  " MeV, must be finite and greater than 0.");
  // The Watt parameters are also validated BEFORE WattSpectrumSource's own
  // constructor throws, so the GUI never sees the exception.
  if(!(s.source.watt_a_MeV > 0.0) || !std::isfinite(s.source.watt_a_MeV))
    out.push_back("Watt parameter a is " + num(s.source.watt_a_MeV) +
                  " MeV, must be finite and greater than 0.");
  // b is the one Watt parameter whose precondition is >= 0, not > 0, and the
  // asymmetry is WattSpectrumSource's deliberate one (source.cpp: `a` and
  // `e_max` demand > 0, `b` demands >= 0). At b = 0 the closed-form draw
  // collapses to its Maxwellian term, e = w, which is a standard fission
  // source model and terminates like any other. Mirroring the precondition as
  // `> 0` refused it - failing CLOSED rather than open, but the same defect
  // R13 was: a mirrored precondition one comparison operator away from the
  // rule it exists to state first.
  if(!(s.source.watt_b_per_MeV >= 0.0) ||
     !std::isfinite(s.source.watt_b_per_MeV))
    out.push_back("Watt parameter b is " + num(s.source.watt_b_per_MeV) +
                  " 1/MeV, must be finite and at least 0 (0 is the pure "
                  "Maxwellian).");
  if(!(s.source.watt_e_max_MeV > 0.0) ||
     !std::isfinite(s.source.watt_e_max_MeV))
    out.push_back("Watt ceiling e_max is " + num(s.source.watt_e_max_MeV) +
                  " MeV, must be finite and greater than 0.");

  if(s.source.spectrum == SpectrumKind::watt && s.source.watt_a_MeV > 0.0 &&
     std::isfinite(s.source.watt_a_MeV) && s.source.watt_b_per_MeV >= 0.0 &&
     std::isfinite(s.source.watt_b_per_MeV) && s.source.watt_e_max_MeV > 0.0 &&
     std::isfinite(s.source.watt_e_max_MeV))
  {
    try
    {
      transport::check_watt_parameters(s.source.watt_a_MeV,
                                       s.source.watt_b_per_MeV,
                                       s.source.watt_e_max_MeV);
    }
    catch(const std::invalid_argument &ex)
    {
      out.emplace_back(ex.what());
    }
  }

  // --- R9: the data the source species needs -----------------------------
  // Every run photon-binds its materials (secondary photons ride the shared
  // stack from any species), so photon.bin is unconditional.
  if(!data.has_photon())
    out.push_back("photon data (photon.bin) is required for every run but did "
                  "not load" +
                  because(data.photon_error()));
  if(s.source.species == transport::ParticleType::neutron &&
     !data.has_neutron())
    out.push_back("a neutron source needs neutron data (neutron.bin), which "
                  "did not load" +
                  because(data.neutron_error()));
  // An electron/positron SOURCE has no arm here, deliberately: it makes
  // transports_electrons() true, so the electron-transport rule below already
  // asks for electron.bin - and asking twice is what R15 used to do for the
  // coupled arm of the same predicate, two sentences about one missing file.
  // The rule that survives is the one true of every case that reaches it.

  // --- R10: transport cutoffs -------------------------------------------
  if(!(s.physics.energy_cutoff_MeV > 0.0) ||
     !std::isfinite(s.physics.energy_cutoff_MeV))
    out.push_back("energy cutoff is " + num(s.physics.energy_cutoff_MeV) +
                  " MeV, must be finite and greater than 0.");
  if(!(s.physics.production_cutoff_MeV > 0.0) ||
     !std::isfinite(s.physics.production_cutoff_MeV))
    out.push_back("production cutoff is " +
                  num(s.physics.production_cutoff_MeV) +
                  " MeV, must be finite and greater than 0.");

  // --- R11/R12/R13/R21: electrons ---------------------------------------
  const ElectronSwitches &e = s.physics.electrons;
  const bool electrons = transports_electrons(s);

  // R13 holds whether or not electrons are transported: an out-of-range knob
  // is wrong in the file even while it is inert.
  //
  // The interval is OPEN at 1, matching the ElectronLoop's own constructor
  // precondition exactly (electron_loop.cpp: "must be in (0, 1)"). It read
  // (0, 1] here, which let f_max = 1 validate clean and then throw out of the
  // constructor - the failure R11/R12 exist to prevent, at the one value a
  // test that probes 0 and 1.5 never reaches. A step that takes ALL of a
  // particle's energy is not a fractional cap.
  if(!(e.f_max > 0.0) || !(e.f_max < 1.0) || !std::isfinite(e.f_max))
    out.push_back("electron f_max is " + num(e.f_max) +
                  ", must lie in (0, 1).");
  // +inf is legal here and means "no step cap" (transport_loop.hpp: unbounded
  // step, not off), so this is the THIRD key the file format spells as `inf`.
  // R1 made it finite-only to close a round-trip hole - correctly diagnosed,
  // wrong half fixed: the writer and the reader now carry the value the engine
  // has always accepted, rather than validate() forbidding an engine mode
  // because the format could not spell it.
  if(!finite_or_positive_inf(e.s_max) || !(e.s_max > 0.0))
    out.push_back("electron s_max is " + num(e.s_max) +
                  ", must be greater than 0 (or +inf for no step cap).");
  if(!(e.mu_cut >= -1.0) || !(e.mu_cut < 1.0))
    out.push_back("electron mu_cut is " + num(e.mu_cut) +
                  ", must lie in [-1, 1) (-1 switches the mixed elastic "
                  "channel off).");
  if(!finite_or_positive_inf(e.w_cut_MeV))
    out.push_back("electron w_cut is not a finite value or +inf.");
  if(!finite_or_positive_inf(e.k_cut_MeV))
    out.push_back("electron k_cut is not a finite value or +inf.");

  if(electrons)
  {
    // R11: the ElectronLoop's own precondition, said first and in the user's
    // terms rather than as a constructor exception.
    if(std::isfinite(e.w_cut_MeV) &&
       !(e.w_cut_MeV > s.physics.energy_cutoff_MeV))
      out.push_back("electron w_cut " + num(e.w_cut_MeV) +
                    " MeV must exceed the energy cutoff " +
                    num(s.physics.energy_cutoff_MeV) + " MeV.");
    if(std::isfinite(e.k_cut_MeV) &&
       !(e.k_cut_MeV > s.physics.energy_cutoff_MeV))
      out.push_back("electron k_cut " + num(e.k_cut_MeV) +
                    " MeV must exceed the energy cutoff " +
                    num(s.physics.energy_cutoff_MeV) + " MeV.");

    if(!data.has_electron())
      out.push_back("electron transport needs electron data (electron.bin), "
                    "which did not load" +
                    because(data.electron_error()));
    // Restricted thresholds need the subshell binding energies relaxation
    // data supplies (Material::bind_electron's contract), checked early.
    if((std::isfinite(e.w_cut_MeV) || std::isfinite(e.k_cut_MeV)) &&
       !data.has_relaxation())
      out.push_back("restricted electron thresholds need atomic relaxation "
                    "data (relaxation.bin), which did not load" +
                    because(data.relaxation_error()));

    // R12: the ElectronLoop constructor enforces this; validate says it first.
    if(e.exact_boundaries && !e.ms)
      out.push_back("electron exact_boundaries requires electron multiple "
                    "scattering (electron_ms) to be on.");

    // R21: the mixed / class-II elastic split (E4) is a BINDING-level choice -
    // compile() carries mu_cut in the MsConfig it hands bind_electron, and it
    // builds an MsConfig at all only when electron_ms is on. So a mu_cut above
    // -1 with MS off configures nothing: no soft cone is condensed, no hard
    // elastic channel is built, and the run silently behaves as mu_cut = -1.
    // Say so instead - a switch that quietly does nothing is worse than one
    // that refuses, the same call G1 made on nse_cli's --data-dir for `print`.
    // (--threads was the example when this was written; G2c made it a working
    // flag, which moves the example and leaves the rule.)
    //
    // The ElectronLoop states the mixed binding's precondition as a
    // CONJUNCTION of three (electron_loop.cpp): electron_ms on, the
    // Goudsmit-Saunderson model, and a wired ElectronProcessManager. R21
    // originally said only the first, so the second failed the run instead:
    // mu_cut with the Highland model validated clean, bound a mixed material,
    // and threw std::logic_error out of the first electron step. Highland is a
    // full-sphere model that knows nothing of mu_cut, so it cannot fire the
    // hard tail the soft cone leaves behind. The third arm needs no rule -
    // compile() builds an ElectronProcessManager whenever the run transports
    // charged particles, so it is satisfied by construction, not by luck.
    if(e.mu_cut > -1.0)
    {
      if(!e.ms)
        out.push_back("electron mu_cut " + num(e.mu_cut) +
                      " splits the elastic channel, which requires electron "
                      "multiple scattering (electron_ms) to be on; -1 switches "
                      "the split off.");
      if(e.ms_model != transport::MsModel::goudsmit_saunderson)
        out.push_back("electron mu_cut " + num(e.mu_cut) +
                      " splits the elastic channel, which requires the "
                      "goudsmit_saunderson multiple-scattering model (the "
                      "highland model is full-sphere and cannot resolve the "
                      "hard tail); -1 switches the split off.");
    }
  }

  // R15 USED TO BE HERE, and it said `coupling = coupled` needs electron.bin
  // AND relaxation.bin. Both halves were wrong, in opposite directions:
  //   * the electron.bin half DUPLICATED the rule above - coupled implies
  //     transports_electrons(), so a coupled run with no electron.bin earned
  //     two messages about one missing file;
  //   * the relaxation.bin half refused an engine mode. Relaxation data is
  //     read by exactly two things: the photoelectric cascade (its own rule,
  //     below) and the Class II hard-ionisation channel, which exists only
  //     under RESTRICTED thresholds - and that is the rule above, mirroring
  //     DataSet::bind's own availability question (`thresholds.restricted()
  //     && !relaxation_`). At the default +inf thresholds bind_electron
  //     ignores relaxation entirely and HardIonisationProcess's cross section
  //     is 0 everywhere, so its null pointer is never dereferenced. Measured:
  //     a coupled run with the cascade off and unrestricted thresholds is
  //     BIT-IDENTICAL against a DataSet with relaxation.bin and one without.
  //     docs/scenario_format.md's key table never asked for it either - it
  //     names relaxation.bin on `photon_cascade` and nowhere else.
  // Nothing replaces it: the two rules above already state the whole
  // precondition, each in one place.
  if(s.physics.photon_cascade && !data.has_relaxation())
    out.push_back("the photon cascade needs atomic relaxation data "
                  "(relaxation.bin), which did not load" +
                  because(data.relaxation_error()));

  // --- R14/R19: neutrons -------------------------------------------------
  if(s.physics.neutrons)
  {
    if(!data.has_neutron())
      out.push_back("neutron transport needs neutron data (neutron.bin), "
                    "which did not load" +
                    because(data.neutron_error()));
    for(std::size_t i = 0; i < s.shells.size(); ++i)
    {
      const data::MaterialComposition *m =
          resolve_material(s.shells[i].material);
      if(m == nullptr || m->thermal_law == data::neutron::ThermalLaw::none)
        continue;
      if(!data.has_neutron_thermal())
      {
        out.push_back("shell " + ordinal(i) + " (" + m->name +
                      ") declares a thermal scattering law, which needs "
                      "neutron_thermal.bin; it did not load" +
                      because(data.neutron_thermal_error()));
        break;
      }
    }
  }
  else if(s.source.species == transport::ParticleType::neutron)
  {
    // R19: named as the contradiction it is.
    out.push_back("the source emits neutrons but neutron transport is off: "
                  "switch neutrons on or change the source species.");
  }

  // --- R16: variance reduction ------------------------------------------
  if(!(s.vr.roulette_weight > 0.0) || !std::isfinite(s.vr.roulette_weight))
    out.push_back("roulette weight is " + num(s.vr.roulette_weight) +
                  ", must be finite and greater than 0.");
  if(!(s.vr.roulette_survival > 0.0) || !(s.vr.roulette_survival <= 1.0))
    out.push_back("roulette survival probability is " +
                  num(s.vr.roulette_survival) + ", must lie in (0, 1].");
  if(!(s.vr.weight_cutoff >= 0.0) || !std::isfinite(s.vr.weight_cutoff))
    out.push_back("weight cutoff is " + num(s.vr.weight_cutoff) +
                  ", must be finite and at least 0.");
  // R22: implicit capture NEEDS a weight floor. Survival biasing multiplies a
  // particle's weight by Sigma_s/Sigma_t at every collision, monotonically
  // downward, and never absorbs it; the weight floor is what terminates the
  // resulting swarm - "it guarantees termination of the shrinking-weight swarm
  // even with roulette off" (WeightControl, transport_loop.hpp). With the
  // floor at 0 the comparison `weight < 0` is never true, not even once the
  // weight has underflowed to exactly zero, so a particle in a medium with a
  // channel that does not lower its energy (coherent scattering in lead) walks
  // FOREVER. That is not a slow run: a single history does not finish, and
  // nse_cli or the GUI simply never comes back.
  //
  // Low-weight roulette is deliberately NOT accepted as a substitute. It is a
  // second switch that may be off, and roulette_survival = 1 - which R16
  // permits - never kills, so "roulette is on" is not the guarantee the floor
  // is. Analog runs (implicit capture off) keep weight 1, where the floor
  // never fires and 0 is a legitimate "no floor".
  else if(s.vr.implicit_capture && !(s.vr.weight_cutoff > 0.0))
    out.push_back("weight cutoff is 0, but implicit capture shrinks a "
                  "particle's weight at every collision and the weight floor "
                  "is what ends the history: with implicit_capture on, "
                  "weight_cutoff must be greater than 0 (the default is "
                  "1e-12).");

  // --- R17/R18: tallies --------------------------------------------------
  check_flux_tally(s.tallies.photon, "photon", out);
  check_flux_tally(s.tallies.neutron, "neutron", out);
  check_flux_tally(s.tallies.electron, "electron", out);

  // --- R25-R30: the mesh tally -------------------------------------------
  //
  // A RULE THAT WAS CONSIDERED AND REJECTED: refusing `species = neutron` when
  // `physics.neutrons` is off. The flux sections have no such rule - an enabled
  // neutron flux tally in a photon run is legal and scores nothing (R19 is
  // about the SOURCE, not the tallies) - and a mesh of zeros is a legitimate
  // answer to a legitimate question. Adding it for the mesh alone would make
  // the two tally families disagree about the same situation.
  check_mesh_tally(s.tallies.mesh, out);

  // --- R31: the track recorder -------------------------------------------
  // NOT under the tallies above, and the placement is the decision (G4-D11): a
  // recorder scores nothing, so it is a sibling of the tally block rather than
  // a member of it, here as in Scenario and as in the file format.
  check_tracks(s.tracks, out);

  return out;
}

} // namespace nse::sim
