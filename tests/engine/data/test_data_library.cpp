#include <catch2/catch_test_macros.hpp>

#include "nse/data/data_library.hpp"
#include "nse/data/errors.hpp"
#include "nse/data/nsdb.hpp"
#include "nsdb_builder.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <vector>

using nse::data::DataLibrary;
using nse::data::FormatError;
using nse::data::MappedFile;
using nse::data::VerifyHash;
using nse::test::NsdbBuilder;

namespace {

// A small but structurally complete file: two elements, an xs table and a
// u64 vector, so both dtypes and the addressing API are exercised.
std::vector<std::byte> sample_file() {
    const std::vector<double> e = {1e-3, 1e-2, 1e-1, 1.0};
    const std::vector<double> sigma = {8.0, 4.0, 2.0, 1.0};
    const std::vector<std::uint64_t> shells = {1, 3, 5};
    NsdbBuilder b;
    b.xs_table(1, 1, e, sigma);
    b.f64(1, 2, nse::data::nsdb::comp_value, std::vector<double>{2.0, 3.0});
    b.u64(6, 1, nse::data::nsdb::comp_value, shells);
    return b.build();
}

DataLibrary open_bytes(std::vector<std::byte> bytes,
                       VerifyHash verify = VerifyHash::on) {
    return DataLibrary::from_file(
        MappedFile::from_buffer(std::move(bytes), "<synthetic>"), verify);
}

}  // namespace

TEST_CASE("synthetic NSDB round-trips through DataLibrary", "[data_library]") {
    const DataLibrary lib = open_bytes(sample_file());

    REQUIRE(lib.elements() == std::vector<int>{1, 6});
    REQUIRE(lib.tables(1) == std::vector<int>{1, 2});
    REQUIRE(lib.tables(6) == std::vector<int>{1});
    REQUIRE(lib.has(1, 1, nse::data::nsdb::comp_e));
    REQUIRE_FALSE(lib.has(1, 1, 99));
    REQUIRE_FALSE(lib.has(2, 1, 1));

    const auto e = lib.f64(1, 1, nse::data::nsdb::comp_e);
    REQUIRE(e.size() == 4);
    REQUIRE(e[0] == 1e-3);
    REQUIRE(e[3] == 1.0);
    const auto shells = lib.u64(6, 1, nse::data::nsdb::comp_value);
    REQUIRE(shells.size() == 3);
    REQUIRE(shells[1] == 3);
}

TEST_CASE("dtype mismatch is a FormatError", "[data_library]") {
    const DataLibrary lib = open_bytes(sample_file());
    // The vector was stored u64; asking for it as f64 must fail loudly.
    REQUIRE_THROWS_AS(lib.f64(6, 1, nse::data::nsdb::comp_value), FormatError);
    // Missing array likewise.
    REQUIRE_THROWS_AS(lib.f64(1, 1, 42), FormatError);
}

// One corruption test per validation rule (mirrors the Python reader's test
// list). Each must throw FormatError; none may crash.
TEST_CASE("corruption is rejected, never crashes", "[data_library]") {
    SECTION("truncated below header") {
        std::vector<std::byte> bytes = sample_file();
        bytes.resize(40);
        REQUIRE_THROWS_AS(open_bytes(std::move(bytes)), FormatError);
    }
    SECTION("bad magic") {
        auto bytes = sample_file();
        bytes[0] = std::byte{'X'};
        REQUIRE_THROWS_AS(open_bytes(std::move(bytes)), FormatError);
    }
    SECTION("wrong format version") {
        auto bytes = sample_file();
        bytes[4] = std::byte{2};
        REQUIRE_THROWS_AS(open_bytes(std::move(bytes)), FormatError);
    }
    SECTION("bad endian marker") {
        auto bytes = sample_file();
        bytes[8] = std::byte{0xff};
        REQUIRE_THROWS_AS(open_bytes(std::move(bytes)), FormatError);
    }
    SECTION("wrong header size") {
        auto bytes = sample_file();
        bytes[12] = std::byte{81};
        REQUIRE_THROWS_AS(open_bytes(std::move(bytes)), FormatError);
    }
    SECTION("payload SHA-256 mismatch") {
        auto bytes = sample_file();
        bytes.back() = std::byte{static_cast<unsigned char>(
            std::to_integer<unsigned char>(bytes.back()) ^ 0xff)};
        REQUIRE_THROWS_AS(open_bytes(std::move(bytes)), FormatError);
    }
    SECTION("hash mismatch is ignored when verification is off") {
        auto bytes = sample_file();
        bytes.back() = std::byte{static_cast<unsigned char>(
            std::to_integer<unsigned char>(bytes.back()) ^ 0xff)};
        // Structure is intact; only the payload bytes changed, so with
        // VerifyHash::off the file opens (spec allows skipping the hash).
        REQUIRE_NOTHROW(open_bytes(std::move(bytes), VerifyHash::off));
    }
    SECTION("file length past declared payload") {
        auto bytes = sample_file();
        bytes.push_back(std::byte{0});  // trailing garbage
        REQUIRE_THROWS_AS(open_bytes(std::move(bytes)), FormatError);
    }
    SECTION("declared toc_count overflows the file") {
        auto bytes = sample_file();
        bytes[24] = std::byte{0xff};  // toc_count low byte huge
        bytes[25] = std::byte{0xff};
        REQUIRE_THROWS_AS(open_bytes(std::move(bytes)), FormatError);
    }
    SECTION("unknown dtype in a TOC entry") {
        auto bytes = sample_file();
        // First TOC entry dtype field at offset 80 + 6.
        bytes[nse::data::nsdb::header_size + 6] = std::byte{9};
        REQUIRE_THROWS_AS(open_bytes(std::move(bytes)), FormatError);
    }
}

