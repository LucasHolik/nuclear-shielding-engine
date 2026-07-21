#include "nse/physics/process_manager.hpp"

namespace nse::physics
{

ProcessManager::Sigmas ProcessManager::sigmas(const data::Material &mat,
                                              double energy) const
{
  Sigmas s;
  for(const auto &proc : processes_)
  {
    const double sigma = proc->macro_xs(mat, energy);
    s.total += sigma;
    if(proc->is_scattering())
      s.scatter += sigma;
    else
      s.absorption += sigma;
  }
  return s;
}

double ProcessManager::sigma_total(const data::Material &mat,
                                   double energy) const
{
  // Identical summation to sigmas().total (registration order), so the loop's
  // per-flight-step total matches the per-collision split's total exactly.
  double total = 0.0;
  for(const auto &proc : processes_)
    total += proc->macro_xs(mat, energy);
  return total;
}

const Process *ProcessManager::select_collision(const data::Material &mat,
                                                double energy,
                                                random::Rng &rng) const
{
  return select_collision(mat, energy, sigmas(mat, energy).total, rng);
}

const Process *ProcessManager::select_collision(const data::Material &mat,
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

const Process *ProcessManager::select_scatter(const data::Material &mat,
                                              double energy,
                                              random::Rng &rng) const
{
  return select_scatter(mat, energy, sigmas(mat, energy).scatter, rng);
}

const Process *ProcessManager::select_scatter(const data::Material &mat,
                                              double energy,
                                              double sigma_scatter,
                                              random::Rng &rng) const
{
  if(!(sigma_scatter > 0.0))
    return nullptr;
  double u = rng.next_double() * sigma_scatter;
  const Process *last = nullptr;
  for(const auto &proc : processes_)
  {
    if(!proc->is_scattering())
      continue;
    last = proc.get();
    u -= proc->macro_xs(mat, energy);
    if(u <= 0.0)
      return proc.get();
  }
  return last; // rounding guard
}

const Process *ProcessManager::select_absorber(const data::Material &mat,
                                               double energy,
                                               random::Rng &rng) const
{
  return select_absorber(mat, energy, sigmas(mat, energy).absorption, rng);
}

const Process *ProcessManager::select_absorber(const data::Material &mat,
                                               double energy,
                                               double sigma_absorption,
                                               random::Rng &rng) const
{
  if(!(sigma_absorption > 0.0))
    return nullptr;
  double u = rng.next_double() * sigma_absorption;
  const Process *last = nullptr;
  for(const auto &proc : processes_)
  {
    if(!proc->is_absorbing())
      continue;
    last = proc.get();
    u -= proc->macro_xs(mat, energy);
    if(u <= 0.0)
      return proc.get();
  }
  return last; // rounding guard
}

ProcessManager make_photon_processes()
{
  return make_photon_processes(nullptr);
}

ProcessManager make_photon_processes_without_coherent()
{
  return make_photon_processes_without_coherent(nullptr);
}

ProcessManager make_photon_processes(const data::RelaxationData *relaxation,
                                     double production_cutoff,
                                     bool couple_charged)
{
  // With `relaxation` null this builds the Phase 4/5 pure-kerma set
  // exactly (cascade-off is the A/B baseline); with it, the photoelectric
  // cascade and the annihilation pair complete the photon-side
  // secondaries (Phase 6). `couple_charged` flips the E2 photon -> electron
  // coupling: charged secondaries become real particles, and pair production
  // defers annihilation to the transported positron's end of path (so
  // creation-point annihilation switches OFF in the same flag, U2).
  const bool cascade = relaxation != nullptr;
  const bool annih = cascade && !couple_charged;
  ProcessManager pm;
  pm.add(std::make_unique<ComptonProcess>(couple_charged));
  pm.add(std::make_unique<RayleighProcess>());
  pm.add(std::make_unique<PhotoelectricProcess>(relaxation, production_cutoff,
                                                couple_charged));
  pm.add(std::make_unique<PairProductionProcess>(
      data::PhotonProcess::pair_nuclear, annih, couple_charged));
  pm.add(std::make_unique<PairProductionProcess>(
      data::PhotonProcess::pair_electron, annih, couple_charged));
  return pm;
}

ProcessManager
make_photon_processes_without_coherent(const data::RelaxationData *relaxation,
                                       double production_cutoff,
                                       bool couple_charged)
{
  const bool cascade = relaxation != nullptr;
  const bool annih = cascade && !couple_charged;
  ProcessManager pm;
  pm.add(std::make_unique<ComptonProcess>(couple_charged));
  pm.add(std::make_unique<PhotoelectricProcess>(relaxation, production_cutoff,
                                                couple_charged));
  pm.add(std::make_unique<PairProductionProcess>(
      data::PhotonProcess::pair_nuclear, annih, couple_charged));
  pm.add(std::make_unique<PairProductionProcess>(
      data::PhotonProcess::pair_electron, annih, couple_charged));
  return pm;
}

} // namespace nse::physics
