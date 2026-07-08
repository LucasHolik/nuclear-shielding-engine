#pragma once

// Kinematics: pure, data-free sampling math for photon scattering (plan
// sections 2, 4). Unit-testable in isolation — no Material, no DataLibrary,
// only numbers and an Rng. The processes (compton, rayleigh) layer the
// data-driven binding factors on top of these.
//
// Everything here honours @eq:compton-kin and @eq:kn from the write-up and
// is validated by chi-square against the analytic distributions (V1).

#include "nse/core/vec3.hpp"
#include "nse/random/rng.hpp"

namespace nse::physics {

// --- momentum transfer ---------------------------------------------------

// Momentum transfer x in inverse angstroms for a photon of energy E (MeV)
// scattered through polar angle theta (given as cos theta):
//   x = (E/hc) * sin(theta/2),   sin(theta/2) = sqrt((1 - cos theta)/2).
// E is converted to keV so that with hc in keV.angstrom, x comes out in the
// data's inverse-angstrom convention (plan section 4).
double momentum_transfer(double energy_MeV, double cos_theta);

// --- Compton energy kinematics (@eq:compton-kin) -------------------------

// Scattered photon energy E' (MeV) after Compton scatter through cos theta:
//   E' = E / (1 + (E/m_e c^2)(1 - cos theta)).
double compton_scattered_energy(double energy_MeV, double cos_theta);

// --- Klein-Nishina angular sampling (@eq:kn) -----------------------------

// Crossover between the two exact KN samplers (D2): Kahn's rejection method
// below, Koblinger's direct method above. 3 m_e c^2 ~ 1.533 MeV — Kahn's
// efficiency is high at low E and degrades with energy, Koblinger's direct
// inversion has no rejection at all, so it wins above.
inline constexpr double kKahnKoblingerCrossoverMeV = 3.0 * 0.51099895;

struct ScatterSample {
    double cos_theta;  // sampled polar cosine
    int trials;        // sampling attempts (1 for a rejection-free draw)
};

// Kahn's rejection method: exact at any energy, efficient at low E.
ScatterSample sample_kn_kahn(double energy_MeV, random::Rng& rng);

// Koblinger's direct method: samples E'/E by inverting the exact KN
// cumulative (closed-form antiderivative, monotone -> bisection). No
// rejection, so trials == 1 always; efficiency-independent of energy.
ScatterSample sample_kn_koblinger(double energy_MeV, random::Rng& rng);

// Dispatch to Kahn below the crossover, Koblinger above. Returns cos theta.
double sample_klein_nishina(double energy_MeV, random::Rng& rng);

// Unnormalised Klein-Nishina angular density in cos theta,
//   dsigma/d(cos theta) proportional to eps^2 (eps + 1/eps - sin^2 theta),
// eps = E'/E. The shape the V1 chi-square test integrates per bin.
double klein_nishina_dsigma_dcos(double energy_MeV, double cos_theta);

// --- direction rotation --------------------------------------------------

// Rotate the unit direction `dir` by polar scattering angle (cos theta) and
// azimuth phi (radians) about itself, returning the new unit direction. The
// standard rotation with a pole-safe branch near dir.z = +/-1.
core::Vec3 rotate_direction(const core::Vec3& dir, double cos_theta,
                            double phi);

}  // namespace nse::physics
