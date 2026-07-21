#include "nse/data/neutron_angular_table.hpp"

#include "nse/data/errors.hpp"
#include "nse/data/neutron_tables.hpp"
#include "nse/data/nsdb.hpp"

#include <algorithm>
#include <cmath>

namespace nse::data
{

namespace
{
// ENDF interpolation codes we support on an angular row.
constexpr std::uint64_t kHistogram = 1; // pdf constant over each segment
constexpr std::uint64_t kLinLin = 2;    // pdf linear between points
} // namespace

NeutronAngularTable::NeutronAngularTable(const DataLibrary &lib, int z,
                                         int table_id, bool require_cm)
    : z_(z), table_id_(table_id), e_(lib.f64(z, table_id, nsdb::comp_e)),
      offsets_(lib.u64(z, table_id, nsdb::comp_offsets)),
      mu_(lib.f64(z, table_id, nsdb::comp_eout)),
      pdf_(lib.f64(z, table_id, nsdb::comp_pdf)),
      interp_(lib.u64(z, table_id, neutron::comp_interp))
{
  const std::size_t n = e_.size();
  if(n < 1)
    throw FormatError(identity() + ": angular table has no incident grid");
  if(offsets_.size() != n + 1)
    throw FormatError(identity() + ": offsets must have (n+1) entries");
  if(offsets_.front() != 0 || offsets_.back() != mu_.size() ||
     pdf_.size() != mu_.size())
    throw FormatError(identity() + ": ragged offsets inconsistent with data");
  if(interp_.size() != n)
    throw FormatError(identity() + ": INT-code count must equal n rows");

  const auto frame = lib.u64(z, table_id, neutron::comp_frame);
  if(frame.size() != 1)
    throw FormatError(identity() + ": frame must be a scalar");
  frame_cm_ = frame[0] == neutron::frame_cm;
  if(require_cm && !frame_cm_)
    throw FormatError(identity() +
                      ": elastic/level angular data must be centre-of-mass");

  for(std::size_t i = 0; i < n; ++i)
  {
    if(offsets_[i] > offsets_[i + 1] || offsets_[i + 1] > mu_.size())
      throw FormatError(identity() + ": non-monotone offsets");
    if(interp_[i] != kHistogram && interp_[i] != kLinLin)
      throw FormatError(identity() + ": unsupported INT code " +
                        std::to_string(interp_[i]) + " (only 1, 2)");
    const auto x = dist_mu(i);
    if(x.empty())
      throw FormatError(identity() + ": empty angular row");
    if(x.front() < -1.0 - 1e-9 || x.back() > 1.0 + 1e-9)
      throw FormatError(identity() + ": mu outside [-1, 1]");
    for(std::size_t s = 0; s + 1 < x.size(); ++s)
      if(!(x[s + 1] >= x[s]))
        throw FormatError(identity() + ": mu grid not non-decreasing");
  }
}

std::string NeutronAngularTable::identity() const
{
  return "neutron angular table (z=" + std::to_string(z_) +
         ", table=" + std::to_string(table_id_) + ")";
}

std::span<const double> NeutronAngularTable::dist_mu(std::size_t i) const
{
  return mu_.subspan(offsets_[i], offsets_[i + 1] - offsets_[i]);
}
std::span<const double> NeutronAngularTable::dist_pdf(std::size_t i) const
{
  return pdf_.subspan(offsets_[i], offsets_[i + 1] - offsets_[i]);
}

double NeutronAngularTable::sample_row(std::size_t i, random::Rng &rng) const
{
  const auto x = dist_mu(i);
  const auto p = dist_pdf(i);
  const std::size_t m = x.size();
  if(m == 1)
    return x[0]; // degenerate delta (a single tabulated cosine)
  const bool hist = interp_[i] == kHistogram;

  // Total mass of the row (renormalise so an evaluation slightly off 1 does
  // not bias the draw).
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
    const double x0 = x[s], x1 = x[s + 1];
    const double dx = x1 - x0;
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
    // lin-lin: solve int_x0^x (p0 + slope (t - x0)) dt = want.
    const double slope = dx > 0.0 ? (p[s + 1] - p[s]) / dx : 0.0;
    double d;
    if(std::abs(slope) < 1e-300)
    {
      d = p[s] > 0.0 ? want / p[s] : 0.0;
    }
    else
    {
      const double disc = std::max(0.0, p[s] * p[s] + 2.0 * slope * want);
      d = (-p[s] + std::sqrt(disc)) / slope;
    }
    return std::clamp(x0 + d, x0, x1);
  }
  return x[m - 1]; // rounding guard
}

double NeutronAngularTable::sample_mu(double energy, random::Rng &rng) const
{
  const std::size_t n = e_.size();
  if(n == 1 || energy <= e_.front())
    return sample_row(0, rng);
  if(energy >= e_.back())
    return sample_row(n - 1, rng);
  const auto it = std::upper_bound(e_.begin(), e_.end(), energy);
  const std::size_t hi = static_cast<std::size_t>(it - e_.begin());
  const std::size_t lo = hi - 1;
  // Statistical interpolation (the SpectrumSampler convention): each row is a
  // full normalised pdf, so the row's mass share reduces to the log-E
  // fraction f — pick the upper row with probability f, the lower with 1 - f.
  const double f = (std::log(energy) - std::log(e_[lo])) /
                   (std::log(e_[hi]) - std::log(e_[lo]));
  const std::size_t pick = rng.next_double() < f ? hi : lo;
  return sample_row(pick, rng);
}

} // namespace nse::data
