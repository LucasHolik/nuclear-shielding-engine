#include <catch2/catch_test_macros.hpp>

#include "nse/data/sha256.hpp"

#include <cstddef>
#include <span>
#include <string>
#include <vector>

using nse::data::sha256;
using nse::data::to_hex;

namespace {
std::span<const std::byte> bytes_of(const std::string& s) {
    return {reinterpret_cast<const std::byte*>(s.data()), s.size()};
}
}  // namespace

// FIPS 180-4 published vectors: empty string, "abc", and the two-block
// 56-character message.
TEST_CASE("SHA-256 FIPS 180-4 vectors", "[sha256]") {
    REQUIRE(to_hex(sha256(bytes_of(""))) ==
            "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    REQUIRE(to_hex(sha256(bytes_of("abc"))) ==
            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    REQUIRE(to_hex(sha256(bytes_of(
                "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"))) ==
            "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
}

// Exactly-one-block (55 bytes fits with padding) and exactly-64-byte inputs
// exercise the padding-block boundary logic.
TEST_CASE("SHA-256 block-boundary inputs", "[sha256]") {
    REQUIRE(to_hex(sha256(bytes_of(std::string(55, 'a')))) ==
            "9f4390f8d30c2dd92ec9f095b65e2b9ae9b0a925a5258e241c9f1e910f734318");
    REQUIRE(to_hex(sha256(bytes_of(std::string(64, 'a')))) ==
            "ffe054fe7ae0cb6dc65c3af9b61d5209f439851db43d0ba5997337df154668eb");
    // 1,000,000 'a's — the classic long-message vector.
    REQUIRE(to_hex(sha256(bytes_of(std::string(1000000, 'a')))) ==
            "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}
