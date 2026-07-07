#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "nse/data/atomic_weight.hpp"
#include "nse/data/data_library.hpp"
#include "nse/data/errors.hpp"
#include "nse/data/material.hpp"
#include "nse/data/photon_tables.hpp"

#include <filesystem>
#include <stdexcept>

using Catch::Matchers::WithinRel;
using nse::data::atomic_weight_amu;
using nse::data::DataLibrary;
using nse::data::kAvogadro;
using nse::data::kBarnCm2;
using nse::data::Material;
using nse::data::PhotonProcess;
using nse::data::RangeError;

TEST_CASE("lead number density hand-check", "[material]") {
    const Material pb =
        Material::from_atom_fractions("Pb", {{82, 1.0}}, 11.35);
    // N = rho * N_A / A * (cm^2/barn), atoms/(barn*cm).
    const double expected =
        11.35 * kAvogadro * kBarnCm2 / atomic_weight_amu(82);
    REQUIRE_THAT(pb.number_density(82), WithinRel(expected, 1e-15));
    REQUIRE_THAT(pb.number_density(82), WithinRel(0.03298538638889854, 1e-14));
    REQUIRE(pb.mass_fraction(82) == 1.0);
    REQUIRE(pb.density() == 11.35);
}

TEST_CASE("water: weight fractions == atom fractions", "[material]") {
    // Water is 2:1 H:O by atoms.
    const Material by_atom =
        Material::from_atom_fractions("H2O", {{1, 2.0}, {8, 1.0}}, 1.0);
    const double a_h = atomic_weight_amu(1), a_o = atomic_weight_amu(8);
    const double m = 2.0 * a_h + a_o;
    const Material by_weight = Material::from_weight_fractions(
        "H2O", {{1, 2.0 * a_h / m}, {8, a_o / m}}, 1.0);

    for (int z : {1, 8}) {
        REQUIRE_THAT(by_weight.mass_fraction(z),
                     WithinRel(by_atom.mass_fraction(z), 1e-15));
        REQUIRE_THAT(by_weight.number_density(z),
                     WithinRel(by_atom.number_density(z), 1e-15));
    }
}

TEST_CASE("composition validation errors", "[material]") {
    REQUIRE_THROWS_AS(Material::from_atom_fractions("empty", {}, 1.0),
                      std::invalid_argument);
    REQUIRE_THROWS_AS(
        Material::from_atom_fractions("bad density", {{1, 1.0}}, 0.0),
        std::invalid_argument);
    REQUIRE_THROWS_AS(
        Material::from_atom_fractions("bad Z", {{101, 1.0}}, 1.0), RangeError);
    REQUIRE_THROWS_AS(
        Material::from_atom_fractions("bad frac", {{1, -0.5}}, 1.0),
        std::invalid_argument);
}

TEST_CASE("photon accessors require bind", "[material]") {
    const Material pb =
        Material::from_atom_fractions("Pb", {{82, 1.0}}, 11.35);
    REQUIRE_FALSE(pb.is_bound());
    REQUIRE_THROWS_AS(pb.mu_rho(PhotonProcess::photoelectric, 1.0),
                      std::logic_error);
}

#ifdef NSE_TEST_DATA_DIR
namespace {
DataLibrary photon_lib() {
    return DataLibrary::open(
        std::filesystem::path(NSE_TEST_DATA_DIR) / "processed" / "photon.bin");
}
}  // namespace

TEST_CASE("single-element mu_rho equals sigma * conversion", "[material][committed]") {
    const DataLibrary lib = photon_lib();
    Material fe = Material::from_atom_fractions("Fe", {{26, 1.0}}, 7.874);
    fe.bind(lib);
    REQUIRE(fe.is_bound());

    // At 0.1 MeV Fe photoelectric mu/rho must equal sigma(barns) * N_A/A * 1e-24.
    const nse::data::CrossSectionTable pe(lib, 26, 1);
    const double sigma = pe.at(0.1);
    const double expected = sigma * kAvogadro * kBarnCm2 / atomic_weight_amu(26);
    REQUIRE_THAT(fe.mu_rho(PhotonProcess::photoelectric, 0.1),
                 WithinRel(expected, 1e-15));
    // Sigma_macro = rho * mu/rho.
    REQUIRE_THAT(fe.sigma_macro(PhotonProcess::photoelectric, 0.1),
                 WithinRel(7.874 * expected, 1e-15));
}

TEST_CASE("mixture rule is linear", "[material][committed]") {
    const DataLibrary lib = photon_lib();
    // A two-element material's mu/rho equals the mass-weighted sum of the
    // pure-element mu/rho values (the rule is exactly linear).
    Material h2o = Material::from_atom_fractions("H2O", {{1, 2.0}, {8, 1.0}}, 1.0);
    h2o.bind(lib);
    Material h = Material::from_atom_fractions("H", {{1, 1.0}}, 1.0);
    Material o = Material::from_atom_fractions("O", {{8, 1.0}}, 1.0);
    h.bind(lib);
    o.bind(lib);

    const double energy = 0.15;
    const double expected =
        h2o.mass_fraction(1) * h.mu_rho(PhotonProcess::incoherent, energy) +
        h2o.mass_fraction(8) * o.mu_rho(PhotonProcess::incoherent, energy);
    REQUIRE_THAT(h2o.mu_rho(PhotonProcess::incoherent, energy),
                 WithinRel(expected, 1e-14));
}

TEST_CASE("pair production is zero below threshold, positive above", "[material][committed]") {
    const DataLibrary lib = photon_lib();
    Material pb = Material::from_atom_fractions("Pb", {{82, 1.0}}, 11.35);
    pb.bind(lib);

    // Below 2 m_e c^2 both pair terms are exactly zero (no coverage == 0).
    REQUIRE(pb.mu_rho(PhotonProcess::pair_nuclear, 0.5) == 0.0);
    REQUIRE(pb.mu_rho(PhotonProcess::pair_electron, 0.5) == 0.0);
    // Above threshold, nuclear pair is positive.
    REQUIRE(pb.mu_rho(PhotonProcess::pair_nuclear, 10.0) > 0.0);

    // At 100 keV (no pair) total-without-coherent equals photoelectric +
    // incoherent exactly (both pair terms zero).
    const double total =
        pb.mu_rho_total_without_coherent(0.1);
    const double sum = pb.mu_rho(PhotonProcess::photoelectric, 0.1) +
                       pb.mu_rho(PhotonProcess::incoherent, 0.1);
    REQUIRE_THAT(total, WithinRel(sum, 1e-15));

    // With-coherent total adds exactly the coherent term.
    REQUIRE_THAT(pb.mu_rho_total(0.1),
                 WithinRel(total + pb.mu_rho(PhotonProcess::coherent, 0.1),
                           1e-15));
}

TEST_CASE("out-of-window energy propagates RangeError", "[material][committed]") {
    const DataLibrary lib = photon_lib();
    Material h = Material::from_atom_fractions("H", {{1, 1.0}}, 1.0);
    h.bind(lib);
    // Above the photoelectric grid end (~103 MeV): a non-threshold process
    // out of range is a hard error, never extrapolation.
    REQUIRE_THROWS_AS(h.mu_rho(PhotonProcess::photoelectric, 1e4), RangeError);
}
#endif
