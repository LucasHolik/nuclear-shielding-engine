#pragma once

// MultipleScatteringSampler (Phase 7 E3) — a flat, cold-built sampler for the
// net polar deflection an electron/positron accumulates over one
// condensed-history step from the thousands of tiny elastic Coulomb scatters
// within it. The E3 sibling of E2's SpectrumSampler: both are built once at
// bind time and answer a narrow runtime query with flat lookups + one
// inverse-CDF draw (U4), never running their reconstruction machinery on the
// hot path. They are SEPARATE classes (SRP): the spectrum sampler restricts an
// energy pdf at a threshold; this one convolves an angular law over a path
// length. What they share is the on-disk ragged encoding, not a base class.
//
// Physics (Goudsmit-Saunderson; D-E3-1/D-E3-2). The elastic scatters along a
// step are a compound-Poisson process: the number of scatters over a path of
// `s` elastic mean free paths is Poisson(s), each drawing a single-scatter
// cosine from f(mu). The exact net-deflection distribution then has the closed
// Legendre form
//     F(mu; s) = sum_l (2l+1)/2 * A_l(s) * P_l(mu),
//     A_l(s)  = exp(-s * (1 - G_l)),   G_l = int P_l(mu) f(mu) dmu  (G_0 = 1),
// which is reconstructed COLD onto a (energy x path x mu) CDF table at build
// time; runtime is a bilinear CDF blend + inverse draw. Limits the tests pin:
//   * s -> 0  : A_l -> 1  =>  F -> delta(mu - 1)      (no deflection);
//   * s -> inf: A_l -> 0 (l>=1) => F -> 1/2 (isotropic);
//   * small s : <1 - cos> = 1 - A_1(s) -> s (1 - G_1) = path * Sigma_tr,
//               the transport-cross-section identity (self-consistency gate).
//
// The internal Legendre-reconstruction scheme is the recorded resolution of
// the D-E3-2 open question; the SEAM (sample_deflection_cos) is fixed so the
// scheme can be swapped without touching the ElectronLoop. Highland/Gaussian
// (D-E3-1) is a separate small model living in Material, not here.
//
// Lifetime: this object owns its tables (built by copying moments out of the
// caller's per-energy angular law), so unlike CrossSectionTable it does NOT
// view the DataLibrary mapping and outlives nothing in particular.

