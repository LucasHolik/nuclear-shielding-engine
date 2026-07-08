#pragma once

// TrackLengthTally (SRP): track-length estimate of the scalar flux,
// sum(w*l)/(N*V), optionally energy-binned for the Compton-softened spectrum
// with depth (plan section 6). The slab is infinite in y/z, so V is a BOUNDED
// per-bin volume — a unit cross-sectional area times the region thickness —
// never a literally infinite slab volume; scores are per unit area.
//
// Each energy bin accumulates PER HISTORY (buffer during the history, commit
// one score at history end). With no energy edges the tally is a single
// total-flux bin.

#include "nse/tally/moment_accumulator.hpp"

#include <algorithm>
#include <cstddef>
#include <stdexcept>
#include <vector>

namespace nse::tally {

class TrackLengthTally {
public:
    // `volume_cm3` is the bounded scoring volume (unit area * thickness).
    // `energy_edges` (ascending, size bins+1) enables spectra; empty => a
    // single total-flux bin.
    explicit TrackLengthTally(double volume_cm3,
                              std::vector<double> energy_edges = {})
        : volume_(volume_cm3), edges_(std::move(energy_edges)) {
        if (!(volume_ > 0.0))
            throw std::invalid_argument("TrackLengthTally: volume must be > 0");
        const std::size_t n = bins();
        acc_.resize(n);
        history_.assign(n, 0.0);
    }

    std::size_t bins() const {
        return edges_.empty() ? 1 : edges_.size() - 1;
    }

    // Add a flight segment of length `length_cm` at energy `energy_MeV`
    // carrying weight `weight`. Segments whose energy falls outside the bin
    // edges are ignored (out of the tallied spectrum).
    void score(double weight, double length_cm, double energy_MeV) {
        const std::size_t b = bin_of(energy_MeV);
        if (b == kNoBin) return;
        history_[b] += weight * length_cm;
    }

    // Close the current history for every bin.
    void commit() {
        for (std::size_t b = 0; b < history_.size(); ++b) {
            acc_[b].add(history_[b]);
            history_[b] = 0.0;
        }
    }

    // Flux in bin b: mean per-history track length / volume.
    double flux(std::size_t b = 0) const { return acc_[b].mean() / volume_; }
    double flux_relative_error(std::size_t b = 0) const {
        return acc_[b].relative_error();
    }
    const MomentAccumulator& results(std::size_t b = 0) const { return acc_[b]; }
    double volume() const { return volume_; }

private:
    static constexpr std::size_t kNoBin = static_cast<std::size_t>(-1);

    std::size_t bin_of(double energy) const {
        if (edges_.empty()) return 0;
        if (energy < edges_.front() || energy > edges_.back()) return kNoBin;
        const auto it = std::upper_bound(edges_.begin(), edges_.end(), energy);
        std::size_t b = static_cast<std::size_t>(it - edges_.begin());
        if (b == 0) b = 1;                    // energy == front edge
        if (b > edges_.size() - 1) b = edges_.size() - 1;
        return b - 1;
    }

    double volume_;
    std::vector<double> edges_;
    std::vector<MomentAccumulator> acc_;
    std::vector<double> history_;
};

}  // namespace nse::tally
