#pragma once

// Attenuation: the closed-form Beer-Lambert uncollided-beam baseline
// (docs physics write-up @eq:beer, @sec:validation "Analytic transport
// limits"). This is Phase 3 — the ground truth Phase 4's Monte Carlo
// (scattering disabled) must reproduce within statistics. There is NO
// Monte Carlo here: pure functions of numbers plus a thin Material adapter.
//
// Two responsibilities, deliberately split (SRP):
//   * the *math* (mu, thickness -> T, HVL, ...) knows nothing about
//     Material or the data layer, so it is trivially testable and reusable
//     by the Phase 4 MC validation;
//   * a *Material adapter* that pulls mu(E) from a bound Material and
//     samples curves for plotting — the narrow interface the GUI consumes
//     (Interface Segregation). It never reaches into DataLibrary internals.
//
// Units follow the house convention: energy MeV, length cm, mu in 1/cm,
// transmission dimensionless.

#include "nse/data/cross_section_table.hpp" // EdgeSide
#include "nse/data/material.hpp"

#include <vector>

namespace nse::physics
{

// --- pure math: no data dependency --------------------------------------

// Uncollided transmission T = exp(-mu * x) through thickness x_cm of a
// medium with linear attenuation coefficient mu (1/cm). Requires x >= 0,
// mu >= 0; T is monotonically decreasing in x, in (0, 1] until it underflows
// to exactly 0 for large mu * x. x == 0 gives exactly 1; mu == 0 gives 1 for
// all x.
double uncollided_transmission(double mu_per_cm, double x_cm);

// Engineering thicknesses derived from a linear attenuation coefficient
// (1/cm). mu == 0 (a perfectly transparent medium) yields +inf; the caller
// displays it.
double mean_free_path(double mu_per_cm);    // 1/mu
double half_value_layer(double mu_per_cm);  // ln2/mu
double tenth_value_layer(double mu_per_cm); // ln10/mu

// --- Material adapter: the narrow interface the GUI consumes ------------

// Which total the baseline uses. Defaults to the XCOM "without coherent"
// total that Material documents as Phase 3's attenuation baseline and that
// Phase 4's scatter-disabled MC reproduces (Rayleigh, deliberately outside
// the 1% XCOM gate, is excluded). include exposes the with-coherent total
// so the GUI can overlay both curves.
enum class Coherent
{
  include,
  exclude
};

// mu(E) for a bound Material at energy E (MeV): Sigma_t in 1/cm. Propagates
// RangeError from Material for out-of-window energies — never extrapolates.
// The Material must be bound (see Material::bind).
double linear_attenuation(const data::Material &mat, double energy_MeV,
                          Coherent c = Coherent::exclude,
                          data::EdgeSide side = data::EdgeSide::above);

// Sampled curves for live plotting: the app fills ImPlot arrays from these
// x/y pairs; the engine owns the physics, the app owns the pixels.
struct Curve
{
  std::vector<double> x, y;
};

// Transmission T(x) versus thickness at fixed energy, `samples` points from
// x_min_cm to x_max_cm inclusive (linear spacing; T itself spans decades,
// so the app plots it on a log-y axis). Requires samples >= 2,
// 0 <= x_min <= x_max.
Curve transmission_vs_thickness(const data::Material &mat, double energy_MeV,
                                double x_min_cm, double x_max_cm, int samples,
                                Coherent c = Coherent::exclude);

// Linear attenuation mu(E) (1/cm) versus energy at `samples` points
// log-spaced from e_min_MeV to e_max_MeV inclusive — the classic
// attenuation curve (edges + Compton dip). Requires samples >= 2,
// 0 < e_min <= e_max, both inside the data window (else RangeError). Points
// sit on the EdgeSide::above branch at a duplicated edge energy, per the
// Phase 2 convention.
Curve attenuation_vs_energy(const data::Material &mat, double e_min_MeV,
                            double e_max_MeV, int samples,
                            Coherent c = Coherent::exclude);

} // namespace nse::physics
