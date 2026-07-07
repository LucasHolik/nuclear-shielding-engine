#include <catch2/catch_test_macros.hpp>

#include "nse/data/atomic_weight.hpp"
#include "nse/data/data_library.hpp"
#include "nse/data/sha256.hpp"

#include <filesystem>

using nse::data::atomic_weight_amu;
using nse::data::DataLibrary;
using nse::data::RangeError;

// Spot values against data/processed/photon.json's atomic_weight_amu (the
// generated header copies them verbatim; full-precision literals).
TEST_CASE("atomic weights match the manifest", "[atomic_weight]") {
    REQUIRE(atomic_weight_amu(1) == 1.0079817494384138);   // H
    REQUIRE(atomic_weight_amu(26) == 55.84514363816803);   // Fe
    REQUIRE(atomic_weight_amu(82) == 207.21690757275502);  // Pb
    REQUIRE(atomic_weight_amu(92) == 238.0289089938894);   // U
}

TEST_CASE("atomic weight is out of range outside 1..100", "[atomic_weight]") {
    REQUIRE_THROWS_AS(atomic_weight_amu(0), RangeError);
    REQUIRE_THROWS_AS(atomic_weight_amu(101), RangeError);
    REQUIRE_THROWS_AS(atomic_weight_amu(-5), RangeError);
    REQUIRE_NOTHROW(atomic_weight_amu(1));
    REQUIRE_NOTHROW(atomic_weight_amu(100));
}

#ifdef NSE_TEST_DATA_DIR
// Drift protection (plan.txt step 4): the header's embedded payload hash
// must equal photon.bin's actual payload hash. Regenerating the binary
// without regenerating the header fails here — CI runs no Python, so this
// is the C++-side tie-down.
TEST_CASE("generated header hash matches photon.bin payload", "[atomic_weight][committed]") {
    const auto path =
        std::filesystem::path(NSE_TEST_DATA_DIR) / "processed" / "photon.bin";
    const DataLibrary lib = DataLibrary::open(path);
    REQUIRE(nse::data::to_hex(lib.payload_sha256()) ==
            nse::data::photon_payload_sha256);
}
#endif
