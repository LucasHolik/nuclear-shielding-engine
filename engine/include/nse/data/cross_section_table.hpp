#pragma once

// Log-log interpolation over one cross-section table (docs/data_format.md
// section 2.1). This class ONLY interpolates: threshold policy ("zero
// below the first grid point" for pair production) belongs to Material,
// and out-of-coverage lookup is a hard error here — never extrapolate.
//
// Hot path: at() runs per flight step, billions of times per run. Plain
// final struct holding spans into the DataLibrary's mapping (zero copy),
// no virtual dispatch, no allocation; one binary search per lookup plus a
// fused multiply-add in log space. Faster search schemes (cached segment,
// hashed log-uniform index) are internal changes deferred to Phase 4
// profiling. Lifetime: views into the DataLibrary — it must outlive this
// table.

#include "nse/data/data_library.hpp"
#include "nse/data/errors.hpp"
#include "nse/data/nsdb.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <span>
#include <string>

namespace nse::data {

// Which branch a lookup exactly at a duplicated edge energy returns.
// Convention (docs/data_format.md section 2.1): plain at(E) is `above` —
// upper-bound semantics, the photon at the edge energy can ionise the
// shell. `below` exists for callers that need the pre-edge branch (the
// XCOM regression does; transport never will).
enum class EdgeSide { below, above };

class CrossSectionTable final {
public:
    CrossSectionTable(const DataLibrary& lib, int z, int table_id)
        : z_(z),
          table_id_(table_id),
          e_(lib.f64(z, table_id, nsdb::comp_e)),
          sigma_(lib.f64(z, table_id, nsdb::comp_value)),
          ln_e_(lib.f64(z, table_id, nsdb::comp_log_e)),
          ln_sigma_(lib.f64(z, table_id, nsdb::comp_log_value)) {
        if (e_.size() < 2 || sigma_.size() != e_.size() ||
            ln_e_.size() != e_.size() || ln_sigma_.size() != e_.size()) {
            throw FormatError(identity() +
                              ": xs components 1-4 must have equal counts "
                              "(>= 2 points)");
        }
    }

    double e_min() const { return e_.front(); }
    double e_max() const { return e_.back(); }
    std::size_t size() const { return e_.size(); }

    // sigma(E) in barns/atom, E in MeV, E within [e_min(), e_max()]
    // (inclusive); throws RangeError outside. E exactly on a grid point
    // returns the tabulated value; at a duplicated edge energy the side
    // picks the branch. The zero-width edge segment is never used for
    // interpolation, so the discontinuity is never smeared.
    double at(double energy, EdgeSide side = EdgeSide::above) const {
        if (!(energy >= e_.front() && energy <= e_.back())) {
            throw RangeError(identity() + ": energy " +
                             std::to_string(energy) +
                             " MeV outside table coverage [" +
                             std::to_string(e_.front()) + ", " +
                             std::to_string(e_.back()) + "]");
        }
        // Segment [lo, hi]: above-side takes the first grid value > E
        // (upper bound), below-side the first >= E (lower bound); the
        // clamp keeps E == e_min / e_max inside a real segment.
        std::size_t hi;
        if (side == EdgeSide::above) {
            hi = static_cast<std::size_t>(
                std::upper_bound(e_.begin(), e_.end(), energy) - e_.begin());
            hi = std::min(hi, e_.size() - 1);
        } else {
            hi = static_cast<std::size_t>(
                std::lower_bound(e_.begin(), e_.end(), energy) - e_.begin());
            hi = std::max<std::size_t>(hi, 1);
        }
        const std::size_t lo = hi - 1;
        // Exact grid hits return the tabulated value (this also selects
        // the requested branch of a duplicate edge pair, and guarantees
        // the zero-width segment can never reach the division below).
        if (energy == e_[lo]) return sigma_[lo];
        if (energy == e_[hi]) return sigma_[hi];
        const double t =
            (std::log(energy) - ln_e_[lo]) / (ln_e_[hi] - ln_e_[lo]);
        return std::exp(std::fma(t, ln_sigma_[hi] - ln_sigma_[lo],
                                 ln_sigma_[lo]));
    }

    int z() const { return z_; }
    int table_id() const { return table_id_; }

private:
    std::string identity() const {
        return "xs table (z=" + std::to_string(z_) +
               ", table=" + std::to_string(table_id_) + ")";
    }

    int z_;
    int table_id_;
    std::span<const double> e_, sigma_, ln_e_, ln_sigma_;
};

}  // namespace nse::data
