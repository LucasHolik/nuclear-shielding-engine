#include "nse/physics/electron_process_manager.hpp"

namespace nse::physics
{

double ElectronProcessManager::sigma_hard_total(const data::Material &mat,
                                                double energy) const
{
  double total = 0.0;
  for(const auto &proc : processes_)
    total += proc->macro_xs(mat, energy);
  return total;
}

const ElectronProcess *ElectronProcessManager::select(const data::Material &mat,
                                                      double energy,
                                                      random::Rng &rng) const
{
  return select(mat, energy, sigma_hard_total(mat, energy), rng);
}

const ElectronProcess *ElectronProcessManager::select(const data::Material &mat,
                                                      double energy,
                                                      double sigma_total,
                                                      random::Rng &rng) const
{
  if(!(sigma_total > 0.0))
    return nullptr;
  double u = rng.next_double() * sigma_total;
  for(const auto &proc : processes_)
  {
    u -= proc->macro_xs(mat, energy);
    if(u <= 0.0)
      return proc.get();
  }
  return processes_.empty() ? nullptr : processes_.back().get();
}

ElectronProcessManager
make_electron_processes(const data::RelaxationData *relaxation,
                        double production_cutoff)
{
  ElectronProcessManager epm;
  epm.add(
      std::make_unique<HardIonisationProcess>(relaxation, production_cutoff));
  epm.add(std::make_unique<HardBremsProcess>());
  // E4: hard elastic reads its cross section from the Material's mixed-
  // elastic binding, which is 0 unless MsConfig::mu_cut was enabled — inert
  // (no RNG drawn, no free-path change) on every pre-E4 configuration.
  epm.add(std::make_unique<HardElasticProcess>());
  return epm;
}

} // namespace nse::physics
