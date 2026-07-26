#include "nse/sim/scenario.hpp"

#include "nse/data/data_set.hpp"
#include "nse/tally/dose_tables.hpp"

#include <cmath>
#include <cstddef>
#include <locale>
#include <sstream>
#include <string>
#include <string_view>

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

const char *species_name(transport::ParticleType t)
{
  switch(t)
  {
  case transport::ParticleType::photon:
    return "photon";
  case transport::ParticleType::electron:
    return "electron";
  case transport::ParticleType::positron:
    return "positron";
  case transport::ParticleType::neutron:
    return "neutron";
  }
  return "unknown";
}

// "... because: <the DataSet's reason>", or a bare full stop when the file
// simply was not there.
std::string because(const std::string &error)
{
  return error.empty() ? std::string(".") : " (" + error + ").";
}

// The geometric bin midpoint fold_flux_to_dose uses.
double bin_mid(double lo, double hi) { return std::sqrt(lo * hi); }

// R17 + R18 for one species' flux tally.
void check_flux_tally(const FluxTallySpec &spec, const char *who,
                      std::vector<std::string> &out)
{
  if(!spec.enabled)
    return;

  // R17: at least two edges, strictly ascending, all positive.
  if(spec.edges_MeV.size() < 2)
  {
    out.push_back(std::string(who) +
                  " flux tally: needs at least 2 energy edges, has " +
                  std::to_string(spec.edges_MeV.size()) + ".");
    return;
  }
  bool edges_ok = true;
  for(std::size_t i = 0; i < spec.edges_MeV.size(); ++i)
  {
    if(!(spec.edges_MeV[i] > 0.0) || !std::isfinite(spec.edges_MeV[i]))
    {
      out.push_back(std::string(who) + " flux tally: energy edge " +
                    ordinal(i) + " is " + num(spec.edges_MeV[i]) +
                    " MeV, must be finite and greater than 0.");
      edges_ok = false;
    }
    else if(i > 0 && !(spec.edges_MeV[i] > spec.edges_MeV[i - 1]))
    {
      out.push_back(std::string(who) + " flux tally: energy edge " +
                    ordinal(i) + " (" + num(spec.edges_MeV[i]) +
                    " MeV) is not above edge " + ordinal(i - 1) + " (" +
                    num(spec.edges_MeV[i - 1]) + " MeV).");
      edges_ok = false;
    }
  }
  if(!edges_ok)
    return;

  // R18: a named dose table must exist AND cover every bin midpoint.
  // FluxToDoseTable hard-errors outside its grid, and a run must not die at
  // the fold after minutes of transport.
  if(spec.dose_table.empty())
    return;
  if(has_edge_space(spec.dose_table))
  {
    out.push_back(edge_space(std::string(who) + " flux tally", "dose table"));
    return; // the lookup below would only report it as "unknown"
  }
  const tally::FluxToDoseTable *table =
      tally::find_dose_table(spec.dose_table);
  if(table == nullptr)
  {
    std::string known;
    for(std::string_view n : tally::dose_table_names())
      known += (known.empty() ? "" : ", ") + std::string(n);
    out.push_back(std::string(who) + " flux tally: unknown dose table '" +
                  spec.dose_table + "'. Known tables: " + known + ".");
    return;
  }
  for(std::size_t b = 0; b + 1 < spec.edges_MeV.size(); ++b)
  {
    const double mid = bin_mid(spec.edges_MeV[b], spec.edges_MeV[b + 1]);
    if(mid < table->e_min() || mid > table->e_max())
    {
      out.push_back(std::string(who) + " flux tally: bin " + ordinal(b) +
                    " has midpoint " + num(mid) +
                    " MeV, outside the coverage of dose table '" +
                    spec.dose_table + "' (" + num(table->e_min()) + " to " +
                    num(table->e_max()) + " MeV).");
      return; // one message per tally is enough to act on
    }
  }
}

