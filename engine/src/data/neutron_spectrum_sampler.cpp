#include "nse/data/neutron_spectrum_sampler.hpp"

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

NeutronSpectrumSampler::NeutronSpectrumSampler(const DataLibrary &lib, int z,
                                               int table_id)
    : z_(z), table_id_(table_id), e_(lib.f64(z, table_id, nsdb::comp_e)),
      offsets_(lib.u64(z, table_id, nsdb::comp_offsets)),
      eout_(lib.f64(z, table_id, nsdb::comp_eout)),
      pdf_(lib.f64(z, table_id, nsdb::comp_pdf)),
      interp_(lib.u64(z, table_id, neutron::comp_interp))
{
  const std::size_t n = e_.size();
  if(n < 1)
    throw FormatError(identity() + ": spectrum table has no incident grid");
  if(offsets_.size() != n + 1 || offsets_.front() != 0 ||
     offsets_.back() != eout_.size() || pdf_.size() != eout_.size())
    throw FormatError(identity() + ": ragged offsets inconsistent with data");
  if(interp_.size() != n)
    throw FormatError(identity() + ": INT-code count must equal n rows");
  for(std::size_t i = 0; i < n; ++i)
  {
    if(offsets_[i] > offsets_[i + 1] || offsets_[i + 1] > eout_.size())
      throw FormatError(identity() + ": non-monotone offsets");
    if(offsets_[i] == offsets_[i + 1])
      throw FormatError(identity() + ": empty outgoing-energy row");
    if(interp_[i] != kHistogram && interp_[i] != kLinLin)
      throw FormatError(identity() + ": unsupported INT code " +
                        std::to_string(interp_[i]) + " (only 1, 2)");
  }
  const auto frame = lib.u64(z, table_id, neutron::comp_frame);
  if(frame.size() != 1)
    throw FormatError(identity() + ": frame must be a scalar");
  frame_cm_ = frame[0] == neutron::frame_cm;
  // The discrete-line count vector is optional (neutron energy laws omit it).
  if(lib.has(z, table_id, neutron::comp_n_discrete))
  {
    n_disc_ = lib.u64(z, table_id, neutron::comp_n_discrete);
    if(n_disc_.size() != n)
      throw FormatError(identity() + ": n_discrete count must equal n rows");
  }
}

std::string NeutronSpectrumSampler::identity() const
{
  return "neutron spectrum table (z=" + std::to_string(z_) +
         ", table=" + std::to_string(table_id_) + ")";
}

std::span<const double> NeutronSpectrumSampler::row_eout(std::size_t i) const
{
  return eout_.subspan(offsets_[i], offsets_[i + 1] - offsets_[i]);
}
std::span<const double> NeutronSpectrumSampler::row_pdf(std::size_t i) const
{
  return pdf_.subspan(offsets_[i], offsets_[i + 1] - offsets_[i]);
}
std::size_t NeutronSpectrumSampler::n_discrete(std::size_t i) const
{
  return n_disc_.empty() ? 0 : static_cast<std::size_t>(n_disc_[i]);
}

double NeutronSpectrumSampler::row_mass(std::size_t i) const
{
  const auto x = row_eout(i);
  const auto p = row_pdf(i);
  const std::size_t nd = std::min(n_discrete(i), x.size());
  const bool hist = interp_[i] == kHistogram;
  double mass = 0.0;
  for(std::size_t k = 0; k < nd; ++k)
    mass += p[k]; // line probabilities (dimensionless)
  for(std::size_t s = nd; s + 1 < x.size(); ++s)
  {
    const double dx = x[s + 1] - x[s];
    mass += hist ? p[s] * dx : 0.5 * (p[s] + p[s + 1]) * dx;
  }
  return mass;
}

double NeutronSpectrumSampler::row_mean(std::size_t i) const
{
  const auto x = row_eout(i);
  const auto p = row_pdf(i);
  const std::size_t nd = std::min(n_discrete(i), x.size());
  const bool hist = interp_[i] == kHistogram;
  double mass = 0.0, first = 0.0;
  for(std::size_t k = 0; k < nd; ++k)
  {
    mass += p[k];
    first += p[k] * x[k];
  }
  for(std::size_t s = nd; s + 1 < x.size(); ++s)
  {
    const double x0 = x[s], x1 = x[s + 1], dx = x1 - x0;
    if(hist)
    {
      const double m = p[s] * dx;
      mass += m;
      first += p[s] * 0.5 * (x1 * x1 - x0 * x0);
    }
    else
    {
      // Linear pdf p(x) = p0 + slope (x - x0): integrate x p(x) over [x0, x1].
      const double p0 = p[s], p1 = p[s + 1];
      mass += 0.5 * (p0 + p1) * dx;
      first += dx * (x0 * (2.0 * p0 + p1) + x1 * (p0 + 2.0 * p1)) / 6.0;
    }
  }
  return mass > 0.0 ? first / mass : 0.0;
}

double NeutronSpectrumSampler::row_sample(std::size_t i, random::Rng &rng) const
{
  const auto x = row_eout(i);
  const auto p = row_pdf(i);
  const std::size_t m = x.size();
  if(m == 1)
    return x[0];
  const std::size_t nd = std::min(n_discrete(i), m);
  const bool hist = interp_[i] == kHistogram;
  const double target = rng.next_double() * row_mass(i);

  double acc = 0.0;
  for(std::size_t k = 0; k < nd; ++k) // discrete lines first
  {
    acc += p[k];
    if(acc >= target)
      return x[k];
  }
  // Continuum inverse-CDF over [nd, m).
  for(std::size_t s = nd; s + 1 < m; ++s)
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

NeutronSpectrumSampler::Bracket
NeutronSpectrumSampler::bracket(double energy) const
{
  const std::size_t n = e_.size();
  if(n == 1 || energy <= e_.front())
    return {0, 0, 0.0};
  if(energy >= e_.back())
    return {n - 1, n - 1, 0.0};
  const std::size_t hi = static_cast<std::size_t>(
      std::upper_bound(e_.begin(), e_.end(), energy) - e_.begin());
  const std::size_t lo = hi - 1;
  const double denom = std::log(e_[hi]) - std::log(e_[lo]);
  const double f =
      denom > 0.0 ? (std::log(energy) - std::log(e_[lo])) / denom : 0.0;
  return {lo, hi, f};
}

double NeutronSpectrumSampler::sample(double energy, random::Rng &rng) const
{
  const Bracket b = bracket(energy);
  const std::size_t pick = rng.next_double() < b.f ? b.hi : b.lo;
  return row_sample(pick, rng);
}

double NeutronSpectrumSampler::mean_energy(double energy) const
{
  const Bracket b = bracket(energy);
  if(b.lo == b.hi)
    return row_mean(b.lo);
  return (1.0 - b.f) * row_mean(b.lo) + b.f * row_mean(b.hi);
}

} // namespace nse::data
