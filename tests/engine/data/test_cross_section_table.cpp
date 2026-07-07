#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "nse/data/cross_section_table.hpp"
#include "nse/data/data_library.hpp"
#include "nse/data/errors.hpp"
#include "nsdb_builder.hpp"

#include <cmath>
#include <filesystem>
#include <utility>
#include <vector>

using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using nse::data::CrossSectionTable;
using nse::data::DataLibrary;
using nse::data::EdgeSide;
using nse::data::MappedFile;
using nse::data::RangeError;
using nse::test::NsdbBuilder;

namespace {
DataLibrary open(NsdbBuilder& b) {
    return DataLibrary::from_file(
        MappedFile::from_buffer(b.build(), "<synthetic>"));
}
}  // namespace

// A pure power law sigma = C * E^n is exactly linear in (ln E, ln sigma), so
// log-log interpolation must reproduce it to floating-point precision at any
// interior energy — the sharpest possible correctness oracle.
TEST_CASE("log-log reproduces a power law", "[cross_section]") {
    constexpr double C = 3.7, n = -2.5;
    std::vector<double> e, sigma;
    for (int i = 0; i <= 20; ++i) {
        const double energy = std::pow(10.0, -3.0 + 0.3 * i);
        e.push_back(energy);
        sigma.push_back(C * std::pow(energy, n));
    }
    NsdbBuilder b;
    b.xs_table(1, 1, e, sigma);
    const DataLibrary lib = open(b);
    const CrossSectionTable table(lib, 1, 1);

    for (double energy : {1.3e-3, 4.4e-2, 0.17, 2.9, 55.0}) {
        REQUIRE_THAT(table.at(energy), WithinRel(C * std::pow(energy, n), 1e-13));
    }
    // Exact grid points return the tabulated value.
    REQUIRE(table.at(e[7]) == sigma[7]);
    REQUIRE(table.e_min() == e.front());
    REQUIRE(table.e_max() == e.back());
    REQUIRE(table.size() == e.size());
    // Inclusive endpoints do not throw.
    REQUIRE_NOTHROW(table.at(e.front()));
    REQUIRE_NOTHROW(table.at(e.back()));
}

TEST_CASE("out-of-window lookup is a hard error", "[cross_section]") {
    const std::vector<double> e = {1e-2, 1e-1, 1.0};
    const std::vector<double> sigma = {5.0, 2.0, 1.0};
    NsdbBuilder b;
    b.xs_table(1, 1, e, sigma);
    const DataLibrary lib = open(b);
    const CrossSectionTable table(lib, 1, 1);
    REQUIRE_THROWS_AS(table.at(9e-3), RangeError);
    REQUIRE_THROWS_AS(table.at(1.01), RangeError);
}

// Duplicate edge pair: the zero-width segment is never used, and each
// interpolation segment stops at the edge so the discontinuity is never
// smeared. at() at the edge energy returns the above value by default;
// EdgeSide::below returns the pre-edge value.
TEST_CASE("duplicate edge is not smeared", "[cross_section]") {
    // Two straight log-log branches meeting at a jump at E = 0.1.
    const std::vector<double> e = {1e-2, 0.1, 0.1, 1.0};
    const std::vector<double> sigma = {10.0, 20.0, 200.0, 40.0};
    NsdbBuilder b;
    b.xs_table(1, 1, e, sigma);
    const DataLibrary lib = open(b);
    const CrossSectionTable table(lib, 1, 1);

    // Exactly at the edge: above-side is the post-edge branch value.
    REQUIRE(table.at(0.1, EdgeSide::above) == 200.0);
    REQUIRE(table.at(0.1, EdgeSide::below) == 20.0);
    REQUIRE(table.at(0.1) == 200.0);  // default is above

    // Just below the edge uses only the lower branch (10 -> 20 over
    // [1e-2, 0.1]); just above uses only the upper branch (200 -> 40).
    const double just_below = 0.1 * (1.0 - 1e-9);
    const double just_above = 0.1 * (1.0 + 1e-9);
    REQUIRE(table.at(just_below, EdgeSide::below) < 20.0);
    REQUIRE(table.at(just_below, EdgeSide::below) > 19.9);
    REQUIRE(table.at(just_above, EdgeSide::above) < 200.0);
    REQUIRE(table.at(just_above, EdgeSide::above) > 199.0);

    // The zero-width segment [0.1, 0.1] is never divided by: no NaN/inf.
    REQUIRE(std::isfinite(table.at(0.1, EdgeSide::above)));
    REQUIRE(std::isfinite(table.at(0.1, EdgeSide::below)));
}

TEST_CASE("two-point table interpolates", "[cross_section]") {
    const std::vector<double> e = {1.0, 10.0};
    const std::vector<double> sigma = {100.0, 1.0};  // slope -2 in log-log
    NsdbBuilder b;
    b.xs_table(1, 1, e, sigma);
    const DataLibrary lib = open(b);
    const CrossSectionTable table(lib, 1, 1);
    // At E = sqrt(10), sigma = 100 * (sqrt10)^-2 = 10.
    REQUIRE_THAT(table.at(std::sqrt(10.0)), WithinRel(10.0, 1e-13));
}

#ifdef NSE_TEST_DATA_DIR
namespace {
std::filesystem::path photon_bin() {
    return std::filesystem::path(NSE_TEST_DATA_DIR) / "processed" / "photon.bin";
}
}  // namespace

// Committed data through CrossSectionTable, vs values the Python reader's
// identical log-log rule produced (pinned here; regenerate as noted).
TEST_CASE("committed H/Pb interpolation matches pinned values",
          "[cross_section][committed]") {
    const DataLibrary lib = DataLibrary::open(photon_bin());

    const CrossSectionTable h_pe(lib, 1, 1);
    REQUIRE_THAT(h_pe.at(1e-2), WithinRel(0.004555533286834654, 1e-12));

    const CrossSectionTable pb_pe(lib, 82, 1);
    REQUIRE_THAT(pb_pe.at(1.0), WithinRel(6.23139485, 1e-7));
}
#endif
