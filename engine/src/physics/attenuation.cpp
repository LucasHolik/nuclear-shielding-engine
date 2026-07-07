#include "nse/physics/attenuation.hpp"

#include "nse/data/errors.hpp"

#include <cmath>
#include <limits>
#include <stdexcept>

namespace nse::physics {

namespace {

// mu(E) selecting the with/without-coherent total on the bound Material.
double material_mu(const data::Material& mat, double energy_MeV, Coherent c,
                   data::EdgeSide side) {
    return c == Coherent::include
               ? mat.sigma_macro_total(energy_MeV, side)
               : mat.sigma_macro_total_without_coherent(energy_MeV, side);
}

}  // namespace

double uncollided_transmission(double mu_per_cm, double x_cm) {
    // exp(-mu x): with mu == 0 or x == 0 the exponent is +-0.0, and IEEE
    // std::exp(+-0.0) is exactly 1.0, so the degenerate cases are bit-exact.
    return std::exp(-mu_per_cm * x_cm);
}

double mean_free_path(double mu_per_cm) {
    return mu_per_cm > 0.0 ? 1.0 / mu_per_cm
                           : std::numeric_limits<double>::infinity();
}

double half_value_layer(double mu_per_cm) {
    return mu_per_cm > 0.0 ? std::log(2.0) / mu_per_cm
                           : std::numeric_limits<double>::infinity();
}

double tenth_value_layer(double mu_per_cm) {
    return mu_per_cm > 0.0 ? std::log(10.0) / mu_per_cm
                           : std::numeric_limits<double>::infinity();
}

double linear_attenuation(const data::Material& mat, double energy_MeV,
                          Coherent c, data::EdgeSide side) {
    return material_mu(mat, energy_MeV, c, side);
}

Curve transmission_vs_thickness(const data::Material& mat, double energy_MeV,
                                double x_min_cm, double x_max_cm, int samples,
                                Coherent c) {
    if (samples < 2) {
        throw std::invalid_argument(
            "transmission_vs_thickness: samples must be >= 2");
    }
    if (!(x_min_cm >= 0.0) || x_max_cm < x_min_cm) {
        throw std::invalid_argument(
            "transmission_vs_thickness: require 0 <= x_min <= x_max");
    }

    // One mu lookup (energy is fixed); the sweep is pure math over x.
    const double mu = material_mu(mat, energy_MeV, c, data::EdgeSide::above);

    Curve curve;
    curve.x.reserve(static_cast<std::size_t>(samples));
    curve.y.reserve(static_cast<std::size_t>(samples));
    const double step = (x_max_cm - x_min_cm) / (samples - 1);
    for (int i = 0; i < samples; ++i) {
        // Land the last point exactly on x_max (avoids float drift at the
        // endpoint the caller reads back for the max-thickness readout).
        const double x =
            i == samples - 1 ? x_max_cm : x_min_cm + step * i;
        curve.x.push_back(x);
        curve.y.push_back(uncollided_transmission(mu, x));
    }
    return curve;
}

Curve attenuation_vs_energy(const data::Material& mat, double e_min_MeV,
                            double e_max_MeV, int samples, Coherent c) {
    if (samples < 2) {
        throw std::invalid_argument(
            "attenuation_vs_energy: samples must be >= 2");
    }
    if (!(e_min_MeV > 0.0) || e_max_MeV < e_min_MeV) {
        throw std::invalid_argument(
            "attenuation_vs_energy: require 0 < e_min <= e_max");
    }

    Curve curve;
    curve.x.reserve(static_cast<std::size_t>(samples));
    curve.y.reserve(static_cast<std::size_t>(samples));
    // Log-spaced energies: attenuation curves span decades in E.
    const double log_lo = std::log(e_min_MeV);
    const double log_hi = std::log(e_max_MeV);
    const double step = (log_hi - log_lo) / (samples - 1);
    for (int i = 0; i < samples; ++i) {
        // Pin the endpoints exactly (exp(log(x)) is not a perfect round
        // trip); the caller reads them back for readouts/markers.
        double e;
        if (i == 0) {
            e = e_min_MeV;
        } else if (i == samples - 1) {
            e = e_max_MeV;
        } else {
            e = std::exp(log_lo + step * i);
        }
        curve.x.push_back(e);
        curve.y.push_back(
            material_mu(mat, e, c, data::EdgeSide::above));
    }
    return curve;
}

}  // namespace nse::physics
