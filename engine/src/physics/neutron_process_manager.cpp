#include "nse/physics/neutron_process_manager.hpp"

#include <cassert>
#include <cmath>
#include <stdexcept>

namespace nse::physics
{

using data::neutron::NeutronChannelClass;

double NeutronProcessManager::sigma_total(const data::Material &mat,
                                          double energy) const
{
  return mat.neutron_sigma_total(energy);
}

NeutronProcessManager::Sigmas
NeutronProcessManager::sigmas(const data::Material &mat, double energy) const
{
  Sigmas s;
  const std::size_t nn = mat.neutron_nuclide_count();
  for(std::size_t i = 0; i < nn; ++i)
  {
    const double density = mat.neutron_nuclide_density(i);
    const std::size_t nc = mat.neutron_nuclide_channel_count(i);
    for(std::size_t c = 0; c < nc; ++c)
    {
      const data::Material::NeutronChannelView ch = mat.neutron_channel(i, c);
      // N4-D3: read the cross section EXCLUSIVELY through Material's query, so
      // "what a channel's xs is" is Material's private concern (thermal
      // replacement lands behind it in N4 with zero walk edits). Implemented
      // today as exactly ch.xs->at(E) — identical arithmetic, bit-for-bit.
      const double macro = density * mat.neutron_channel_xs(i, c, energy);
      s.total += macro;
      if(is_scatter(ch.cls))
        s.scatter += macro;
      else
        s.absorption += macro;
    }
  }
  // N2-D2: the walked channel sum equals the flat Sigma_t (the material union
  // grid keeps every nuclide point verbatim, so the transport total IS the
  // exact channel sum). Assert the consistency at each collision in Debug.
  //
  // The tolerance is the D8 residual-clamp noise, not fp round-off. The flat
  // Sigma_t sums the per-nuclide evaluated total (MT=1); the walk sums the
  // individual channels, whose residual lump is the CLAMPED remainder
  // max(0, MT1 - transported). Where MT1 - transported dips slightly negative
  // (evaluated-total vs linearised-partials interpolation noise), the clamp
  // pins residual at 0 and the walk exceeds the flat total by that noise. D8
  // pledged this stays "at interpolation-noise level"; measured across every
  // preset material over the full energy window the worst case is ~2e-5
  // relative (Al-27 near 8.6 MeV, in the fast inelastic regime the earlier
  // stages never transported). A 1e-4 relative bound clears that with margin
  // while still catching a genuine walk defect (a dropped or double-counted
  // channel moves Sigma_t by ORDERS more). Debug-diagnostic only: no result
  // or RNG stream depends on it (N5 note).
  const double flat = mat.neutron_sigma_total(energy);
  assert(std::abs(s.total - flat) <= 1e-4 * (flat + 1e-30) + 1e-12 &&
         "neutron roster walk disagrees with the flat Sigma_t");
  (void)flat;
  return s;
}

const NeutronProcess *
NeutronProcessManager::handler(NeutronChannelClass cls) const
{
  for(const auto &proc : processes_)
    if(proc->handles(cls))
      return proc.get();
  throw std::logic_error(
      "NeutronProcessManager: no process registered for a selected channel "
      "class");
}

template <class Include>
NeutronSampleResult NeutronProcessManager::sample_walk(
    transport::Particle &p, const data::Material &mat, double energy,
    double sigma_partial, Include include, random::Rng &rng,
    transport::ParticleStack &secondaries) const
{
  // One uniform selects the (nuclide, channel) among those satisfying
  // `include`, proportional to N_i sigma_c(E) (N2-D7 draw order: channel
  // selection first, then the process's own draws). sigma_partial is the
  // matching partial total the loop already computed.
  const double target = rng.next_double() * sigma_partial;
  double acc = 0.0;
  const std::size_t nn = mat.neutron_nuclide_count();
  std::size_t last_i = 0, last_c = 0;
  bool any = false;
  for(std::size_t i = 0; i < nn; ++i)
  {
    const double density = mat.neutron_nuclide_density(i);
    const std::size_t nc = mat.neutron_nuclide_channel_count(i);
    for(std::size_t c = 0; c < nc; ++c)
    {
      const data::Material::NeutronChannelView ch = mat.neutron_channel(i, c);
      if(!include(ch.cls))
        continue;
      any = true;
      last_i = i;
      last_c = c;
      acc +=
          density * mat.neutron_channel_xs(i, c, energy); // N4-D3 (see above)
      if(acc >= target)
        return handler(ch.cls)->sample(p, mat, i, ch, rng, secondaries);
    }
  }
  // Rounding guard: fp accumulation fell just short of the target — dispatch
  // the last matching channel (the standard selection tail).
  if(any)
  {
    const data::Material::NeutronChannelView ch =
        mat.neutron_channel(last_i, last_c);
    return handler(ch.cls)->sample(p, mat, last_i, ch, rng, secondaries);
  }
  // Unreachable in practice (the caller only walks a class with positive
  // partial total): no channel to sample — leave the neutron unchanged, dead.
  return {0.0, 0.0, false};
}

NeutronSampleResult NeutronProcessManager::sample_collision(
    transport::Particle &p, const data::Material &mat, double energy,
    double sigma_total, random::Rng &rng,
    transport::ParticleStack &secondaries) const
{
  return sample_walk(
      p, mat, energy, sigma_total, [](NeutronChannelClass) { return true; },
      rng, secondaries);
}

NeutronSampleResult NeutronProcessManager::sample_scatter(
    transport::Particle &p, const data::Material &mat, double energy,
    double sigma_scatter, random::Rng &rng,
    transport::ParticleStack &secondaries) const
{
  return sample_walk(
      p, mat, energy, sigma_scatter,
      [this](NeutronChannelClass cls) { return is_scatter(cls); }, rng,
      secondaries);
}

NeutronSampleResult NeutronProcessManager::sample_absorber(
    transport::Particle &p, const data::Material &mat, double energy,
    double sigma_absorption, random::Rng &rng,
    transport::ParticleStack &secondaries) const
{
  return sample_walk(
      p, mat, energy, sigma_absorption,
      [this](NeutronChannelClass cls) { return !is_scatter(cls); }, rng,
      secondaries);
}

NeutronProcessManager make_neutron_processes(const NeutronPhysicsOptions &opt)
{
  NeutronProcessManager pm(/*inelastic_survives=*/opt.inelastic_transport);
  pm.add(std::make_unique<ElasticScatterProcess>(opt.free_gas,
                                                 opt.free_gas_threshold_kT));
  // Absorption always; it serves the staged inelastic mapping only when
  // inelastic transport is off (no InelasticProcess registered).
  pm.add(std::make_unique<AbsorptionProcess>(
      opt.photon_production, opt.production_cutoff,
      /*serve_inelastic=*/!opt.inelastic_transport));
  if(opt.inelastic_transport)
    pm.add(std::make_unique<InelasticProcess>(opt.photon_production,
                                              opt.production_cutoff));
  // Thermal S(alpha,beta) scattering, registered unconditionally (N4-D5): a
  // material without a bound law exposes no thermal channel, so it never fires
  // and draws nothing (stream-safe; the N2/N3-equivalence configs are
  // bit-for-bit).
  pm.add(std::make_unique<ThermalScatterProcess>());
  pm.add(std::make_unique<ResidualAbsorptionProcess>());
  return pm;
}

} // namespace nse::physics
