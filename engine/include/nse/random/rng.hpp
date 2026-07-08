#pragma once

// Rng: a thin, replayable per-history stream over Philox (plan section 7).
// The stream is addressed by (run_seed, history_index); within a history the
// 64-bit draw counter increments per draw. Consequences the tests pin down:
//
//   * same (run_seed, history_index) -> bit-identical sequence, always;
//   * different history indices are independent substreams;
//   * skip-ahead is a counter add, so any draw is reachable in O(1) and a
//     history is replayable in isolation by seeding on its index — the
//     debugging superpower the write-up calls for.
//
// Because a draw depends ONLY on (seed, history, draw#) and never on wall
// order, results are identical regardless of how histories are distributed
// across threads (proven by the V5 determinism test). Phase 4 runs
// single-threaded; the guarantee is structural, not incidental.

#include "nse/core/vec3.hpp"
#include "nse/random/philox.hpp"

#include <cmath>
#include <cstdint>
#include <numbers>

namespace nse::random {

class Rng {
public:
    // Seed a stream for one history. run_seed identifies the run;
    // history_index selects the substream (typically the history number).
    constexpr Rng(std::uint64_t run_seed, std::uint64_t history_index)
        : key_{low32(run_seed), high32(run_seed)}, history_(history_index) {}

    // Raw 64 bits from the current counter, then advance one draw.
    std::uint64_t next_u64() {
        const Counter c{low32(history_), high32(history_), low32(draw_),
                        high32(draw_)};
        const Counter out = philox4x32_10(c, key_);
        ++draw_;
        return (static_cast<std::uint64_t>(out[1]) << 32) | out[0];
    }

    // Uniform double in [0, 1). 53-bit mantissa (the exactly-representable
    // range); the low 11 bits are discarded.
    double next_double() {
        return static_cast<double>(next_u64() >> 11) *
               (1.0 / 9007199254740992.0);  // 2^-53
    }

    // Skip n draws forward (counter add). skip(n) then a draw equals the
    // (n+1)-th draw of the un-skipped stream — the V5 skip-ahead identity.
    void skip(std::uint64_t n) { draw_ += n; }
    std::uint64_t draw_index() const { return draw_; }
    std::uint64_t history_index() const { return history_; }

    // --- sampling helpers ----------------------------------------------

    // Free-path length for a medium with macroscopic cross section
    // sigma_total [1/cm]: -ln(xi)/Sigma with xi uniform in (0, 1], so the
    // log argument is never 0. Requires sigma_total > 0.
    double exponential_free_path(double sigma_total) {
        const double xi = 1.0 - next_double();  // (0, 1]
        return -std::log(xi) / sigma_total;
    }

    // A direction uniform on the unit sphere: cos(theta) flat in [-1, 1),
    // phi flat in [0, 2pi). Returned as a unit Vec3.
    core::Vec3 isotropic_direction() {
        const double cos_theta = 2.0 * next_double() - 1.0;
        const double sin_theta = std::sqrt((1.0 - cos_theta) * (1.0 + cos_theta));
        const double phi = 2.0 * std::numbers::pi * next_double();
        return {sin_theta * std::cos(phi), sin_theta * std::sin(phi),
                cos_theta};
    }

private:
    static constexpr std::uint32_t low32(std::uint64_t v) {
        return static_cast<std::uint32_t>(v & 0xffffffffu);
    }
    static constexpr std::uint32_t high32(std::uint64_t v) {
        return static_cast<std::uint32_t>(v >> 32);
    }

    Key key_;
    std::uint64_t history_;
    std::uint64_t draw_ = 0;
};

}  // namespace nse::random
