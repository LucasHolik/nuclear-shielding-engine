#pragma once

// DataLibrary validates and memory-maps one NSDB file and addresses its
// arrays by (z, table_id, component_id) as typed spans. Container
// validation + array addressing only — it knows nothing about physics;
// adding a new library or table kind never changes this module
// (docs/data_format.md).
//
// Lifetime rule (the pattern for every later phase): the spans returned
// here are non-owning views into the mapping, valid while the DataLibrary
// lives. One DataLibrary is opened per library per run and outlives
// everything built on it (CrossSectionTable, bound Material, ...).

#include "nse/data/mapped_file.hpp"
#include "nse/data/sha256.hpp"

#include <cstdint>
#include <filesystem>
#include <span>
#include <vector>

namespace nse::data {

// Whether open() checks the payload SHA-256 against the header. The spec
// permits skipping it for release startup speed (docs/data_format.md
// section 1.1) — callers decide, the loader does not guess.
enum class VerifyHash { off, on };

class DataLibrary {
public:
    // Memory-map and validate; throws IoError on OS failure, FormatError
    // on any structural invalidity (see docs/data_format.md section 1).
    static DataLibrary open(const std::filesystem::path& path,
                            VerifyHash verify = VerifyHash::on);

    // Validate an already-obtained file (tests build synthetic NSDB
    // buffers in memory and wrap them in a buffer-backed MappedFile).
    static DataLibrary from_file(MappedFile file,
                                 VerifyHash verify = VerifyHash::on);

    // Elements present (z > 0), ascending.
    std::vector<int> elements() const;
    // Table ids present for element z, ascending.
    std::vector<int> tables(int z) const;
    bool has(int z, int table_id, int component_id) const;

    // Typed array views; FormatError if the array is missing or its
    // stored dtype does not match the requested one.
    std::span<const double> f64(int z, int table_id, int component_id) const;
    std::span<const std::uint64_t> u64(int z, int table_id,
                                       int component_id) const;

    // Payload SHA-256 from the header (verified against the bytes when
    // opened with VerifyHash::on).
    const Sha256Digest& payload_sha256() const { return payload_sha256_; }
    const std::string& path() const { return file_.path(); }

private:
    struct TocEntry {
        std::uint16_t z, table_id, component_id, dtype;
        std::uint64_t count;
        const std::byte* data;
    };

    DataLibrary() = default;
    const TocEntry* find(int z, int table_id, int component_id) const;
    const TocEntry& require(int z, int table_id, int component_id,
                            std::uint16_t dtype) const;

    MappedFile file_;
    std::vector<TocEntry> toc_;  // sorted by (z, table_id, component_id)
    Sha256Digest payload_sha256_{};
};

}  // namespace nse::data
