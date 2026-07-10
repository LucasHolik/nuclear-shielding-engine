#pragma once

// Philox-4x32-10: a counter-based pseudo-random bijection (Salmon et al.,
// "Parallel Random Numbers: As Easy as 1, 2, 3"). Pure function of a 128-bit
// counter and a 64-bit key -> 128 bits of output; NO global state, NO
// buffering. This is the keystone of thread-count-independent determinism
// (plan section 7): any draw is addressable by its (key, counter), so
// skip-ahead is a counter add and two threads splitting a history range
// produce bit-identical streams.
//
// Hot path (SOLID relaxed): a flat struct of four uint32 and a fixed
// 10-round loop the compiler fully unrolls. No virtual dispatch, no
// allocation.

#include <array>
#include <cstdint>

namespace nse::random {

// A 128-bit counter (4 x uint32) and a 64-bit key (2 x uint32).
using Counter = std::array<std::uint32_t, 4>;
using Key = std::array<std::uint32_t, 2>;

namespace detail {

// Philox round multipliers and Weyl key-schedule increments (the published
// constants; odd multipliers make the low-word map a bijection).
inline constexpr std::uint32_t kM0 = 0xD2511F53u;
inline constexpr std::uint32_t kM1 = 0xCD9E8D57u;
inline constexpr std::uint32_t kW0 = 0x9E3779B9u;  // golden ratio
inline constexpr std::uint32_t kW1 = 0xBB67AE85u;  // sqrt(2) fractional

// Full 32x32 -> 64 product, split into hi/lo halves.
inline constexpr void mulhilo(std::uint32_t a, std::uint32_t b,
                              std::uint32_t& hi, std::uint32_t& lo) {
    const std::uint64_t product =
        static_cast<std::uint64_t>(a) * static_cast<std::uint64_t>(b);
    hi = static_cast<std::uint32_t>(product >> 32);
    lo = static_cast<std::uint32_t>(product & 0xffffffffu);
}

inline constexpr Counter single_round(const Counter& c, const Key& k) {
    std::uint32_t hi0, lo0, hi1, lo1;
    mulhilo(kM0, c[0], hi0, lo0);
    mulhilo(kM1, c[2], hi1, lo1);
    return {static_cast<std::uint32_t>(hi1 ^ c[1] ^ k[0]), lo1,
            static_cast<std::uint32_t>(hi0 ^ c[3] ^ k[1]), lo0};
}

}  // namespace detail

// Evaluate Philox-4x32 with 10 rounds. Deterministic, pure, constexpr-usable.
inline constexpr Counter philox4x32_10(Counter c, Key k) {
    for (int round = 0; round < 10; ++round) {
        c = detail::single_round(c, k);
        k[0] += detail::kW0;  // bump key each round (Weyl schedule)
        k[1] += detail::kW1;
    }
    return c;
}

}  // namespace nse::random
