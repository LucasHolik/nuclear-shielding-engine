#pragma once

// Self-contained SHA-256 (FIPS 180-4) for the NSDB payload-hash check —
// deliberately no third-party dependency for ~100 lines of fully
// vector-testable code. Cold path: runs once per file open.

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

namespace nse::data {

using Sha256Digest = std::array<std::uint8_t, 32>;

Sha256Digest sha256(std::span<const std::byte> data);

// Lowercase hex of a digest, for comparison against manifest constants.
std::string to_hex(const Sha256Digest& digest);

}  // namespace nse::data
