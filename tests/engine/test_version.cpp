#include <catch2/catch_test_macros.hpp>

#include "nse/version.hpp"

#include <string>

TEST_CASE("version string is non-empty", "[version]") {
    REQUIRE_FALSE(nse::version().empty());
}

TEST_CASE("version components compose the version string", "[version]") {
    const std::string composed = std::to_string(nse::version_major()) + "." +
                                 std::to_string(nse::version_minor()) + "." +
                                 std::to_string(nse::version_patch());
    REQUIRE(composed == std::string(nse::version()));
}

// The engine's version is written by hand in engine/src/version.cpp; the
// CMake project() version is configured in the top-level CMakeLists.txt.
// Comparing the two catches the classic drift bug where one is bumped and
// the other forgotten.
TEST_CASE("compiled-in version matches the CMake project version", "[version]") {
    REQUIRE(std::string(nse::version()) == NSE_CMAKE_PROJECT_VERSION);
    REQUIRE(nse::version_major() == NSE_CMAKE_PROJECT_VERSION_MAJOR);
    REQUIRE(nse::version_minor() == NSE_CMAKE_PROJECT_VERSION_MINOR);
    REQUIRE(nse::version_patch() == NSE_CMAKE_PROJECT_VERSION_PATCH);
}
