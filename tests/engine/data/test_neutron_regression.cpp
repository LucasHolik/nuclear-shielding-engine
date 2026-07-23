// Phase 8 N1.7 — committed-binary regression in the Phase 2 idiom: the
// N1.5 thermal-point spot-check table (tests/references/
// neutron_thermal_reference.json, Mughabghab Atlas provenance) transcribed
// into Catch2 and run THROUGH THE FULL ENGINE STACK: DataLibrary ->
// NeutronData -> Material. The payload-hash pin ties this test to the
// exact committed bytes: regenerating neutron.bin without updating the
// pins fails the suite, by design. Data absence is a broken checkout —
// these tests FAIL, not skip (tests/CMakeLists.txt).

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "nse/data/data_library.hpp"
#include "nse/data/linear_xs_table.hpp"
#include "nse/data/material.hpp"
#include "nse/data/neutron_data.hpp"
#include "nse/data/neutron_tables.hpp"
#include "nse/data/sha256.hpp"

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <vector>

#ifdef NSE_TEST_DATA_DIR

using Catch::Matchers::WithinRel;
using nse::data::DataLibrary;
using nse::data::LinearXsTable;
using nse::data::Material;
using nse::data::NeutronBindOptions;
using nse::data::NeutronData;
using nse::data::NeutronThermalData;
namespace neutron = nse::data::neutron;

namespace
{

// Payload hashes of the committed binaries (data/processed/*.json). The
// pin: regenerated data must re-run the N1.5 gates and update BOTH the
// manifests and these constants together.
constexpr const char *kNeutronPayloadSha =
    "0649aaef04cf1274233c80c4d0c7448a04e96a6a69c3eada33b53eee15c7460f";
constexpr const char *kThermalPayloadSha =
    "3c078a72218a7173761f6a2265afd8cb60664311f9b2fc500d42ff8410c3114f";

constexpr double kThermalPointMev = 0.0253e-6; // 2200 m/s

// tests/references/neutron_thermal_reference.json transcribed (see its
// provenance note; values in barns at 0.0253 eV).
struct SpotCheck
{
  std::uint64_t za;
  std::vector<int> mts;
  double sigma_barns;
  double tolerance;
};
const std::vector<SpotCheck> kSpotChecks = {
    {1001, {102}, 0.3326, 0.02},      {1002, {102}, 0.000508, 0.03},
    {5010, {800, 801}, 3844.0, 0.02}, {7014, {600}, 1.83, 0.02},
    {11023, {102}, 0.53, 0.02},       {13027, {102}, 0.231, 0.03},
    {26056, {102}, 2.59, 0.03},       {82207, {102}, 0.712, 0.03},
    {82208, {102}, 0.00023, 0.15},
};

const DataLibrary &neutron_lib()
{
  static const DataLibrary lib = DataLibrary::open(
      std::filesystem::path(NSE_TEST_DATA_DIR) / "processed" / "neutron.bin");
  return lib;
}

const DataLibrary &thermal_lib()
{
  static const DataLibrary lib =
      DataLibrary::open(std::filesystem::path(NSE_TEST_DATA_DIR) / "processed" /
                        "neutron_thermal.bin");
  return lib;
}

const NeutronData &neutron_data()
{
  static const NeutronData data(neutron_lib());
  return data;
}

const NeutronThermalData &thermal_data()
{
  static const NeutronThermalData data(thermal_lib());
  return data;
}

} // namespace

TEST_CASE("neutron payload hashes match the committed pins",
          "[neutron][regression]")
{
  REQUIRE(nse::data::to_hex(neutron_lib().payload_sha256()) ==
          kNeutronPayloadSha);
  REQUIRE(nse::data::to_hex(thermal_lib().payload_sha256()) ==
          kThermalPayloadSha);
}

