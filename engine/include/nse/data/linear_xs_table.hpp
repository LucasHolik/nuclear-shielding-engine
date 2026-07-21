#pragma once

// Linear-linear interpolation over one neutron cross-section table on its
// nuclide's union grid (docs/data_format.md sections 2.8/2.9). Sibling of
// CrossSectionTable, NOT a modification of it — SRP, and the photon
// log-log hot path must not grow a branch. This class ONLY interpolates.
//
// Hot path: at() backs the material Sigma_t build (cold) and the
// per-collision channel splits. Plain final struct holding spans into the
// DataLibrary's mapping (zero copy), no virtual dispatch, no allocation;
// one binary search plus a fused multiply-add. Lifetime: views into the
// DataLibrary — it must outlive this table.
//
// Coverage rules (2.9): lookup outside the *grid* is a hard RangeError —
// never extrapolate. Below the table's threshold_index coverage the value
// is 0 by the omission convention (capture and total extend to the grid
// floor, threshold reactions do not). sigma >= 0 permitted — resonance
// dips evaluate to ~0; the photon `xs` kind's > 0 rule does not apply.

#include "nse/data/data_library.hpp"
#include "nse/data/errors.hpp"
#include "nse/data/neutron_tables.hpp"
#include "nse/data/nsdb.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <span>
#include <string>

namespace nse::data
{

class LinearXsTable final
{
public:
  // `z` is the nuclide index (1..N in file order, docs 3.4), not an
  // atomic number. Reads the nuclide's `grid` table (id 1) plus the
  // reaction table's sigma / threshold (and Q when present).
  LinearXsTable(const DataLibrary &lib, int z, int table_id)
      : z_(z), table_id_(table_id),
        grid_(lib.f64(z, neutron::table_grid, nsdb::comp_e)),
        sigma_(lib.f64(z, table_id, nsdb::comp_value))
  {
    const auto threshold = lib.u64(z, table_id, neutron::comp_threshold);
    if(threshold.size() != 1)
      throw FormatError(identity() + ": threshold_index must be a scalar");
    threshold_ = static_cast<std::size_t>(threshold[0]);
    if(grid_.size() < 2 || threshold_ + sigma_.size() != grid_.size())
      throw FormatError(identity() + ": sigma does not fit the union grid");
    if(lib.has(z, table_id, neutron::comp_scalar))
    {
      const auto q = lib.f64(z, table_id, neutron::comp_scalar);
      if(q.size() != 1)
        throw FormatError(identity() + ": Q must be a scalar");
      q_ = q[0];
      has_q_ = true;
    }
  }

  double e_min() const { return grid_.front(); }
  double e_max() const { return grid_.back(); }
  // First energy with coverage (the reaction threshold's grid point).
  double e_threshold() const { return grid_[threshold_]; }
  std::size_t size() const { return sigma_.size(); }
  bool has_q() const { return has_q_; }
  double q_value() const { return q_; } // MeV; 0 when absent

  // sigma(E) in barns/atom, E in MeV within [e_min(), e_max()] (inclusive;
  // RangeError outside). Below threshold coverage: exactly 0. Lin-lin.
  double at(double energy) const
  {
    if(!(energy >= grid_.front() && energy <= grid_.back()))
    {
      throw RangeError(identity() + ": energy " + std::to_string(energy) +
                       " MeV outside grid [" + std::to_string(grid_.front()) +
                       ", " + std::to_string(grid_.back()) + "]");
    }
    const std::span<const double> e = grid_.subspan(threshold_);
    if(energy < e.front())
      return 0.0; // omission convention: no coverage below threshold
    if(e.size() == 1)
      return sigma_.front(); // single covered point (== grid top): energy
                             // is pinned to it by the range check above
    std::size_t hi = static_cast<std::size_t>(
        std::upper_bound(e.begin(), e.end(), energy) - e.begin());
    hi = std::min(hi, e.size() - 1);
    const std::size_t lo = hi - 1;
    if(energy == e[lo])
      return sigma_[lo];
    if(energy == e[hi])
      return sigma_[hi];
    const double t = (energy - e[lo]) / (e[hi] - e[lo]);
    return std::fma(t, sigma_[hi] - sigma_[lo], sigma_[lo]);
  }

  int z() const { return z_; }
  int table_id() const { return table_id_; }

private:
  std::string identity() const
  {
    return "xs_lin table (index=" + std::to_string(z_) +
           ", table=" + std::to_string(table_id_) + ")";
  }

  int z_;
  int table_id_;
  std::span<const double> grid_;  // full union grid
  std::span<const double> sigma_; // from threshold_ onward
  std::size_t threshold_ = 0;
  double q_ = 0.0;
  bool has_q_ = false;
};

} // namespace nse::data
