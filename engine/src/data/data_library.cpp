#include "nse/data/data_library.hpp"

#include "nse/data/errors.hpp"
#include "nse/data/nsdb.hpp"

#include <algorithm>
#include <cstring>
#include <string>
#include <tuple>
#include <utility>

namespace nse::data {

namespace {

// Field-by-field reads at the documented offsets (docs/data_format.md
// sections 1.1/1.2) — no struct packing assumptions. Host is little-endian
// (static_assert in nsdb.hpp), so memcpy yields the file's values directly.
template <typename T>
T read_at(std::span<const std::byte> bytes, std::size_t offset) {
    T value;
    std::memcpy(&value, bytes.data() + offset, sizeof(T));
    return value;
}

[[noreturn]] void fail(const std::string& path, const std::string& why) {
    throw FormatError(path + ": " + why);
}

std::string key_str(int z, int table_id, int component_id) {
    return "(z=" + std::to_string(z) + ", table=" + std::to_string(table_id) +
           ", component=" + std::to_string(component_id) + ")";
}

}  // namespace

DataLibrary DataLibrary::open(const std::filesystem::path& path,
                              VerifyHash verify) {
    return from_file(MappedFile::map(path), verify);
}

DataLibrary DataLibrary::from_file(MappedFile file, VerifyHash verify) {
    const auto bytes = file.bytes();
    const std::string& path = file.path();

    // Header (docs/data_format.md section 1.1).
    if (bytes.size() < nsdb::header_size)
        fail(path, "shorter than the header");
    if (std::memcmp(bytes.data(), nsdb::magic, sizeof(nsdb::magic)) != 0)
        fail(path, "bad magic");
    if (const auto v = read_at<std::uint32_t>(bytes, 4); v != nsdb::format_version)
        fail(path, "format version " + std::to_string(v) + ", expected " +
                       std::to_string(nsdb::format_version));
    if (read_at<std::uint32_t>(bytes, 8) != nsdb::endian_marker)
        fail(path, "bad endianness marker");
    if (read_at<std::uint32_t>(bytes, 12) != nsdb::header_size)
        fail(path, "unexpected header size");
    const auto toc_offset = read_at<std::uint64_t>(bytes, 16);
    const auto toc_count = read_at<std::uint64_t>(bytes, 24);
    const auto payload_offset = read_at<std::uint64_t>(bytes, 32);
    const auto payload_length = read_at<std::uint64_t>(bytes, 40);
    if (toc_offset != nsdb::header_size)
        fail(path, "unexpected TOC offset");
    // Overflow-safe: bound toc_count before multiplying.
    if (toc_count > (bytes.size() - toc_offset) / nsdb::toc_entry_size)
        fail(path, "TOC extends past end of file");
    const std::uint64_t toc_end = toc_offset + toc_count * nsdb::toc_entry_size;
    if (payload_offset != toc_end)
        fail(path, "payload does not start at the end of the TOC");
    if (payload_offset % 8 != 0)
        fail(path, "payload offset not 8-byte aligned");
    if (payload_length > bytes.size() - payload_offset)
        fail(path, "payload extends past end of file");
    if (payload_offset + payload_length != bytes.size())
        fail(path, "file length does not match header");

    DataLibrary lib;
    std::memcpy(lib.payload_sha256_.data(), bytes.data() + 48, 32);
    const std::span<const std::byte> payload =
        bytes.subspan(payload_offset, payload_length);
    if (verify == VerifyHash::on && sha256(payload) != lib.payload_sha256_)
        fail(path, "payload SHA-256 mismatch (corrupt file)");

    // TOC (section 1.2): strictly sorted, dtypes known, extents aligned
    // and in bounds. The reserved field is ignored per spec.
    lib.toc_.reserve(toc_count);
    for (std::uint64_t i = 0; i < toc_count; ++i) {
        const std::size_t at = toc_offset + i * nsdb::toc_entry_size;
        TocEntry e{};
        e.z = read_at<std::uint16_t>(bytes, at);
        e.table_id = read_at<std::uint16_t>(bytes, at + 2);
        e.component_id = read_at<std::uint16_t>(bytes, at + 4);
        e.dtype = read_at<std::uint16_t>(bytes, at + 6);
        e.count = read_at<std::uint64_t>(bytes, at + 8);
        const auto offset = read_at<std::uint64_t>(bytes, at + 16);

        if (!lib.toc_.empty()) {
            const TocEntry& prev = lib.toc_.back();
            if (std::tie(prev.z, prev.table_id, prev.component_id) >=
                std::tie(e.z, e.table_id, e.component_id))
                fail(path, "TOC not sorted at entry " + std::to_string(i));
        }
        if (e.dtype != nsdb::dtype_f64 && e.dtype != nsdb::dtype_u64)
            fail(path, "unknown dtype " + std::to_string(e.dtype) +
                           " at entry " + std::to_string(i));
        if (offset % 8 != 0)
            fail(path, "unaligned array at entry " + std::to_string(i));
        if (offset > payload_length || e.count > (payload_length - offset) / 8)
            fail(path, "entry " + std::to_string(i) + " extends past payload");
        e.data = payload.data() + offset;
        lib.toc_.push_back(e);
    }

    lib.file_ = std::move(file);
    return lib;
}

const DataLibrary::TocEntry* DataLibrary::find(int z, int table_id,
                                               int component_id) const {
    const auto key = std::make_tuple(z, table_id, component_id);
    const auto it = std::lower_bound(
        toc_.begin(), toc_.end(), key, [](const TocEntry& e, const auto& k) {
            return std::make_tuple(int{e.z}, int{e.table_id},
                                   int{e.component_id}) < k;
        });
    if (it == toc_.end() ||
        std::make_tuple(int{it->z}, int{it->table_id},
                        int{it->component_id}) != key)
        return nullptr;
    return &*it;
}

const DataLibrary::TocEntry& DataLibrary::require(int z, int table_id,
                                                  int component_id,
                                                  std::uint16_t dtype) const {
    const TocEntry* e = find(z, table_id, component_id);
    if (e == nullptr)
        fail(path(), "no array " + key_str(z, table_id, component_id));
    if (e->dtype != dtype)
        fail(path(), "array " + key_str(z, table_id, component_id) +
                         " has dtype " + std::to_string(e->dtype) +
                         ", requested " + std::to_string(dtype));
    return *e;
}

std::vector<int> DataLibrary::elements() const {
    std::vector<int> out;
    for (const TocEntry& e : toc_)  // TOC is sorted by z first
        if (e.z > 0 && (out.empty() || out.back() != e.z))
            out.push_back(e.z);
    return out;
}

std::vector<int> DataLibrary::tables(int z) const {
    std::vector<int> out;
    for (const TocEntry& e : toc_)
        if (e.z == z && (out.empty() || out.back() != e.table_id))
            out.push_back(e.table_id);
    return out;
}

bool DataLibrary::has(int z, int table_id, int component_id) const {
    return find(z, table_id, component_id) != nullptr;
}

std::span<const double> DataLibrary::f64(int z, int table_id,
                                         int component_id) const {
    const TocEntry& e = require(z, table_id, component_id, nsdb::dtype_f64);
    // In-place view of the mapped little-endian float64 array — the format
    // is laid out for exactly this (docs/data_format.md, design intent);
    // 8-byte alignment is validated above.
    return {reinterpret_cast<const double*>(e.data),
            static_cast<std::size_t>(e.count)};
}

std::span<const std::uint64_t> DataLibrary::u64(int z, int table_id,
                                                int component_id) const {
    const TocEntry& e = require(z, table_id, component_id, nsdb::dtype_u64);
    return {reinterpret_cast<const std::uint64_t*>(e.data),
            static_cast<std::size_t>(e.count)};
}

}  // namespace nse::data
