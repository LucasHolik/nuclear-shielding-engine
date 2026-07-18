#include "nse/physics/electron_process.hpp"

#include "nse/physics/kinematics.hpp"
#include "nse/physics/relaxation.hpp"

#include <cmath>
#include <numbers>
#include <vector>

namespace nse::physics
{

ElectronProcess::~ElectronProcess() = default;

namespace
{
// Select a channel proportional to its macroscopic hard-xs share at E; the
// shares are recomputed from the same tables the free-path total used, so
// selection is consistent with the event rate. Returns `count` if no channel
// carries any share (a guarded corner).
template <class ShareFn>
std::size_t select_channel(std::size_t count, random::Rng &rng, ShareFn share)
{
  double total = 0.0;
  for(std::size_t i = 0; i < count; ++i)
    total += share(i);
  if(!(total > 0.0))
    return count;
  double u = rng.next_double() * total;
  for(std::size_t i = 0; i < count; ++i)
  {
    u -= share(i);
    if(u <= 0.0)
      return i;
  }
  return count - 1; // rounding guard
}
} // namespace

double
HardIonisationProcess::sample(transport::Particle &p, const data::Material &mat,
                              random::Rng &rng,
                              transport::ParticleStack &secondaries) const
{
  const double energy = p.energy;
  const std::size_t n = mat.hard_ion_channel_count();
  const std::size_t ch = select_channel(n, rng, [&](std::size_t i) {
    return mat.hard_ion_channel_xs(i, energy);
  });
  if(ch == n) // no open channel here (interpolation corner): no event
    return 0.0;

  const int z = mat.hard_ion_channel_z(ch);
  const auto d0 =
      static_cast<std::uint64_t>(mat.hard_ion_channel_designator(ch));
  const double binding = mat.hard_ion_channel_binding(ch);

  // Corner guard: if the binding alone would overdraw the primary (only
  // possible from an interpolation-shielded edge, the recoil support already
  // forbids it), deposit locally and stop the primary — never emit an
  // unphysical negative-energy delta.
  if(binding >= energy)
  {
    p.energy = 0.0;
    return energy;
  }

  double w = mat.sample_hard_ion_delta(ch, energy, rng);
  w = std::min(w, energy - binding); // never overdraw

  // Push the delta electron along the Moller two-body recoil direction.
  transport::Particle delta = p;
  delta.type = transport::ParticleType::electron;
  delta.alive = true;
  delta.collided = true;
  delta.energy = w;
  const double cos_theta = moller_recoil_cos(energy, w);
  const double phi = 2.0 * std::numbers::pi * rng.next_double();
  delta.direction = rotate_direction(p.direction, cos_theta, phi);
  secondaries.push(delta);

  // The vacancy in subshell d0 relaxes through the existing Phase 6 cascade:
  // fluorescence photons ride the stack, Auger / sub-cutoff joins the local
  // deposit. Closure: local + emitted == binding, so primary loss == w +
  // binding exactly (V4).
  static thread_local std::vector<double> photons;
  photons.clear();
  const data::RelaxationData::Element &el = relaxation_->element(z);
  const double local =
      sample_vacancy_cascade(el, d0, production_cutoff_, rng, photons);

  transport::Particle photon = p;
  photon.type = transport::ParticleType::photon;
  photon.alive = true;
  photon.collided = true;
  for(const double e_photon : photons)
  {
    photon.energy = e_photon;
    photon.direction = rng.isotropic_direction();
    secondaries.push(photon);
  }

  p.energy = energy - w - binding; // primary is not deflected at E2
  return local;
}

double HardBremsProcess::sample(transport::Particle &p,
                                const data::Material &mat, random::Rng &rng,
                                transport::ParticleStack &secondaries) const
{
  const double energy = p.energy;
  const std::size_t n = mat.hard_brems_channel_count();
  const std::size_t ch = select_channel(n, rng, [&](std::size_t i) {
    return mat.hard_brems_channel_xs(i, energy);
  });
  if(ch == n)
    return 0.0;

  double k = mat.sample_hard_brems_photon(ch, energy, rng);
  k = std::min(k, energy); // never overdraw the primary

  // Emit the photon along the undeflected electron direction (D-E2-5); the
  // radiative loss is carried away, nothing deposits locally.
  transport::Particle photon = p;
  photon.type = transport::ParticleType::photon;
  photon.alive = true;
  photon.collided = true;
  photon.energy = k;
  secondaries.push(photon);

  p.energy = energy - k;
  return 0.0;
}

double HardElasticProcess::sample(transport::Particle &p,
                                  const data::Material &mat, random::Rng &rng,
                                  transport::ParticleStack &) const
{
  const double energy = p.energy;
  const std::size_t n = mat.hard_elastic_channel_count();
  const std::size_t ch = select_channel(n, rng, [&](std::size_t i) {
    return mat.hard_elastic_channel_xs(i, energy);
  });
  if(ch == n)
    return 0.0;

  const double mu = mat.sample_hard_elastic_mu(ch, energy, rng);
  const double phi = 2.0 * std::numbers::pi * rng.next_double();
  p.direction = rotate_direction(p.direction, mu, phi);
  return 0.0; // elastic: direction only, every MeV stays with the primary
}

} // namespace nse::physics