TEST_CASE("2200 m/s spot checks through the engine stack",
          "[neutron][regression]")
{
  const NeutronData &data = neutron_data();
  for(const SpotCheck &row : kSpotChecks)
  {
    const std::size_t index = data.index_of_za(row.za);
    REQUIRE(index != 0);
    double sigma = 0.0;
    for(const int mt : row.mts)
      sigma += data.xs(index, neutron::xs_base + mt).at(kThermalPointMev);
    INFO("ZA " << row.za);
    REQUIRE_THAT(sigma, WithinRel(row.sigma_barns, row.tolerance));
  }
}

TEST_CASE("B10 absorption is 1/v below 1 eV", "[neutron][regression]")
{
  const NeutronData &data = neutron_data();
  const std::size_t b10 = data.index_of_za(5010);
  const LinearXsTable a0 = data.xs(b10, neutron::xs_base + 800);
  const LinearXsTable a1 = data.xs(b10, neutron::xs_base + 801);
  const auto sigma = [&](double e) { return a0.at(e) + a1.at(e); };
  const double anchor = sigma(kThermalPointMev) * std::sqrt(kThermalPointMev);
  for(const double e_ev : {0.001, 0.01, 0.1, 1.0})
  {
    const double e = e_ev * 1e-6;
    REQUIRE_THAT(sigma(e) * std::sqrt(e), WithinRel(anchor, 0.02));
  }
}

TEST_CASE("evaluated Q anchors", "[neutron][regression]")
{
  const NeutronData &data = neutron_data();
  // H1 capture releases the deuteron binding energy.
  const LinearXsTable h1_cap =
      data.xs(data.index_of_za(1001), neutron::xs_base + 102);
  REQUIRE(h1_cap.has_q());
  REQUIRE_THAT(h1_cap.q_value(), WithinRel(2.224648, 1e-6));
  // B10 (n,alpha1) feeds the 478 keV Li-7* level.
  const LinearXsTable b10_a1 =
      data.xs(data.index_of_za(5010), neutron::xs_base + 801);
  REQUIRE_THAT(b10_a1.q_value(), WithinRel(2.311472, 1e-6));
}

