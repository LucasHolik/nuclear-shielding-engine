// Phase 3 acceptance gate — the closed-form Beer-Lambert baseline. Two
// layers, mirroring the module split:
//   * pure-math cases exercise T = exp(-mu x) and the engineering
//     thicknesses with no data at all (exact identities);
//   * data-backed cases run the adapter through the full
//     DataLibrary -> Material stack (the same stack the XCOM regression
//     uses) and check that it adds no error over Material's own totals.
// These graduate into permanent regressions (CLAUDE.md standing
// convention): Phase 4's scatter-disabled MC must reproduce them.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "nse/data/data_library.hpp"
#include "nse/data/errors.hpp"
#include "nse/data/material.hpp"
#include "nse/physics/attenuation.hpp"

#include <cmath>
#include <filesystem>
#include <limits>
#include <stdexcept>

using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using nse::data::EdgeSide;
using nse::data::Material;
using nse::data::RangeError;
using nse::physics::Coherent;
using nse::physics::Curve;

namespace phys = nse::physics;

// ---------------------------------------------------------------------------
// Pure math — no data, exact identities.
// ---------------------------------------------------------------------------

TEST_CASE("transmission at zero thickness is exactly 1", "[attenuation]") {
    for (double mu : {0.0, 0.1, 1.0, 42.0}) {
        REQUIRE(phys::uncollided_transmission(mu, 0.0) == 1.0);
    }
}

TEST_CASE("one mean free path attenuates by e", "[attenuation]") {
    const double mu = 2.5;
    const double mfp = phys::mean_free_path(mu);
    REQUIRE_THAT(phys::uncollided_transmission(mu, mfp),
                 WithinRel(1.0 / std::exp(1.0), 1e-15));
}

TEST_CASE("HVL halves and TVL tenths the beam", "[attenuation]") {
    const double mu = 0.7;
    REQUIRE_THAT(phys::uncollided_transmission(mu, phys::half_value_layer(mu)),
                 WithinRel(0.5, 1e-15));
    REQUIRE_THAT(phys::uncollided_transmission(mu, phys::tenth_value_layer(mu)),
                 WithinRel(0.1, 1e-15));
}

TEST_CASE("engineering thicknesses match their closed forms", "[attenuation]") {
    const double mu = 1.3;
    REQUIRE_THAT(phys::mean_free_path(mu), WithinRel(1.0 / mu, 1e-15));
    REQUIRE_THAT(phys::half_value_layer(mu),
                 WithinRel(std::log(2.0) / mu, 1e-15));
    REQUIRE_THAT(phys::tenth_value_layer(mu),
                 WithinRel(std::log(10.0) / mu, 1e-15));
    // HVL < MFP < TVL for any positive mu (ln2 < 1 < ln10).
    REQUIRE(phys::half_value_layer(mu) < phys::mean_free_path(mu));
    REQUIRE(phys::mean_free_path(mu) < phys::tenth_value_layer(mu));
}

TEST_CASE("transmission is monotone decreasing and bounded in (0,1]",
          "[attenuation]") {
    const double mu = 0.9;
    double prev = phys::uncollided_transmission(mu, 0.0);
    REQUIRE(prev == 1.0);
    for (double x = 0.5; x <= 20.0; x += 0.5) {
        const double t = phys::uncollided_transmission(mu, x);
        REQUIRE(t > 0.0);
        REQUIRE(t <= 1.0);
        REQUIRE(t < prev);
        prev = t;
    }
}

TEST_CASE("a transparent medium (mu == 0) never attenuates", "[attenuation]") {
    REQUIRE(std::isinf(phys::mean_free_path(0.0)));
    REQUIRE(std::isinf(phys::half_value_layer(0.0)));
    REQUIRE(std::isinf(phys::tenth_value_layer(0.0)));
    for (double x : {0.0, 1.0, 1e6}) {
        REQUIRE(phys::uncollided_transmission(0.0, x) == 1.0);
    }
}

// ---------------------------------------------------------------------------
// Data-backed — through the full DataLibrary -> Material stack.
// ---------------------------------------------------------------------------

#ifdef NSE_TEST_DATA_DIR

using nse::data::DataLibrary;

namespace {

// Water is 2:1 H:O by atoms; lead is elemental. Clean densities.
Material water(const DataLibrary& lib) {
    Material m = Material::from_atom_fractions("Water", {{1, 2.0}, {8, 1.0}},
                                               1.0);
    m.bind(lib);
    return m;
}
Material lead(const DataLibrary& lib) {
    Material m = Material::from_atom_fractions("Lead", {{82, 1.0}}, 11.35);
    m.bind(lib);
    return m;
}

}  // namespace

TEST_CASE("adapter mu equals Material's total bit-for-bit",
          "[attenuation][committed]") {
    const DataLibrary lib = DataLibrary::open(
        std::filesystem::path(NSE_TEST_DATA_DIR) / "processed" / "photon.bin");
    const Material pb = lead(lib);
    const Material h2o = water(lib);

    // Energies well away from absorption edges (0.1 / 1 / 10 MeV).
    for (double e : {0.1, 1.0, 10.0}) {
        for (const Material* mat : {&pb, &h2o}) {
            REQUIRE(phys::linear_attenuation(*mat, e, Coherent::exclude) ==
                    mat->sigma_macro_total_without_coherent(e));
            REQUIRE(phys::linear_attenuation(*mat, e, Coherent::include) ==
                    mat->sigma_macro_total(e));
        }
    }
}

