#include "nse/tally/dose.hpp"

#include "nse/core/constants.hpp"

#include <algorithm>
#include <string>

namespace nse::tally
{

double dose_gray_per_source_particle(double deposited_MeV_per_history,
                                     double mass_kg)
{
  if(!(mass_kg > 0.0))
    throw std::invalid_argument("dose: mass must be positive");
  if(!(deposited_MeV_per_history >= 0.0))
    throw std::invalid_argument("dose: deposited energy must be >= 0");
  return deposited_MeV_per_history * core::kMeVToJoule / mass_kg;
}

FluxToDoseTable::FluxToDoseTable(std::vector<double> energies_MeV,
                                 std::vector<double> coefficients)
    : e_(std::move(energies_MeV)), h_(std::move(coefficients))
{
  if(e_.size() < 2 || h_.size() != e_.size())
    throw std::invalid_argument(
        "FluxToDoseTable: need >= 2 (energy, coefficient) pairs");
  for(std::size_t i = 0; i < e_.size(); ++i)
  {
    if(!(e_[i] > 0.0) || !(h_[i] > 0.0))
      throw std::invalid_argument(
          "FluxToDoseTable: energies and coefficients must be positive");
    if(i > 0 && !(e_[i] > e_[i - 1]))
      throw std::invalid_argument(
          "FluxToDoseTable: energies must be strictly ascending");
  }
  ln_e_.resize(e_.size());
  ln_h_.resize(h_.size());
  for(std::size_t i = 0; i < e_.size(); ++i)
  {
    ln_e_[i] = std::log(e_[i]);
    ln_h_[i] = std::log(h_[i]);
  }
}

double FluxToDoseTable::coefficient(double energy_MeV) const
{
  if(!(energy_MeV >= e_.front() && energy_MeV <= e_.back()))
    throw std::out_of_range("FluxToDoseTable: energy " +
                            std::to_string(energy_MeV) +
                            " MeV outside table coverage [" +
                            std::to_string(e_.front()) + ", " +
                            std::to_string(e_.back()) + "]");
  std::size_t hi = static_cast<std::size_t>(
      std::upper_bound(e_.begin(), e_.end(), energy_MeV) - e_.begin());
  hi = std::min(hi, e_.size() - 1);
  const std::size_t lo = hi - 1;
  if(energy_MeV == e_[lo])
    return h_[lo];
  if(energy_MeV == e_[hi])
    return h_[hi];
  const double t =
      (std::log(energy_MeV) - ln_e_[lo]) / (ln_e_[hi] - ln_e_[lo]);
  return std::exp(std::fma(t, ln_h_[hi] - ln_h_[lo], ln_h_[lo]));
}

double fold_flux_to_dose(std::span<const double> energy_edges,
                         std::span<const double> flux_per_bin,
                         const FluxToDoseTable &conversion)
{
  if(flux_per_bin.empty() || energy_edges.size() != flux_per_bin.size() + 1)
    throw std::invalid_argument(
        "fold_flux_to_dose: need bins+1 edges for a non-empty spectrum");
  double dose = 0.0;
  for(std::size_t b = 0; b < flux_per_bin.size(); ++b)
  {
    const double mid = std::sqrt(energy_edges[b] * energy_edges[b + 1]);
    dose += flux_per_bin[b] * conversion.coefficient(mid);
  }
  return dose;
}

} // namespace nse::tally