// R5, applied to one shell's material.
void check_material(const ShellSpec &shell, std::size_t index,
                    std::vector<std::string> &out)
{
  const std::string who = "shell " + ordinal(index);
  if(!shell.material.preset.empty())
  {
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
  if(m.fractions.empty())
    out.push_back(who + ": inline material has no elements.");
  if(!(m.density_g_cm3 > 0.0) || !std::isfinite(m.density_g_cm3))
    out.push_back(who + ": inline material density is " +
                  num(m.density_g_cm3) +
                  " g/cm^3, must be finite and greater than 0.");
  for(std::size_t i = 0; i < m.fractions.size(); ++i)
  {
    const auto [z, fraction] = m.fractions[i];
    if(z < 1 || z > 100)
      out.push_back(who + ": inline material component " + ordinal(i) +
                    " has Z = " + std::to_string(z) +
                    ", outside the supported range 1 to 100.");
    if(!(fraction > 0.0) || !std::isfinite(fraction))
      out.push_back(who + ": inline material component " + ordinal(i) +
                    " has fraction " + num(fraction) +
                    ", must be finite and greater than 0.");
    for(std::size_t j = 0; j < i; ++j)
      if(m.fractions[j].first == z)
      {
        out.push_back(who + ": inline material lists Z = " +
                      std::to_string(z) + " more than once.");
        break;
      }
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
  for(std::size_t i = 0; i < s.shells.size(); ++i)
  {
    const ShellSpec &shell = s.shells[i];
    const std::string who = "shell " + ordinal(i);
    if(shell.label.empty() || !printable_ascii(shell.label))
      out.push_back(who + ": label must be non-empty printable ASCII.");
    else if(has_edge_space(shell.label))
      out.push_back(edge_space(who, "label"));

    // R3: both dimensions positive and strictly increasing outward, so every
    // shell has a positive volume and the ends are shielded too.
    if(!(shell.outer_radius_cm > 0.0) || !std::isfinite(shell.outer_radius_cm))
      out.push_back(who + ": outer radius is " + num(shell.outer_radius_cm) +
                    " cm, must be finite and greater than 0.");
    else if(i > 0 && !(shell.outer_radius_cm > s.shells[i - 1].outer_radius_cm))
      out.push_back(who + ": outer radius " + num(shell.outer_radius_cm) +
                    " cm is not greater than shell " + ordinal(i - 1) + "'s " +
                    num(s.shells[i - 1].outer_radius_cm) + " cm.");

    if(!(shell.half_height_cm > 0.0) || !std::isfinite(shell.half_height_cm))
      out.push_back(who + ": half height is " + num(shell.half_height_cm) +
                    " cm, must be finite and greater than 0.");
    else if(i > 0 && !(shell.half_height_cm > s.shells[i - 1].half_height_cm))
      out.push_back(who + ": half height " + num(shell.half_height_cm) +
                    " cm is not greater than shell " + ordinal(i - 1) + "'s " +
                    num(s.shells[i - 1].half_height_cm) + " cm.");

    // R4
    if(!(shell.importance > 0.0) || !std::isfinite(shell.importance))
      out.push_back(who + ": importance is " + num(shell.importance) +
                    ", must be finite and greater than 0.");

    // R5
    check_material(shell, i, out);
  }

  // --- R6/R7/R8: the source ---------------------------------------------
  if(!s.shells.empty())
  {
    const ShellSpec &outer = s.shells.back();
    const core::Vec3 &p = s.source.position;
    const double rho = std::sqrt(p.x * p.x + p.y * p.y);
    if(!std::isfinite(rho) || !std::isfinite(p.z))
      out.push_back("source position is not finite.");
    else if(!(rho < outer.outer_radius_cm) ||
            !(std::abs(p.z) < outer.half_height_cm))
      out.push_back("source position (" + num(p.x) + ", " + num(p.y) + ", " +
                    num(p.z) +
                    ") cm is not strictly inside the outermost shell (radius " +
                    num(outer.outer_radius_cm) + " cm, half height " +
                    num(outer.half_height_cm) + " cm).");
  }
  if(s.source.kind == SourceKind::pencil_beam &&
     !(s.source.direction.norm2() > 0.0))
    out.push_back("source direction must be non-zero for a pencil beam.");

  if(s.source.spectrum == SpectrumKind::mono)
  {
    if(!(s.source.energy_MeV > 0.0) || !std::isfinite(s.source.energy_MeV))
      out.push_back("source energy is " + num(s.source.energy_MeV) +
                    " MeV, must be finite and greater than 0.");
  }
  else
  {
    // Validated BEFORE WattSpectrumSource's own constructor throws, so the
    // GUI never sees the exception.
    if(!(s.source.watt_a_MeV > 0.0) || !std::isfinite(s.source.watt_a_MeV))
      out.push_back("Watt parameter a is " + num(s.source.watt_a_MeV) +
                    " MeV, must be finite and greater than 0.");
    if(!(s.source.watt_b_per_MeV > 0.0) ||
       !std::isfinite(s.source.watt_b_per_MeV))
      out.push_back("Watt parameter b is " + num(s.source.watt_b_per_MeV) +
                    " 1/MeV, must be finite and greater than 0.");
    if(!(s.source.watt_e_max_MeV > 0.0) ||
       !std::isfinite(s.source.watt_e_max_MeV))
      out.push_back("Watt ceiling e_max is " + num(s.source.watt_e_max_MeV) +
                    " MeV, must be finite and greater than 0.");
  }

  // --- R9: the data the source species needs -----------------------------
  // Every run photon-binds its materials (secondary photons ride the shared
  // stack from any species), so photon.bin is unconditional.
  if(!data.has_photon())
    out.push_back("photon data (photon.bin) is required for every run but did "
                  "not load" +
                  because(data.photon_error()));
  if(s.source.species == transport::ParticleType::neutron && !data.has_neutron())
    out.push_back("a neutron source needs neutron data (neutron.bin), which "
                  "did not load" +
                  because(data.neutron_error()));
  if((s.source.species == transport::ParticleType::electron ||
      s.source.species == transport::ParticleType::positron) &&
     !data.has_electron())
    out.push_back(std::string("a ") + species_name(s.source.species) +
                  " source needs electron data (electron.bin), which did not "
                  "load" +
                  because(data.electron_error()));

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

  // --- R11/R12/R13/R15: electrons ---------------------------------------
  const ElectronSwitches &e = s.physics.electrons;
  const bool electrons = transports_electrons(s);

  // R13 holds whether or not electrons are transported: an out-of-range knob
  // is wrong in the file even while it is inert.
  if(!(e.f_max > 0.0) || !(e.f_max <= 1.0) || !std::isfinite(e.f_max))
    out.push_back("electron f_max is " + num(e.f_max) +
                  ", must lie in (0, 1].");
  // Finite as well as positive: +inf slipped through here while every other
  // double demanded finiteness, and the writer emits it as `inf`, which the
  // reader legally rejects for every key but the two electron cuts - so an
  // inf s_max validated clean and then could not be written and read back.
  if(!(e.s_max > 0.0) || !std::isfinite(e.s_max))
    out.push_back("electron s_max is " + num(e.s_max) +
                  ", must be finite and greater than 0.");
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
    if(std::isfinite(e.w_cut_MeV) && !(e.w_cut_MeV > s.physics.energy_cutoff_MeV))
      out.push_back("electron w_cut " + num(e.w_cut_MeV) +
                    " MeV must exceed the energy cutoff " +
                    num(s.physics.energy_cutoff_MeV) + " MeV.");
    if(std::isfinite(e.k_cut_MeV) && !(e.k_cut_MeV > s.physics.energy_cutoff_MeV))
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
  }

  // R15: coupled needs both halves of the coupling.
  if(s.physics.coupling == CouplingMode::coupled)
  {
    if(!data.has_electron())
      out.push_back("coupled transport needs electron data (electron.bin), "
                    "which did not load" +
                    because(data.electron_error()));
    if(!data.has_relaxation())
      out.push_back("coupled transport needs atomic relaxation data "
                    "(relaxation.bin), which did not load" +
                    because(data.relaxation_error()));
  }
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

  // --- R17/R18: tallies --------------------------------------------------
  check_flux_tally(s.tallies.photon, "photon", out);
  check_flux_tally(s.tallies.neutron, "neutron", out);
  check_flux_tally(s.tallies.electron, "electron", out);

  return out;
}

} // namespace nse::sim
