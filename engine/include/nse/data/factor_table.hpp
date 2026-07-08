#pragma once

// FactorTable: linear-linear interpolation over one momentum-transfer table
// (docs/data_format.md 2.2) — the incoherent scattering function S(x,Z) or
// the coherent form factor F(x,Z), indexed by momentum transfer x in inverse
// angstroms. Unlike CrossSectionTable there are NO log arrays: the value is
// legitimately 0 at x = 0 (S) so log space is unusable; interpolation is
// linear in both x and value (plan section 2, data_format.md 2.2).
//
// Hot path: at() runs per Compton/Rayleigh collision. Plain final struct of
// spans into the DataLibrary mapping (zero copy), one binary search + one
// lerp. Lifetime: views into the DataLibrary, which must outlive the table.

#include "nse/data/data_library.hpp"
#include "nse/data/errors.hpp"
#include "nse/data/nsdb.hpp"

#include <algorithm>
#include <cstddef>
#include <span>
#include <string>

namespace nse::data {

class FactorTable final {
public:
    FactorTable(const DataLibrary& lib, int z, int table_id)
        : z_(z),
          table_id_(table_id),
          x_(lib.f64(z, table_id, nsdb::comp_e)),
          value_(lib.f64(z, table_id, nsdb::comp_value)) {
        if (x_.size() < 2 || value_.size() != x_.size())
            throw FormatError(identity() +
                              ": factor components 1-2 must have equal counts "
                              "(>= 2 points)");
    }

    double x_min() const { return x_.front(); }
    double x_max() const { return x_.back(); }
    std::size_t size() const { return x_.size(); }

    // S(x,Z) or F(x,Z) at momentum transfer x (inverse angstrom), x within
    // [x_min(), x_max()] inclusive; throws RangeError outside. The grid runs
    // from 0 to a very large x (1e9), so any physical momentum transfer
    // (x <= ~8065 at 100 MeV backscatter) is always in range.
    double at(double x) const {
        if (!(x >= x_.front() && x <= x_.back()))
            throw RangeError(identity() + ": x " + std::to_string(x) +
                             " outside table coverage [" +
                             std::to_string(x_.front()) + ", " +
                             std::to_string(x_.back()) + "]");
        const std::size_t hi = std::min<std::size_t>(
            static_cast<std::size_t>(
                std::upper_bound(x_.begin(), x_.end(), x) - x_.begin()),
            x_.size() - 1);
        const std::size_t lo = hi - 1;
        if (x == x_[lo]) return value_[lo];
        if (x == x_[hi]) return value_[hi];
        const double t = (x - x_[lo]) / (x_[hi] - x_[lo]);
        return std::fma(t, value_[hi] - value_[lo], value_[lo]);
    }

    int z() const { return z_; }
    int table_id() const { return table_id_; }

private:
    std::string identity() const {
        return "factor table (z=" + std::to_string(z_) +
               ", table=" + std::to_string(table_id_) + ")";
    }
    int z_, table_id_;
    std::span<const double> x_, value_;
};

}  // namespace nse::data
