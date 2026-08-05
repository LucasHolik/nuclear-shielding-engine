#include "nse/data/neutron_photon_production.hpp"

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
constexpr std::uint64_t kLogLog = 5;
} // namespace

NeutronPhotonProduction::NeutronPhotonProduction(const DataLibrary &lib, int z,
                                                 int lines_table_id,
                                                 int spectrum_table_id)
    : z_(z), table_id_(lines_table_id),
      offsets_(lib.u64(z, lines_table_id, nsdb::comp_offsets)),
      x_(lib.f64(z, lines_table_id, nsdb::comp_eout)),
      y_(lib.f64(z, lines_table_id, nsdb::comp_pdf)),
      interp_(lib.u64(z, lines_table_id, neutron::comp_interp)),
      line_(lib.f64(z, lines_table_id, neutron::comp_line_energy)),
      flags_(lib.u64(z, lines_table_id, neutron::comp_flags))
{
  const std::size_t n = flags_.size();
  if(n < 1)
    throw FormatError(identity() + ": photon directory has no products");
  if(offsets_.size() != n + 1 || offsets_.front() != 0 ||
     offsets_.back() != x_.size() || y_.size() != x_.size() ||
     interp_.size() != n || line_.size() != n)
    throw FormatError(identity() +
                      ": photon directory components inconsistent");
  bool needs_spectrum = false;
  for(std::size_t p = 0; p < n; ++p)
  {
    if(offsets_[p] > offsets_[p + 1] || offsets_[p + 1] > x_.size())
      throw FormatError(identity() + ": non-monotone product offsets");
    if(offsets_[p] == offsets_[p + 1])
      throw FormatError(identity() + ": empty product yield row");
    if(interp_[p] != kHistogram && interp_[p] != kLinLin &&
       interp_[p] != kLogLog)
      throw FormatError(identity() + ": unsupported yield INT code");
    if(flags_[p] & neutron::flag_continuous)
      needs_spectrum = true;
  }
  if(needs_spectrum)
    continuous_.emplace(lib, z, spectrum_table_id);
}

std::string NeutronPhotonProduction::identity() const
{
  return "neutron photon_lines (z=" + std::to_string(z_) +
         ", table=" + std::to_string(table_id_) + ")";
}

std::span<const double> NeutronPhotonProduction::product_x(std::size_t p) const
{
  return x_.subspan(offsets_[p], offsets_[p + 1] - offsets_[p]);
}
std::span<const double> NeutronPhotonProduction::product_y(std::size_t p) const
{
  return y_.subspan(offsets_[p], offsets_[p + 1] - offsets_[p]);
}

bool NeutronPhotonProduction::is_continuous(std::size_t p) const
{
  return (flags_[p] & neutron::flag_continuous) != 0;
}
bool NeutronPhotonProduction::is_primary(std::size_t p) const
{
  return (flags_[p] & neutron::flag_primary) != 0;
}

double NeutronPhotonProduction::yield(std::size_t p, double energy) const
{
  const auto x = product_x(p);
  const auto y = product_y(p);
  if(energy <= x.front())
    return y.front();
  if(energy >= x.back())
    return y.back();
  const std::size_t hi = static_cast<std::size_t>(
      std::upper_bound(x.begin(), x.end(), energy) - x.begin());
  const std::size_t lo = hi - 1;
  const double x0 = x[lo], x1 = x[hi], y0 = y[lo], y1 = y[hi];
  if(interp_[p] == kHistogram || x1 <= x0)
    return y0;
  if(interp_[p] == kLogLog && x0 > 0.0 && x1 > 0.0 && y0 > 0.0 && y1 > 0.0)
  {
    const double lt =
        (std::log(energy) - std::log(x0)) / (std::log(x1) - std::log(x0));
    return std::exp(std::fma(lt, std::log(y1) - std::log(y0), std::log(y0)));
  }
  const double t = (energy - x0) / (x1 - x0);
  return std::fma(t, y1 - y0, y0);
}

} // namespace nse::data
