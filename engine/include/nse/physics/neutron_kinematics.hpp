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
#include <numbers>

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

// --- Free-gas thermal target motion (Phase 8 N4, N4-D2) --------------------
// Below the free-gas threshold an elastic collision is off a MOVING target
// drawn from the material Maxwellian. Pure math (data-free); the target
// velocity is sampled by the standard constant-cross-section SVT scheme
// (MCNP/OpenMC), the CM angular table is then sampled at the RELATIVE energy
// E_rel, and the outgoing lab (energy, direction) is assembled from the two.
// Everything is carried in beta-scaled velocity units u = beta * v with
// beta = sqrt(A / (2 kT)); only y = beta * v_n = sqrt(A E / kT) and the sampled
// x = beta * V enter, so no absolute constant (neutron mass) is needed. The
// whole assembly reduces EXACTLY to the static identities at x = 0 (V_t = 0),
// asserted by test (the N3-D4 idiom).

struct FreeGasTarget
{
  double speed = 0.0; // beta-scaled target speed x = beta * V (dimensionless)
  double mu = 0.0;    // cosine between the target velocity and the neutron dir
};

// Sample (x, mu_t) from the relative-speed-weighted Maxwellian
//   P(V, mu_t) proportional to v_rel * V^2 exp(-A V^2 / (2 kT))
// by the constant-xs SVT composition-rejection scheme. y = sqrt(A E / kT) is
// the beta-scaled neutron speed. With probability alpha = 1/(1 + sqrt(pi) y/2)
// the target speed-squared is drawn from the x e^{-x^2} component
// (x^2 = -ln(r1 r2)), else from the x^2 e^{-x^2} component
// (x^2 = -ln r1 - cos^2(pi z/2) ln r2); mu_t is uniform and the pair is
// accepted with probability v_rel/(v_n + V) = sqrt(y^2 + x^2 - 2 x y mu_t) /
// (y + x). Draw order (N4-D7), per attempt: the two speed uniforms, the branch
// selector, mu_t, then the acceptance uniform — looped until acceptance.
inline FreeGasTarget sample_free_gas_target(double energy, double A, double kT,
                                            random::Rng &rng)
{
  const double y = std::sqrt(A * energy / kT);
  const double alpha = 1.0 / (1.0 + std::sqrt(std::numbers::pi) * y * 0.5);
  for(int tries = 0; tries < 1000; ++tries)
  {
    const double r1 = 1.0 - rng.next_double(); // (0, 1]
    const double r2 = 1.0 - rng.next_double();
    double x2;
    if(rng.next_double() < alpha)
      x2 = -std::log(r1 * r2);
    else
    {
      const double c = std::cos(std::numbers::pi * 0.5 * rng.next_double());
      x2 = -std::log(r1) - std::log(r2) * c * c;
    }
    const double x = std::sqrt(x2);
    const double mu = 2.0 * rng.next_double() - 1.0;
    const double vrel = std::sqrt(y * y + x2 - 2.0 * x * y * mu);
    if(rng.next_double() * (y + x) <= vrel)
      return {x, mu};
  }
  return {0.0, 1.0}; // pathological: hand back a static target (V ~ 0)
}

// Relative energy E_rel = E (v_rel/v_n)^2 = E (y^2 + x^2 - 2 x y mu_t)/y^2 —
// the target-at-rest-equivalent energy at which the elastic angular table is
// sampled (the MCNP/OpenMC convention). Reduces to E at x = 0.
inline double free_gas_relative_energy(double energy, double A, double kT,
                                       const FreeGasTarget &t)
{
  const double y2 = A * energy / kT;
  const double vrel2 = y2 + t.speed * t.speed -
                       2.0 * t.speed * std::sqrt(y2) * t.mu;
  return energy * vrel2 / y2;
}

struct FreeGasOutgoing
{
  double energy = 0.0;    // outgoing lab energy E' (MeV)
  core::Vec3 direction{}; // outgoing lab unit direction
};

// Assemble the outgoing lab (energy, direction) of a free-gas elastic
// collision. `incident` is the neutron unit direction; (x, mu_t) the sampled
// target; phi_t the target azimuth about `incident`; mu_cm the CM scattering
// cosine (from the angular table at E_rel); phi the scattering azimuth about
// the relative-velocity direction. In beta-scaled velocity units the target
// velocity is x along the (mu_t, phi_t) direction, v_cm = (y n + A x t)/(1+A),
// the neutron's CM speed (A/(1+A))|u_rel| is conserved and its direction
// rotated by (mu_cm, phi) about u_rel, and u_out = v_cm + (A/(1+A)) u_rel'.
// E_out = E (|u_out|/y)^2; reduces to neutron_elastic_energy_out / _mu_lab at
// x = 0 (V_t = 0).
inline FreeGasOutgoing
free_gas_elastic_outgoing(const core::Vec3 &incident, double energy, double A,
                          double kT, const FreeGasTarget &target, double phi_t,
                          double mu_cm, double phi)
{
  const double y = std::sqrt(A * energy / kT);
  const core::Vec3 u_n = incident * y;
  const core::Vec3 t_dir = rotate_direction(incident, target.mu, phi_t);
  const core::Vec3 u_t = t_dir * target.speed;
  const core::Vec3 u_rel = u_n - u_t;
  const double vrel = u_rel.norm();
  const core::Vec3 u_cm = (u_n + u_t * A) / (1.0 + A);
  // vrel ~ 0 (neutron co-moving with the target) leaves the CM direction
  // immaterial (the rotated term vanishes) — use `incident` so
  // rotate_direction stays well-defined.
  const core::Vec3 rel_dir = vrel > 1e-300 ? u_rel / vrel : incident;
  const core::Vec3 rel_out = rotate_direction(rel_dir, mu_cm, phi);
  const core::Vec3 u_out = u_cm + rel_out * (A / (1.0 + A) * vrel);
  const double u_out_mag = u_out.norm();
  const double e_out = energy * (u_out_mag * u_out_mag) / (y * y);
  const core::Vec3 dir = u_out_mag > 1e-300 ? u_out / u_out_mag : incident;
  return {e_out, dir};
}

} // namespace nse::physics
