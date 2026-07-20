// Phase 8 N1 (D4/D7): NeutronData directory views and Material's neutron
// binding — nuclide expansion through the committed abundance directory,
// the material-level union grid + flat Sigma_t, and the thermal-law
// declaration's hard-error paths. Synthetic NSDB fixtures with closed-form
// expectations throughout.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "nsdb_builder.hpp"
#include "nse/data/data_library.hpp"
#include "nse/data/errors.hpp"
#include "nse/data/material.hpp"
#include "nse/data/neutron_data.hpp"
#include "nse/data/neutron_tables.hpp"

#include <stdexcept>
#include <vector>

using Catch::Matchers::WithinRel;
using nse::data::DataLibrary;
using nse::data::FormatError;
using nse::data::MappedFile;
using nse::data::Material;
using nse::data::NeutronBindOptions;
using nse::data::NeutronData;
using nse::data::NeutronThermalData;
using nse::data::RangeError;
using nse::data::VerifyHash;
using nse::test::NsdbBuilder;
namespace neutron = nse::data::neutron;
namespace nsdb = nse::data::nsdb;

namespace
{

DataLibrary open_bytes(std::vector<std::byte> bytes)
{
  return DataLibrary::from_file(
      MappedFile::from_buffer(std::move(bytes), "<synthetic>"), VerifyHash::on);
}

void add_nuclide(NsdbBuilder &b, std::uint16_t index,
                 const std::vector<double> &grid,
                 const std::vector<double> &total)
{
  b.f64(index, neutron::table_grid, nsdb::comp_e, grid);
  b.f64(index, neutron::table_total, nsdb::comp_value, total);
  const std::vector<std::uint64_t> thr = {0};
  b.u64(index, neutron::table_total, neutron::comp_threshold, thr);
}

// Three nuclides: H1 / H2 (element 1, abundances 0.75 / 0.25) and O16
// (element 8). Constant totals make every macroscopic expectation exact.
DataLibrary synthetic_lib()
{
  NsdbBuilder b;
  add_nuclide(b, 1, {1.0e-11, 1.0, 20.0}, {2.0, 2.0, 2.0});
  add_nuclide(b, 2, {1.0e-10, 2.0, 30.0}, {4.0, 4.0, 4.0});
  add_nuclide(b, 3, {1.0e-11, 3.0, 25.0}, {8.0, 8.0, 8.0});
  const std::vector<std::uint64_t> za = {1001, 1002, 8016};
  const std::vector<double> awr = {0.9992, 1.9968, 15.8575};
  const std::vector<double> ab = {0.75, 0.25, 1.0};
  b.u64(0, neutron::dir_za, nsdb::comp_value, za);
  b.f64(0, neutron::dir_awr, nsdb::comp_value, awr);
  b.f64(0, neutron::dir_abundance, nsdb::comp_value, ab);
  return open_bytes(b.build());
}

DataLibrary synthetic_thermal(double awr = 0.9992, std::uint64_t law = 1)
{
  NsdbBuilder b;
  const std::vector<double> grid = {1.0e-11, 5.0e-6};
  const std::vector<double> xs = {20.0, 10.0};
  b.f64(1, neutron::table_grid, nsdb::comp_e, grid);
  b.f64(1, neutron::table_total, nsdb::comp_value, xs);
  const std::vector<std::uint64_t> thr = {0};
  b.u64(1, neutron::table_total, neutron::comp_threshold, thr);
  const std::vector<double> params = {81.8, 2.7e7};
  b.f64(1, neutron::thermal_elastic_params, nsdb::comp_value, params);
  const std::vector<std::uint64_t> laws = {law};
  const std::vector<double> awrs = {awr};
  b.u64(0, neutron::dir_thermal_laws, nsdb::comp_value, laws);
  b.f64(0, neutron::dir_awr, nsdb::comp_value, awrs);
  return open_bytes(b.build());
}

} // namespace

TEST_CASE("NeutronData resolves the z=0 directory", "[neutron][data]")
{
  const DataLibrary lib = synthetic_lib();
  const NeutronData data(lib);
  REQUIRE(data.nuclide_count() == 3);
  REQUIRE(data.za(1) == 1001);
  REQUIRE(data.abundance(2) == 0.25);
  REQUIRE_THAT(data.awr(3), WithinRel(15.8575, 1e-12));
  REQUIRE(data.index_of_za(8016) == 3);
  REQUIRE(data.index_of_za(5010) == 0);
  REQUIRE(data.isotopes_of_element(1) == std::vector<std::size_t>{1, 2});
  REQUIRE(data.isotopes_of_element(26).empty());
  REQUIRE(data.grid(1).size() == 3);
  REQUIRE(data.total(3).at(10.0) == 8.0);
}

TEST_CASE("NeutronData rejects malformed directories", "[neutron][data]")
{
  NsdbBuilder b;
  add_nuclide(b, 1, {1.0e-11, 20.0}, {1.0, 1.0});
  const std::vector<std::uint64_t> za = {1001};
  const std::vector<double> awr = {0.9992, 1.9968}; // length mismatch
  const std::vector<double> ab = {1.0};
  b.u64(0, neutron::dir_za, nsdb::comp_value, za);
  b.f64(0, neutron::dir_awr, nsdb::comp_value, awr);
  b.f64(0, neutron::dir_abundance, nsdb::comp_value, ab);
  const DataLibrary lib = open_bytes(b.build());
  REQUIRE_THROWS_AS(NeutronData(lib), FormatError);
}

