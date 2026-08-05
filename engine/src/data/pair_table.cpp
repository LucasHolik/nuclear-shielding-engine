#include "nse/data/pair_table.hpp"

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

PairTable::PairTable(const DataLibrary &lib, int z, int table_id)
    : z_(z), table_id_(table_id), x_(lib.f64(z, table_id, nsdb::comp_e)),
      y_(lib.f64(z, table_id, nsdb::comp_value))
{
  if(x_.size() < 2 || x_.size() != y_.size())
    throw FormatError(identity() + ": pair table needs >=2 equal-length rows");
  const auto code = lib.u64(z, table_id, neutron::comp_interp);
  if(code.size() != 1)
    throw FormatError(identity() + ": interpolation code must be a scalar");
  interp_ = code[0];
  if(interp_ != kHistogram && interp_ != kLinLin && interp_ != kLogLog)
    throw FormatError(identity() + ": unsupported INT code " +
                      std::to_string(interp_));
  for(std::size_t i = 1; i < x_.size(); ++i)
    if(x_[i] < x_[i - 1])
      throw FormatError(identity() + ": x grid decreases");
  if(lib.has(z, table_id, neutron::comp_scalar))
  {
    const auto s = lib.f64(z, table_id, neutron::comp_scalar);
    if(s.size() != 1)
      throw FormatError(identity() + ": scalar U must be a single value");
    has_scalar_ = true;
    scalar_ = s[0];
  }
}

std::string PairTable::identity() const
{
  return "pair table (z=" + std::to_string(z_) +
         ", table=" + std::to_string(table_id_) + ")";
}

double PairTable::y(double x) const
{
  if(x <= x_.front())
    return y_.front();
  if(x >= x_.back())
    return y_.back();
  const std::size_t hi = static_cast<std::size_t>(
      std::upper_bound(x_.begin(), x_.end(), x) - x_.begin());
  const std::size_t lo = hi - 1;
  const double x0 = x_[lo], x1 = x_[hi], y0 = y_[lo], y1 = y_[hi];
  if(interp_ == kHistogram || x1 <= x0)
    return y0;
  const double t = (x - x0) / (x1 - x0);
  if(interp_ == kLogLog && x0 > 0.0 && x1 > 0.0 && y0 > 0.0 && y1 > 0.0)
  {
    const double lt =
        (std::log(x) - std::log(x0)) / (std::log(x1) - std::log(x0));
    return std::exp(std::fma(lt, std::log(y1) - std::log(y0), std::log(y0)));
  }
  return std::fma(t, y1 - y0, y0); // lin-lin (and the log-log zero fallback)
}

} // namespace nse::data
