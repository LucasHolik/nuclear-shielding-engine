#include "nse/physics/electron_process.hpp"

#include "nse/core/constants.hpp"
#include "nse/physics/kinematics.hpp"
#include "nse/physics/relaxation.hpp"

#include <algorithm>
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

namespace
{
// Heitler differential in the reduced photon energy zeta = k / (E + 2m):
// dsigma/dzeta ~ S(zeta) + S(1 - zeta) on [zeta_min, 1/2], with
//   S(z) = -(gamma+1)^2 + (gamma^2 + 4 gamma + 1)/z - 1/z^2,
//   zeta_min = 1 / (gamma + 1 + sqrt(gamma^2 - 1))
// (the kinematic bound where the softer photon points straight backward).
// The antiderivative is closed-form, so the CDF is inverted by bisection —
// per annihilation event (rare), not per step (U4).
double heitler_antiderivative(double z, double gamma)
{
  const double gp1 = gamma + 1.0;
  return -gp1 * gp1 * z + (gamma * (gamma + 4.0) + 1.0) * std::log(z) + 1.0 / z;
}

double heitler_cdf_unnorm(double z, double zeta_min, double gamma)
{
  // integral over [zeta_min, z] of S(t) + S(1 - t) dt.
  return (heitler_antiderivative(z, gamma) -
          heitler_antiderivative(zeta_min, gamma)) +
         (heitler_antiderivative(1.0 - zeta_min, gamma) -
          heitler_antiderivative(1.0 - z, gamma));
}
} // namespace

double AnnihilationProcess::sample(transport::Particle &p,
                                   const data::Material & /*mat*/,
                                   random::Rng &rng,
                                   transport::ParticleStack &secondaries) const
{
  const double m = core::kElectronMassMeV;
  const double e_kin = p.energy;
  const double gamma = 1.0 + e_kin / m;
  const double e_tot = e_kin + 2.0 * m; // both photons' lab energies sum
  const double p_mom = std::sqrt(e_kin * (e_kin + 2.0 * m));
  const double zeta_min = 1.0 / (gamma + 1.0 + std::sqrt(gamma * gamma - 1.0));

  // Sample the softer photon's fraction zeta in [zeta_min, 1/2] by inverting
  // the closed-form CDF (monotone: the integrand is non-negative on the
  // kinematic range). One uniform; ~60 bisections of cheap closed forms.
  double zeta = 0.5;
  if(zeta_min < 0.5 - 1e-12)
  {
    const double target =
        rng.next_double() * heitler_cdf_unnorm(0.5, zeta_min, gamma);
    double lo = zeta_min, hi = 0.5;
    for(int it = 0; it < 60; ++it)
    {
      const double mid = 0.5 * (lo + hi);
      (heitler_cdf_unnorm(mid, zeta_min, gamma) < target ? lo : hi) = mid;
    }
    zeta = 0.5 * (lo + hi);
  }

  // Two-body kinematics: a photon of lab energy k leaves the positron
  // direction at cos(theta) = (E_tot/p)(1 - m/k); the pair shares one
  // azimuthal plane (phi, phi + pi), so transverse momentum balances by
  // construction. Non-collinear in flight, back-to-back in the E -> 0 limit.
  const double k1 = zeta * e_tot;
  const double k2 = e_tot - k1;
  const double phi = 2.0 * std::numbers::pi * rng.next_double();
  const auto photon_cos = [&](double k) {
    return p_mom > 0.0 ? std::clamp(e_tot / p_mom * (1.0 - m / k), -1.0, 1.0)
                       : 1.0;
  };

  transport::Particle photon = p;
  photon.type = transport::ParticleType::photon;
  photon.alive = true;
  photon.collided = true;
  photon.energy = k1;
  photon.direction = rotate_direction(p.direction, photon_cos(k1), phi);
  secondaries.push(photon);
  photon.energy = k2;
  photon.direction =
      rotate_direction(p.direction, photon_cos(k2), phi + std::numbers::pi);
  secondaries.push(photon);

  // The primary dies in the event; the pushed photons carry E_kin + 2 m_e
  // c^2 — the kinetic loss plus the annihilation budget booked at emission
  // (U3). Nothing deposits locally, and the electron loop leaves by its own
  // `!p.alive` exit immediately after this call, without the at-rest
  // terminate() (no double annihilation). It used to leave through the
  // `while(p.alive)` condition instead, which is an exit that names no end
  // reason — the G4b review's finding 1, and the reason the loop now tests
  // for a dead primary rather than letting the condition do it.
  p.energy = 0.0;
  p.kill();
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
