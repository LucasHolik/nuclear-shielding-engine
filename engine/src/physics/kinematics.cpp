#include "nse/physics/kinematics.hpp"

#include "nse/core/constants.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace nse::physics
{

using core::kElectronMassMeV;
using core::kHcKeVAngstrom;

double momentum_transfer(double energy_MeV, double cos_theta)
{
  // sin(theta/2) = sqrt((1 - cos theta)/2); clamp the tiny negative that
  // rounding can produce at cos_theta = 1.
  const double s2 = std::max(0.0, 0.5 * (1.0 - cos_theta));
  const double sin_half = std::sqrt(s2);
  const double energy_keV = energy_MeV * 1000.0;
  return (energy_keV / kHcKeVAngstrom) * sin_half;
}

double compton_scattered_energy(double energy_MeV, double cos_theta)
{
  const double alpha = energy_MeV / kElectronMassMeV;
  return energy_MeV / (1.0 + alpha * (1.0 - cos_theta));
}

double moller_recoil_cos(double kinetic_T_MeV, double delta_W_MeV)
{
  constexpr double two_m = 2.0 * kElectronMassMeV;
  if(!(kinetic_T_MeV > 0.0) || !(delta_W_MeV > 0.0))
    return 0.0;
  const double c2 = (delta_W_MeV / kinetic_T_MeV) * (kinetic_T_MeV + two_m) /
                    (delta_W_MeV + two_m);
  return std::sqrt(std::clamp(c2, 0.0, 1.0));
}

double klein_nishina_dsigma_dcos(double energy_MeV, double cos_theta)
{
  const double eps =
      compton_scattered_energy(energy_MeV, cos_theta) / energy_MeV;
  const double sin2 = (1.0 - cos_theta) * (1.0 + cos_theta); // sin^2 theta
  return eps * eps * (eps + 1.0 / eps - sin2);
}

ScatterSample sample_kn_kahn(double energy_MeV, random::Rng &rng)
{
  // Kahn's rejection method (Lux & Koblinger). x = E/E' in [1, 1+2a];
  // both branch acceptance functions peak at exactly 1, so the method is
  // exact and needs no external majorant.
  const double alpha = energy_MeV / kElectronMassMeV;
  const double a2 = 2.0 * alpha;
  const double branch1 = (1.0 + a2) / (9.0 + a2);
  int trials = 0;
  while(true)
  {
    ++trials;
    const double r1 = rng.next_double();
    if(r1 <= branch1)
    {
      // Branch 1: x uniform in [1, 1+2a], accept with 4(1/x - 1/x^2).
      const double x = 1.0 + a2 * rng.next_double();
      const double inv = 1.0 / x;
      if(rng.next_double() <= 4.0 * (inv - inv * inv))
      {
        const double cos_theta = 1.0 - (x - 1.0) / alpha;
        return {cos_theta, trials};
      }
    }
    else
    {
      // Branch 2: x ~ 1/x on [1, 1+2a], accept with (cos^2 + 1/x)/2.
      const double x = (1.0 + a2) / (1.0 + a2 * rng.next_double());
      const double cos_theta = 1.0 - (x - 1.0) / alpha;
      if(rng.next_double() <= 0.5 * (cos_theta * cos_theta + 1.0 / x))
      {
        return {cos_theta, trials};
      }
    }
  }
}

ScatterSample sample_kn_koblinger(double energy_MeV, random::Rng &rng)
{
  // Direct inversion of the exact KN cumulative in eps = E'/E. The density
  // dsigma/deps ∝ eps + a/eps + b/eps^2 + c has closed-form antiderivative
  //   G(eps) = eps^2/2 + a ln eps - b/eps + c eps,
  // strictly increasing (the density is >= 1 > 0), so G is inverted by
  // bisection — no rejection (trials == 1).
  const double alpha = energy_MeV / kElectronMassMeV;
  const double eps0 = 1.0 / (1.0 + 2.0 * alpha);
  const double a = 1.0 - 2.0 / alpha - 2.0 / (alpha * alpha);
  const double b = 1.0 / (alpha * alpha);
  const double c = 2.0 / alpha + 1.0 / (alpha * alpha);
  const auto G = [&](double e) {
    return 0.5 * e * e + a * std::log(e) - b / e + c * e;
  };
  const double g0 = G(eps0);
  const double target = g0 + rng.next_double() * (G(1.0) - g0);
  double lo = eps0, hi = 1.0;
  for(int i = 0; i < 60; ++i)
  {
    const double mid = 0.5 * (lo + hi);
    if(G(mid) < target)
      lo = mid;
    else
      hi = mid;
  }
  const double eps = 0.5 * (lo + hi);
  // x = 1/eps = E/E'; cos theta = 1 - (x - 1)/alpha.
  const double cos_theta = 1.0 - (1.0 / eps - 1.0) / alpha;
  return {cos_theta, 1};
}

double sample_klein_nishina(double energy_MeV, random::Rng &rng)
{
  if(energy_MeV < kKahnKoblingerCrossoverMeV)
    return sample_kn_kahn(energy_MeV, rng).cos_theta;
  return sample_kn_koblinger(energy_MeV, rng).cos_theta;
}

core::Vec3 rotate_direction(const core::Vec3 &dir, double cos_theta, double phi)
{
  const double sin_theta =
      std::sqrt(std::max(0.0, (1.0 - cos_theta) * (1.0 + cos_theta)));
  const double cos_phi = std::cos(phi);
  const double sin_phi = std::sin(phi);
  const double ux = dir.x, uy = dir.y, uz = dir.z;

  core::Vec3 out;
  const double perp2 = 1.0 - uz * uz;
  if(perp2 > 1e-12)
  {
    // General case: build the scattered vector in the frame with `dir`
    // as the polar axis (standard rotation).
    const double perp = std::sqrt(perp2);
    out.x =
        ux * cos_theta + sin_theta * (ux * uz * cos_phi - uy * sin_phi) / perp;
    out.y =
        uy * cos_theta + sin_theta * (uy * uz * cos_phi + ux * sin_phi) / perp;
    out.z = uz * cos_theta - sin_theta * perp * cos_phi;
  }
  else
  {
    // dir is (near) +/-z: the transverse frame is the x-y axes directly.
    const double sign = (uz >= 0.0) ? 1.0 : -1.0;
    out.x = sin_theta * cos_phi;
    out.y = sin_theta * sin_phi;
    out.z = sign * cos_theta;
  }
  return out.normalised();
}

} // namespace nse::physics
