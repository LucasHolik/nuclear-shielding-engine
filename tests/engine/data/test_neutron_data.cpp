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
  // Give every nuclide a free elastic channel equal to its total (so the
  // transport total IS the channel sum, the N1/N2-D2 property the walk relies
  // on) plus a CM-isotropic elastic angular table (N2-D5 requires one).
  b.f64(index, neutron::xs_base + 2, nsdb::comp_value, total);
  b.u64(index, neutron::xs_base + 2, neutron::comp_threshold, thr);
  const int ang = neutron::angular_base[0] + 2; // 3002
  b.f64(index, ang, nsdb::comp_e, {grid.front(), grid.back()});
  b.u64(index, ang, nsdb::comp_offsets, {0, 2, 4});
  b.f64(index, ang, nsdb::comp_eout, {-1.0, 1.0, -1.0, 1.0});
  b.f64(index, ang, nsdb::comp_pdf, {0.5, 0.5, 0.5, 0.5});
  b.u64(index, ang, neutron::comp_interp, {2, 2});
  b.u64(index, ang, neutron::comp_frame, {neutron::frame_cm});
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
  // Incoherent-inelastic secondary distribution (2001), LAB frame: one row per
  // incident grid point, two outgoing energies each with discrete cosines.
  const int ae = neutron::thermal_inelastic_dist; // 2001
  b.f64(1, ae, nsdb::comp_e, {1.0e-11, 5.0e-6});
  b.u64(1, ae, nsdb::comp_offsets, {0, 2, 4});
  b.f64(1, ae, nsdb::comp_eout, {1.0e-8, 4.0e-6, 1.0e-8, 4.0e-6});
  b.f64(1, ae, nsdb::comp_pdf, {1.0, 1.0, 1.0, 1.0});
  b.u64(1, ae, neutron::comp_interp, {2, 2});
  b.u64(1, ae, neutron::comp_frame, {neutron::frame_lab});
  b.u64(1, ae, neutron::comp_mu_offsets, {0, 2, 4, 6, 8});
  b.f64(1, ae, neutron::comp_mu, {-1.0, 1.0, -1.0, 1.0, -1.0, 1.0, -1.0, 1.0});
  b.f64(1, ae, neutron::comp_mu_pdf, {1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0});
  b.u64(1, ae, neutron::comp_mu_kind, {0, 0, 0, 0}); // discrete cosines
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

TEST_CASE("thermal binding gates the free elastic and rebuilds Sigma_t",
          "[neutron][material][thermal]")
{
  // N4-D4: below the cutoff the H1 free elastic is gated off and replaced by
  // the thermal inelastic + elastic channels; the flat Sigma_t and the walked
  // channel sum stay identical (the N2-D2 invariant) below, at, and above the
  // cutoff, and the cutoff gate (E < cutoff = thermal, E >= cutoff = free) is
  // consistent everywhere. Constant nuclide totals + closed-form thermal xs
  // make every expectation exact.
  const DataLibrary lib = synthetic_lib();
  const NeutronData data(lib);
  const DataLibrary tlib = synthetic_thermal();
  const NeutronThermalData thermal(tlib);

  Material water =
      Material::from_atom_fractions("W", {{1, 2.0}, {8, 1.0}}, 1.0);
  NeutronBindOptions opts;
  opts.thermal_law = neutron::ThermalLaw::h_in_h2o;
  opts.thermal = &thermal;
  water.bind_neutron(data, opts);
  const double cutoff = 5.0e-6;
  REQUIRE(water.neutron_thermal_cutoff() == cutoff);
  REQUIRE(water.neutron_thermal_has_elastic());

  std::size_t ih1 = water.neutron_nuclide_count();
  for(std::size_t i = 0; i < water.neutron_nuclide_count(); ++i)
    if(water.neutron_nuclide_za(i) == 1001)
      ih1 = i;
  REQUIRE(ih1 < water.neutron_nuclide_count());

  // The cutoff gate on H1's three elastic-region channels.
  bool saw_free = false, saw_ti = false, saw_te = false;
  for(std::size_t c = 0; c < water.neutron_nuclide_channel_count(ih1); ++c)
  {
    const auto v = water.neutron_channel(ih1, c);
    if(v.cls == neutron::NeutronChannelClass::elastic)
    {
      saw_free = true;
      CHECK(water.neutron_channel_xs(ih1, c, 1.0e-6) == 0.0); // gated below
      CHECK(water.neutron_channel_xs(ih1, c, 1.0) > 0.0);     // free above
    }
    else if(v.cls == neutron::NeutronChannelClass::thermal_inelastic)
    {
      saw_ti = true;
      CHECK(water.neutron_channel_xs(ih1, c, 1.0e-6) > 0.0);
      CHECK(water.neutron_channel_xs(ih1, c, cutoff) == 0.0); // gated at/above
      CHECK(water.neutron_channel_xs(ih1, c, 1.0) == 0.0);
    }
    else if(v.cls == neutron::NeutronChannelClass::thermal_elastic)
    {
      saw_te = true;
      CHECK(water.neutron_channel_xs(ih1, c, 1.0e-6) > 0.0);
      CHECK(water.neutron_channel_xs(ih1, c, cutoff) == 0.0);
    }
  }
  CHECK(saw_free);
  CHECK(saw_ti);
  CHECK(saw_te);

  // The walked channel sum equals the flat Sigma_t below, at, and above the
  // cutoff (the N2-D2 identity, exercised where it is hardest - the thermal
  // replacement region).
  const auto walked = [&](double e) {
    double s = 0.0;
    for(std::size_t i = 0; i < water.neutron_nuclide_count(); ++i)
      for(std::size_t c = 0; c < water.neutron_nuclide_channel_count(i); ++c)
        s += water.neutron_nuclide_density(i) *
             water.neutron_channel_xs(i, c, e);
    return s;
  };
  for(const double e : {1.0e-7, 1.0e-6, cutoff, 1.0, 19.0})
  {
    INFO("E = " << e << " MeV");
    REQUIRE_THAT(water.neutron_sigma_total(e), WithinRel(walked(e), 1e-9));
  }

  // The thermal region is genuinely harder than free elastic (moderation): the
  // bound inelastic xs (~18 b) dwarfs the free elastic it replaced (2 b).
  const double n_h = water.neutron_nuclide_density(ih1);
  const double free_below = n_h * 2.0 +
                            water.neutron_nuclide_density(1) * 4.0 + // H2
                            water.neutron_nuclide_density(2) * 8.0;  // O16
  REQUIRE(water.neutron_sigma_total(1.0e-6) > free_below);

  // A material declaring no law is untouched below the (nonexistent) cutoff.
  Material dry = Material::from_atom_fractions("W", {{1, 2.0}, {8, 1.0}}, 1.0);
  dry.bind_neutron(data);
  REQUIRE(dry.neutron_thermal_cutoff() == 0.0);
  REQUIRE_THAT(dry.neutron_sigma_total(1.0e-6),
               WithinRel(free_below, 1e-9)); // pure free total
}
