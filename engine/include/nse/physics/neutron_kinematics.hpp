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
#include "nse/random/rng.hpp"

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

// --- Two-body / continuum outgoing kinematics (Phase 8 N3, N3-D4) ----------
// The general non-elastic outgoing (energy, lab cosine) of a neutron. Newtonian
// (matching the evaluations at <= 20 MeV); the target is static (free-gas
// motion is N4). Both a discrete level (Q < 0, outgoing CM energy derived from
// Q + AWR) and a continuum reaction (outgoing CM energy sampled from the stored
// law) reduce to ONE lab boost of a centre-of-mass (E_cm, mu_cm) pair, so the
// elastic identities above are its Q = 0 special case (asserted by test).

struct NeutronOutgoing
{
  double energy = 0.0; // outgoing lab energy E' (MeV)
  double mu_lab = 0.0; // outgoing laboratory cosine
};

// Outgoing neutron energy in the CENTRE-OF-MASS frame for a two-body reaction
// A(n, n')B with reaction Q (MeV), incident lab energy E (MeV), mass ratio A:
//   E_cm = (A/(1+A)) * ( (A/(1+A)) E + Q ).
// Q = 0 gives the elastic E_cm = (A/(1+A))^2 E. At the reaction threshold
// E_cm -> 0 (E = -Q (1+A)/A); a level channel's xs threshold guarantees
// E_cm >= 0 for any energy that can reach here. Clamped at 0 against rounding.
inline double neutron_level_energy_cm(double energy, double A, double Q)
{
  const double f = A / (1.0 + A);
  const double e_cm = f * (f * energy + Q);
  return e_cm > 0.0 ? e_cm : 0.0;
}

// Boost a sampled/derived centre-of-mass outgoing pair (E_cm, mu_cm) to the
// laboratory, given the incident lab energy E and mass ratio A. The recoil of
// the centre of mass contributes (1/2)V_cm^2 = E/(1+A)^2:
//   E_lab  = E/(1+A)^2 + E_cm + 2 mu_cm sqrt( E/(1+A)^2 * E_cm )
//   mu_lab = ( sqrt(E)/(1+A) + sqrt(E_cm) mu_cm ) / sqrt(E_lab).
// With E_cm = neutron_level_energy_cm(E, A, 0) and any mu_cm this reproduces
// the elastic identities exactly. E_lab -> 0 (a stopped neutron at the
// backscatter corner) leaves mu_lab undefined; return 0 there (direction is
// immaterial for a stopped neutron), keeping the result finite.
inline NeutronOutgoing neutron_cm_to_lab(double energy, double A, double e_cm,
                                         double mu_cm)
{
  const double vcm2_half = energy / ((1.0 + A) * (1.0 + A)); // (1/2) V_cm^2
  const double cross = 2.0 * mu_cm * std::sqrt(vcm2_half * e_cm);
  double e_lab = vcm2_half + e_cm + cross;
  if(e_lab < 0.0)
    e_lab = 0.0;
  if(e_lab <= 1e-300)
    return {0.0, 0.0};
  const double mu =
      (std::sqrt(vcm2_half) + std::sqrt(e_cm) * mu_cm) / std::sqrt(e_lab);
  return {e_lab, mu < -1.0 ? -1.0 : (mu > 1.0 ? 1.0 : mu)};
}

// Convenience: the full discrete-level outgoing (energy, lab cosine) from a CM
// cosine mu_cm — E_cm from Q, then the lab boost.
inline NeutronOutgoing neutron_level_outgoing(double energy, double A, double Q,
                                              double mu_cm)
{
  return neutron_cm_to_lab(energy, A,
                           neutron_level_energy_cm(energy, A, Q), mu_cm);
}

// Evaporation (ENDF LAW=9) outgoing energy: p(E') proportional to
// E' exp(-E'/theta) on 0 <= E' <= E_in - U (the restriction energy U, MeV).
// theta (MeV) is the tabulated nuclear temperature at the incident energy; the
// caller looks it up from the reaction's stored theta(E) pair table. Sampled
// closed-form by the standard two-uniform scheme: -theta (ln u1 + ln u2) is a
// Gamma(2, theta) draw with exactly the E' exp(-E'/theta) shape, rejected until
// it falls under the restriction (the restriction rarely bites — theta is
// small next to E_in - U). Requires theta > 0 and E_in - U > 0 (the reaction
// threshold guarantees the latter); a degenerate window returns 0.
inline double sample_evaporation_energy(double theta, double u_restrict,
                                        double energy_in, random::Rng &rng)
{
  const double e_max = energy_in - u_restrict;
  if(!(theta > 0.0) || !(e_max > 0.0))
    return 0.0;
  for(int tries = 0; tries < 1000; ++tries)
  {
    const double u1 = 1.0 - rng.next_double(); // (0, 1]
    const double u2 = 1.0 - rng.next_double();
    const double e = -theta * (std::log(u1) + std::log(u2));
    if(e <= e_max)
      return e;
  }
  return e_max; // pathological theta >> e_max: hand back the ceiling
}

} // namespace nse::physics