TEST_CASE("out-of-window energy propagates RangeError",
          "[attenuation][committed]") {
    const DataLibrary lib = DataLibrary::open(
        std::filesystem::path(NSE_TEST_DATA_DIR) / "processed" / "photon.bin");
    const Material pb = lead(lib);
    // The transport window tops out at 100 MeV; 1 GeV is off the grid.
    REQUIRE_THROWS_AS(phys::linear_attenuation(pb, 1000.0), RangeError);
    REQUIRE_THROWS_AS(
        phys::attenuation_vs_energy(pb, 1.0, 1000.0, 16), RangeError);
}

TEST_CASE("transmission_vs_thickness matches exp(-mu x) at every point",
          "[attenuation][committed]") {
    const DataLibrary lib = DataLibrary::open(
        std::filesystem::path(NSE_TEST_DATA_DIR) / "processed" / "photon.bin");
    const Material pb = lead(lib);

    const double e = 1.0;
    const double mu = phys::linear_attenuation(pb, e, Coherent::exclude);
    const Curve curve =
        phys::transmission_vs_thickness(pb, e, 0.0, 10.0, 64, Coherent::exclude);

    REQUIRE(curve.x.size() == 64);
    REQUIRE(curve.y.size() == 64);
    REQUIRE(curve.x.front() == 0.0);
    REQUIRE(curve.y.front() == 1.0);
    REQUIRE(curve.x.back() == 10.0);  // endpoint lands exactly on x_max
    for (std::size_t i = 0; i < curve.x.size(); ++i) {
        REQUIRE_THAT(curve.y[i],
                     WithinRel(std::exp(-mu * curve.x[i]), 1e-12));
    }

    // The HVL point transmits exactly one half.
    const double hvl = phys::half_value_layer(mu);
    const Curve at_hvl =
        phys::transmission_vs_thickness(pb, e, hvl, hvl, 2, Coherent::exclude);
    REQUIRE_THAT(at_hvl.y.front(), WithinRel(0.5, 1e-12));
}

TEST_CASE("lead HVL at 1 MeV is order ~0.9 cm", "[attenuation][committed]") {
    // A smoke check that mu is physical (not a unit slip): NIST puts the
    // lead HVL near 1 MeV around 0.9 cm. Loose tolerance — this catches a
    // factor-of-ten error, not a percent-level one.
    const DataLibrary lib = DataLibrary::open(
        std::filesystem::path(NSE_TEST_DATA_DIR) / "processed" / "photon.bin");
    const Material pb = lead(lib);
    const double mu = phys::linear_attenuation(pb, 1.0, Coherent::exclude);
    const double hvl = phys::half_value_layer(mu);
    REQUIRE_THAT(hvl, WithinAbs(0.9, 0.3));
}

TEST_CASE("attenuation_vs_energy endpoints and spacing", "[attenuation][committed]") {
    const DataLibrary lib = DataLibrary::open(
        std::filesystem::path(NSE_TEST_DATA_DIR) / "processed" / "photon.bin");
    const Material h2o = water(lib);

    const Curve curve =
        phys::attenuation_vs_energy(h2o, 0.01, 10.0, 32, Coherent::exclude);
    REQUIRE(curve.x.size() == 32);
    REQUIRE(curve.x.front() == 0.01);
    REQUIRE(curve.x.back() == 10.0);
    // Log-spaced and ascending; each mu matches the adapter at that energy.
    for (std::size_t i = 0; i < curve.x.size(); ++i) {
        if (i > 0) REQUIRE(curve.x[i] > curve.x[i - 1]);
        REQUIRE_THAT(curve.y[i],
                     WithinRel(phys::linear_attenuation(h2o, curve.x[i],
                                                        Coherent::exclude),
                               1e-15));
        REQUIRE(curve.y[i] > 0.0);
    }
    // Photon attenuation in water falls monotonically across this band
    // (photoelectric + Compton, no edges), so higher energy penetrates
    // further.
    REQUIRE(curve.y.front() > curve.y.back());
}

TEST_CASE("with-coherent total is at least the without-coherent total",
          "[attenuation][committed]") {
    const DataLibrary lib = DataLibrary::open(
        std::filesystem::path(NSE_TEST_DATA_DIR) / "processed" / "photon.bin");
    const Material pb = lead(lib);
    for (double e : {0.1, 1.0, 10.0}) {
        const double with = phys::linear_attenuation(pb, e, Coherent::include);
        const double without =
            phys::linear_attenuation(pb, e, Coherent::exclude);
        REQUIRE(with >= without);  // coherent scattering only adds removal
    }
}

TEST_CASE("degenerate curve arguments are rejected", "[attenuation]") {
    // These need no data — the argument checks fire before any lookup, so a
    // default-constructed (unbound) Material would still reach them, but we
    // build a real one to keep the call well-formed.
    const Material unbound =
        Material::from_atom_fractions("Pb", {{82, 1.0}}, 11.35);
    REQUIRE_THROWS_AS(
        phys::transmission_vs_thickness(unbound, 1.0, 0.0, 1.0, 1),
        std::invalid_argument);
    REQUIRE_THROWS_AS(
        phys::transmission_vs_thickness(unbound, 1.0, 2.0, 1.0, 8),
        std::invalid_argument);
    REQUIRE_THROWS_AS(
        phys::attenuation_vs_energy(unbound, 1.0, 10.0, 1),
        std::invalid_argument);
    REQUIRE_THROWS_AS(
        phys::attenuation_vs_energy(unbound, 0.0, 10.0, 8),
        std::invalid_argument);
}

#endif  // NSE_TEST_DATA_DIR
