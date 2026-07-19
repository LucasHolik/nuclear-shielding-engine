#include "nse/physics/electron_process_manager.hpp"

namespace nse::physics
{

double
ElectronProcessManager::sigma_hard_total(const data::Material &mat,
                                         double energy,
                                         transport::ParticleType type) const
{
  double total = 0.0;
  for(const auto &proc : processes_)
    if(proc->applies(type))
      total += proc->macro_xs(mat, energy);
  return total;
}

const ElectronProcess *
ElectronProcessManager::select(const data::Material &mat, double energy,
                               transport::ParticleType type,
                               random::Rng &rng) const
{
  return select(mat, energy, type, sigma_hard_total(mat, energy, type), rng);
}

const ElectronProcess *
ElectronProcessManager::select(const data::Material &mat, double energy,
                               transport::ParticleType type,
                               double sigma_total, random::Rng &rng) const
{
  if(!(sigma_total > 0.0))
    return nullptr;
  double u = rng.next_double() * sigma_total;
  const ElectronProcess *last = nullptr;
  for(const auto &proc : processes_)
  {
    if(!proc->applies(type))
      continue;
    last = proc.get();
    u -= proc->macro_xs(mat, energy);
    if(u <= 0.0)
      return proc.get();
  }
  return last; // rounding guard: land on the last applicable process
}

ElectronProcessManager
make_electron_processes(const data::RelaxationData *relaxation,
                        double production_cutoff, bool in_flight_annihilation)
{
  ElectronProcessManager epm;
  epm.add(
      std::make_unique<HardIonisationProcess>(relaxation, production_cutoff));
  epm.add(std::make_unique<HardBremsProcess>());
  // E4: hard elastic reads its cross section from the Material's mixed-
  // elastic binding, which is 0 unless MsConfig::mu_cut was enabled — inert
  // (no RNG drawn, no free-path change) on every pre-E4 configuration.
  epm.add(std::make_unique<HardElasticProcess>());
  // E5: in-flight annihilation is a factory switch, not an always-on
  // registration — its Heitler cross section is nonzero on EVERY
  // electron-bound material, so the ctor flag (default off) is what keeps
  // the E2-E4 positron streams bit-for-bit (U6).
  if(in_flight_annihilation)
    epm.add(std::make_unique<AnnihilationProcess>());
  return epm;
}

} // namespace nse::physics
