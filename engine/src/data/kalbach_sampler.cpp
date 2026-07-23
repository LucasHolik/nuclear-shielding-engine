#include "nse/data/kalbach_sampler.hpp"

#include "nse/data/errors.hpp"
#include "nse/data/neutron_tables.hpp"
#include "nse/data/nsdb.hpp"

#include <algorithm>
#include <cmath>

namespace nse::data
{

namespace
{
constexpr std::uint64_t kHistogram = 1;
constexpr std::uint64_t kLinLin = 2;
} // namespace

KalbachSampler::KalbachSampler(const DataLibrary &lib, int z, int table_id)
    : z_(z), table_id_(table_id), e_(lib.f64(z, table_id, nsdb::comp_e)),
      offsets_(lib.u64(z, table_id, nsdb::comp_offsets)),
      eout_(lib.f64(z, table_id, nsdb::comp_eout)),
      pdf_(lib.f64(z, table_id, nsdb::comp_pdf)),
      kr_(lib.f64(z, table_id, neutron::comp_kalbach_r)),
      ka_(lib.f64(z, table_id, neutron::comp_kalbach_a)),
      interp_(lib.u64(z, table_id, neutron::comp_interp))
{
  const std::size_t n = e_.size();
  if(n < 1)
    throw FormatError(identity() + ": correlated table has no incident grid");
  if(offsets_.size() != n + 1 || offsets_.front() != 0 ||
     offsets_.back() != eout_.size() || pdf_.size() != eout_.size())
    throw FormatError(identity() + ": ragged offsets inconsistent with data");
  if(kr_.size() != eout_.size() || ka_.size() != eout_.size())
    throw FormatError(identity() + ": Kalbach r/a not parallel to eout");
  if(interp_.size() != n)
    throw FormatError(identity() + ": INT-code count must equal n rows");
  for(std::size_t i = 0; i < n; ++i)
  {
    if(offsets_[i] > offsets_[i + 1] || offsets_[i + 1] > eout_.size())
      throw FormatError(identity() + ": non-monotone offsets");
    if(offsets_[i] == offsets_[i + 1])
      throw FormatError(identity() + ": empty outgoing-energy row");
    if(interp_[i] != kHistogram && interp_[i] != kLinLin)
      throw FormatError(identity() + ": unsupported INT code");
  }
  const auto frame = lib.u64(z, table_id, neutron::comp_frame);
  if(frame.size() != 1 || frame[0] != neutron::frame_cm)
    throw FormatError(identity() + ": Kalbach-Mann must be centre-of-mass");
}

std::string KalbachSampler::identity() const
{
  return "neutron correlated table (z=" + std::to_string(z_) +
         ", table=" + std::to_string(table_id_) + ")";
}

std::span<const double> KalbachSampler::row_eout(std::size_t i) const
{
  return eout_.subspan(offsets_[i], offsets_[i + 1] - offsets_[i]);
}
std::span<const double> KalbachSampler::row_pdf(std::size_t i) const
{
  return pdf_.subspan(offsets_[i], offsets_[i + 1] - offsets_[i]);
}
std::span<const double> KalbachSampler::row_r(std::size_t i) const
{
  return kr_.subspan(offsets_[i], offsets_[i + 1] - offsets_[i]);
}
std::span<const double> KalbachSampler::row_a(std::size_t i) const
{
  return ka_.subspan(offsets_[i], offsets_[i + 1] - offsets_[i]);
}

double KalbachSampler::row_sample_eout(std::size_t i, random::Rng &rng) const
{
  const auto x = row_eout(i);
  const auto p = row_pdf(i);
  const std::size_t m = x.size();
  if(m == 1)
    return x[0];
  const bool hist = interp_[i] == kHistogram;
  double total = 0.0;
  for(std::size_t s = 0; s + 1 < m; ++s)
  {
    const double dx = x[s + 1] - x[s];
    total += hist ? p[s] * dx : 0.5 * (p[s] + p[s + 1]) * dx;
  }
  const double target = rng.next_double() * total;
  double acc = 0.0;
  for(std::size_t s = 0; s + 1 < m; ++s)
  {
    const double x0 = x[s], x1 = x[s + 1], dx = x1 - x0;
    const double seg = hist ? p[s] * dx : 0.5 * (p[s] + p[s + 1]) * dx;
    if(acc + seg < target && s + 2 < m)
    {
      acc += seg;
      continue;
    }
    const double want = target - acc;
    if(hist)
    {
      const double d = p[s] > 0.0 ? want / p[s] : 0.0;
      return std::clamp(x0 + d, x0, x1);
    }
    const double slope = dx > 0.0 ? (p[s + 1] - p[s]) / dx : 0.0;
    double d;
    if(std::abs(slope) < 1e-300)
      d = p[s] > 0.0 ? want / p[s] : 0.0;
    else
    {
      const double disc = std::max(0.0, p[s] * p[s] + 2.0 * slope * want);
      d = (-p[s] + std::sqrt(disc)) / slope;
    }
    return std::clamp(x0 + d, x0, x1);
  }
  return x[m - 1];
}

double KalbachSampler::sample_mu(double a, double r, random::Rng &rng)
{
  // Isotropic limit: a -> 0 leaves the kernel flat.
  if(!(a > 1e-8))
    return 2.0 * rng.next_double() - 1.0;
  double mu;
  if(rng.next_double() > r)
  {
    // cosh(a mu) branch: sinh(a mu) = (2 xi - 1) sinh(a).
    const double t = (2.0 * rng.next_double() - 1.0) * std::sinh(a);
    mu = std::asinh(t) / a;
  }
  else
  {
    // Precompound e^{a mu} branch.
    const double xi = rng.next_double();
    mu = std::log(xi * std::exp(a) + (1.0 - xi) * std::exp(-a)) / a;
  }
  return mu < -1.0 ? -1.0 : (mu > 1.0 ? 1.0 : mu);
}

KalbachSampler::Sample KalbachSampler::sample(double energy,
                                              random::Rng &rng) const
{
  double f = 0.0;
  const std::size_t n = e_.size();
  std::size_t row;
  if(n == 1 || energy <= e_.front())
    row = 0;
  else if(energy >= e_.back())
    row = n - 1;
  else
  {
    const std::size_t hi = static_cast<std::size_t>(
        std::upper_bound(e_.begin(), e_.end(), energy) - e_.begin());
    const std::size_t lo = hi - 1;
    const double denom = std::log(e_[hi]) - std::log(e_[lo]);
    f = denom > 0.0 ? (std::log(energy) - std::log(e_[lo])) / denom : 0.0;
    row = rng.next_double() < f ? hi : lo;
  }

  const double e_out = row_sample_eout(row, rng);
  // Interpolate (r, a) at the sampled outgoing energy within the row.
  const auto x = row_eout(row);
  const auto rr = row_r(row);
  const auto aa = row_a(row);
  double r_val, a_val;
  if(x.size() == 1 || e_out <= x.front())
  {
    r_val = rr.front();
    a_val = aa.front();
  }
  else if(e_out >= x.back())
  {
    r_val = rr.back();
    a_val = aa.back();
  }
  else
  {
    const std::size_t hi = static_cast<std::size_t>(
        std::upper_bound(x.begin(), x.end(), e_out) - x.begin());
    const std::size_t lo = hi - 1;
    const double t = (x[hi] > x[lo]) ? (e_out - x[lo]) / (x[hi] - x[lo]) : 0.0;
    r_val = std::fma(t, rr[hi] - rr[lo], rr[lo]);
    a_val = std::fma(t, aa[hi] - aa[lo], aa[lo]);
  }
  r_val = std::clamp(r_val, 0.0, 1.0);
  return {e_out, sample_mu(a_val, r_val, rng)};
}

} // namespace nse::data
