#pragma once

// NSDB container constants, transcribed from docs/data_format.md — that
// document is the contract; section references below point into it. The
// container is generic over (z, table_id, component_id): per-library
// table-id meanings (section 3) live in per-library headers (e.g.
// photon_tables.hpp), never here or in the loader.

#include <bit>
#include <cstdint>

namespace nse::data::nsdb {

// The engine targets little-endian hosts: the file-level endian marker
// (section 1.1) guards the file, this guards the platform.
static_assert(std::endian::native == std::endian::little,
              "the NSDB reader assumes a little-endian host");

// Section 1.1 — header (80 bytes at offset 0).
inline constexpr char magic[4] = {'N', 'S', 'D', 'B'};
inline constexpr std::uint32_t format_version = 1;
inline constexpr std::uint32_t endian_marker = 0x01020304;
inline constexpr std::uint32_t header_size = 80;

// Section 1.2 — TOC entries (32 bytes each).
inline constexpr std::uint32_t toc_entry_size = 32;

// Section 1.2 — dtype codes.
inline constexpr std::uint16_t dtype_f64 = 1;
inline constexpr std::uint16_t dtype_u64 = 2;

// Section 2 — component ids (array role within a table).
inline constexpr std::uint16_t comp_e = 1;          // energy / x grid
inline constexpr std::uint16_t comp_value = 2;      // sigma / factor / vector
inline constexpr std::uint16_t comp_log_e = 3;      // ln of component 1
inline constexpr std::uint16_t comp_log_value = 4;  // ln of component 2
inline constexpr std::uint16_t comp_offsets = 5;    // spectrum: ragged offsets
inline constexpr std::uint16_t comp_eout = 6;       // spectrum: outgoing grids
inline constexpr std::uint16_t comp_pdf = 7;        // spectrum: densities

}  // namespace nse::data::nsdb
