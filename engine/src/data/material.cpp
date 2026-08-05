#include "nse/data/material.hpp"

#include "nse/data/atomic_weight.hpp"
#include "nse/data/electron_tables.hpp"
#include "nse/data/errors.hpp"
#include "nse/data/nsdb.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <string>

namespace nse::data
{

namespace
{

void validate_composition(const Material::Composition &comp, double density)
{
  if(comp.empty())
    throw std::invalid_argument("Material: empty composition");
  if(!(density > 0.0))
    throw std::invalid_argument("Material: density must be positive");
  for(const auto &[z, f] : comp)
  {
    if(z < atomic_weight_min_z || z > atomic_weight_max_z)
      throw RangeError("Material: Z=" + std::to_string(z) + " outside 1..100");
    if(!(f > 0.0))
      throw std::invalid_argument("Material: fraction for Z=" +
                                  std::to_string(z) + " must be positive");
  }
}

} // namespace

Material Material::finalize(std::string name, std::vector<Element> components,
                            double density_g_cm3)
{
  Material m;
  m.name_ = std::move(name);
  m.density_g_cm3_ = density_g_cm3;
  m.components_ = std::move(components);
  m.z_.reserve(m.components_.size());
  for(const Element &el : m.components_)
    m.z_.push_back(el.z);
  return m;
}

Material Material::from_atom_fractions(std::string name,
                                       const Composition &atom_fractions,
                                       double density_g_cm3)
{
  validate_composition(atom_fractions, density_g_cm3);

  // Normalise atom fractions; derive mass fractions via A_i.
  double atom_sum = 0.0, mass_sum = 0.0;
  for(const auto &[z, f] : atom_fractions)
    atom_sum += f;
  for(const auto &[z, f] : atom_fractions)
    mass_sum += (f / atom_sum) * atomic_weight_amu(z);

  std::vector<Element> els;
  els.reserve(atom_fractions.size());
  for(const auto &[z, f] : atom_fractions)
  {
    Element el{};
    el.z = z;
    el.atom_fraction = f / atom_sum;
    el.mass_fraction = el.atom_fraction * atomic_weight_amu(z) / mass_sum;
    // N_i [atoms/(barn*cm)] = rho * w_i * N_A / A_i * (cm^2/barn).
    el.number_density = density_g_cm3 * el.mass_fraction * kAvogadro *
                        kBarnCm2 / atomic_weight_amu(z);
    els.push_back(std::move(el));
  }
  return finalize(std::move(name), std::move(els), density_g_cm3);
}

Material Material::from_weight_fractions(std::string name,
                                         const Composition &weight_fractions,
                                         double density_g_cm3)
{
  validate_composition(weight_fractions, density_g_cm3);

  // Normalise mass fractions; derive atom fractions via A_i.
  double mass_sum = 0.0, atom_sum = 0.0;
  for(const auto &[z, f] : weight_fractions)
    mass_sum += f;
  for(const auto &[z, f] : weight_fractions)
    atom_sum += (f / mass_sum) / atomic_weight_amu(z);

  std::vector<Element> els;
  els.reserve(weight_fractions.size());
  for(const auto &[z, f] : weight_fractions)
  {
    Element el{};
    el.z = z;
    el.mass_fraction = f / mass_sum;
    el.atom_fraction = (el.mass_fraction / atomic_weight_amu(z)) / atom_sum;
    el.number_density = density_g_cm3 * el.mass_fraction * kAvogadro *
                        kBarnCm2 / atomic_weight_amu(z);
    els.push_back(std::move(el));
  }
  return finalize(std::move(name), std::move(els), density_g_cm3);
}

void Material::bind(const DataLibrary &lib)
{
  // Momentum-transfer factor table ids (data_format.md 3.1): 6 = S(x,Z)
  // incoherent scattering function, 7 = F(x,Z) coherent form factor.
  constexpr int kIncoherentSfId = 6;
  constexpr int kCoherentFfId = 7;
  for(Element &el : components_)
  {
    el.tables.clear();
    el.tables.reserve(all_photon_processes.size());
    for(PhotonProcess p : all_photon_processes)
      el.tables.emplace_back(lib, el.z, photon_table_id(p));
    el.incoherent_sf.emplace(lib, el.z, kIncoherentSfId);
    el.coherent_ff.emplace(lib, el.z, kCoherentFfId);
    // Per-subshell photoelectric tables (ids 100+d, Phase 6): bind
    // whichever the library carries for this element. tables(z) is
    // ascending, so the designator list comes out ascending too.
    el.subshell_designators.clear();
    el.subshell_tables.clear();
    for(const int tid : lib.tables(el.z))
    {
      if(tid <= 100)
        continue;
      el.subshell_designators.push_back(tid - 100);
      el.subshell_tables.emplace_back(lib, el.z, tid);
    }
  }
  bound_ = &lib;
}

const Material::Element &Material::element(int z) const
{
  for(const Element &el : components_)
    if(el.z == z)
      return el;
  throw RangeError("Material '" + name_ + "': element Z=" + std::to_string(z) +
                   " is not present");
}

double Material::mass_fraction(int z) const { return element(z).mass_fraction; }
double Material::number_density(int z) const
{
  return element(z).number_density;
}

double Material::element_mu_rho(const Element &el, PhotonProcess p,
                                double energy, EdgeSide side) const
{
  const CrossSectionTable &table =
      el.tables[static_cast<std::size_t>(photon_table_id(p)) - 1];
  // Threshold processes: below the first grid point the cross section is
  // zero by construction (no coverage == zero), not an error.
  if(is_threshold_process(p) && energy < table.e_min())
    return 0.0;
  const double sigma = table.at(energy, side); // RangeError if truly out
  // (mu/rho)_i = w_i * sigma_i(barns) * N_A/A_i * (cm^2/barn). Grouped to
  // reproduce validate_xcom's `sigma * (N_A*BARN_CM2/A)` bit-for-bit for a
  // single-element material (mass_fraction == 1.0 there).
  return el.mass_fraction * sigma *
         (kAvogadro * kBarnCm2 / atomic_weight_amu(el.z));
}

double Material::mu_rho(PhotonProcess p, double energy, EdgeSide side) const
{
  if(bound_ == nullptr)
    throw std::logic_error("Material '" + name_ +
                           "': mu_rho called before bind()");
  double total = 0.0;
  for(const Element &el : components_)
    total += element_mu_rho(el, p, energy, side);
  return total;
}

double Material::sigma_macro(PhotonProcess p, double energy,
                             EdgeSide side) const
{
  // Sigma = rho * (mu/rho): consistent with the per-element number
  // densities (Sigma_i = N_i * sigma_i), and keeps one conversion path.
  return density_g_cm3_ * mu_rho(p, energy, side);
}

double Material::photon_e_min() const
{
  if(bound_ == nullptr)
    throw std::logic_error("Material '" + name_ +
                           "': photon_e_min called before bind()");
  // The highest floor among the tables a lookup may actually hit at low
  // energy: the threshold ones are exempt below their first grid point (0,
  // not an error - element_mu_rho above), so including them would report a
  // window starting at the pair threshold.
  double floor = 0.0;
  for(const Element &el : components_)
    for(PhotonProcess p : all_photon_processes)
    {
      if(is_threshold_process(p))
        continue;
      const double lo =
          el.tables[static_cast<std::size_t>(photon_table_id(p)) - 1].e_min();
      if(lo > floor)
        floor = lo;
    }
  return floor;
}

double Material::photon_e_max() const
{
  if(bound_ == nullptr)
    throw std::logic_error("Material '" + name_ +
                           "': photon_e_max called before bind()");
  // The lowest ceiling over EVERY table, threshold ones included: above a
  // table's top grid point there is no zero-by-construction exemption, so the
  // first one to run out is where the material stops being usable.
  double ceiling = std::numeric_limits<double>::infinity();
  for(const Element &el : components_)
    for(PhotonProcess p : all_photon_processes)
    {
      const double hi =
          el.tables[static_cast<std::size_t>(photon_table_id(p)) - 1].e_max();
      if(hi < ceiling)
        ceiling = hi;
    }
  return ceiling;
}

double Material::mu_rho_total_without_coherent(double energy,
                                               EdgeSide side) const
{
  // Order: photoelectric, incoherent, pair_nuclear, pair_electron —
  // matches the Phase 0 gate's summation.
  return mu_rho(PhotonProcess::photoelectric, energy, side) +
         mu_rho(PhotonProcess::incoherent, energy, side) +
         mu_rho(PhotonProcess::pair_nuclear, energy, side) +
         mu_rho(PhotonProcess::pair_electron, energy, side);
}

double Material::mu_rho_total(double energy, EdgeSide side) const
{
  return mu_rho_total_without_coherent(energy, side) +
         mu_rho(PhotonProcess::coherent, energy, side);
}

double Material::sigma_macro_total_without_coherent(double energy,
                                                    EdgeSide side) const
{
  return density_g_cm3_ * mu_rho_total_without_coherent(energy, side);
}

double Material::sigma_macro_total(double energy, EdgeSide side) const
{
  return density_g_cm3_ * mu_rho_total(energy, side);
}

double Material::element_sigma_macro(PhotonProcess p, int z, double energy,
                                     EdgeSide side) const
{
  if(bound_ == nullptr)
    throw std::logic_error("Material '" + name_ +
                           "': element_sigma_macro called before bind()");
  // Sigma_i = rho * (mu/rho)_i = N_i * sigma_i(E), the per-element
  // macroscopic contribution (consistent with sigma_macro's one path).
  return density_g_cm3_ * element_mu_rho(element(z), p, energy, side);
}

const std::vector<int> &Material::subshell_designators(int z) const
{
  if(bound_ == nullptr)
    throw std::logic_error("Material '" + name_ +
                           "': subshell_designators called before bind()");
  return element(z).subshell_designators;
}

double Material::element_subshell_sigma_macro(int z, int d, double energy) const
{
  if(bound_ == nullptr)
    throw std::logic_error(
        "Material '" + name_ +
        "': element_subshell_sigma_macro called before bind()");
  const Element &el = element(z);
  for(std::size_t i = 0; i < el.subshell_designators.size(); ++i)
  {
    if(el.subshell_designators[i] != d)
      continue;
    const CrossSectionTable &table = el.subshell_tables[i];
    // Below the subshell's edge the channel is closed: no coverage == 0,
    // the threshold-process policy (docs/data_format.md 2.1).
    if(energy < table.e_min())
      return 0.0;
    // Sigma_d = N_i * sigma_d(barns) * (cm^2/barn), via the same grouped
    // conversion as element_mu_rho for consistency.
    return density_g_cm3_ * el.mass_fraction * table.at(energy) *
           (kAvogadro * kBarnCm2 / atomic_weight_amu(el.z));
  }
  throw RangeError("Material '" + name_ + "': element Z=" + std::to_string(z) +
                   " has no subshell table for designator " +
                   std::to_string(d));
}

namespace
{

// The log-log-tabulated stopping power is a power law S(E) = S0 (E/E0)^p
// within each grid segment, so the range integral dE/S has a closed form
// per segment; near p == 1 the general expression degenerates to the
// logarithmic case. The threshold trades truncation against cancellation
// error; both branches agree to ~1e-9 relative there.
constexpr double kLogCaseEps = 1e-9;

double segment_exponent(double ln_s0, double ln_s1, double ln_e0, double ln_e1)
{
  return (ln_s1 - ln_s0) / (ln_e1 - ln_e0);
}

// Integral of dE'/S over [e0, e] within a segment anchored at (e0, s0).
double segment_range(double e, double e0, double s0, double p)
{
  if(std::abs(1.0 - p) < kLogCaseEps)
    return e0 / s0 * std::log(e / e0);
  return (e * std::pow(e / e0, -p) - e0) / (s0 * (1.0 - p));
}

// Inverse of segment_range: the energy whose in-segment range is r.
double segment_energy(double r, double e0, double s0, double p)
{
  if(std::abs(1.0 - p) < kLogCaseEps)
    return e0 * std::exp(r * s0 / e0);
  return e0 * std::pow(1.0 + r * s0 * (1.0 - p) / e0, 1.0 / (1.0 - p));
}

// CSDA range from the grid floor: exact per power-law segment of S(E).
std::vector<double> build_range(const std::vector<double> &e,
                                const std::vector<double> &ln_e,
                                const std::vector<double> &s,
                                const std::vector<double> &ln_s)
{
  std::vector<double> range(e.size());
  range[0] = 0.0;
  for(std::size_t i = 0; i + 1 < e.size(); ++i)
  {
    const double p =
        segment_exponent(ln_s[i], ln_s[i + 1], ln_e[i], ln_e[i + 1]);
    range[i + 1] = range[i] + segment_range(e[i + 1], e[i], s[i], p);
  }
  return range;
}

// Linear-in-E interpolation of a flat table that may cross zero (the hard
// cross sections), clamped to the grid endpoints.
double lin_lookup(const std::vector<double> &e, const std::vector<double> &v,
                  double energy)
{
  if(energy <= e.front())
    return v.front();
  if(energy >= e.back())
    return v.back();
  const auto it = std::upper_bound(e.begin(), e.end(), energy);
  const std::size_t hi = static_cast<std::size_t>(it - e.begin());
  const std::size_t lo = hi - 1;
  const double t = (energy - e[lo]) / (e[hi] - e[lo]);
  return std::fma(t, v[hi] - v[lo], v[lo]);
}

bool in_coverage(const CrossSectionTable &t, double energy)
{
  return energy >= t.e_min() && energy <= t.e_max();
}

// Heitler two-gamma in-flight annihilation cross section on a free electron
// at rest, per target electron, in barns (D-E5-3; the EGS/PENELOPE/Geant4
// standard closed form). gamma = 1 + E_kin/m is the positron Lorentz factor:
//   sigma = pi r_e^2 / (gamma+1) * [ (gamma^2+4 gamma+1)/(gamma^2-1)
//             * ln(gamma + sqrt(gamma^2-1)) - (gamma+3)/sqrt(gamma^2-1) ].
// Diverges ~1/beta toward rest (the at-rest annihilation limit the loop's
// terminate() handles); finite and smooth over the tabulated grid.
double heitler_annihilation_xs_barns(double kinetic_MeV)
{
  const double g = 1.0 + kinetic_MeV / core::kElectronMassMeV;
  const double g2m1 = g * g - 1.0;
  const double root = std::sqrt(g2m1);
  const double pi_re2_barn = std::numbers::pi *
                             core::kClassicalElectronRadiusCm *
                             core::kClassicalElectronRadiusCm / core::kBarnCm2;
  return pi_re2_barn / (g + 1.0) *
         ((g * (g + 4.0) + 1.0) / g2m1 * std::log(g + root) - (g + 3.0) / root);
}

} // namespace

void Material::bind_electron(const DataLibrary &lib)
{
  bind_electron(lib, ElectronThresholds{}, nullptr);
}

void Material::bind_electron(const DataLibrary &lib, ElectronThresholds thr,
                             const RelaxationData *relax, const MsConfig *ms)
{
  const int col_id = electron_table_id(ElectronTable::collision_stopping);
  const int rad_id = electron_table_id(ElectronTable::radiative_stopping);

  // Per-element table views (validated by the CrossSectionTable ctor:
  // missing/malformed tables throw FormatError) and the union grid,
  // clipped to the energy band every table covers.
  std::vector<CrossSectionTable> tables; // col, rad per element, in order
  std::vector<double> grid;
  double lo = 0.0, hi = std::numeric_limits<double>::infinity();
  tables.reserve(components_.size() * 2);
  for(const Element &el : components_)
  {
    for(const int table_id : {col_id, rad_id})
    {
      const CrossSectionTable &t = tables.emplace_back(lib, el.z, table_id);
      lo = std::max(lo, t.e_min());
      hi = std::min(hi, t.e_max());
      const auto e = lib.f64(el.z, table_id, nsdb::comp_e);
      grid.insert(grid.end(), e.begin(), e.end());
    }
  }
  if(!(lo < hi))
    throw FormatError("Material '" + name_ +
                      "': electron stopping tables have no common "
                      "energy coverage");
  std::sort(grid.begin(), grid.end());
  grid.erase(std::unique(grid.begin(), grid.end()), grid.end());
  std::erase_if(grid, [&](double e) { return e < lo || e > hi; });
  if(grid.size() < 2)
    throw FormatError("Material '" + name_ +
                      "': electron stopping union grid has < 2 points");

  // Mixture rule at every union grid point: S [MeV/cm] = Sigma_i N_i *
  // (S_col,i + S_rad,i) [MeV*barn], N_i in atoms/(barn*cm).
  ElectronTables et;
  et.e = std::move(grid);
  et.ln_e.reserve(et.e.size());
  et.s.reserve(et.e.size());
  et.ln_s.reserve(et.e.size());
  for(const double e : et.e)
  {
    double s = 0.0;
    for(std::size_t i = 0; i < components_.size(); ++i)
    {
      s += components_[i].number_density *
           (tables[2 * i].at(e) + tables[2 * i + 1].at(e));
    }
    et.ln_e.push_back(std::log(e));
    et.s.push_back(s);
    et.ln_s.push_back(std::log(s));
  }

  // TOTAL CSDA range from the grid floor: exact per power-law segment.
  et.range = build_range(et.e, et.ln_e, et.s, et.ln_s);

  electron_ = std::move(et);
  thresholds_ = thr;
  ion_channels_.clear();
  brems_channels_.clear();
  sigma_hard_ion_.assign(electron_.e.size(), 0.0);
  sigma_hard_brems_.assign(electron_.e.size(), 0.0);
  // Scattering state (E3/E4) is rebuilt by build_scattering when an MsConfig
  // is supplied; cleared here so a re-bind without one cannot leave a stale
  // MS sampler (or hard-elastic channel) serving the previous binding's data.
  elastic_mu_cut_ = -1.0;
  ms_e_.clear();
  ln_ms_e_.clear();
  sigma_hard_elastic_.clear();
  elastic_channels_.clear();
  ms_.reset();
  radiation_length_cm_ = 0.0;

  // E5 columns ride BOTH binding paths (cold): Omega2 reads only the
  // committed recoil spectra + w_cut (the full second moment at +inf), the
  // annihilation table only the composition — neither depends on the Class II
  // switchyard below.
  build_soft_variance(lib);
  build_annihilation();

  // E1 A/B mode: no hard channel opens; the restricted tables collapse onto
  // the total ones so the ElectronLoop can always walk the restricted table.
  if(!thr.restricted())
  {
    electron_restricted_ = electron_;
    electron_bound_ = &lib;
    if(ms != nullptr)
      build_scattering(lib, *ms);
    return;
  }
  if(relax == nullptr)
    throw std::invalid_argument(
        "Material '" + name_ +
        "': restricted electron thresholds require relaxation data");

  build_hard_channels(lib, relax);

  // Restricted (soft-only) stopping = total minus the mean energy the hard
  // channels remove above threshold, per D-E2-1, computed from the same
  // committed spectra the samplers use (so the split is self-consistent).
  ElectronTables res;
  res.e = electron_.e;
  res.ln_e = electron_.ln_e;
  res.s.resize(res.e.size());
  res.ln_s.resize(res.e.size());
  for(std::size_t i = 0; i < res.e.size(); ++i)
  {
    const double e = res.e[i];
    double s_hard_col = 0.0, s_hard_rad = 0.0, sig_ion = 0.0, sig_brems = 0.0;
    for(const IonChannel &ch : ion_channels_)
    {
      if(!in_coverage(ch.xs, e))
        continue;
      const double sigma = ch.xs.at(e); // barns
      const double prob = ch.recoil.prob_above(e, thr.w_cut);
      const double emean = ch.recoil.energy_above(e, thr.w_cut);
      // The primary loses binding + delta kinetic per hard ionisation; both
      // leave the continuous channel (binding -> cascade, delta -> pushed).
      s_hard_col += ch.number_density * sigma * (ch.binding * prob + emean);
      sig_ion += ch.number_density * sigma * prob;
    }
    for(const BremsChannel &ch : brems_channels_)
    {
      if(!in_coverage(ch.xs, e))
        continue;
      const double sigma = ch.xs.at(e);
      s_hard_rad +=
          ch.number_density * sigma * ch.spectrum.energy_above(e, thr.k_cut);
      sig_brems +=
          ch.number_density * sigma * ch.spectrum.prob_above(e, thr.k_cut);
    }
    sigma_hard_ion_[i] = sig_ion;
    sigma_hard_brems_[i] = sig_brems;
    // Guard the inevitable few-per-cent inconsistency between the id 9/10
    // stopping tables and the spectrum-integrated hard mean (bounded by the
    // W1 pipeline gate): the restricted stopping never drops below a tiny
    // fraction of the total, keeping the range table monotone and finite.
    const double s_soft = electron_.s[i] - s_hard_col - s_hard_rad;
    res.s[i] = std::max(s_soft, 1e-4 * electron_.s[i]);
    res.ln_s[i] = std::log(res.s[i]);
  }
  res.range = build_range(res.e, res.ln_e, res.s, res.ln_s);
  electron_restricted_ = std::move(res);
  electron_bound_ = &lib;
  if(ms != nullptr)
    build_scattering(lib, *ms);
}

void Material::build_hard_channels(const DataLibrary &lib,
                                   const RelaxationData *relax)
{
  const int brems_id = electron_table_id(ElectronTable::bremsstrahlung);
  const int brems_spec_id = electron_table_id(ElectronTable::brems_spectrum);
  for(const Element &el : components_)
  {
    // Bremsstrahlung channel (id 3 xs + id 8 spectrum), if k_cut is open.
    if(std::isfinite(thresholds_.k_cut) &&
       lib.has(el.z, brems_id, nsdb::comp_e) &&
       lib.has(el.z, brems_spec_id, nsdb::comp_e))
    {
      brems_channels_.push_back(BremsChannel{
          el.z, el.number_density, CrossSectionTable(lib, el.z, brems_id),
          SpectrumSampler(lib, el.z, brems_spec_id)});
    }
    // Ionisation channels: subshells with both id 100+d xs and id 200+d
    // recoil spectrum, and a known EADL binding energy (else the subshell
    // is left fully continuous — its deltas never become discrete).
    if(!std::isfinite(thresholds_.w_cut) || !relax->has_element(el.z))
      continue;
    const RelaxationData::Element &rel = relax->element(el.z);
    for(const int tid : lib.tables(el.z))
    {
      if(tid <= 100 || tid >= 200)
        continue;
      const int d = tid - 100;
      const int spec_id = electron_recoil_spectrum_table_id(d);
      if(!lib.has(el.z, spec_id, nsdb::comp_e) ||
         !rel.has_subshell(static_cast<std::uint64_t>(d)))
        continue;
      ion_channels_.push_back(
          IonChannel{el.z, d, rel.binding_energy(static_cast<std::uint64_t>(d)),
                     el.number_density, CrossSectionTable(lib, el.z, tid),
                     SpectrumSampler(lib, el.z, spec_id)});
    }
  }
}

void Material::build_soft_variance(const DataLibrary &lib)
{
  omega2_.assign(electron_.e.size(), 0.0);
  for(const Element &el : components_)
  {
    for(const int tid : lib.tables(el.z))
    {
      // Per-subshell ionisation xs (id 100+d) paired with its recoil
      // spectrum (id 200+d) — the SAME committed differential data the
      // restricted-stopping subtraction integrates (D-E5-2), so the soft
      // mean and the soft variance stay self-consistent by construction.
      // No relaxation binding is needed: the sub-w_cut delta W^2 moment
      // does not involve the subshell binding energy.
      if(tid <= 100 || tid >= 200)
        continue;
      const int spec_id = electron_recoil_spectrum_table_id(tid - 100);
      if(!lib.has(el.z, spec_id, nsdb::comp_e))
        continue;
      const CrossSectionTable xs(lib, el.z, tid);
      const SpectrumSampler recoil(lib, el.z, spec_id);
      for(std::size_t i = 0; i < electron_.e.size(); ++i)
      {
        const double e = electron_.e[i];
        if(!in_coverage(xs, e))
          continue;
        omega2_[i] += el.number_density * xs.at(e) *
                      recoil.energy2_below(e, thresholds_.w_cut);
      }
    }
  }
}

void Material::build_annihilation()
{
  // Electron density in electrons/(barn*cm), so with sigma in barns the
  // macroscopic table lands in 1/cm like every other hard channel.
  double n_e = 0.0;
  for(const Element &el : components_)
    n_e += el.number_density * static_cast<double>(el.z);
  sigma_ann_.resize(electron_.e.size());
  ln_sigma_ann_.resize(electron_.e.size());
  for(std::size_t i = 0; i < electron_.e.size(); ++i)
  {
    sigma_ann_[i] = n_e * heitler_annihilation_xs_barns(electron_.e[i]);
    ln_sigma_ann_[i] = std::log(sigma_ann_[i]);
  }
}

double Material::electron_soft_loss_variance(double energy) const
{
  electron_tables();
  return lin_lookup(electron_.e, omega2_, energy);
}

double Material::electron_sigma_annihilation(double energy) const
{
  const ElectronTables &et = electron_tables();
  if(energy <= et.e.front())
    return sigma_ann_.front();
  if(energy >= et.e.back())
    return sigma_ann_.back();
  const auto it = std::upper_bound(et.e.begin(), et.e.end(), energy);
  const std::size_t hi = static_cast<std::size_t>(it - et.e.begin());
  const std::size_t lo = hi - 1;
  const double t =
      (std::log(energy) - et.ln_e[lo]) / (et.ln_e[hi] - et.ln_e[lo]);
  return std::exp(
      std::fma(t, ln_sigma_ann_[hi] - ln_sigma_ann_[lo], ln_sigma_ann_[lo]));
}

namespace
{

// Truncate a piecewise-linear angular law to the soft cone [mu_cut, 1],
// inserting an interpolated point exactly at mu_cut (E4, D-E4-2). mu_cut at
// or below the support start returns the law unchanged.
void restrict_to_cone(std::vector<double> &mu, std::vector<double> &pdf,
                      double mu_cut)
{
  if(mu.size() < 2 || mu_cut <= mu.front())
    return;
  if(mu_cut >= mu.back())
  {
    // Cone empty: the row's tabulated support ends at or below mu_cut (EEDL
    // cuts every id 11 row at 0.999999, so any mu_cut in [0.999999, 1)
    // lands here). Collapse to a massless law so the caller's soft-cone
    // mass check throws the informative FormatError.
    //
    // COPY THE EDGE OUT FIRST. `mu.assign(1, mu.back())` passes a reference
    // INTO the vector being assigned, which the sequence-container
    // requirements exclude: the value must not be a reference into the
    // container, because assign is free to destroy the existing elements
    // before reading it. libstdc++ and libc++ happen to survive it for a
    // trivial type; nothing guarantees that, and the guarantee is what a
    // third standard library is entitled to differ on.
    const double edge = mu.back();
    mu.assign(1, edge);
    pdf.assign(1, 0.0);
    return;
  }
  const auto it = std::upper_bound(mu.begin(), mu.end(), mu_cut);
  const std::size_t hi = static_cast<std::size_t>(it - mu.begin());
  const std::size_t lo = hi - 1; // mu[lo] <= mu_cut < mu[hi]
  const double f = (mu_cut - mu[lo]) / (mu[hi] - mu[lo]);
  const double p_cut = pdf[lo] + f * (pdf[hi] - pdf[lo]);
  mu.erase(mu.begin(), mu.begin() + static_cast<std::ptrdiff_t>(hi));
  pdf.erase(pdf.begin(), pdf.begin() + static_cast<std::ptrdiff_t>(hi));
  mu.insert(mu.begin(), mu_cut);
  pdf.insert(pdf.begin(), p_cut);
}

} // namespace

void Material::build_scattering(const DataLibrary &lib, const MsConfig &cfg)
{
  // PAIRING (E4, D-E4-1): the id 11 angular pdf is EEDL's LARGE-ANGLE
  // distribution (support [-1, 0.999999], unit mass), so its magnitude is the
  // MT=525 large-angle cross section (id 2), NOT the MT=526 total (id 1).
  // Below the per-element crossover (~1-8 MeV) the two are identical; above
  // it the forward needle (mu > 0.999999, deflections < 0.1 deg) is dropped
  // from MS entirely — negligible transport effect (docs/edge_cases.txt).
  const int elastic_id =
      electron_table_id(ElectronTable::elastic_large_angle);            // 2
  const int ang_id = electron_table_id(ElectronTable::elastic_angular); // 11
  const int L = cfg.legendre_terms;
  const bool mixed = cfg.mu_cut > -1.0;
  if(mixed && !(cfg.mu_cut < 1.0))
    throw std::invalid_argument("Material '" + name_ +
                                "': MsConfig::mu_cut must be < 1");

  // One element's elastic magnitude (id 2 xs), its angular incident grid,
  // and per grid energy: the SOFT-cone (full sphere when mu_cut is off)
  // single-scatter moments, normalised so G_0 = 1, plus the hard-tail
  // fraction P(mu < mu_cut).
  struct ElAng
  {
    CrossSectionTable xs;
    std::vector<double> e_ang;            // MeV, ascending
    std::vector<std::vector<double>> mom; // per e_ang, size L+1, G_0 = 1
    std::vector<double> p_hard;           // per e_ang; 0 when mu_cut off
    double number_density;
  };
  std::vector<ElAng> per;
  per.reserve(components_.size());
  double lo = 0.0, hi = std::numeric_limits<double>::infinity();

  for(const Element &el : components_)
  {
    if(!lib.has(el.z, ang_id, nsdb::comp_e) ||
       !lib.has(el.z, elastic_id, nsdb::comp_e))
      throw FormatError("Material '" + name_ +
                        "': element Z=" + std::to_string(el.z) +
                        " lacks elastic angular (id 11) / large-angle elastic "
                        "xs (id 2) data required for multiple scattering");
    CrossSectionTable xs(lib, el.z, elastic_id);
    const auto e_inc = lib.f64(el.z, ang_id, nsdb::comp_e);
    const auto offs = lib.u64(el.z, ang_id, nsdb::comp_offsets);
    const auto mu_all = lib.f64(el.z, ang_id, nsdb::comp_eout);
    const auto pdf_all = lib.f64(el.z, ang_id, nsdb::comp_pdf);
    if(e_inc.empty() || offs.size() != e_inc.size() + 1 || offs.front() != 0 ||
       offs.back() != mu_all.size() || pdf_all.size() != mu_all.size())
      throw FormatError("Material '" + name_ +
                        "': malformed elastic angular "
                        "table for Z=" +
                        std::to_string(el.z));

    ElAng ea{xs, {}, {}, {}, el.number_density};
    ea.e_ang.assign(e_inc.begin(), e_inc.end());
    ea.mom.reserve(e_inc.size());
    ea.p_hard.reserve(e_inc.size());
    for(std::size_t k = 0; k < e_inc.size(); ++k)
    {
      std::vector<double> mu(mu_all.begin() + offs[k],
                             mu_all.begin() + offs[k + 1]);
      std::vector<double> pdf(pdf_all.begin() + offs[k],
                              pdf_all.begin() + offs[k + 1]);
      const double full_mass =
          MultipleScatteringSampler::single_scatter_moments(mu, pdf, 0)[0];
      if(!(full_mass > 0.0))
        throw FormatError("Material '" + name_ +
                          "': elastic angular pdf of "
                          "Z=" +
                          std::to_string(el.z) +
                          " has non-positive "
                          "mass");
      if(mixed)
        restrict_to_cone(mu, pdf, cfg.mu_cut);
      std::vector<double> g =
          MultipleScatteringSampler::single_scatter_moments(mu, pdf, L);
      if(!(g[0] > 0.0))
        throw FormatError("Material '" + name_ +
                          "': elastic angular pdf of "
                          "Z=" +
                          std::to_string(el.z) +
                          " has no soft-cone mass above mu_cut");
      // Renormalise so G_0 = 1. Cache the mass FIRST: the loop overwrites
      // g[0] on its own iteration, so dividing by g[0] in place would leave
      // g[1..L] scaled by the raw pdf mass (a real bug when the tabulated pdf
      // does not already integrate to 1 — it drives Sigma_tr negative).
      const double g0 = g[0];
      for(int l = 0; l <= L; ++l)
        g[l] /= g0;
      ea.mom.push_back(std::move(g));
      ea.p_hard.push_back(mixed ? std::max(0.0, 1.0 - g0 / full_mass) : 0.0);
    }
    // Common coverage is the intersection of the angular grids, kept inside
    // the elastic-xs grid so Sigma_el(E) is always in range.
    lo = std::max({lo, ea.e_ang.front(), xs.e_min()});
    hi = std::min({hi, ea.e_ang.back(), xs.e_max()});
    per.push_back(std::move(ea));
  }
  if(!(lo < hi))
    throw FormatError("Material '" + name_ +
                      "': elastic angular tables have "
                      "no common energy coverage");

  // Union of the per-element angular incident grids, clipped to [lo, hi]...
  std::vector<double> ms_e;
  for(const ElAng &ea : per)
    ms_e.insert(ms_e.end(), ea.e_ang.begin(), ea.e_ang.end());
  std::sort(ms_e.begin(), ms_e.end());
  ms_e.erase(std::unique(ms_e.begin(), ms_e.end()), ms_e.end());
  std::erase_if(ms_e, [&](double e) { return e < lo || e > hi; });
  if(ms_e.size() < 2)
    throw FormatError("Material '" + name_ +
                      "': elastic angular union grid has < 2 points");
  // ... then DENSIFIED (E4, D-E4-1): EEDL's angular grid is sparse (a
  // 0.256 -> 10 MeV hole), so log-spaced energies are inserted until
  // adjacent points stay within max_grid_ratio. The inserted rows carry
  // log-log-interpolated moments (below), which is what makes the sampler's
  // internal linear row blending benign across the hole.
  if(cfg.max_grid_ratio > 1.0)
  {
    std::vector<double> dense;
    dense.reserve(ms_e.size() * 4);
    const double ln_r = std::log(cfg.max_grid_ratio);
    for(std::size_t i = 0; i + 1 < ms_e.size(); ++i)
    {
      dense.push_back(ms_e[i]);
      const double span = std::log(ms_e[i + 1] / ms_e[i]);
      const int extra = static_cast<int>(std::ceil(span / ln_r)) - 1;
      for(int k = 1; k <= extra; ++k)
        dense.push_back(ms_e[i] *
                        std::exp(span * static_cast<double>(k) / (extra + 1)));
    }
    dense.push_back(ms_e.back());
    ms_e = std::move(dense);
  }

  // Per-element interpolation between tabulated rows is LOG-LOG in the
  // momentum-transfer moments (1 - G_l) — exact for the power-law evolution
  // screening theory predicts and pinned by the pipeline's analytic
  // screened-Rutherford cross-check. Linear-in-value interpolation across
  // EEDL's grid hole over-predicts <1 - cos> mid-gap by 2-4x (the E3 low-Z
  // backscatter residual).
  auto interp_moments = [L](const ElAng &ea, double e) {
    const auto &eg = ea.e_ang;
    if(e <= eg.front())
      return ea.mom.front();
    if(e >= eg.back())
      return ea.mom.back();
    const auto it = std::upper_bound(eg.begin(), eg.end(), e);
    const std::size_t hi2 = static_cast<std::size_t>(it - eg.begin());
    const std::size_t lo2 = hi2 - 1;
    const double f = (std::log(e) - std::log(eg[lo2])) /
                     (std::log(eg[hi2]) - std::log(eg[lo2]));
    std::vector<double> g(L + 1);
    g[0] = 1.0;
    for(int l = 1; l <= L; ++l)
    {
      const double q0 = std::max(1.0 - ea.mom[lo2][l], 1e-15);
      const double q1 = std::max(1.0 - ea.mom[hi2][l], 1e-15);
      g[l] = 1.0 - std::exp((1.0 - f) * std::log(q0) + f * std::log(q1));
    }
    return g;
  };
  // The hard-tail fraction interpolates log-log too (a tail probability with
  // the same power-law evolution); rows are clamped away from 0 so a
  // vanishing tail stays vanishing rather than becoming NaN.
  auto interp_p_hard = [](const ElAng &ea, double e) {
    const auto &eg = ea.e_ang;
    if(e <= eg.front())
      return ea.p_hard.front();
    if(e >= eg.back())
      return ea.p_hard.back();
    const auto it = std::upper_bound(eg.begin(), eg.end(), e);
    const std::size_t hi2 = static_cast<std::size_t>(it - eg.begin());
    const std::size_t lo2 = hi2 - 1;
    const double f = (std::log(e) - std::log(eg[lo2])) /
                     (std::log(eg[hi2]) - std::log(eg[lo2]));
    const double p0 = std::max(ea.p_hard[lo2], 1e-300);
    const double p1 = std::max(ea.p_hard[hi2], 1e-300);
    return std::exp((1.0 - f) * std::log(p0) + f * std::log(p1));
  };

  // Per-energy mixture-rule combination over the SOFT cone: the moments of a
  // mixture of elastic laws are the (soft) elastic-xs-weighted sum of the
  // per-element moments (linear, exact). Sigma_soft(E) = Sigma_i N_i
  // sigma_el,i(E) (1 - P_hard,i(E)); the hard remainder feeds the discrete
  // channel below. With mu_cut off this is exactly the E3 full-sphere build.
  std::vector<std::vector<double>> combined;
  std::vector<double> sigma_soft, sigma_hard;
  std::vector<std::vector<double>> hard_cols(per.size());
  combined.reserve(ms_e.size());
  sigma_soft.reserve(ms_e.size());
  sigma_hard.reserve(ms_e.size());
  for(const double e : ms_e)
  {
    double sig_soft = 0.0, sig_hard = 0.0;
    std::vector<double> gc(L + 1, 0.0);
    for(std::size_t i = 0; i < per.size(); ++i)
    {
      const ElAng &ea = per[i];
      const double sig_el = ea.number_density * ea.xs.at(e);
      const double ph = mixed ? interp_p_hard(ea, e) : 0.0;
      const double soft_i = sig_el * (1.0 - ph);
      const double hard_i = sig_el * ph;
      sig_soft += soft_i;
      sig_hard += hard_i;
      if(mixed)
        hard_cols[i].push_back(hard_i);
      const std::vector<double> gi = interp_moments(ea, e);
      for(int l = 0; l <= L; ++l)
        gc[l] += soft_i * gi[l];
    }
    if(!(sig_soft > 0.0))
      throw FormatError("Material '" + name_ +
                        "': non-positive macroscopic "
                        "soft elastic cross section building MS tables");
    for(int l = 0; l <= L; ++l)
      gc[l] /= sig_soft;
    combined.push_back(std::move(gc));
    sigma_soft.push_back(sig_soft);
    sigma_hard.push_back(sig_hard);
  }

  elastic_mu_cut_ = mixed ? cfg.mu_cut : -1.0;
  ms_e_ = ms_e;
  ln_ms_e_.resize(ms_e_.size());
  for(std::size_t i = 0; i < ms_e_.size(); ++i)
    ln_ms_e_[i] = std::log(ms_e_[i]);
  elastic_channels_.clear();
  sigma_hard_elastic_.clear();
  if(mixed)
  {
    sigma_hard_elastic_ = std::move(sigma_hard);
    for(std::size_t i = 0; i < per.size(); ++i)
      elastic_channels_.push_back(ElasticChannel{
          components_[i].z, SpectrumSampler(lib, components_[i].z, ang_id),
          std::move(hard_cols[i])});
  }
  ms_.emplace(std::move(ms_e), std::move(combined), std::move(sigma_soft), cfg);

  // Radiation length for the Highland A/B model (Tsai approximation, mass-
  // weighted mixture rule): 1/X0 [cm^2/g] = Sigma_i w_i / X0_i.
  double inv_x0_mass = 0.0;
  for(const Element &el : components_)
  {
    const double a = atomic_weight_amu(el.z);
    const double z = el.z;
    const double x0i =
        716.4 * a / (z * (z + 1.0) * std::log(287.0 / std::sqrt(z))); // g/cm^2
    inv_x0_mass += el.mass_fraction / x0i;
  }
  radiation_length_cm_ = 1.0 / (inv_x0_mass * density_g_cm3_);
}

double Material::electron_sigma_transport(double energy) const
{
  if(!ms_)
    throw std::logic_error("Material '" + name_ +
                           "': electron_sigma_transport before "
                           "bind_electron(..., ms)");
  return ms_->sigma_transport(energy);
}
double Material::electron_transport_mfp(double energy) const
{
  const double st = electron_sigma_transport(energy);
  return st > 0.0 ? 1.0 / st : std::numeric_limits<double>::infinity();
}
namespace
{
// Linear-in-lnE interpolation of one flat column over the MS grid, clamped
// at the ends. Linearity keeps the per-channel columns and their sum (the
// total) exactly consistent, so the share walk always terminates.
double interp_ms_column(const std::vector<double> &ln_e,
                        const std::vector<double> &col, double energy)
{
  if(col.empty())
    return 0.0;
  const double ln_q = std::log(energy);
  if(ln_q <= ln_e.front())
    return col.front();
  if(ln_q >= ln_e.back())
    return col.back();
  const auto it = std::upper_bound(ln_e.begin(), ln_e.end(), ln_q);
  const std::size_t hi = static_cast<std::size_t>(it - ln_e.begin());
  const std::size_t lo = hi - 1;
  const double f = (ln_q - ln_e[lo]) / (ln_e[hi] - ln_e[lo]);
  return col[lo] + f * (col[hi] - col[lo]);
}
} // namespace

double Material::electron_sigma_hard_elastic(double energy) const
{
  return interp_ms_column(ln_ms_e_, sigma_hard_elastic_, energy);
}
std::size_t Material::hard_elastic_channel_count() const
{
  return elastic_channels_.size();
}
int Material::hard_elastic_channel_z(std::size_t i) const
{
  return elastic_channels_.at(i).z;
}
double Material::hard_elastic_channel_xs(std::size_t i, double energy) const
{
  return interp_ms_column(ln_ms_e_, elastic_channels_.at(i).hard_xs, energy);
}
double Material::sample_hard_elastic_mu(std::size_t i, double energy,
                                        random::Rng &rng) const
{
  return elastic_channels_.at(i).tail.sample_below(energy, elastic_mu_cut_,
                                                   rng);
}

double Material::sample_ms_deflection_cos(double energy, double path_cm,
                                          random::Rng &rng) const
{
  if(!ms_)
    throw std::logic_error("Material '" + name_ +
                           "': sample_ms_deflection_cos before "
                           "bind_electron(..., ms)");
  return ms_->sample_deflection_cos(energy, path_cm, rng);
}
double Material::radiation_length() const
{
  if(!ms_)
    throw std::logic_error("Material '" + name_ +
                           "': radiation_length before bind_electron(..., ms)");
  return radiation_length_cm_;
}
double Material::sample_highland_deflection_cos(double energy, double path_cm,
                                                random::Rng &rng) const
{
  if(!ms_)
    throw std::logic_error("Material '" + name_ +
                           "': sample_highland_deflection_cos before "
                           "bind_electron(..., ms)");
  if(!(path_cm > 0.0))
    return 1.0;
  const double m = core::kElectronMassMeV;
  const double pc = std::sqrt(energy * (energy + 2.0 * m)); // MeV
  const double beta = pc / (energy + m);
  const double x_over_x0 = path_cm / radiation_length_cm_;
  if(!(x_over_x0 > 0.0) || !(beta > 0.0))
    return 1.0;
  // PDG Highland: the RMS projected-plane angle; the space polar angle is
  // Rayleigh with this scale (theta0 clamped >= 0 for the very-thin corner
  // where the logarithmic correction turns negative).
  const double theta0 =
      std::max(0.0, 13.6 / (beta * pc) * std::sqrt(x_over_x0) *
                        (1.0 + 0.038 * std::log(x_over_x0 / (beta * beta))));
  const double u = 1.0 - rng.next_double(); // (0, 1]
  const double theta = theta0 * std::sqrt(-2.0 * std::log(u));
  return std::clamp(std::cos(theta), -1.0, 1.0);
}

const Material::ElectronTables &Material::electron_tables() const
{
  if(electron_bound_ == nullptr)
    throw std::logic_error("Material '" + name_ +
                           "': electron query before bind_electron()");
  return electron_;
}

double Material::electron_e_min() const { return electron_tables().e.front(); }
double Material::electron_e_max() const { return electron_tables().e.back(); }

double Material::stopping_at(const ElectronTables &et, double energy,
                             const std::string &who)
{
  if(!(energy >= et.e.front() && energy <= et.e.back()))
    throw RangeError(who + ": electron energy " + std::to_string(energy) +
                     " MeV outside stopping-table coverage");
  const auto it = std::upper_bound(et.e.begin(), et.e.end(), energy);
  const std::size_t hi =
      std::min(static_cast<std::size_t>(it - et.e.begin()), et.e.size() - 1);
  const std::size_t lo = hi - 1;
  if(energy == et.e[lo])
    return et.s[lo];
  if(energy == et.e[hi])
    return et.s[hi];
  const double t =
      (std::log(energy) - et.ln_e[lo]) / (et.ln_e[hi] - et.ln_e[lo]);
  return std::exp(std::fma(t, et.ln_s[hi] - et.ln_s[lo], et.ln_s[lo]));
}

double Material::range_at(const ElectronTables &et, double energy,
                          const std::string &who)
{
  if(!(energy >= et.e.front() && energy <= et.e.back()))
    throw RangeError(who + ": electron energy " + std::to_string(energy) +
                     " MeV outside stopping-table coverage");
  const auto it = std::upper_bound(et.e.begin(), et.e.end(), energy);
  const std::size_t hi =
      std::min(static_cast<std::size_t>(it - et.e.begin()), et.e.size() - 1);
  const std::size_t lo = hi - 1;
  if(energy == et.e[lo])
    return et.range[lo];
  if(energy == et.e[hi])
    return et.range[hi];
  const double p =
      segment_exponent(et.ln_s[lo], et.ln_s[hi], et.ln_e[lo], et.ln_e[hi]);
  return et.range[lo] + segment_range(energy, et.e[lo], et.s[lo], p);
}

double Material::energy_at_range(const ElectronTables &et, double range,
                                 const std::string &who)
{
  if(range <= 0.0)
    return et.e.front();
  if(!(range <= et.range.back()))
    throw RangeError(who + ": electron range " + std::to_string(range) +
                     " cm beyond the bound range table");
  const auto it = std::upper_bound(et.range.begin(), et.range.end(), range);
  const std::size_t hi = std::min(
      static_cast<std::size_t>(it - et.range.begin()), et.range.size() - 1);
  const std::size_t lo = hi - 1;
  if(range == et.range[lo])
    return et.e[lo];
  if(range == et.range[hi])
    return et.e[hi];
  const double p =
      segment_exponent(et.ln_s[lo], et.ln_s[hi], et.ln_e[lo], et.ln_e[hi]);
  return segment_energy(range - et.range[lo], et.e[lo], et.s[lo], p);
}

double Material::electron_stopping_power(double energy) const
{
  return stopping_at(electron_tables(), energy, "Material '" + name_ + "'");
}
double Material::electron_csda_range(double energy) const
{
  return range_at(electron_tables(), energy, "Material '" + name_ + "'");
}
double Material::electron_energy_at_range(double range) const
{
  return energy_at_range(electron_tables(), range, "Material '" + name_ + "'");
}

double Material::electron_restricted_range(double energy) const
{
  electron_tables(); // bind check
  return range_at(electron_restricted_, energy, "Material '" + name_ + "'");
}
double Material::electron_energy_at_restricted_range(double range) const
{
  electron_tables();
  return energy_at_range(electron_restricted_, range,
                         "Material '" + name_ + "'");
}

double Material::electron_sigma_hard_ionisation(double energy) const
{
  electron_tables();
  return lin_lookup(electron_.e, sigma_hard_ion_, energy);
}
double Material::electron_sigma_hard_bremsstrahlung(double energy) const
{
  electron_tables();
  return lin_lookup(electron_.e, sigma_hard_brems_, energy);
}

std::size_t Material::hard_ion_channel_count() const
{
  return ion_channels_.size();
}
int Material::hard_ion_channel_z(std::size_t i) const
{
  return ion_channels_.at(i).z;
}
int Material::hard_ion_channel_designator(std::size_t i) const
{
  return ion_channels_.at(i).designator;
}
double Material::hard_ion_channel_binding(std::size_t i) const
{
  return ion_channels_.at(i).binding;
}
double Material::hard_ion_channel_xs(std::size_t i, double energy) const
{
  const IonChannel &ch = ion_channels_.at(i);
  if(!in_coverage(ch.xs, energy))
    return 0.0;
  return ch.number_density * ch.xs.at(energy) *
         ch.recoil.prob_above(energy, thresholds_.w_cut);
}
double Material::sample_hard_ion_delta(std::size_t i, double energy,
                                       random::Rng &rng) const
{
  const IonChannel &ch = ion_channels_.at(i);
  return ch.recoil.sample_above(energy, thresholds_.w_cut, rng);
}

std::size_t Material::hard_brems_channel_count() const
{
  return brems_channels_.size();
}
int Material::hard_brems_channel_z(std::size_t i) const
{
  return brems_channels_.at(i).z;
}
double Material::hard_brems_channel_xs(std::size_t i, double energy) const
{
  const BremsChannel &ch = brems_channels_.at(i);
  if(!in_coverage(ch.xs, energy))
    return 0.0;
  return ch.number_density * ch.xs.at(energy) *
         ch.spectrum.prob_above(energy, thresholds_.k_cut);
}
double Material::sample_hard_brems_photon(std::size_t i, double energy,
                                          random::Rng &rng) const
{
  const BremsChannel &ch = brems_channels_.at(i);
  return ch.spectrum.sample_above(energy, thresholds_.k_cut, rng);
}

double Material::scattering_function(int z, double x) const
{
  if(bound_ == nullptr)
    throw std::logic_error("Material '" + name_ +
                           "': scattering_function called before bind()");
  return element(z).incoherent_sf->at(x);
}

double Material::form_factor(int z, double x) const
{
  if(bound_ == nullptr)
    throw std::logic_error("Material '" + name_ +
                           "': form_factor called before bind()");
  return element(z).coherent_ff->at(x);
}

// --------------------------------------------------------------------------
// Neutron binding (Phase 8 N1, D7)
// --------------------------------------------------------------------------

namespace
{
// Incoherent-elastic (short-collision) cross section (N4-D5):
//   sigma(E) = (sigma_b/2) (1 - e^{-4EW}) / (2EW) = sigma_b (1 - e^{-a})/a,
// a = 4 E W. sigma -> sigma_b as E -> 0 (the bound cross section) and falls
// as 1/E at high E. sigma_b in barns, W in 1/MeV, E in MeV.
double thermal_elastic_sigma(double sigma_b, double W, double energy)
{
  const double a = 4.0 * energy * W;
  if(!(a > 0.0))
    return sigma_b; // E or W -> 0: the (1 - e^{-a})/a -> 1 limit
  // Series near a = 0 to avoid catastrophic cancellation in (1 - e^{-a}).
  const double factor = a < 1e-8 ? 1.0 - 0.5 * a : (1.0 - std::exp(-a)) / a;
  return sigma_b * factor;
}
} // namespace

void Material::bind_neutron(const NeutronData &data,
                            const NeutronBindOptions &options)
{
  // Expand the element composition to nuclides via the committed
  // abundance directory — the engine never hard-codes abundances (D2/D4).
  std::vector<NeutronNuclide> nuclides;
  for(const Element &el : components_)
  {
    const std::vector<std::size_t> isotopes = data.isotopes_of_element(el.z);
    if(isotopes.empty())
    {
      throw FormatError("Material '" + name_ +
                        "': neutron library carries no isotopes of Z=" +
                        std::to_string(el.z));
    }
    double abundance_sum = 0.0;
    for(const std::size_t index : isotopes)
      abundance_sum += data.abundance(index);
    if(std::abs(abundance_sum - 1.0) > 1e-3)
    {
      throw FormatError("Material '" + name_ + "': Z=" + std::to_string(el.z) +
                        " isotope abundances do not sum to 1 (partial "
                        "expansion in the library)");
    }
    for(const std::size_t index : isotopes)
    {
      NeutronNuclide nuc{data.za(index),
                         data.awr(index),
                         el.number_density * data.abundance(index),
                         index,
                         data.total(index),
                         {},
                         std::nullopt,
                         {}};
      build_neutron_channels(data, index, nuc);
      nuclides.push_back(std::move(nuc));
    }
  }

  // --- Thermal S(alpha,beta) law (D7/N4-D4): hard errors, never silent
  // fallbacks. Validate the declaration and gather the law's data first;
  // nothing is committed to members until the bind cannot fail. All of this is
  // law-gated, so a material declaring no law binds bit-identically to N3.
  neutron::ThermalLaw thermal_law = neutron::ThermalLaw::none;
  double thermal_cutoff = 0.0;
  bool thermal_has_elastic = false;
  double thermal_sigma_b = 0.0, thermal_dw = 0.0;
  std::optional<TabulatedAESampler> thermal_sampler;
  std::optional<LinearXsTable> thermal_inelastic_xs;
  std::optional<LinearXsTable> h1_free_elastic_xs; // copy: outlives the append
  std::span<const double> thermal_law_grid;
  NeutronNuclide *h1 = nullptr;
  double n_h = 0.0;

  if(options.thermal_law != neutron::ThermalLaw::none)
  {
    if(options.thermal == nullptr)
      throw FormatError("Material '" + name_ +
                        "': thermal law declared without a thermal library");
    const std::size_t law_index =
        options.thermal->index_of_law(options.thermal_law);
    if(law_index == 0)
      throw FormatError("Material '" + name_ +
                        "': declared thermal law is not in the library");
    for(NeutronNuclide &n : nuclides)
      if(n.za == neutron::thermal_bound_za)
        h1 = &n;
    if(h1 == nullptr)
      throw FormatError("Material '" + name_ +
                        "': thermal law declared but the material contains "
                        "no H1");
    if(std::abs(options.thermal->awr(law_index) - h1->awr) > 1e-3)
      throw FormatError("Material '" + name_ +
                        "': thermal law AWR does not match the bound nuclide");
    const NeutronChannel *h1_elastic = nullptr;
    for(const NeutronChannel &ch : h1->channels)
      if(ch.cls == neutron::NeutronChannelClass::elastic)
        h1_elastic = &ch;
    if(h1_elastic == nullptr || !h1_elastic->xs.has_value())
      throw FormatError("Material '" + name_ +
                        "': H1 carries no free elastic channel to replace");

    thermal_law = options.thermal_law;
    thermal_cutoff = options.thermal->cutoff_energy(law_index);
    thermal_law_grid = options.thermal->grid(law_index);
    thermal_inelastic_xs = options.thermal->inelastic_xs(law_index);
    h1_free_elastic_xs = *h1_elastic->xs;
    n_h = h1->number_density;
    // The incoherent-inelastic secondary distribution (2001), asserted LAB
    // (the require_cm idiom, mirrored — the pipeline stores thermal AE in the
    // laboratory frame).
    thermal_sampler.emplace(options.thermal->library(),
                            static_cast<int>(law_index),
                            neutron::thermal_inelastic_dist);
    if(thermal_sampler->frame_cm())
      throw FormatError("Material '" + name_ +
                        "': thermal inelastic law must be lab-frame");
    thermal_has_elastic = options.thermal->has_elastic(law_index);
    if(thermal_has_elastic)
    {
      thermal_sigma_b = options.thermal->elastic_bound_xs(law_index);
      thermal_dw = options.thermal->elastic_debye_waller(law_index);
    }
  }

  // Material coverage = the intersection of the nuclide evaluations; the
  // union grid keeps every nuclide's points inside it verbatim (resonance
  // structure is never thinned, D7). A bound thermal law raises the window
  // floor to the law grid floor: below it there is neither free elastic
  // (replaced) nor thermal data (N4-D4).
  double lo = 0.0, hi = std::numeric_limits<double>::infinity();
  for(const NeutronNuclide &n : nuclides)
  {
    lo = std::max(lo, n.total.e_min());
    hi = std::min(hi, n.total.e_max());
  }
  if(thermal_law != neutron::ThermalLaw::none)
    lo = std::max(lo, thermal_law_grid.front());
  if(!(lo < hi))
    throw FormatError("Material '" + name_ +
                      "': nuclide grids have no common coverage");

  // Base union points (every nuclide grid point in [lo, hi], verbatim).
  std::vector<double> base;
  base.push_back(lo);
  base.push_back(hi);
  for(const NeutronNuclide &n : nuclides)
    for(const double e : data.grid(n.index))
      if(e >= lo && e <= hi)
        base.push_back(e);
  std::sort(base.begin(), base.end());
  base.erase(std::unique(base.begin(), base.end()), base.end());

  // The free (static-target) macroscopic total at E — the exact channel sum on
  // the union grid (the N1 transport total is that sum, D7/N2-D2).
  const auto free_sigma = [&](double e) {
    double s = 0.0;
    for(const NeutronNuclide &n : nuclides)
      s += n.number_density * n.total.at(e);
    return s;
  };

  std::vector<double> grid, sigma_t;
  if(thermal_law == neutron::ThermalLaw::none)
  {
    grid = std::move(base);
    sigma_t.resize(grid.size());
    for(std::size_t k = 0; k < grid.size(); ++k)
      sigma_t[k] = free_sigma(grid[k]);
  }
  else
  {
    // Below-cutoff grid: base points <= cutoff merged with the law grid points,
    // cutoff as the top. Above-cutoff grid: cutoff prefixed to base points >
    // cutoff. The cutoff abscissa is DUPLICATED at the seam (below = thermal
    // sum, above = free sum — the photon xs edge-pair convention), so
    // neutron_sigma_total resolves an exact-cutoff lookup to the free value,
    // matching the gate (E >= cutoff = free).
    std::vector<double> below;
    for(const double e : base)
      if(e <= thermal_cutoff)
        below.push_back(e);
    for(const double e : thermal_law_grid)
      if(e >= lo && e <= thermal_cutoff)
        below.push_back(e);
    below.push_back(thermal_cutoff);
    std::sort(below.begin(), below.end());
    below.erase(std::unique(below.begin(), below.end()), below.end());

    std::vector<double> above;
    above.push_back(thermal_cutoff);
    for(const double e : base)
      if(e > thermal_cutoff)
        above.push_back(e);

    // thermal_elastic closed-form xs tabulated on `below` (owned by the
    // channel; the flat sum reads the SAME values so the walked-sum == flat
    // assert stays exact below the cutoff).
    std::vector<double> te_tab(below.size(), 0.0);
    if(thermal_has_elastic)
      for(std::size_t k = 0; k < below.size(); ++k)
        te_tab[k] =
            thermal_elastic_sigma(thermal_sigma_b, thermal_dw, below[k]);

    // Gate the free elastic off below the cutoff and append the thermal
    // channels to H1. (Set the gate BEFORE the push_back that may reallocate
    // the channel vector — the copied free-elastic xs and the local thermal xs
    // outlive it.)
    for(NeutronChannel &ch : h1->channels)
      if(ch.cls == neutron::NeutronChannelClass::elastic)
        ch.thermal_gated_free = true;
    NeutronChannel ti;
    ti.mt = 0;
    ti.cls = neutron::NeutronChannelClass::thermal_inelastic;
    ti.q = 0.0;
    ti.xs = thermal_inelastic_xs;
    h1->channels.push_back(std::move(ti));
    if(thermal_has_elastic)
    {
      NeutronChannel te;
      te.mt = 0;
      te.cls = neutron::NeutronChannelClass::thermal_elastic;
      te.q = 0.0;
      te.xs = std::nullopt;
      te.thermal_grid = below;
      te.thermal_sigma = te_tab;
      h1->channels.push_back(std::move(te));
    }

    grid.reserve(below.size() + above.size());
    sigma_t.reserve(below.size() + above.size());
    for(std::size_t k = 0; k < below.size(); ++k)
    {
      const double e = below[k];
      // Replace N_H * free elastic with N_H * (thermal inelastic + elastic).
      const double s = free_sigma(e) - n_h * h1_free_elastic_xs->at(e) +
                       n_h * thermal_inelastic_xs->at(e) + n_h * te_tab[k];
      grid.push_back(e);
      sigma_t.push_back(s);
    }
    for(const double e : above)
    {
      grid.push_back(e);
      sigma_t.push_back(free_sigma(e));
    }
  }

  neutron_nuclides_ = std::move(nuclides);
  neutron_e_ = std::move(grid);
  neutron_sigma_t_ = std::move(sigma_t);
  neutron_bound_ = &data;
  thermal_law_ = thermal_law;
  thermal_cutoff_ = thermal_cutoff;
  thermal_has_elastic_ = thermal_has_elastic;
  thermal_elastic_dw_ = thermal_dw;
  thermal_inelastic_sampler_ = std::move(thermal_sampler);
}

double Material::neutron_sigma_total(double energy) const
{
  if(neutron_bound_ == nullptr)
    throw std::logic_error("Material '" + name_ +
                           "': neutron_sigma_total called before "
                           "bind_neutron()");
  if(!(energy >= neutron_e_.front() && energy <= neutron_e_.back()))
  {
    throw RangeError("Material '" + name_ + "': neutron energy " +
                     std::to_string(energy) + " MeV outside coverage [" +
                     std::to_string(neutron_e_.front()) + ", " +
                     std::to_string(neutron_e_.back()) + "]");
  }
  std::size_t hi = static_cast<std::size_t>(
      std::upper_bound(neutron_e_.begin(), neutron_e_.end(), energy) -
      neutron_e_.begin());
  hi = std::min(hi, neutron_e_.size() - 1);
  const std::size_t lo = hi - 1;
  if(energy == neutron_e_[lo])
    return neutron_sigma_t_[lo];
  if(energy == neutron_e_[hi])
    return neutron_sigma_t_[hi];
  const double t =
      (energy - neutron_e_[lo]) / (neutron_e_[hi] - neutron_e_[lo]);
  return std::fma(t, neutron_sigma_t_[hi] - neutron_sigma_t_[lo],
                  neutron_sigma_t_[lo]);
}

double Material::neutron_e_min() const
{
  if(neutron_bound_ == nullptr)
    throw std::logic_error("Material '" + name_ +
                           "': neutron_e_min called before bind_neutron()");
  return neutron_e_.front();
}

double Material::neutron_e_max() const
{
  if(neutron_bound_ == nullptr)
    throw std::logic_error("Material '" + name_ +
                           "': neutron_e_max called before bind_neutron()");
  return neutron_e_.back();
}

std::size_t Material::neutron_grid_size() const { return neutron_e_.size(); }

std::size_t Material::neutron_nuclide_count() const
{
  return neutron_nuclides_.size();
}

std::uint64_t Material::neutron_nuclide_za(std::size_t i) const
{
  return neutron_nuclides_.at(i).za;
}

double Material::neutron_nuclide_awr(std::size_t i) const
{
  return neutron_nuclides_.at(i).awr;
}

double Material::neutron_nuclide_density(std::size_t i) const
{
  return neutron_nuclides_.at(i).number_density;
}

std::size_t Material::neutron_nuclide_index(std::size_t i) const
{
  return neutron_nuclides_.at(i).index;
}

void Material::build_neutron_channels(const NeutronData &data,
                                      std::size_t index, NeutronNuclide &nuc)
{
  // Enumerate the library's tables for this nuclide (ascending) and fold each
  // reaction cross section into the roster (N2-D2). The union grid (id 1),
  // the transport total (id 1001), and the distribution/photon blocks are not
  // collision channels — only the residual (id 2) and the 1000+MT reaction
  // cross sections are.
  const DataLibrary &lib = data.library();
  for(const int table_id : lib.tables(static_cast<int>(index)))
  {
    if(table_id == neutron::table_residual)
    {
      // The D8 lump: kill + deposit E_n, Q booked 0. The residual table
      // carries no Q component by construction.
      nuc.channels.push_back(
          NeutronChannel{0,
                         neutron::NeutronChannelClass::residual,
                         0.0,
                         data.xs(index, neutron::table_residual),
                         {},
                         {},
                         neutron::NeutronPhotonMode::none,
                         -1});
      continue;
    }
    if(table_id <= neutron::xs_base || table_id >= neutron::dist_base[0])
      continue; // not a 1000+MT reaction xs table
    const int mt = table_id - neutron::xs_base;
    if(mt == neutron::table_total - neutron::xs_base)
      continue; // the derived transport total, not a collision channel (1001)

    neutron::NeutronChannelClass cls;
    if(mt == 2)
      cls = neutron::NeutronChannelClass::elastic;
    else if(neutron::is_inelastic_mt(mt))
      cls = neutron::NeutronChannelClass::inelastic;
    else if(neutron::is_absorption_mt(mt))
      cls = neutron::NeutronChannelClass::absorption;
    else
      throw FormatError("Material neutron binding: nuclide index " +
                        std::to_string(index) +
                        " carries an out-of-set "
                        "reaction MT=" +
                        std::to_string(mt));

    LinearXsTable xs = data.xs(index, table_id);
    nuc.channels.push_back(NeutronChannel{mt,
                                          cls,
                                          xs.has_q() ? xs.q_value() : 0.0,
                                          xs,
                                          {},
                                          {},
                                          neutron::NeutronPhotonMode::none,
                                          -1});
  }

  // Every neutron nuclide scatters elastically; a bound elastic channel with
  // no CM angular table is a hard error, never a silent isotropic fallback
  // (N2-D5). Build the sampler from the 3000+2 slot-0 angular table.
  const bool has_elastic = std::any_of(
      nuc.channels.begin(), nuc.channels.end(), [](const NeutronChannel &c) {
        return c.cls == neutron::NeutronChannelClass::elastic;
      });
  if(has_elastic)
  {
    nuc.elastic_angular.emplace(lib, static_cast<int>(index),
                                neutron::angular_base[0] + 2,
                                /*require_cm=*/true);
  }

  // N3 (N3.2): build each inelastic channel's outgoing-neutron law and resolve
  // every channel's photon source (N3-D2). Cold, bind-time; views only.
  const int z = static_cast<int>(index);
  const auto classify_dist = [&](int tid) {
    if(lib.has(z, tid, neutron::comp_kalbach_r))
      return neutron::NeutronScatterLawKind::kalbach;
    if(lib.has(z, tid, neutron::comp_mu_offsets))
      return neutron::NeutronScatterLawKind::tabulated_ae;
    if(lib.has(z, tid, nsdb::comp_value)) // pair-shaped evaporation parameters
      return neutron::NeutronScatterLawKind::evaporation;
    return neutron::NeutronScatterLawKind::spectrum;
  };
  const auto build_slot = [&](int mt, int slot) -> NeutronScatterLaw {
    NeutronScatterLaw s;
    const int dist_tid = neutron::dist_base[slot] + mt;
    const int ang_tid = neutron::angular_base[slot] + mt;
    if(lib.has(z, dist_tid, nsdb::comp_e))
    {
      s.kind = classify_dist(dist_tid);
      switch(s.kind)
      {
      case neutron::NeutronScatterLawKind::kalbach:
        s.kalbach.emplace(lib, z, dist_tid);
        s.frame_cm = true;
        break;
      case neutron::NeutronScatterLawKind::tabulated_ae:
        s.tabulated_ae.emplace(lib, z, dist_tid);
        s.frame_cm = s.tabulated_ae->frame_cm();
        break;
      case neutron::NeutronScatterLawKind::spectrum:
        s.spectrum.emplace(lib, z, dist_tid);
        s.frame_cm = s.spectrum->frame_cm();
        break;
      case neutron::NeutronScatterLawKind::evaporation: {
        s.evaporation.emplace(lib, z, dist_tid);
        const auto fr = lib.u64(z, dist_tid, neutron::comp_frame);
        s.frame_cm = fr.size() == 1 && fr[0] == neutron::frame_cm;
        break;
      }
      case neutron::NeutronScatterLawKind::level:
        break; // unreachable: a stored dist table is never a bare level
      }
      // Uncorrelated laws (spectrum / evaporation) carry a SEPARATE angular
      // table; absent -> isotropic in the stored frame.
      if((s.kind == neutron::NeutronScatterLawKind::spectrum ||
          s.kind == neutron::NeutronScatterLawKind::evaporation) &&
         lib.has(z, ang_tid, nsdb::comp_e))
        s.angular.emplace(lib, z, ang_tid, /*require_cm=*/false);
    }
    else
    {
      // Discrete level: outgoing energy is two-body kinematics from Q + AWR
      // (nothing stored); the CM angular is present for most levels, isotropic
      // CM otherwise.
      s.kind = neutron::NeutronScatterLawKind::level;
      s.frame_cm = true;
      if(lib.has(z, ang_tid, nsdb::comp_e))
        s.angular.emplace(lib, z, ang_tid, /*require_cm=*/true);
    }
    return s;
  };

  for(NeutronChannel &ch : nuc.channels)
  {
    if(ch.cls == neutron::NeutronChannelClass::inelastic)
    {
      ch.slots.push_back(build_slot(ch.mt, 0));
      if(lib.has(z, neutron::dist_base[1] + ch.mt, nsdb::comp_e))
      {
        ch.slots.push_back(build_slot(ch.mt, 1));
        ch.applicability.emplace_back(lib, z,
                                      neutron::applicability_base[0] + ch.mt);
        ch.applicability.emplace_back(lib, z,
                                      neutron::applicability_base[1] + ch.mt);
      }
    }

    // Photon-source resolution (N3-D2 precedence): own 8000+MT, else the
    // narrowest covering summary (8000+4 for inelastic, else 8000+3 for any
    // non-elastic channel), else the discrete-level E_level fallback, else
    // null.
    int resolve_mt = -1;
    if(ch.cls == neutron::NeutronChannelClass::absorption ||
       ch.cls == neutron::NeutronChannelClass::inelastic)
    {
      if(lib.has(z, neutron::photon_lines_base + ch.mt, nsdb::comp_offsets))
        resolve_mt = ch.mt;
      else if(neutron::is_inelastic_mt(ch.mt) &&
              lib.has(z,
                      neutron::photon_lines_base +
                          neutron::photon_summary_inelastic,
                      nsdb::comp_offsets))
        resolve_mt = neutron::photon_summary_inelastic;
      else if(lib.has(z,
                      neutron::photon_lines_base +
                          neutron::photon_summary_nonelastic,
                      nsdb::comp_offsets))
        resolve_mt = neutron::photon_summary_nonelastic;
    }
    if(resolve_mt >= 0)
    {
      ch.photon_mode = neutron::NeutronPhotonMode::resolved;
      ch.photon_source_mt = resolve_mt;
      nuc.photon_tables.try_emplace(resolve_mt, lib, z,
                                    neutron::photon_lines_base + resolve_mt,
                                    neutron::photon_spectrum_base + resolve_mt);
    }
    else if(neutron::is_discrete_level_mt(ch.mt))
    {
      ch.photon_mode = neutron::NeutronPhotonMode::level_fallback;
    }
  }
}

std::size_t Material::neutron_nuclide_channel_count(std::size_t i) const
{
  return neutron_nuclides_.at(i).channels.size();
}

Material::NeutronChannelView Material::neutron_channel(std::size_t i,
                                                       std::size_t c) const
{
  const NeutronChannel &ch = neutron_nuclides_.at(i).channels.at(c);
  return NeutronChannelView{ch.mt, ch.cls, ch.q, ch.xs ? &*ch.xs : nullptr, c};
}

namespace
{
// Lin-lin interpolate an owned (grid, sigma) tabulation at E (the thermal_
// elastic closed-form tabulation, on the below-cutoff material grid). E is
// guaranteed inside [grid.front(), grid.back()] by the cutoff gate + window
// floor; the flat Sigma_t sum reads these same points, so lin-interp here keeps
// the walked-sum == flat identity exact (N4-D4).
double interp_owned(const std::vector<double> &grid,
                    const std::vector<double> &sigma, double energy)
{
  if(grid.empty())
    return 0.0;
  if(energy <= grid.front())
    return sigma.front();
  if(energy >= grid.back())
    return sigma.back();
  std::size_t hi = static_cast<std::size_t>(
      std::upper_bound(grid.begin(), grid.end(), energy) - grid.begin());
  hi = std::min(hi, grid.size() - 1);
  const std::size_t lo = hi - 1;
  if(energy == grid[lo])
    return sigma[lo];
  const double t = (energy - grid[lo]) / (grid[hi] - grid[lo]);
  return std::fma(t, sigma[hi] - sigma[lo], sigma[lo]);
}
} // namespace

double Material::neutron_channel_xs(std::size_t i, std::size_t c,
                                    double energy) const
{
  const NeutronChannel &ch = neutron_nuclides_.at(i).channels.at(c);
  // N4-D4 gating: the cutoff splits thermal (below) from free (at and above).
  // The convention is pinned identically here and in the flat Sigma_t rebuild:
  // E < cutoff = thermal, E >= cutoff = free.
  switch(ch.cls)
  {
  case neutron::NeutronChannelClass::thermal_inelastic:
    return energy < thermal_cutoff_ ? ch.xs->at(energy) : 0.0;
  case neutron::NeutronChannelClass::thermal_elastic:
    return energy < thermal_cutoff_
               ? interp_owned(ch.thermal_grid, ch.thermal_sigma, energy)
               : 0.0;
  default:
    // The free MT=2 elastic is replaced below the cutoff (returns 0 there);
    // every other channel is answered from its own table at all energies.
    if(ch.thermal_gated_free && energy < thermal_cutoff_)
      return 0.0;
    return ch.xs->at(energy);
  }
}

const TabulatedAESampler &Material::neutron_thermal_inelastic_law() const
{
  if(!thermal_inelastic_sampler_.has_value())
    throw std::logic_error("Material '" + name_ +
                           "': no bound thermal inelastic law");
  return *thermal_inelastic_sampler_;
}

double Material::sample_neutron_elastic_mu(std::size_t i, double energy,
                                           random::Rng &rng) const
{
  const NeutronNuclide &nuc = neutron_nuclides_.at(i);
  if(!nuc.elastic_angular.has_value())
    throw std::logic_error("Material '" + name_ +
                           "': nuclide has no bound elastic angular table");
  return nuc.elastic_angular->sample_mu(energy, rng);
}

std::size_t Material::neutron_scatter_slot_count(std::size_t i,
                                                 std::size_t c) const
{
  return neutron_nuclides_.at(i).channels.at(c).slots.size();
}

Material::NeutronScatterView
Material::neutron_scatter_slot(std::size_t i, std::size_t c,
                               std::size_t slot) const
{
  const NeutronNuclide &nuc = neutron_nuclides_.at(i);
  const NeutronChannel &ch = nuc.channels.at(c);
  const NeutronScatterLaw &s = ch.slots.at(slot);
  NeutronScatterView v;
  v.kind = s.kind;
  v.frame_cm = s.frame_cm;
  v.q = ch.q;
  v.awr = nuc.awr;
  v.angular = s.angular ? &*s.angular : nullptr;
  v.kalbach = s.kalbach ? &*s.kalbach : nullptr;
  v.tabulated_ae = s.tabulated_ae ? &*s.tabulated_ae : nullptr;
  v.spectrum = s.spectrum ? &*s.spectrum : nullptr;
  v.evaporation = s.evaporation ? &*s.evaporation : nullptr;
  return v;
}

double Material::neutron_scatter_applicability(std::size_t i, std::size_t c,
                                               std::size_t slot,
                                               double energy) const
{
  const NeutronChannel &ch = neutron_nuclides_.at(i).channels.at(c);
  if(ch.applicability.empty())
    return 1.0; // single-slot channel: always applicable
  return ch.applicability.at(slot).y(energy);
}

Material::NeutronPhotonView Material::neutron_photon_source(std::size_t i,
                                                            std::size_t c) const
{
  const NeutronNuclide &nuc = neutron_nuclides_.at(i);
  const NeutronChannel &ch = nuc.channels.at(c);
  NeutronPhotonView v;
  v.mode = ch.photon_mode;
  v.awr = nuc.awr;
  if(ch.photon_mode == neutron::NeutronPhotonMode::resolved)
    v.production = &nuc.photon_tables.at(ch.photon_source_mt);
  else if(ch.photon_mode == neutron::NeutronPhotonMode::level_fallback)
    v.level_energy = -ch.q; // E_level = -Q (Q < 0 for a level)
  return v;
}

} // namespace nse::data
