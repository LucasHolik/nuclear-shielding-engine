#pragma once

// Neutron elastic kinematics: pure, data-free sampling math (Phase 8 N2, the
// kinematics.hpp idiom). Unit-testable in isolation — no Material, no
// DataLibrary, only numbers. The elastic-scatter Process layers the
// data-driven CM angular sampler (NeutronAngularTable) on top of these.
//
// Convention: `A` is the ratio of target mass to neutron mass (the evaluated
// AWR — the kinematics input the pipeline carries per nuclide, never
// re-derived from atomic weights, D4). The target is STATIC at N2 (free-gas
// thermal motion is N4); collisions are two-body elastic and Newtonian, which
// matches the evaluations' convention below ~20 MeV. Angles are given as
// cosines; `mu_cm` is the scattering cosine in the centre-of-mass frame (the
// frame the evaluated elastic angular data is tabulated in, asserted by the
// data format), `mu_lab` the corresponding laboratory cosine.
//
// The identities (docs eq:elastic):
//   E'/E   = (1 + A^2 + 2 A mu_cm) / (1 + A)^2
//   mu_lab = (1 + A mu_cm) / sqrt(1 + A^2 + 2 A mu_cm)
// The outgoing lab energy spans [alpha E, E] with alpha = ((A-1)/(A+1))^2 at
// the backscatter corner mu_cm = -1 (E' = alpha E) and the forward corner
// mu_cm = +1 (E' = E).

#include "nse/core/vec3.hpp"
#include "nse/physics/kinematics.hpp"

#include <cmath>

namespace nse::physics
{

// Maximum fractional energy a neutron can lose in one elastic scatter is
// (1 - alpha); alpha(A) = ((A-1)/(A+1))^2. alpha -> 0 for hydrogen (A = 1: a
// neutron can lose all its energy) and -> 1 for heavy nuclei (little loss per
// collision). A must be >= 1 (a neutron scattering off a lighter free nucleus
// does not occur for the bound-nucleon targets here).
inline double neutron_elastic_alpha(double A)
{
  const double r = (A - 1.0) / (A + 1.0);
  return r * r;
}

// Outgoing lab energy E' (MeV) of a neutron of incident energy E (MeV)
// elastically scattered off a static target of mass ratio A through CM cosine
// mu_cm in [-1, 1]:
//   E' = E (1 + A^2 + 2 A mu_cm) / (1 + A)^2.
inline double neutron_elastic_energy_out(double energy, double A, double mu_cm)
{
  const double num = 1.0 + A * A + 2.0 * A * mu_cm;
  const double den = (1.0 + A) * (1.0 + A);
  return energy * num / den;
}

// Laboratory scattering cosine for a CM cosine mu_cm off a static target of
// mass ratio A:
//   mu_lab = (1 + A mu_cm) / sqrt(1 + A^2 + 2 A mu_cm).
// The denominator is >= |1 - A| > 0 for A >= 1 and mu_cm in [-1, 1], so this
// is finite; clamped to [-1, 1] against rounding at the corners.
inline double neutron_elastic_mu_lab(double A, double mu_cm)
{
  const double s = 1.0 + A * A + 2.0 * A * mu_cm;
  // The single degenerate point: A == 1 and mu_cm == -1 (hydrogen head-on),
  // where E' -> 0 and the lab direction is undefined (0/0). The neutron is
  // stopped, so its outgoing direction is immaterial; return 0 (the limit of
  // the sqrt-form for A == 1), keeping the function finite everywhere.
  if(s <= 1e-300)
    return 0.0;
  const double mu = (1.0 + A * mu_cm) / std::sqrt(s);
  return mu < -1.0 ? -1.0 : (mu > 1.0 ? 1.0 : mu);
}

// Rotate `direction` by the lab scattering angle (cosine mu_lab) and azimuth
// phi (radians) — the elastic direction update. A thin wrapper over the
// shared rotation helper, kept here so the elastic Process reads as one unit.
inline core::Vec3 neutron_elastic_scatter_direction(const core::Vec3 &direction,
                                                    double mu_lab, double phi)
{
  return rotate_direction(direction, mu_lab, phi);
}

} // namespace nse::physics
