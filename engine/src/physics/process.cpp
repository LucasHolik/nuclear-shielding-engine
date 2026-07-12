#include "nse/physics/process.hpp"

#include "nse/core/constants.hpp"
#include "nse/physics/kinematics.hpp"
#include "nse/physics/relaxation.hpp"

#include <cmath>
#include <numbers>
#include <vector>

namespace nse::physics
{

Process::~Process() = default;

int Process::sample_struck_element(const data::Material &mat, double energy,
                                   random::Rng &rng) const
{
  // Walk the cumulative per-element macroscopic shares of this process.
  const auto &elements = mat.elements();
  if(elements.size() == 1)
    return elements.front();
  double total = 0.0;
  for(int z : elements)
    total += mat.element_sigma_macro(kind(), z, energy);
  double u = rng.next_double() * total;
  for(int z : elements)
  {
    u -= mat.element_sigma_macro(kind(), z, energy);
    if(u <= 0.0)
      return z;
  }
  return elements.back(); // rounding guard
}

SampleResult ComptonProcess::sample(transport::Particle &p,
                                    const data::Material &mat, random::Rng &rng,
                                    transport::ParticleStack &) const
{
  const double energy = p.energy;
  const int z = sample_struck_element(mat, energy, rng);

  // Binding-suppression majorant: S is monotone increasing in x, and x is
  // maximised at backscatter (cos theta = -1), so S(x) <= S(x_max) over the
  // whole angular range — a tight, exact rejection bound.
  const double x_max = momentum_transfer(energy, -1.0);
  const double s_max = mat.scattering_function(z, x_max);

  double cos_theta;
  while(true)
  {
    cos_theta = sample_klein_nishina(energy, rng);
    const double x = momentum_transfer(energy, cos_theta);
    const double s = mat.scattering_function(z, x);
    if(rng.next_double() * s_max <= s)
      break; // accept with S/S_max
  }

  const double e_prime = compton_scattered_energy(energy, cos_theta);
  const double phi = 2.0 * std::numbers::pi * rng.next_double();
  p.direction = rotate_direction(p.direction, cos_theta, phi);
  p.energy = e_prime;
  // Recoil-electron energy deposited locally (kerma).
  return {energy - e_prime, /*survived=*/true};
}

SampleResult RayleighProcess::sample(transport::Particle &p,
                                     const data::Material &mat,
                                     random::Rng &rng,
                                     transport::ParticleStack &) const
{
  const double energy = p.energy;
  const int z = sample_struck_element(mat, energy, rng);

  // Rejection against (1 + cos^2) * F(x,Z)^2. Majorant: (1+cos^2) <= 2 and
  // F(x)^2 <= F(0)^2 = Z^2 (F is monotone decreasing, peaks forward). So
  // sample cos theta uniformly and accept with (1+cos^2)F^2 / (2 Z^2).
  const double f0 = mat.form_factor(z, 0.0); // = Z
  const double majorant = 2.0 * f0 * f0;

  double cos_theta;
  while(true)
  {
    cos_theta = 2.0 * rng.next_double() - 1.0;
    const double x = momentum_transfer(energy, cos_theta);
    const double f = mat.form_factor(z, x);
    const double pdf = (1.0 + cos_theta * cos_theta) * f * f;
    if(rng.next_double() * majorant <= pdf)
      break;
  }

  const double phi = 2.0 * std::numbers::pi * rng.next_double();
  p.direction = rotate_direction(p.direction, cos_theta, phi);
  // Coherent: no energy change, no deposit.
  return {0.0, /*survived=*/true};
}

SampleResult PhotoelectricProcess::sample(
    transport::Particle &p, const data::Material &mat, random::Rng &rng,
    transport::ParticleStack &secondaries) const
{
  const double energy = p.energy;
  p.energy = 0.0; // absorbed either way

  // Pure kerma (no relaxation data): deposit everything locally — the
  // exact Phase 4/5 behaviour, no RNG consumed.
  if(relaxation_ == nullptr)
    return {energy, /*survived=*/false};

  const int z = sample_struck_element(mat, energy, rng);
  if(!relaxation_->has_element(z))
    return {energy, /*survived=*/false};

  // Pick the ionised subshell proportional to the per-subshell
  // macroscopic shares at E. A closed channel has no table coverage below
  // its edge, so it can never be picked; only the RELATIVE shares matter,
  // so the subshell sum tracking the total table only in ratio is fine
  // (docs/edge_cases.txt). No subshell tables, or E below every edge:
  // deposit everything locally, as before Phase 6.
  const std::vector<int> &designators = mat.subshell_designators(z);
  double total = 0.0;
  for(const int d : designators)
    total += mat.element_subshell_sigma_macro(z, d, energy);
  if(!(total > 0.0))
    return {energy, /*survived=*/false};
  double u = rng.next_double() * total;
  // designators is ascending, so back() is the outermost subshell — the
  // smallest edge, always an open channel when total > 0 (rounding guard).
  int selected = designators.back();
  for(const int d : designators)
  {
    u -= mat.element_subshell_sigma_macro(z, d, energy);
    if(u <= 0.0)
    {
      selected = d;
      break;
    }
  }

  const auto d0 = static_cast<std::uint64_t>(selected);
  const data::RelaxationData::Element &el = relaxation_->element(z);
  // Guards against photon/relaxation library inconsistency: an unknown
  // subshell or a binding above the incident energy (the subshell table's
  // own edge normally forbids both) falls back to a local deposit.
  if(!el.has_subshell(d0) || el.binding_energy(d0) > energy)
    return {energy, /*survived=*/false};

  // The photoelectron's kinetic energy E - binding deposits locally
  // (kerma until Phase 7); the vacancy relaxes via the D2 cascade.
  // Reused across collisions so the hot path stays allocation-free.
  static thread_local std::vector<double> photons;
  photons.clear();
  sample_vacancy_cascade(el, d0, production_cutoff_, rng, photons);

  double emitted = 0.0;
  transport::Particle photon = p;
  photon.type = transport::ParticleType::photon;
  photon.alive = true;
  photon.collided = true; // the uncollided tally stays honest
  for(const double e_photon : photons)
  {
    photon.energy = e_photon;
    photon.direction = rng.isotropic_direction(); // standard treatment
    secondaries.push(photon);
    emitted += e_photon;
  }

  // Closure: deposited + sum(pushed photons) == E exactly (the cascade
  // guarantees emitted <= binding <= E) — the Liskov energy identity the
  // V4 audit polices.
  return {energy - emitted, /*survived=*/false};
}

SampleResult PairProductionProcess::sample(
    transport::Particle &p, const data::Material &, random::Rng &rng,
    transport::ParticleStack &secondaries) const
{
  const double energy = p.energy;
  p.energy = 0.0; // absorbed either way

  // Kerma mode (Phase 4/5 exact): deposit everything locally.
  if(!emit_annihilation_)
    return {energy, /*survived=*/false};

  // Physically impossible below 2 m_e c^2 (the data grids start at the
  // threshold), but interpolation-shielded corners deposit locally rather
  // than emit unphysical photons (docs/edge_cases.txt).
  constexpr double kPairRestMass = 2.0 * core::kElectronMassMeV;
  if(energy < kPairRestMass)
    return {energy, /*survived=*/false};

  // The pair's kinetic energy deposits locally (kerma until Phase 7); the
  // positron annihilates at rest at its creation point (the documented
  // interim until Phase 7 E4): two back-to-back 511 keV photons.
  transport::Particle photon = p;
  photon.type = transport::ParticleType::photon;
  photon.alive = true;
  photon.collided = true;
  photon.energy = core::kElectronMassMeV;
  photon.direction = rng.isotropic_direction();
  secondaries.push(photon);
  photon.direction = -photon.direction;
  secondaries.push(photon);

  return {energy - kPairRestMass, /*survived=*/false};
}

} // namespace nse::physics
