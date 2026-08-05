#include "nse/data/tabulated_ae_sampler.hpp"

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
constexpr std::uint64_t kDiscrete = 0;
} // namespace

TabulatedAESampler::TabulatedAESampler(const DataLibrary &lib, int z,
                                       int table_id)
    : z_(z), table_id_(table_id), e_(lib.f64(z, table_id, nsdb::comp_e)),
      offsets_(lib.u64(z, table_id, nsdb::comp_offsets)),
      eout_(lib.f64(z, table_id, nsdb::comp_eout)),
      pdf_(lib.f64(z, table_id, nsdb::comp_pdf)),
      interp_(lib.u64(z, table_id, neutron::comp_interp)),
      mu_off_(lib.u64(z, table_id, neutron::comp_mu_offsets)),
      mu_(lib.f64(z, table_id, neutron::comp_mu)),
      mu_pdf_(lib.f64(z, table_id, neutron::comp_mu_pdf)),
      mu_kind_(lib.u64(z, table_id, neutron::comp_mu_kind))
{
  const std::size_t n = e_.size();
  if(n < 1)
    throw FormatError(identity() + ": tabulated_ae has no incident grid");
  if(offsets_.size() != n + 1 || offsets_.front() != 0 ||
     offsets_.back() != eout_.size() || pdf_.size() != eout_.size())
    throw FormatError(identity() + ": first-level offsets inconsistent");
  if(interp_.size() != n)
    throw FormatError(identity() + ": INT-code count must equal n rows");
  const std::size_t n_out = eout_.size();
  if(mu_off_.size() != n_out + 1 || mu_off_.front() != 0 ||
     mu_off_.back() != mu_.size() || mu_pdf_.size() != mu_.size() ||
     mu_kind_.size() != n_out)
    throw FormatError(identity() + ": second-level mu offsets inconsistent");
  for(std::size_t i = 0; i < n; ++i)
  {
    if(offsets_[i] >= offsets_[i + 1])
      throw FormatError(identity() + ": empty outgoing-energy row");
    if(interp_[i] != kHistogram && interp_[i] != kLinLin)
      throw FormatError(identity() + ": unsupported energy INT code");
  }
  for(std::size_t j = 0; j < n_out; ++j)
    if(mu_off_[j] >= mu_off_[j + 1])
      throw FormatError(identity() + ": empty mu row");
  const auto frame = lib.u64(z, table_id, neutron::comp_frame);
  if(frame.size() != 1)
    throw FormatError(identity() + ": frame must be a scalar");
  frame_cm_ = frame[0] == neutron::frame_cm;
}

std::string TabulatedAESampler::identity() const
{
  return "neutron tabulated_ae (z=" + std::to_string(z_) +
         ", table=" + std::to_string(table_id_) + ")";
}

std::span<const double> TabulatedAESampler::row_eout(std::size_t i) const
{
  return eout_.subspan(offsets_[i], offsets_[i + 1] - offsets_[i]);
}
std::span<const double> TabulatedAESampler::row_pdf(std::size_t i) const
{
  return pdf_.subspan(offsets_[i], offsets_[i + 1] - offsets_[i]);
}

double TabulatedAESampler::row_sample_eout(std::size_t i, random::Rng &rng,
                                           std::size_t &global_point) const
{
  const auto x = row_eout(i);
  const auto p = row_pdf(i);
  const std::size_t m = x.size();
  if(m == 1)
  {
    global_point = offsets_[i];
    return x[0];
  }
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
    double d;
    if(hist)
      d = p[s] > 0.0 ? want / p[s] : 0.0;
    else
    {
      const double slope = dx > 0.0 ? (p[s + 1] - p[s]) / dx : 0.0;
      if(std::abs(slope) < 1e-300)
        d = p[s] > 0.0 ? want / p[s] : 0.0;
      else
      {
        const double disc = std::max(0.0, p[s] * p[s] + 2.0 * slope * want);
        d = (-p[s] + std::sqrt(disc)) / slope;
      }
    }
    const double e_out = std::clamp(x0 + d, x0, x1);
    // The mu law is that of the nearer bracketing outgoing point
    // (deterministic, no extra draw): round the fractional position within the
    // segment.
    const double frac = dx > 0.0 ? (e_out - x0) / dx : 0.0;
    global_point = offsets_[i] + s + (frac >= 0.5 ? 1 : 0);
    if(global_point >= offsets_[i + 1])
      global_point = offsets_[i + 1] - 1;
    return e_out;
  }
  global_point = offsets_[i + 1] - 1;
  return x[m - 1];
}

double TabulatedAESampler::sample_mu_at(std::size_t gp, random::Rng &rng) const
{
  const std::size_t a = mu_off_[gp], b = mu_off_[gp + 1];
  const std::span<const double> mu = mu_.subspan(a, b - a);
  const std::span<const double> p = mu_pdf_.subspan(a, b - a);
  const std::size_t m = mu.size();
  if(m == 1)
    return std::clamp(mu[0], -1.0, 1.0);

  if(mu_kind_[gp] == kDiscrete)
  {
    // Discrete cosines: component 17 holds the (equiprobable-style)
    // probabilities. Sample the index as a pmf.
    double total = 0.0;
    for(double w : p)
      total += w;
    const double target = rng.next_double() * total;
    double acc = 0.0;
    for(std::size_t k = 0; k < m; ++k)
    {
      acc += p[k];
      if(acc >= target)
        return std::clamp(mu[k], -1.0, 1.0);
    }
    return std::clamp(mu[m - 1], -1.0, 1.0);
  }

  // Tabulated mu pdf (INT code stored per point in mu_kind_).
  const bool hist = mu_kind_[gp] == kHistogram;
  double total = 0.0;
  for(std::size_t s = 0; s + 1 < m; ++s)
  {
    const double dx = mu[s + 1] - mu[s];
    total += hist ? p[s] * dx : 0.5 * (p[s] + p[s + 1]) * dx;
  }
  const double target = rng.next_double() * total;
  double acc = 0.0;
  for(std::size_t s = 0; s + 1 < m; ++s)
  {
    const double x0 = mu[s], x1 = mu[s + 1], dx = x1 - x0;
    const double seg = hist ? p[s] * dx : 0.5 * (p[s] + p[s + 1]) * dx;
    if(acc + seg < target && s + 2 < m)
    {
      acc += seg;
      continue;
    }
    const double want = target - acc;
    double d;
    if(hist)
      d = p[s] > 0.0 ? want / p[s] : 0.0;
    else
    {
      const double slope = dx > 0.0 ? (p[s + 1] - p[s]) / dx : 0.0;
      if(std::abs(slope) < 1e-300)
        d = p[s] > 0.0 ? want / p[s] : 0.0;
      else
      {
        const double disc = std::max(0.0, p[s] * p[s] + 2.0 * slope * want);
        d = (-p[s] + std::sqrt(disc)) / slope;
      }
    }
    return std::clamp(x0 + d, -1.0, 1.0);
  }
  return std::clamp(mu[m - 1], -1.0, 1.0);
}

TabulatedAESampler::Sample TabulatedAESampler::sample(double energy,
                                                      random::Rng &rng) const
{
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
    const double f =
        denom > 0.0 ? (std::log(energy) - std::log(e_[lo])) / denom : 0.0;
    row = rng.next_double() < f ? hi : lo;
  }
  std::size_t gp = 0;
  const double e_out = row_sample_eout(row, rng, gp);
  return {e_out, sample_mu_at(gp, rng)};
}

} // namespace nse::data