TEST_CASE("bind_neutron expands elements and builds the union Sigma_t",
          "[neutron][material]")
{
  const DataLibrary lib = synthetic_lib();
  const NeutronData data(lib);

  // Composition uses ELEMENTS; the binding expands to nuclides via the
  // directory. Water-like: 2 H : 1 O.
  Material m = Material::from_atom_fractions("W", {{1, 2.0}, {8, 1.0}}, 1.0);
  REQUIRE_FALSE(m.is_neutron_bound());
  REQUIRE_THROWS_AS(m.neutron_sigma_total(1.0), std::logic_error);

  m.bind_neutron(data);
  REQUIRE(m.is_neutron_bound());
  REQUIRE(m.neutron_nuclide_count() == 3);
  REQUIRE(m.neutron_nuclide_za(0) == 1001);
  REQUIRE_THAT(m.neutron_nuclide_density(0),
               WithinRel(m.number_density(1) * 0.75, 1e-12));
  REQUIRE_THAT(m.neutron_nuclide_density(1),
               WithinRel(m.number_density(1) * 0.25, 1e-12));
  REQUIRE(m.neutron_nuclide_index(2) == 3);

  // Coverage = intersection: lo = 1e-10 (H2), hi = 20 (H1).
  REQUIRE(m.neutron_e_min() == 1.0e-10);
  REQUIRE(m.neutron_e_max() == 20.0);
  REQUIRE(m.neutron_grid_size() >= 5);

  // Constant totals: Sigma_t = N_H*(0.75*2 + 0.25*4) + N_O*8 everywhere.
  const double expected = m.number_density(1) * (0.75 * 2.0 + 0.25 * 4.0) +
                          m.number_density(8) * 8.0;
  for(const double e : {1.0e-10, 1.0e-5, 1.0, 19.9, 20.0})
    REQUIRE_THAT(m.neutron_sigma_total(e), WithinRel(expected, 1e-12));
  REQUIRE_THROWS_AS(m.neutron_sigma_total(2.0e1 + 1.0e-6), RangeError);
  REQUIRE_THROWS_AS(m.neutron_sigma_total(1.0e-11), RangeError);
  REQUIRE(m.neutron_thermal_law() == neutron::ThermalLaw::none);
}

TEST_CASE("bind_neutron hard-errors on a missing element",
          "[neutron][material]")
{
  const DataLibrary lib = synthetic_lib();
  const NeutronData data(lib);
  Material m = Material::from_atom_fractions("Fe", {{26, 1.0}}, 7.87);
  REQUIRE_THROWS_AS(m.bind_neutron(data), FormatError);
}

TEST_CASE("thermal law declaration binds and validates", "[neutron][material]")
{
  const DataLibrary lib = synthetic_lib();
  const NeutronData data(lib);
  const DataLibrary tlib = synthetic_thermal();
  const NeutronThermalData thermal(tlib);

  REQUIRE(thermal.law_count() == 1);
  REQUIRE(thermal.index_of_law(neutron::ThermalLaw::h_in_h2o) == 1);
  REQUIRE(thermal.cutoff_energy(1) == 5.0e-6);
  REQUIRE(thermal.has_elastic(1));
  REQUIRE(thermal.elastic_bound_xs(1) == 81.8);

  Material m = Material::from_atom_fractions("W", {{1, 2.0}, {8, 1.0}}, 1.0);
  NeutronBindOptions opts;
  opts.thermal_law = neutron::ThermalLaw::h_in_h2o;
  opts.thermal = &thermal;
  m.bind_neutron(data, opts);
  REQUIRE(m.neutron_thermal_law() == neutron::ThermalLaw::h_in_h2o);
  REQUIRE(m.neutron_thermal_cutoff() == 5.0e-6);

  SECTION("declared law without a thermal library is a hard error")
  {
    Material w = Material::from_atom_fractions("W", {{1, 2.0}}, 1.0);
    NeutronBindOptions bad;
    bad.thermal_law = neutron::ThermalLaw::h_in_h2o;
    REQUIRE_THROWS_AS(w.bind_neutron(data, bad), FormatError);
  }
  SECTION("law the library lacks is a hard error")
  {
    Material w = Material::from_atom_fractions("W", {{1, 2.0}}, 1.0);
    NeutronBindOptions bad;
    bad.thermal_law = neutron::ThermalLaw::h_in_ch2; // library has law 1
    bad.thermal = &thermal;
    REQUIRE_THROWS_AS(w.bind_neutron(data, bad), FormatError);
  }
  SECTION("material without H1 cannot declare a hydrogen law")
  {
    Material o = Material::from_atom_fractions("O", {{8, 1.0}}, 1.0);
    NeutronBindOptions bad;
    bad.thermal_law = neutron::ThermalLaw::h_in_h2o;
    bad.thermal = &thermal;
    REQUIRE_THROWS_AS(o.bind_neutron(data, bad), FormatError);
  }
  SECTION("AWR mismatch between law and bound nuclide is a hard error")
  {
    const DataLibrary tlib2 = synthetic_thermal(1.2, 1);
    const NeutronThermalData thermal2(tlib2);
    Material w = Material::from_atom_fractions("W", {{1, 2.0}}, 1.0);
    NeutronBindOptions bad;
    bad.thermal_law = neutron::ThermalLaw::h_in_h2o;
    bad.thermal = &thermal2;
    REQUIRE_THROWS_AS(w.bind_neutron(data, bad), FormatError);
  }
}
