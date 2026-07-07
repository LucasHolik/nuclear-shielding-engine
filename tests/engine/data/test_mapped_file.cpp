#include <catch2/catch_test_macros.hpp>

#include "nse/data/errors.hpp"
#include "nse/data/mapped_file.hpp"

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

using nse::data::IoError;
using nse::data::MappedFile;

namespace {

std::filesystem::path scratch_file(const std::string& name,
                                   const std::string& contents) {
    auto path = std::filesystem::temp_directory_path() /
                ("nse_mapped_" + name);
    std::ofstream out(path, std::ios::binary);
    out.write(contents.data(), static_cast<std::streamsize>(contents.size()));
    out.close();
    return path;
}

std::string as_string(std::span<const std::byte> bytes) {
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

}  // namespace

TEST_CASE("mapped file exposes the file's bytes", "[mapped_file]") {
    const std::string contents = "the quick brown fox\x00\x01\x02 jumps";
    const auto path = scratch_file("basic.bin", contents);
    const MappedFile f = MappedFile::map(path);
    REQUIRE(f.size() == contents.size());
    REQUIRE(as_string(f.bytes()) == contents);
    std::filesystem::remove(path);
}

TEST_CASE("buffer-backed variant equals the mapped variant", "[mapped_file]") {
    const std::string contents(4096, 'Z');
    const auto path = scratch_file("buffered.bin", contents);
    const MappedFile mapped = MappedFile::map(path);
    const MappedFile read = MappedFile::read(path);
    REQUIRE(read.is_mapped() == false);
    REQUIRE(as_string(mapped.bytes()) == as_string(read.bytes()));
    std::filesystem::remove(path);
}

TEST_CASE("missing file throws IoError", "[mapped_file]") {
    const auto path = std::filesystem::temp_directory_path() /
                      "nse_mapped_does_not_exist_9f2a.bin";
    std::filesystem::remove(path);
    REQUIRE_THROWS_AS(MappedFile::map(path), IoError);
    REQUIRE_THROWS_AS(MappedFile::read(path), IoError);
}

TEST_CASE("empty file maps without UB", "[mapped_file]") {
    const auto path = scratch_file("empty.bin", "");
    const MappedFile f = MappedFile::map(path);
    REQUIRE(f.size() == 0);
    REQUIRE(f.bytes().empty());
    std::filesystem::remove(path);
}

TEST_CASE("move transfers ownership", "[mapped_file]") {
    const std::string contents = "movable payload";
    const auto path = scratch_file("move.bin", contents);
    MappedFile a = MappedFile::map(path);
    const bool was_mapped = a.is_mapped();
    MappedFile b = std::move(a);
    REQUIRE(as_string(b.bytes()) == contents);
    REQUIRE(b.is_mapped() == was_mapped);
    REQUIRE(a.size() == 0);       // NOLINT(bugprone-use-after-move) — checking moved-from
    REQUIRE(a.bytes().empty());
    std::filesystem::remove(path);
}

TEST_CASE("from_buffer wraps an in-memory buffer", "[mapped_file]") {
    std::vector<std::byte> buf(3);
    buf[0] = std::byte{'a'};
    buf[1] = std::byte{'b'};
    buf[2] = std::byte{'c'};
    const MappedFile f = MappedFile::from_buffer(std::move(buf), "<mem>");
    REQUIRE(f.size() == 3);
    REQUIRE(as_string(f.bytes()) == "abc");
    REQUIRE(f.path() == "<mem>");
}
