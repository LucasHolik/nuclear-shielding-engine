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
                                    transport::ParticleStack &secondaries) const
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
  const core::Vec3 incident = p.direction;
  p.direction = rotate_direction(p.direction, cos_theta, phi);
  p.energy = e_prime;

  if(!couple_)
    return {energy - e_prime, /*survived=*/true}; // recoil kerma (Phase 4-6)

  // E2 coupling: push the recoil electron of energy E-E' along the recoil
  // direction fixed by momentum conservation, p_e = E d_in - E' d_out (photon
  // momentum magnitude = energy in these units). Zero-momentum corner (no
  // energy transferred) is degenerate; fall back to the incident axis.
  const core::Vec3 p_e = incident * energy - p.direction * e_prime;
  transport::Particle electron = p;
  electron.type = transport::ParticleType::electron;
  electron.alive = true;
  electron.collided = true;
  electron.energy = energy - e_prime;
  const double pmag = p_e.norm();
  electron.direction = pmag > 0.0 ? p_e * (1.0 / pmag) : incident;
  secondaries.push(electron);
  return {0.0, /*survived=*/true};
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

SampleResult
PhotoelectricProcess::sample(transport::Particle &p, const data::Material &mat,
                             random::Rng &rng,
                             transport::ParticleStack &secondaries) const
{
  const double energy = p.energy;
  p.energy = 0.0; // absorbed either way

  // Either deposit `e` locally (kerma) or, under E2 coupling, push it as a
  // real photoelectron of kinetic energy `e` (isotropic, D-E2-5). Used for
  // both the main path and every data-mismatch fallback so the coupling
  // switch is total.
  auto deposit_or_couple = [&](double e) -> SampleResult {
    if(couple_ && e > 0.0)
    {
      transport::Particle electron = p;
      electron.type = transport::ParticleType::electron;
      electron.alive = true;
      electron.collided = true;
      electron.energy = e;
      electron.direction = rng.isotropic_direction();
      secondaries.push(electron);
      return {0.0, /*survived=*/false};
    }
    return {e, /*survived=*/false};
  };

  // Pure kerma (no relaxation data): deposit (or, coupled, emit) the whole
  // energy — the exact Phase 4/5 behaviour when not coupled, no RNG consumed.
  if(relaxation_ == nullptr)
    return deposit_or_couple(energy);

  const int z = sample_struck_element(mat, energy, rng);
  if(!relaxation_->has_element(z))
    return deposit_or_couple(energy);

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
    return deposit_or_couple(energy);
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
    return deposit_or_couple(energy);

  // The vacancy relaxes via the D2 cascade (fluorescence photons pushed,
  // Auger / sub-cutoff local). Reused across collisions so the hot path
  // stays allocation-free.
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

  const double binding = el.binding_energy(d0);
  if(couple_)
  {
    // E2 coupling: the photoelectron (KE = E - binding) leaves as a real
    // electron; only the cascade's Auger / sub-cutoff residual (binding -
    // emitted) deposits locally. Closure: (E-binding) + emitted + (binding-
    // emitted) == E.
    transport::Particle electron = p;
    electron.type = transport::ParticleType::electron;
    electron.alive = true;
    electron.collided = true;
    electron.energy = energy - binding;
    electron.direction = rng.isotropic_direction(); // D-E2-5
    secondaries.push(electron);
    return {binding - emitted, /*survived=*/false};
  }

  // Kerma of the photoelectron (Phase 6): deposited + sum(pushed photons) ==
  // E exactly (emitted <= binding <= E) — the Liskov identity V4 polices.
  return {energy - emitted, /*survived=*/false};
}

SampleResult
PairProductionProcess::sample(transport::Particle &p, const data::Material &,
                              random::Rng &rng,
                              transport::ParticleStack &secondaries) const
{
  const double energy = p.energy;
  p.energy = 0.0; // absorbed either way

  // Kerma mode (Phase 4/5 exact): deposit everything locally.
  if(!emit_annihilation_ && !couple_)
    return {energy, /*survived=*/false};

  // Physically impossible below 2 m_e c^2 (the data grids start at the
  // threshold), but interpolation-shielded corners deposit locally rather
  // than emit unphysical photons (docs/edge_cases.txt).
  constexpr double kPairRestMass = 2.0 * core::kElectronMassMeV;
  if(energy < kPairRestMass)
    return {energy, /*survived=*/false};

  if(couple_)
  {
    // E2 coupling: push a real electron and positron sharing E - 2 m_e c^2
    // (equal split at E2, D-E2-5; a sampled split is an E3+ refinement).
    // No creation-point annihilation photons — the transported positron
    // annihilates at its end-of-path (E1 W4), and its 2 m_e c^2 budget is
    // the rest mass drawn from the photon's own energy, so the history books
    // still close (the 2 m_e c^2 reappears as the end-of-path 511 keV pair).
    const double ke_each = 0.5 * (energy - kPairRestMass);
    transport::Particle lepton = p;
    lepton.alive = true;
    lepton.collided = true;
    lepton.energy = ke_each;
    lepton.type = transport::ParticleType::electron;
    lepton.direction = rng.isotropic_direction();
    secondaries.push(lepton);
    lepton.type = transport::ParticleType::positron;
    lepton.direction = rng.isotropic_direction();
    secondaries.push(lepton);
    return {0.0, /*survived=*/false};
  }

  // Annihilation-at-creation (Phase 6 interim): the pair's kinetic energy
  // deposits locally; the positron annihilates at rest at its creation point
  // — two back-to-back 511 keV photons.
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