#ifdef NSE_TEST_DATA_DIR
// Committed binaries: absence is a broken checkout, so these FAIL (not skip).
namespace {
std::filesystem::path data_dir() { return std::filesystem::path(NSE_TEST_DATA_DIR); }
std::filesystem::path processed(const char* name) {
    return data_dir() / "processed" / name;
}
}  // namespace

TEST_CASE("committed binaries open with hash verification on", "[data_library][committed]") {
    for (const char* name : {"photon.bin", "electron.bin", "relaxation.bin"}) {
        const auto path = processed(name);
        REQUIRE(std::filesystem::exists(path));
        const DataLibrary lib = DataLibrary::open(path, VerifyHash::on);
        // Every element Z = 1..100 present.
        REQUIRE(lib.elements().size() == 100);
        REQUIRE(lib.elements().front() == 1);
        REQUIRE(lib.elements().back() == 100);
    }
}

TEST_CASE("photon tables 1-7 present for a sample of elements", "[data_library][committed]") {
    const DataLibrary lib = DataLibrary::open(processed("photon.bin"));
    for (int z : {1, 6, 26, 82, 92}) {
        for (int table_id = 1; table_id <= 7; ++table_id)
            REQUIRE(lib.has(z, table_id, nse::data::nsdb::comp_e));
    }
}

TEST_CASE("committed array spot-checks against pinned Python-reader values",
          "[data_library][committed]") {
    // Regenerate with: python -c "from data_pipeline import binfmt; ...".
    const DataLibrary lib = DataLibrary::open(processed("photon.bin"));

    // H photoelectric (table 1): grid extent and a mid-grid sample.
    const auto he = lib.f64(1, 1, nse::data::nsdb::comp_e);
    const auto hs = lib.f64(1, 1, nse::data::nsdb::comp_value);
    REQUIRE(he.size() == 644);
    REQUIRE(he.front() == 9.837896659999999e-05);
    REQUIRE(he.back() == 103.216709);
    REQUIRE(hs.front() == 20323.568);
    REQUIRE(he[100] == 0.0005559043);
    REQUIRE(hs[100] == 79.98682);

    // Pb photoelectric first duplicate edge pair (below then above).
    const auto pe = lib.f64(82, 1, nse::data::nsdb::comp_e);
    const auto ps = lib.f64(82, 1, nse::data::nsdb::comp_value);
    REQUIRE(pe[29] == pe[30]);          // duplicate edge energy
    REQUIRE(pe[29] == 0.000111);
    REQUIRE(ps[29] == 2921535.51);      // below-edge value
    REQUIRE(ps[30] == 3414067.73);      // above-edge value

    // Pb incoherent (table 2), a mid-grid sample.
    const auto pie = lib.f64(82, 2, nse::data::nsdb::comp_e);
    const auto pis = lib.f64(82, 2, nse::data::nsdb::comp_value);
    REQUIRE(pie[100] == 1.0592483899999998);
    REQUIRE(pis[100] == 16.6795247);
}
#endif