TEST_CASE("every preset material binds and Sigma_t is the nuclide sum",
          "[neutron][regression]")
{
  // The preset compositions (app/src/model/preset_materials.cpp) — the D2
  // assertion that the committed subset covers what the presets need.
  const NeutronData &data = neutron_data();
  const NeutronThermalData &thermal = thermal_data();

  struct Preset
  {
    Material material;
    neutron::ThermalLaw law;
  };
  std::vector<Preset> presets;
  presets.push_back(
      {Material::from_atom_fractions("Water", {{1, 2.0}, {8, 1.0}}, 1.0),
       neutron::ThermalLaw::h_in_h2o});
  presets.push_back(
      {Material::from_atom_fractions("Aluminium", {{13, 1.0}}, 2.70),
       neutron::ThermalLaw::none});
  presets.push_back({Material::from_atom_fractions("Iron", {{26, 1.0}}, 7.874),
                     neutron::ThermalLaw::none});
  presets.push_back({Material::from_atom_fractions("Lead", {{82, 1.0}}, 11.35),
                     neutron::ThermalLaw::none});
  presets.push_back({Material::from_weight_fractions("Concrete",
                                                     {{1, 0.022100},
                                                      {6, 0.002484},
                                                      {8, 0.574930},
                                                      {11, 0.015208},
                                                      {12, 0.001266},
                                                      {13, 0.019953},
                                                      {14, 0.304627},
                                                      {19, 0.010045},
                                                      {20, 0.042951},
                                                      {26, 0.006435}},
                                                     2.3),
                     neutron::ThermalLaw::h_in_h2o});
  presets.push_back(
      {Material::from_weight_fractions("Steel", {{6, 0.01}, {26, 0.99}}, 7.85),
       neutron::ThermalLaw::none});
  presets.push_back(
      {Material::from_weight_fractions(
           "Air", {{7, 0.755}, {8, 0.232}, {18, 0.013}}, 1.205e-3),
       neutron::ThermalLaw::none});
  presets.push_back(
      {Material::from_weight_fractions(
           "Borated resin", {{1, 0.1365}, {5, 0.05}, {6, 0.8135}}, 0.95),
       neutron::ThermalLaw::h_in_ch2});

  for(Preset &p : presets)
  {
    NeutronBindOptions opts;
    opts.thermal_law = p.law;
    opts.thermal = p.law == neutron::ThermalLaw::none ? nullptr : &thermal;
    p.material.bind_neutron(data, opts);
    REQUIRE(p.material.is_neutron_bound());
    REQUIRE(p.material.neutron_nuclide_count() >= 1);

    // Sigma_t on the flat union grid equals the walked channel sum (the
    // flight-step/collision identity the transport loop relies on). Below a
    // thermal cutoff the free elastic is gated off and replaced by the thermal
    // channels, so the invariant is the GATED channel sum (neutron_channel_xs),
    // not the raw free per-nuclide total (N4-D4). It holds identically below,
    // at, and above the cutoff. 1e-6 MeV is below the H thermal cutoffs
    // (~4.9e-6), so the thermal region is exercised for Water/Concrete/resin.
    for(const double e : {p.material.neutron_e_min(), 1.0e-6, 1.0, 19.0})
    {
      double expected = 0.0;
      for(std::size_t i = 0; i < p.material.neutron_nuclide_count(); ++i)
      {
        const double density = p.material.neutron_nuclide_density(i);
        for(std::size_t c = 0;
            c < p.material.neutron_nuclide_channel_count(i); ++c)
          expected += density * p.material.neutron_channel_xs(i, c, e);
      }
      INFO(p.material.name() << " at " << e << " MeV");
      REQUIRE_THAT(p.material.neutron_sigma_total(e),
                   WithinRel(expected, 1e-9));
    }
  }

  // The borated-resin story in one number: its thermal-point macroscopic
  // total is boron-dominated (B10 absorption), far above its fast value.
  Material &resin = presets.back().material;
  REQUIRE(resin.neutron_sigma_total(kThermalPointMev) >
          10.0 * resin.neutron_sigma_total(1.0));
  REQUIRE(resin.neutron_thermal_law() == neutron::ThermalLaw::h_in_ch2);
  REQUIRE_THAT(resin.neutron_thermal_cutoff(), WithinRel(4.9e-6, 1e-3));
}

TEST_CASE("thermal library carries both v1 laws", "[neutron][regression]")
{
  const NeutronThermalData &thermal = thermal_data();
  REQUIRE(thermal.law_count() == 2);
  const std::size_t h2o = thermal.index_of_law(neutron::ThermalLaw::h_in_h2o);
  const std::size_t ch2 = thermal.index_of_law(neutron::ThermalLaw::h_in_ch2);
  REQUIRE(h2o != 0);
  REQUIRE(ch2 != 0);
  REQUIRE_THAT(thermal.cutoff_energy(h2o), WithinRel(10.0e-6, 1e-6));
  REQUIRE_THAT(thermal.cutoff_energy(ch2), WithinRel(4.9e-6, 1e-3));
  // H in H2O has no elastic reaction; H in CH2 carries the incoherent
  // two-parameter form.
  REQUIRE_FALSE(thermal.has_elastic(h2o));
  REQUIRE(thermal.has_elastic(ch2));
  REQUIRE_THAT(thermal.elastic_bound_xs(ch2), WithinRel(81.8135, 1e-6));
  REQUIRE(thermal.elastic_debye_waller(ch2) > 0.0);
  // The bound inelastic xs at the thermal point: water's famous ~80 b
  // per H atom scale.
  REQUIRE(thermal.inelastic_xs(h2o).at(kThermalPointMev) > 50.0);
}

#endif // NSE_TEST_DATA_DIR
