#include "nse/data/spectrum_sampler.hpp"

#include "nse/data/errors.hpp"
#include "nse/data/nsdb.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace nse::data
{

namespace
{

// A piecewise-linear pdf over the outgoing grid, evaluated / integrated in
// closed form (EEDL LEP=2). All helpers work on the raw (x, p) spans of one
// distribution; `cutoff` restrictions clip the lower bound to a partial
// segment exactly.

// pdf value at x within segment [x0,x1] (linear between p0,p1).
double pdf_at(double x, double x0, double x1, double p0, double p1)
{
  const double dx = x1 - x0;
  return dx > 0.0 ? p0 + (p1 - p0) * (x - x0) / dx : p0;
}

// integral of pdf over [a,b] within segment [x0,x1] (linear pdf, trapezoid
// is exact); a,b already clamped into [x0,x1].
double seg_mass(double a, double b, double x0, double x1, double p0, double p1)
{
  const double pa = pdf_at(a, x0, x1, p0, p1);
  const double pb = pdf_at(b, x0, x1, p0, p1);
  return 0.5 * (pa + pb) * (b - a);
}

// integral of x*pdf(x) over [a,b] within segment [x0,x1] (exact for the
// piecewise-quadratic integrand).
double seg_energy(double a, double b, double x0, double x1, double p0,
                  double p1)
{
  const double dx = x1 - x0;
  const double m = dx > 0.0 ? (p1 - p0) / dx : 0.0;
  // pdf(x) = p0 + m (x - x0); ∫ x·pdf dx = p0·(b²-a²)/2
  //          + m·[ (b³-a³)/3 - x0·(b²-a²)/2 ].
  const double d2 = 0.5 * (b * b - a * a);
  const double d3 = (b * b * b - a * a * a) / 3.0;
  return p0 * d2 + m * (d3 - x0 * d2);
}

// integral of x^2*pdf(x) over [a,b] within segment [x0,x1] (exact for the
// piecewise-cubic integrand).
double seg_energy2(double a, double b, double x0, double x1, double p0,
                   double p1)
{
  const double dx = x1 - x0;
  const double m = dx > 0.0 ? (p1 - p0) / dx : 0.0;
  // pdf(x) = p0 + m (x - x0); ∫ x²·pdf dx = p0·(b³-a³)/3
  //          + m·[ (b⁴-a⁴)/4 - x0·(b³-a³)/3 ].
  const double d3 = (b * b * b - a * a * a) / 3.0;
  const double d4 = 0.25 * (b * b * b * b - a * a * a * a);
  return p0 * d3 + m * (d4 - x0 * d3);
}

} // namespace

SpectrumSampler::SpectrumSampler(const DataLibrary &lib, int z, int table_id)
    : z_(z), table_id_(table_id), e_(lib.f64(z, table_id, nsdb::comp_e)),
      offsets_(lib.u64(z, table_id, nsdb::comp_offsets)),
      eout_(lib.f64(z, table_id, nsdb::comp_eout)),
      pdf_(lib.f64(z, table_id, nsdb::comp_pdf))
{
  const std::size_t n = e_.size();
  if(n < 1)
    throw FormatError(identity() + ": spectrum has no incident grid points");
  if(offsets_.size() != n + 1)
    throw FormatError(identity() + ": offsets must have (n+1) entries");
  if(offsets_.front() != 0 || offsets_.back() != eout_.size() ||
     pdf_.size() != eout_.size())
    throw FormatError(identity() + ": ragged offsets inconsistent with data");
  norm_.resize(n);
  for(std::size_t i = 0; i < n; ++i)
  {
    if(offsets_[i] > offsets_[i + 1] || offsets_[i + 1] > eout_.size())
      throw FormatError(identity() + ": non-monotone offsets");
    // Full-support integral: renormalise by the pdf's own mass so the
    // evaluated normalisation being epsilon off 1 does not bias prob/mean.
    // -inf, not 0: an angular table's outgoing axis is a cosine with support
    // from -1, and a cutoff of 0 would count only the forward hemisphere
    // (skewing prob_below and sample_below's row blend on such tables).
    norm_[i] = dist_prob_above(i, -std::numeric_limits<double>::infinity());
    if(!(norm_[i] > 0.0))
      throw FormatError(identity() + ": distribution has non-positive norm");
  }
}

std::string SpectrumSampler::identity() const
{
  return "spectrum table (z=" + std::to_string(z_) +
         ", table=" + std::to_string(table_id_) + ")";
}

std::span<const double> SpectrumSampler::dist_eout(std::size_t i) const
{
  return eout_.subspan(offsets_[i], offsets_[i + 1] - offsets_[i]);
}
std::span<const double> SpectrumSampler::dist_pdf(std::size_t i) const
{
  return pdf_.subspan(offsets_[i], offsets_[i + 1] - offsets_[i]);
}

// Unnormalised mass above cutoff (norm_ applied by the public accessors).
double SpectrumSampler::dist_prob_above(std::size_t i, double cutoff) const
{
  const auto x = dist_eout(i);
  const auto p = dist_pdf(i);
  const std::size_t m = x.size();
  if(m < 2)
    return (m == 1 && x[0] > cutoff) ? 1.0 : 0.0; // degenerate delta
  double mass = 0.0;
  for(std::size_t s = 0; s + 1 < m; ++s)
  {
    double a = x[s], b = x[s + 1];
    if(b <= cutoff)
      continue;
    a = std::max(a, cutoff);
    mass += seg_mass(a, b, x[s], x[s + 1], p[s], p[s + 1]);
  }
  return mass;
}

double SpectrumSampler::dist_energy_above(std::size_t i, double cutoff) const
{
  const auto x = dist_eout(i);
  const auto p = dist_pdf(i);
  const std::size_t m = x.size();
  if(m < 2)
    return (m == 1 && x[0] > cutoff) ? x[0] : 0.0;
  double e = 0.0;
  for(std::size_t s = 0; s + 1 < m; ++s)
  {
    double a = x[s], b = x[s + 1];
    if(b <= cutoff)
      continue;
    a = std::max(a, cutoff);
    e += seg_energy(a, b, x[s], x[s + 1], p[s], p[s + 1]);
  }
  return e;
}

double SpectrumSampler::dist_sample_above(std::size_t i, double cutoff,
                                          random::Rng &rng) const
{
  const auto x = dist_eout(i);
  const auto p = dist_pdf(i);
  const std::size_t m = x.size();
  if(m < 2)
    return x[0];
  const double target = rng.next_double() * dist_prob_above(i, cutoff);
  double acc = 0.0;
  for(std::size_t s = 0; s + 1 < m; ++s)
  {
    const double x0 = x[s], x1 = x[s + 1];
    if(x1 <= cutoff)
      continue;
    const double a = std::max(x0, cutoff);
    const double seg = seg_mass(a, x1, x0, x1, p[s], p[s + 1]);
    if(acc + seg < target)
    {
      acc += seg;
      continue;
    }
    // Invert within [a, x1]: solve ∫_a^x pdf = target - acc, pdf linear.
    const double pa = pdf_at(a, x0, x1, p[s], p[s + 1]);
    const double slope = (x1 > x0) ? (p[s + 1] - p[s]) / (x1 - x0) : 0.0;
    const double want = target - acc;
    double d; // x - a
    if(std::abs(slope) < 1e-300)
    {
      d = pa > 0.0 ? want / pa : 0.0;
    }
    else
    {
      const double disc = std::max(0.0, pa * pa + 2.0 * slope * want);
      d = (-pa + std::sqrt(disc)) / slope;
    }
    return std::clamp(a + d, a, x1);
  }
  return x[m - 1]; // rounding guard: land on the top of support
}

// Unnormalised mass below cutoff — the mirror of dist_prob_above, clipping
// each segment's UPPER bound to the cutoff.
double SpectrumSampler::dist_prob_below(std::size_t i, double cutoff) const
{
  const auto x = dist_eout(i);
  const auto p = dist_pdf(i);
  const std::size_t m = x.size();
  if(m < 2)
    return (m == 1 && x[0] < cutoff) ? 1.0 : 0.0; // degenerate delta
  double mass = 0.0;
  for(std::size_t s = 0; s + 1 < m; ++s)
  {
    const double a = x[s];
    double b = x[s + 1];
    if(a >= cutoff)
      break;
    b = std::min(b, cutoff);
    mass += seg_mass(a, b, x[s], x[s + 1], p[s], p[s + 1]);
  }
  return mass;
}

double SpectrumSampler::dist_sample_below(std::size_t i, double cutoff,
                                          random::Rng &rng) const
{
  const auto x = dist_eout(i);
  const auto p = dist_pdf(i);
  const std::size_t m = x.size();
  if(m < 2)
    return x[0];
  const double target = rng.next_double() * dist_prob_below(i, cutoff);
  double acc = 0.0;
  for(std::size_t s = 0; s + 1 < m; ++s)
  {
    const double x0 = x[s], x1 = x[s + 1];
    if(x0 >= cutoff)
      break;
    const double b = std::min(x1, cutoff);
    const double seg = seg_mass(x0, b, x0, x1, p[s], p[s + 1]);
    if(acc + seg < target && x1 < cutoff)
    {
      acc += seg;
      continue;
    }
    // Invert within [x0, b]: solve ∫_x0^x pdf = target - acc, pdf linear.
    const double p0 = p[s];
    const double slope = (x1 > x0) ? (p[s + 1] - p[s]) / (x1 - x0) : 0.0;
    const double want = target - acc;
    double d; // x - x0
    if(std::abs(slope) < 1e-300)
    {
      d = p0 > 0.0 ? want / p0 : 0.0;
    }
    else
    {
      const double disc = std::max(0.0, p0 * p0 + 2.0 * slope * want);
      d = (-p0 + std::sqrt(disc)) / slope;
    }
    return std::clamp(x0 + d, x0, b);
  }
  return std::min(x[m - 1], cutoff); // rounding guard
}

// Unnormalised second moment below cutoff — the E5 mirror of
// dist_energy_above, clipping each segment's UPPER bound to the cutoff.
double SpectrumSampler::dist_energy2_below(std::size_t i, double cutoff) const
{
  const auto x = dist_eout(i);
  const auto p = dist_pdf(i);
  const std::size_t m = x.size();
  if(m < 2)
    return (m == 1 && x[0] < cutoff) ? x[0] * x[0] : 0.0;
  double e2 = 0.0;
  for(std::size_t s = 0; s + 1 < m; ++s)
  {
    const double a = x[s];
    double b = x[s + 1];
    if(a >= cutoff)
      break;
    b = std::min(b, cutoff);
    e2 += seg_energy2(a, b, x[s], x[s + 1], p[s], p[s + 1]);
  }
  return e2;
}

SpectrumSampler::Bracket SpectrumSampler::bracket(double energy) const
{
  const std::size_t n = e_.size();
  if(n == 1 || energy <= e_.front())
    return {0, 0, 0.0};
  if(energy >= e_.back())
    return {n - 1, n - 1, 0.0};
  const auto it = std::upper_bound(e_.begin(), e_.end(), energy);
  const std::size_t hi = static_cast<std::size_t>(it - e_.begin());
  const std::size_t lo = hi - 1;
  const double f = (std::log(energy) - std::log(e_[lo])) /
                   (std::log(e_[hi]) - std::log(e_[lo]));
  return {lo, hi, f};
}

double SpectrumSampler::prob_above(double energy, double cutoff) const
{
  const Bracket b = bracket(energy);
  const double w0 = dist_prob_above(b.lo, cutoff) / norm_[b.lo];
  if(b.lo == b.hi)
    return w0;
  const double w1 = dist_prob_above(b.hi, cutoff) / norm_[b.hi];
  return (1.0 - b.f) * w0 + b.f * w1;
}

double SpectrumSampler::energy_above(double energy, double cutoff) const
{
  const Bracket b = bracket(energy);
  const double e0 = dist_energy_above(b.lo, cutoff) / norm_[b.lo];
  if(b.lo == b.hi)
    return e0;
  const double e1 = dist_energy_above(b.hi, cutoff) / norm_[b.hi];
  return (1.0 - b.f) * e0 + b.f * e1;
}

double SpectrumSampler::sample_above(double energy, double cutoff,
                                     random::Rng &rng) const
{
  const Bracket b = bracket(energy);
  if(b.lo == b.hi)
    return dist_sample_above(b.lo, cutoff, rng);
  // Pick the bracketing distribution proportional to its above-threshold
  // mass share, so the sampled tail matches prob_above / energy_above.
  const double m0 = (1.0 - b.f) * dist_prob_above(b.lo, cutoff) / norm_[b.lo];
  const double m1 = b.f * dist_prob_above(b.hi, cutoff) / norm_[b.hi];
  const double total = m0 + m1;
  const std::size_t pick =
      (total > 0.0 && rng.next_double() * total < m1) ? b.hi : b.lo;
  return dist_sample_above(pick, cutoff, rng);
}

double SpectrumSampler::prob_below(double energy, double cutoff) const
{
  const Bracket b = bracket(energy);
  const double w0 = dist_prob_below(b.lo, cutoff) / norm_[b.lo];
  if(b.lo == b.hi)
    return w0;
  const double w1 = dist_prob_below(b.hi, cutoff) / norm_[b.hi];
  return (1.0 - b.f) * w0 + b.f * w1;
}

double SpectrumSampler::energy2_below(double energy, double cutoff) const
{
  const Bracket b = bracket(energy);
  const double e0 = dist_energy2_below(b.lo, cutoff) / norm_[b.lo];
  if(b.lo == b.hi)
    return e0;
  const double e1 = dist_energy2_below(b.hi, cutoff) / norm_[b.hi];
  return (1.0 - b.f) * e0 + b.f * e1;
}

double SpectrumSampler::sample_below(double energy, double cutoff,
                                     random::Rng &rng) const
{
  const Bracket b = bracket(energy);
  if(b.lo == b.hi)
    return dist_sample_below(b.lo, cutoff, rng);
  const double m0 = (1.0 - b.f) * dist_prob_below(b.lo, cutoff) / norm_[b.lo];
  const double m1 = b.f * dist_prob_below(b.hi, cutoff) / norm_[b.hi];
  const double total = m0 + m1;
  const std::size_t pick =
      (total > 0.0 && rng.next_double() * total < m1) ? b.hi : b.lo;
  return dist_sample_below(pick, cutoff, rng);
}

} // namespace nse::data