#include "nse/random/rng.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace nse::data
{

// Cold-build resolution knobs. Defaults are the E3/E4 shipped values; tests
// shrink them for speed. `legendre_terms` is L in the series above (the
// large-angle tail — backscatter — needs enough terms for peaked laws);
// `mu_bins` the reconstruction/CDF resolution; the path grid is log-spaced in
// elastic-collision count s over [s_min, s_max], which must bracket the s a
// boundary-/f_max-capped step can reach.
//
// The last two knobs are BIND-TIME POLICIES consumed by
// Material::build_scattering, not by this sampler (they shape the moment
// tables the Material hands over):
//   * max_grid_ratio (E4, D-E4-1): the Material fills the elastic angular
//     union energy grid until adjacent energies stay within this ratio,
//     interpolating the per-element moments log-log in (1 - G_l) across the
//     inserted points. EEDL tabulates the angular laws on a sparse grid with
//     a 0.256 -> 10 MeV hole; interpolating moments linearly across it
//     over-predicts <1 - cos> mid-gap by 2-4x (the E3 low-Z backscatter
//     residual). <= 1 disables densification (tests; synthetic grids).
//   * mu_cut (E4, D-E4-2, mixed / class-II elastic): single-scatter cosines
//     below mu_cut become DISCRETE hard elastic events (HardElasticProcess);
//     the sampler condenses only the soft cone [mu_cut, 1], built from
//     cone-restricted, renormalised moments. Restricting the cone removes
//     the forward needle that needs hundreds of Legendre terms, so the
//     small-s reconstruction converges by construction. -1 (the default)
//     disables the split: pure GS over the full sphere, the E3 A/B mode.
struct MsConfig
{
  int legendre_terms = 64;
  int mu_bins = 256;
  int path_bins = 48;
  double s_min = 1e-3;
  double s_max = 1e3;
  double max_grid_ratio = 1.25;
  double mu_cut = -1.0;
};

class MultipleScatteringSampler
{
public:
  // Build from a material's COMBINED single-scatter elastic law, tabulated on
  // `energies` (MeV, strictly ascending). `mu[i]` / `pdf[i]` are the angular
  // pdf f(mu|E_i) over mu = cos(theta) in [-1, 1] (ascending mu, same sizes,
  // >= 2 points, integrating to a positive mass — it is renormalised here).
  // `sigma_el[i]` is the macroscopic TOTAL elastic cross section [1/cm] at
  // E_i, used to turn a geometric path length into an expected elastic-
  // collision count. Throws std::invalid_argument on shape violations.
  MultipleScatteringSampler(std::vector<double> energies,
                            const std::vector<std::vector<double>> &mu,
                            const std::vector<std::vector<double>> &pdf,
                            std::vector<double> sigma_el, MsConfig cfg = {});

  // Build directly from precomputed single-scatter Legendre moments — the
  // path a bound Material takes, since the moments of a mixture of elastic
  // laws are the elastic-xs-weighted sum of the per-element moments (linear,
  // exact, no mu-grid resampling). `moments[i]` holds G_0..G_L at E_i with L =
  // cfg.legendre_terms (renormalised here so G_0 = 1). Same energies/sigma_el
  // contract as above.
  MultipleScatteringSampler(std::vector<double> energies,
                            std::vector<std::vector<double>> moments,
                            std::vector<double> sigma_el, MsConfig cfg = {});

  // Single-scatter Legendre moments G_0..G_L of one piecewise-linear angular
  // law (mu ascending in [-1, 1], pdf same size, >= 2 points), NOT normalised
  // (G_0 is the pdf mass). Exact closed-form per segment (Bonnet
  // antiderivatives). The reusable "Legendre moments" operation Material calls
  // per element before the mixture-rule sum.
  static std::vector<double>
  single_scatter_moments(const std::vector<double> &mu,
                         const std::vector<double> &pdf, int L);

  // cos(theta_net) after travelling `path_length` cm at `energy` MeV. Energy
  // is clamped to the tabulated grid; path_length <= 0 returns 1.0 exactly
  // (no deflection). Draws exactly one uniform from `rng`.
  double sample_deflection_cos(double energy, double path_length,
                               random::Rng &rng) const;

  // Mean <1 - cos theta_net> over the step (exact from the moments, no table):
  // the bind-time self-consistency hook. Equals path_length * Sigma_tr(E) in
  // the short-step limit. path_length <= 0 -> 0.
  double mean_one_minus_cos(double energy, double path_length) const;

  // Macroscopic elastic transport cross section Sigma_tr(E) = Sigma_el(E) *
  // (1 - G_1(E)) [1/cm] at a tabulated energy (log-interpolated). The
  // transport mean free path is its reciprocal; the stepper's s_max cap and
  // Material's lambda_tr query read this.
  double sigma_transport(double energy) const;

  double e_min() const { return e_.front(); }
  double e_max() const { return e_.back(); }
  std::size_t energies() const { return e_.size(); }
  const MsConfig &config() const { return cfg_; }

private:
  // Energy bracket [lo, hi] with log-E fraction f (0 at lo, 1 at hi).
  struct Bracket
  {
    std::size_t lo, hi;
    double f;
  };
  Bracket bracket_energy(double energy) const;
  // Shared cold build: reconstruct the (energy x s x mu) CDF table from the
  // per-energy moments (renormalised so G_0 = 1). Both public constructors
  // funnel here after validating shapes.
  void build_from_moments(std::vector<std::vector<double>> moments);
  // Blend the s-column CDFs of energy row `i` at collision count s into `out`
  // (weights add to the caller's running total). Returns the blended CDF via
  // out[k] += weight * CDF.
  void accumulate_cdf(std::size_t i, double s, double weight,
                      std::vector<double> &out) const;
  // Is the truncated-Legendre reconstruction trustworthy for energy row `i` at
  // collision count s? False in the small-s / very-forward-peaked corner where
  // the L-term series has not converged and rings (see reliable_ below); there
  // the caller uses the small-angle fallback instead of the CDF.
  bool reliable_at(std::size_t i, double s) const;

  MsConfig cfg_;
  std::vector<double> e_, ln_e_; // incident energy grid, MeV
  std::vector<double> sigma_el_; // macroscopic total elastic, 1/cm
  std::vector<double> g1_;       // single-scatter first moment G_1 per E
  std::vector<double> mu_grid_;  // shared reconstruction/CDF mu grid
  std::vector<double> ln_s_;     // log of the s (collision-count) grid
  // cdf_[(i * path_bins + j) * mu_bins + k]: CDF over mu_grid_ for energy i,
  // collision count s_grid[j]. Monotone 0..1 in k.
  std::vector<double> cdf_;
  // Per (energy i, s_grid[j]) flag: was the reconstruction well-converged?
  // A very forward-peaked single-scatter law has Legendre moments out to
  // l ~ 1/sqrt(screening) (hundreds), so at small s the L-term A_l series is
  // truncated mid-tail and the reconstruction develops large negative lobes
  // that, once clamped to zero, leave spurious backward mass. Cells where the
  // clamped-away area is a non-negligible fraction of the continuous mass are
  // marked unreliable; sample_deflection_cos falls back to a Rayleigh
  // small-angle draw with the EXACT <1 - cos> there (the true distribution is a
  // narrow forward peak with negligible backscatter). Layout matches cdf_'s
  // (i, j) plane: reliable_[i * path_bins + j].
  std::vector<std::uint8_t> reliable_;
  std::size_t stride_e_ = 0, stride_s_ = 0;
};

} // namespace nse::data
