#include "nse/data/material.hpp"

#include "nse/data/atomic_weight.hpp"
#include "nse/data/electron_tables.hpp"
#include "nse/data/errors.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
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

} // namespace

void Material::bind_electron(const DataLibrary &lib)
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

  // CSDA range from the grid floor: exact per power-law segment.
  et.range.resize(et.e.size());
  et.range[0] = 0.0;
  for(std::size_t i = 0; i + 1 < et.e.size(); ++i)
  {
    const double p = segment_exponent(et.ln_s[i], et.ln_s[i + 1], et.ln_e[i],
                                      et.ln_e[i + 1]);
    et.range[i + 1] =
        et.range[i] + segment_range(et.e[i + 1], et.e[i], et.s[i], p);
  }

  electron_ = std::move(et);
  electron_bound_ = &lib;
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

double Material::electron_stopping_power(double energy) const
{
  const ElectronTables &et = electron_tables();
  if(!(energy >= et.e.front() && energy <= et.e.back()))
    throw RangeError("Material '" + name_ + "': electron energy " +
                     std::to_string(energy) +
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

double Material::electron_csda_range(double energy) const
{
  const ElectronTables &et = electron_tables();
  if(!(energy >= et.e.front() && energy <= et.e.back()))
    throw RangeError("Material '" + name_ + "': electron energy " +
                     std::to_string(energy) +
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

double Material::electron_energy_at_range(double range) const
{
  const ElectronTables &et = electron_tables();
  if(range <= 0.0)
    return et.e.front();
  if(!(range <= et.range.back()))
    throw RangeError("Material '" + name_ + "': electron range " +
                     std::to_string(range) +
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

} // namespace nse::data
