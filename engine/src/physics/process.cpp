#include "nse/physics/process.hpp"

#include "nse/physics/kinematics.hpp"

#include <cmath>
#include <numbers>

namespace nse::physics {

Process::~Process() = default;

int Process::sample_struck_element(const data::Material& mat, double energy,
                                   random::Rng& rng) const {
    // Walk the cumulative per-element macroscopic shares of this process.
    const auto& elements = mat.elements();
    if (elements.size() == 1) return elements.front();
    double total = 0.0;
    for (int z : elements) total += mat.element_sigma_macro(kind(), z, energy);
    double u = rng.next_double() * total;
    for (int z : elements) {
        u -= mat.element_sigma_macro(kind(), z, energy);
        if (u <= 0.0) return z;
    }
    return elements.back();  // rounding guard
}

SampleResult ComptonProcess::sample(transport::Particle& p,
                                    const data::Material& mat, random::Rng& rng,
                                    transport::ParticleStack&) const {
    const double energy = p.energy;
    const int z = sample_struck_element(mat, energy, rng);

    // Binding-suppression majorant: S is monotone increasing in x, and x is
    // maximised at backscatter (cos theta = -1), so S(x) <= S(x_max) over the
    // whole angular range — a tight, exact rejection bound.
    const double x_max = momentum_transfer(energy, -1.0);
    const double s_max = mat.scattering_function(z, x_max);

    double cos_theta;
    while (true) {
        cos_theta = sample_klein_nishina(energy, rng);
        const double x = momentum_transfer(energy, cos_theta);
        const double s = mat.scattering_function(z, x);
        if (rng.next_double() * s_max <= s) break;  // accept with S/S_max
    }

    const double e_prime = compton_scattered_energy(energy, cos_theta);
    const double phi = 2.0 * std::numbers::pi * rng.next_double();
    p.direction = rotate_direction(p.direction, cos_theta, phi);
    p.energy = e_prime;
    // Recoil-electron energy deposited locally (kerma).
    return {energy - e_prime, /*survived=*/true};
}

SampleResult RayleighProcess::sample(transport::Particle& p,
                                     const data::Material& mat,
                                     random::Rng& rng,
                                     transport::ParticleStack&) const {
    const double energy = p.energy;
    const int z = sample_struck_element(mat, energy, rng);

    // Rejection against (1 + cos^2) * F(x,Z)^2. Majorant: (1+cos^2) <= 2 and
    // F(x)^2 <= F(0)^2 = Z^2 (F is monotone decreasing, peaks forward). So
    // sample cos theta uniformly and accept with (1+cos^2)F^2 / (2 Z^2).
    const double f0 = mat.form_factor(z, 0.0);  // = Z
    const double majorant = 2.0 * f0 * f0;

    double cos_theta;
    while (true) {
        cos_theta = 2.0 * rng.next_double() - 1.0;
        const double x = momentum_transfer(energy, cos_theta);
        const double f = mat.form_factor(z, x);
        const double pdf = (1.0 + cos_theta * cos_theta) * f * f;
        if (rng.next_double() * majorant <= pdf) break;
    }

    const double phi = 2.0 * std::numbers::pi * rng.next_double();
    p.direction = rotate_direction(p.direction, cos_theta, phi);
    // Coherent: no energy change, no deposit.
    return {0.0, /*survived=*/true};
}

SampleResult PhotoelectricProcess::sample(transport::Particle& p,
                                          const data::Material&, random::Rng&,
                                          transport::ParticleStack&) const {
    // Absorb: deposit the whole energy locally (kerma), kill the photon.
    const double deposited = p.energy;
    p.energy = 0.0;
    return {deposited, /*survived=*/false};
}

SampleResult PairProductionProcess::sample(transport::Particle& p,
                                           const data::Material&, random::Rng&,
                                           transport::ParticleStack&) const {
    // Absorb: deposit all energy locally (charged pair + annihilation
    // photons, all kerma in Phase 4; D5), kill the photon.
    const double deposited = p.energy;
    p.energy = 0.0;
    return {deposited, /*survived=*/false};
}

}  // namespace nse::physics
