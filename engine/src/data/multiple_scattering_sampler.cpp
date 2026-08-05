#include "nse/data/multiple_scattering_sampler.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>
#include <string>

namespace nse::data
{

namespace
{

// A reconstruction cell is trusted while the clamped-away negative area is at
// most this fraction of the continuous mass (1 - p0). Above it the truncated
// series is ringing and the shape/backward-tail are unusable, so the sampler
// switches to the small-angle fallback. Calibrated against a direct
// compound-Poisson reference for screened-Rutherford laws: the transition from
// a faithful reconstruction to a spurious backward tail is sharp, so the exact
// threshold in [0.02, 0.2] is not sensitive.
constexpr double kReliableClampFrac = 0.05;

// Legendre polynomials P_0..P_n at x, filled into `p` (size n+1), by the
// Bonnet recurrence. Stable on [-1, 1].
void legendre_all(double x, int n, std::vector<double> &p)
{
  p[0] = 1.0;
  if(n >= 1)
    p[1] = x;
  for(int l = 1; l < n; ++l)
    p[l + 1] = ((2 * l + 1) * x * p[l] - l * p[l - 1]) / (l + 1);
}

double log_interp(const std::vector<double> &ln_x, const std::vector<double> &y,
                  std::size_t lo, std::size_t hi, double ln_q)
{
  if(hi == lo)
    return y[lo];
  const double f = (ln_q - ln_x[lo]) / (ln_x[hi] - ln_x[lo]);
  return y[lo] + f * (y[hi] - y[lo]);
}

} // namespace

// Single-scatter Legendre moments (see header).
//
// NUMERICS (E4 rewrite): the E3 closed form accumulated G_l from
// antiderivative DIFFERENCES, then downstream derived the momentum-transfer
// moments 1 - G_l. For EEDL's high-energy elastic needles (pdf ~ 1e12 over
// mu-widths ~ 1e-9) the difference form carries an absolute error ~ 1e-4 in
// G_l — catastrophically larger than the true 1 - G_1 ~ 1e-5, which
// collapsed to 0 (Sigma_tr thousands of times too small at the >= 10 MeV
// rows, and the log-log gap interpolation dragged the whole 0.256-10 MeV
// hole down with it). The rewrite integrates the momentum-transfer moments
//   q_l = int (1 - P_l(mu)) f(mu) dmu  >= 0
// DIRECTLY as a sum of positive terms and returns g_l = mass - q_l, so
// 1 - G_l is recoverable downstream at full relative precision. 1 - P_l is
// evaluated by the exact Bonnet transform
//   (l+1) d_{l+1} = (2l+1) (t + mu d_l) - l d_{l-1},   d_l = 1 - P_l,
//   t = 1 - mu,
// which is stable for the tiny t the needle lives at. Each tabulated
// segment is subdivided uniformly in theta = acos(mu) so P_L never
// oscillates more than ~ pi/4 per piece, then integrated with 8-point
// Gauss-Legendre — exact for the low-order laws the unit tests pin (the
// l = 1 transport moment is a quadratic integrand, machine-exact), and
// ~ 1e-12 relative for the oscillatory high-l tail. The pdf mass (g_0) is
// the exact trapezoid (f is piecewise linear).
std::vector<double> MultipleScatteringSampler::single_scatter_moments(
    const std::vector<double> &mu, const std::vector<double> &pdf, int L)
{
  static constexpr double kNode[8] = {-0.9602898564975363, -0.7966664774136267,
                                      -0.5255324099163290, -0.1834346424956498,
                                      0.1834346424956498,  0.5255324099163290,
                                      0.7966664774136267,  0.9602898564975363};
  static constexpr double kWeight[8] = {0.1012285362903763, 0.2223810344533745,
                                        0.3137066458778873, 0.3626837833783620,
                                        0.3626837833783620, 0.3137066458778873,
                                        0.2223810344533745, 0.1012285362903763};

  std::vector<double> g(L + 1, 0.0);
  std::vector<double> q(L + 1, 0.0);
  std::vector<double> d(L + 1);
  const double h_theta =
      std::numbers::pi / (4.0 * static_cast<double>(std::max(L, 1)));
  double mass = 0.0;

  for(std::size_t s = 0; s + 1 < mu.size(); ++s)
  {
    const double a = mu[s], b = mu[s + 1];
    if(!(b > a))
      continue;
    const double c1 = (pdf[s + 1] - pdf[s]) / (b - a); // f(mu) = c0 + c1 mu
    const double c0 = pdf[s] - c1 * a;
    mass += 0.5 * (pdf[s] + pdf[s + 1]) * (b - a); // exact for linear f

    const double th_a = std::acos(std::clamp(a, -1.0, 1.0)); // th_a >= th_b
    const double th_b = std::acos(std::clamp(b, -1.0, 1.0));
    const int pieces =
        std::max(1, static_cast<int>(std::ceil((th_a - th_b) / h_theta)));
    for(int k = 0; k < pieces; ++k)
    {
      const double t0 = th_a + (th_b - th_a) * k / pieces;
      const double t1 = th_a + (th_b - th_a) * (k + 1) / pieces;
      const double m0 = std::cos(t0), m1 = std::cos(t1); // m0 <= m1
      const double half = 0.5 * (m1 - m0);
      const double mid = 0.5 * (m0 + m1);
      if(!(half > 0.0))
        continue;
      for(int j = 0; j < 8; ++j)
      {
        const double x = mid + half * kNode[j];
        const double w = half * kWeight[j] * (c0 + c1 * x);
        const double t = 1.0 - x;
        d[0] = 0.0;
        if(L >= 1)
          d[1] = t;
        for(int l = 1; l < L; ++l)
          d[l + 1] = ((2 * l + 1) * (t + x * d[l]) - l * d[l - 1]) / (l + 1);
        for(int l = 1; l <= L; ++l)
          q[l] += w * d[l];
      }
    }
  }
  g[0] = mass;
  for(int l = 1; l <= L; ++l)
    g[l] = mass - q[l];
  return g;
}

MultipleScatteringSampler::MultipleScatteringSampler(
    std::vector<double> energies, const std::vector<std::vector<double>> &mu,
    const std::vector<std::vector<double>> &pdf, std::vector<double> sigma_el,
    MsConfig cfg)
    : cfg_(cfg), e_(std::move(energies)), sigma_el_(std::move(sigma_el))
{
  const std::size_t n = e_.size();
  if(n < 1 || mu.size() != n || pdf.size() != n || sigma_el_.size() != n)
    throw std::invalid_argument(
        "MultipleScatteringSampler: energy/mu/pdf/sigma_el size mismatch");
  std::vector<std::vector<double>> moments(n);
  for(std::size_t i = 0; i < n; ++i)
  {
    if(mu[i].size() < 2 || mu[i].size() != pdf[i].size())
      throw std::invalid_argument(
          "MultipleScatteringSampler: bad angular distribution shape");
    moments[i] = single_scatter_moments(mu[i], pdf[i], cfg_.legendre_terms);
  }
  build_from_moments(std::move(moments));
}

MultipleScatteringSampler::MultipleScatteringSampler(
    std::vector<double> energies, std::vector<std::vector<double>> moments,
    std::vector<double> sigma_el, MsConfig cfg)
    : cfg_(cfg), e_(std::move(energies)), sigma_el_(std::move(sigma_el))
{
  if(e_.size() < 1 || moments.size() != e_.size() ||
     sigma_el_.size() != e_.size())
    throw std::invalid_argument(
        "MultipleScatteringSampler: energy/moments/sigma_el size mismatch");
  build_from_moments(std::move(moments));
}

void MultipleScatteringSampler::build_from_moments(
    std::vector<std::vector<double>> moments)
{
  const std::size_t n = e_.size();
  if(cfg_.legendre_terms < 1 || cfg_.mu_bins < 3 || cfg_.path_bins < 2 ||
     !(cfg_.s_min > 0.0) || !(cfg_.s_max > cfg_.s_min))
    throw std::invalid_argument("MultipleScatteringSampler: invalid MsConfig");
  const int L = cfg_.legendre_terms;
  for(std::size_t i = 0; i < n; ++i)
  {
    if(i + 1 < n && !(e_[i + 1] > e_[i]))
      throw std::invalid_argument(
          "MultipleScatteringSampler: energies must strictly ascend");
    if(!(sigma_el_[i] > 0.0))
      throw std::invalid_argument(
          "MultipleScatteringSampler: sigma_el must be positive");
    if(static_cast<int>(moments[i].size()) < L + 1)
      throw std::invalid_argument(
          "MultipleScatteringSampler: too few Legendre moments");
    const double m0 = moments[i][0];
    if(!(m0 > 0.0))
      throw std::invalid_argument(
          "MultipleScatteringSampler: angular pdf has non-positive mass");
    for(int l = 0; l <= L; ++l)
      moments[i][l] /= m0; // renormalise so G_0 = 1
  }

  const std::size_t nmu = static_cast<std::size_t>(cfg_.mu_bins);
  const std::size_t ns = static_cast<std::size_t>(cfg_.path_bins);

  ln_e_.resize(n);
  for(std::size_t i = 0; i < n; ++i)
    ln_e_[i] = std::log(e_[i]);

  // Reconstruction mu grid: clustered near mu = +1 (where forward-peaked laws
  // put their mass) while still spanning to -1 for the backscatter tail.
  // Endpoints land exactly on -1 and +1.
  mu_grid_.resize(nmu);
  for(std::size_t k = 0; k < nmu; ++k)
  {
    const double t = static_cast<double>(k) / static_cast<double>(nmu - 1);
    mu_grid_[k] = 1.0 - 2.0 * std::pow(1.0 - t, 1.7);
  }
  mu_grid_.front() = -1.0;
  mu_grid_.back() = 1.0;

  // s (elastic-collision count) grid: log-spaced over [s_min, s_max].
  ln_s_.resize(ns);
  const double ls0 = std::log(cfg_.s_min), ls1 = std::log(cfg_.s_max);
  for(std::size_t j = 0; j < ns; ++j)
    ln_s_[j] = ls0 + (ls1 - ls0) * static_cast<double>(j) /
                         static_cast<double>(ns - 1);

  stride_s_ = nmu;
  stride_e_ = ns * nmu;
  cdf_.assign(n * stride_e_, 0.0);
  reliable_.assign(n * ns, 1);
  g1_.resize(n);

  // Precompute P_l(mu_k) once (shared across energies and s).
  std::vector<std::vector<double>> pk(nmu, std::vector<double>(L + 1));
  for(std::size_t k = 0; k < nmu; ++k)
    legendre_all(mu_grid_[k], L, pk[k]);

  std::vector<double> a_l(L + 1);
  for(std::size_t i = 0; i < n; ++i)
  {
    const std::vector<double> &g = moments[i]; // already G_0 = 1
    g1_[i] = g[1];

    for(std::size_t j = 0; j < ns; ++j)
    {
      const double s = std::exp(ln_s_[j]);
      // Split the compound-Poisson mixture: with probability p0 = exp(-s) the
      // step had ZERO elastic collisions (mu = 1 exactly), else the deflection
      // is drawn from the CONTINUOUS >= 1-collision part, whose Legendre
      // coefficients are B_l = A_l(s) - p0 (>= 0, B_0 = 1 - p0). Peeling the
      // delta off keeps the truncated-Legendre reconstruction smooth and
      // ring-free even when p0 is large (the naive series is a delta at mu = 1
      // there and reconstructs terribly).
      const double p0 = std::exp(-s);
      for(int l = 0; l <= L; ++l)
        a_l[l] = std::exp(-s * (1.0 - g[l])) - p0;
      double *cdf = &cdf_[i * stride_e_ + j * stride_s_];
      double prev_mu = mu_grid_[0], prev_f = 0.0, acc = 0.0;
      for(std::size_t k = 0; k < nmu; ++k)
      {
        double f = 0.0;
        for(int l = 0; l <= L; ++l)
          f += (2 * l + 1) * 0.5 * a_l[l] * pk[k][l];
        f = std::max(f, 0.0);
        if(k > 0)
          acc += 0.5 * (prev_f + f) * (mu_grid_[k] - prev_mu); // trapezoid
        cdf[k] = acc;
        prev_mu = mu_grid_[k];
        prev_f = f;
      }
      // Convergence gate: the raw truncated series integrates to a_0 = 1 - p0
      // exactly (higher-l terms integrate to 0), so `acc` (the integral of the
      // CLAMPED series) exceeds 1 - p0 by exactly the negative area the
      // max(.,0) clamp removed. A large excess means the L-term series was
      // truncated mid-tail and rings: the reconstructed shape (and its backward
      // tail) is untrustworthy. Flag the cell so the sampler uses the
      // small-angle fallback there. 1 - p0 -> 0 as s -> 0 (pure no-collision
      // delta); guard it, and treat a vanishing continuous mass as reliable
      // (nothing to draw but mu = 1).
      const double cont_mass = 1.0 - p0;
      const double clamp_excess =
          cont_mass > 0.0 ? (acc - cont_mass) / cont_mass : 0.0;
      reliable_[i * ns + j] = (clamp_excess <= kReliableClampFrac) ? 1 : 0;

      // Scale the continuous CDF to its mass (1 - p0) and add the no-collision
      // delta as a jump to 1.0 at the top grid point (mu = 1).
      if(acc > 0.0)
        for(std::size_t k = 0; k < nmu; ++k)
          cdf[k] *= (1.0 - p0) / acc;
      else
        for(std::size_t k = 0; k < nmu; ++k)
          cdf[k] = 0.0;
      cdf[nmu - 1] = 1.0;
    }
  }
}

MultipleScatteringSampler::Bracket
MultipleScatteringSampler::bracket_energy(double energy) const
{
  const std::size_t n = e_.size();
  if(n == 1 || energy <= e_.front())
    return {0, 0, 0.0};
  if(energy >= e_.back())
    return {n - 1, n - 1, 0.0};
  const auto it = std::upper_bound(e_.begin(), e_.end(), energy);
  const std::size_t hi = static_cast<std::size_t>(it - e_.begin());
  const std::size_t lo = hi - 1;
  const double f = (std::log(energy) - ln_e_[lo]) / (ln_e_[hi] - ln_e_[lo]);
  return {lo, hi, f};
}

void MultipleScatteringSampler::accumulate_cdf(std::size_t i, double s,
                                               double weight,
                                               std::vector<double> &out) const
{
  const std::size_t nmu = mu_grid_.size();
  const double ln_s =
      std::log(std::clamp(s, std::exp(ln_s_.front()), std::exp(ln_s_.back())));
  // Bracket s in the log grid.
  std::size_t hj = 1;
  while(hj + 1 < ln_s_.size() && ln_s_[hj] < ln_s)
    ++hj;
  const std::size_t lj = hj - 1;
  double fs = (ln_s_[hj] > ln_s_[lj])
                  ? (ln_s - ln_s_[lj]) / (ln_s_[hj] - ln_s_[lj])
                  : 0.0;
  fs = std::clamp(fs, 0.0, 1.0);
  const double *clo = &cdf_[i * stride_e_ + lj * stride_s_];
  const double *chi = &cdf_[i * stride_e_ + hj * stride_s_];
  for(std::size_t k = 0; k < nmu; ++k)
    out[k] += weight * ((1.0 - fs) * clo[k] + fs * chi[k]);
}

bool MultipleScatteringSampler::reliable_at(std::size_t i, double s) const
{
  const std::size_t ns = ln_s_.size();
  const double ln_s =
      std::log(std::clamp(s, std::exp(ln_s_.front()), std::exp(ln_s_.back())));
  std::size_t hj = 1;
  while(hj + 1 < ns && ln_s_[hj] < ln_s)
    ++hj;
  const std::size_t lj = hj - 1;
  // Conservative: trust the draw only if BOTH bracketing cells converged.
  return reliable_[i * ns + lj] && reliable_[i * ns + hj];
}

double MultipleScatteringSampler::sample_deflection_cos(double energy,
                                                        double path_length,
                                                        random::Rng &rng) const
{
  if(!(path_length > 0.0))
    return 1.0;
  const Bracket be = bracket_energy(energy);

  // Small-s / very-forward-peaked corner: the truncated-Legendre reconstruction
  // rings there (see reliable_). The true net deflection is a narrow forward
  // peak whose <1 - cos> we know exactly from the moments and whose backscatter
  // is negligible, so draw a Rayleigh small-angle deflection with that exact
  // mean instead of the untrustworthy CDF. Exactly one uniform is drawn, as on
  // the CDF path, so the RNG stream is unchanged.
  const bool ok =
      reliable_at(be.lo, path_length * sigma_el_[be.lo]) &&
      (be.hi == be.lo || reliable_at(be.hi, path_length * sigma_el_[be.hi]));
  if(!ok)
  {
    const double omc = mean_one_minus_cos(energy, path_length); // exact <1-cos>
    const double theta0 = std::sqrt(std::max(omc, 0.0));        // <1-cos> = θ0²
    const double u = 1.0 - rng.next_double();                   // (0, 1]
    const double theta = theta0 * std::sqrt(-2.0 * std::log(u));
    return std::clamp(std::cos(theta), -1.0, 1.0);
  }

  static thread_local std::vector<double> cdf;
  cdf.assign(mu_grid_.size(), 0.0);
  accumulate_cdf(be.lo, path_length * sigma_el_[be.lo], 1.0 - be.f, cdf);
  if(be.hi != be.lo)
    accumulate_cdf(be.hi, path_length * sigma_el_[be.hi], be.f, cdf);

  // Inverse-CDF draw over the mu grid (cdf is monotone, ends at ~1).
  const double u = rng.next_double();
  const auto it = std::lower_bound(cdf.begin(), cdf.end(), u);
  std::size_t k = static_cast<std::size_t>(it - cdf.begin());
  if(k == 0)
    return mu_grid_.front();
  if(k >= cdf.size())
    return mu_grid_.back();
  const double c0 = cdf[k - 1], c1 = cdf[k];
  const double t = (c1 > c0) ? (u - c0) / (c1 - c0) : 0.0;
  return std::clamp(mu_grid_[k - 1] + t * (mu_grid_[k] - mu_grid_[k - 1]), -1.0,
                    1.0);
}

double MultipleScatteringSampler::mean_one_minus_cos(double energy,
                                                     double path_length) const
{
  if(!(path_length > 0.0))
    return 0.0;
  const Bracket be = bracket_energy(energy);
  const double sig =
      log_interp(ln_e_, sigma_el_, be.lo, be.hi,
                 std::log(std::clamp(energy, e_.front(), e_.back())));
  const double g1 =
      log_interp(ln_e_, g1_, be.lo, be.hi,
                 std::log(std::clamp(energy, e_.front(), e_.back())));
  const double s = path_length * sig;
  return 1.0 - std::exp(-s * (1.0 - g1));
}

double MultipleScatteringSampler::sigma_transport(double energy) const
{
  const Bracket be = bracket_energy(energy);
  const double ln_q = std::log(std::clamp(energy, e_.front(), e_.back()));
  const double sig = log_interp(ln_e_, sigma_el_, be.lo, be.hi, ln_q);
  const double g1 = log_interp(ln_e_, g1_, be.lo, be.hi, ln_q);
  return sig * (1.0 - g1);
}

} // namespace nse::data
