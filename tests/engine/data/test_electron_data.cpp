// Phase 7 E1 (W2): the Material electron binding — stopping power, CSDA
// range and its inverse, built cold from the electron.bin stopping tables
// (docs/data_format.md 2.5). Synthetic constant-S and power-law elements
// pin the mechanics against closed forms (no data tolerance); the
// committed-binary spot checks anchor real values against the W1 ESTAR
// references (the full-stack gate lives in test_estar_regression.cpp).

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "nsdb_builder.hpp"
#include "nse/data/atomic_weight.hpp"
#include "nse/data/data_library.hpp"
#include "nse/data/electron_tables.hpp"
#include "nse/data/errors.hpp"
#include "nse/data/material.hpp"

#include <cmath>
#include <filesystem>
#include <stdexcept>
#include <vector>

using Catch::Matchers::WithinRel;
using nse::data::atomic_weight_amu;
using nse::data::DataLibrary;
using nse::data::electron_table_id;
using nse::data::ElectronTable;
using nse::data::FormatError;
using nse::data::kAvogadro;
using nse::data::kBarnCm2;
using nse::data::MappedFile;
using nse::data::Material;
using nse::data::RangeError;
using nse::data::VerifyHash;
using nse::test::NsdbBuilder;

namespace
{

constexpr int kColId = electron_table_id(ElectronTable::collision_stopping);
constexpr int kRadId = electron_table_id(ElectronTable::radiative_stopping);

const std::vector<double> kGrid = {1e-4, 1e-3, 1e-2, 1e-1, 1.0, 10.0, 100.0};

DataLibrary open_bytes(std::vector<std::byte> bytes)
{
  return DataLibrary::from_file(
      MappedFile::from_buffer(std::move(bytes), "<synthetic>"), VerifyHash::on);
}

// One element with constant stopping cross sections (MeV*barn): log-log
// interpolation of a constant is the constant, so every derived quantity
// has an exact closed form.
DataLibrary constant_s_lib(std::uint16_t z, double s_col, double s_rad)
{
  NsdbBuilder b;
  const std::vector<double> col(kGrid.size(), s_col);
  const std::vector<double> rad(kGrid.size(), s_rad);
  b.xs_table(z, static_cast<std::uint16_t>(kColId), kGrid, col);
  b.xs_table(z, static_cast<std::uint16_t>(kRadId), kGrid, rad);
  return open_bytes(b.build());
}

} // namespace

TEST_CASE("electron queries require bind_electron", "[material][electron]")
{
  const Material m = Material::from_atom_fractions("M", {{1, 1.0}}, 1.0);
  REQUIRE_FALSE(m.is_electron_bound());
  REQUIRE_THROWS_AS(m.electron_stopping_power(1.0), std::logic_error);
  REQUIRE_THROWS_AS(m.electron_csda_range(1.0), std::logic_error);
  REQUIRE_THROWS_AS(m.electron_energy_at_range(0.1), std::logic_error);
}

TEST_CASE("constant-S element: closed forms are exact", "[material][electron]")
{
  const DataLibrary lib = constant_s_lib(1, 3.0, 1.0); // total 4 MeV*barn
  Material m = Material::from_atom_fractions("M", {{1, 1.0}}, 2.0);
  m.bind_electron(lib);
  REQUIRE(m.is_electron_bound());

  const double n = m.number_density(1); // atoms/(barn*cm)
  const double s = n * 4.0;             // MeV/cm

  REQUIRE(m.electron_e_min() == 1e-4);
  REQUIRE(m.electron_e_max() == 100.0);
  for(double e : {1e-4, 5e-4, 1e-2, 0.5, 1.0, 20.0, 100.0})
  {
    REQUIRE_THAT(m.electron_stopping_power(e), WithinRel(s, 1e-12));
    // R(E) = (E - E_floor) / S, exactly (the p == 0 power-law segment).
    REQUIRE_THAT(m.electron_csda_range(e), WithinRel((e - 1e-4) / s, 1e-9));
  }
  REQUIRE(m.electron_csda_range(1e-4) == 0.0);
  REQUIRE(m.electron_energy_at_range(0.0) == 1e-4);

  // Range <-> energy round-trips to floating-point precision.
  for(double e : {2e-4, 7e-3, 0.3, 4.0, 60.0})
  {
    REQUIRE_THAT(m.electron_energy_at_range(m.electron_csda_range(e)),
                 WithinRel(e, 1e-12));
  }

  // Out-of-coverage lookups are hard errors — never extrapolate.
  REQUIRE_THROWS_AS(m.electron_stopping_power(5e-5), RangeError);
  REQUIRE_THROWS_AS(m.electron_stopping_power(200.0), RangeError);
  REQUIRE_THROWS_AS(m.electron_csda_range(200.0), RangeError);
  REQUIRE_THROWS_AS(
      m.electron_energy_at_range(m.electron_csda_range(100.0) * 1.01),
      RangeError);
}

TEST_CASE("S proportional to E: the logarithmic segment case",
          "[material][electron]")
{
  // S_xs(E) = 3E MeV*barn (p == 1): R(E) = ln(E/E_floor) / (3N).
  NsdbBuilder b;
  std::vector<double> col(kGrid.size()), rad(kGrid.size());
  for(std::size_t i = 0; i < kGrid.size(); ++i)
  {
    col[i] = 2.0 * kGrid[i];
    rad[i] = kGrid[i];
  }
  b.xs_table(1, static_cast<std::uint16_t>(kColId), kGrid, col);
  b.xs_table(1, static_cast<std::uint16_t>(kRadId), kGrid, rad);
  const DataLibrary lib = open_bytes(b.build());

  Material m = Material::from_atom_fractions("M", {{1, 1.0}}, 1.0);
  m.bind_electron(lib);
  const double n = m.number_density(1);

  for(double e : {1e-3, 0.05, 1.0, 100.0})
  {
    REQUIRE_THAT(m.electron_stopping_power(e), WithinRel(3.0 * n * e, 1e-12));
    REQUIRE_THAT(m.electron_csda_range(e),
                 WithinRel(std::log(e / 1e-4) / (3.0 * n), 1e-9));
    REQUIRE_THAT(m.electron_energy_at_range(m.electron_csda_range(e)),
                 WithinRel(e, 1e-12));
  }
}

TEST_CASE("mixture rule over two elements", "[material][electron]")
{
  NsdbBuilder b;
  const std::vector<double> c1(kGrid.size(), 4.0), r1(kGrid.size(), 1.0);
  const std::vector<double> c8(kGrid.size(), 10.0), r8(kGrid.size(), 2.0);
  b.xs_table(1, static_cast<std::uint16_t>(kColId), kGrid, c1);
  b.xs_table(1, static_cast<std::uint16_t>(kRadId), kGrid, r1);
  b.xs_table(8, static_cast<std::uint16_t>(kColId), kGrid, c8);
  b.xs_table(8, static_cast<std::uint16_t>(kRadId), kGrid, r8);
  const DataLibrary lib = open_bytes(b.build());

  Material m = Material::from_atom_fractions("M", {{1, 2.0}, {8, 1.0}}, 1.0);
  m.bind_electron(lib);
  const double s = m.number_density(1) * 5.0 + m.number_density(8) * 12.0;
  REQUIRE_THAT(m.electron_stopping_power(0.7), WithinRel(s, 1e-12));
  REQUIRE_THAT(m.electron_csda_range(1.0), WithinRel((1.0 - 1e-4) / s, 1e-9));
}

TEST_CASE("bind_electron failure modes", "[material][electron]")
{
  SECTION("missing radiative table is a FormatError")
  {
    NsdbBuilder b;
    const std::vector<double> col(kGrid.size(), 1.0);
    b.xs_table(1, static_cast<std::uint16_t>(kColId), kGrid, col);
    const DataLibrary lib = open_bytes(b.build());
    Material m = Material::from_atom_fractions("M", {{1, 1.0}}, 1.0);
    REQUIRE_THROWS_AS(m.bind_electron(lib), FormatError);
    REQUIRE_FALSE(m.is_electron_bound());
  }
  SECTION("element absent from the library is a FormatError")
  {
    const DataLibrary lib = constant_s_lib(1, 1.0, 1.0);
    Material m = Material::from_atom_fractions("M", {{8, 1.0}}, 1.0);
    REQUIRE_THROWS_AS(m.bind_electron(lib), FormatError);
  }
  SECTION("disjoint element coverage is a FormatError")
  {
    NsdbBuilder b;
    const std::vector<double> lo_grid = {1e-4, 1e-3, 1e-2};
    const std::vector<double> hi_grid = {1e-1, 1.0, 100.0};
    const std::vector<double> v3(3, 1.0);
    b.xs_table(1, static_cast<std::uint16_t>(kColId), lo_grid, v3);
    b.xs_table(1, static_cast<std::uint16_t>(kRadId), lo_grid, v3);
    b.xs_table(8, static_cast<std::uint16_t>(kColId), hi_grid, v3);
    b.xs_table(8, static_cast<std::uint16_t>(kRadId), hi_grid, v3);
    const DataLibrary lib = open_bytes(b.build());
    Material m = Material::from_atom_fractions("M", {{1, 1.0}, {8, 1.0}}, 1.0);
    REQUIRE_THROWS_AS(m.bind_electron(lib), FormatError);
  }
}

#ifdef NSE_TEST_DATA_DIR

namespace
{
DataLibrary electron_lib()
{
  return DataLibrary::open(std::filesystem::path(NSE_TEST_DATA_DIR) /
                           "processed" / "electron.bin");
}
} // namespace

TEST_CASE("committed-binary CSDA spot checks vs ESTAR anchors",
          "[material][electron][committed]")
{
  const DataLibrary lib = electron_lib();

  // ESTAR reference values (data/electron/, W1): CSDA range at 1 MeV.
  // Water 0.4367 g/cm2 (~4.4 mm at 1 g/cm3), Al 0.5546 g/cm2, Pb
  // 0.7843 g/cm2 (~0.7 mm at 11.35 g/cm3) — the docs 7.7 orders of
  // magnitude. Tolerances are the W1 gate's mid-range CSDA band (7%).
  Material water =
      Material::from_atom_fractions("water", {{1, 2}, {8, 1}}, 1.0);
  Material al = Material::from_atom_fractions("Al", {{13, 1.0}}, 2.6989);
  Material pb = Material::from_atom_fractions("Pb", {{82, 1.0}}, 11.35);
  for(Material *m : {&water, &al, &pb})
    m->bind_electron(lib);

  REQUIRE_THAT(water.electron_csda_range(1.0) * 1.0, WithinRel(0.4367, 0.07));
  REQUIRE_THAT(al.electron_csda_range(1.0) * 2.6989, WithinRel(0.5546, 0.07));
  REQUIRE_THAT(pb.electron_csda_range(1.0) * 11.35, WithinRel(0.7843, 0.07));

  // Range <-> energy round-trip through the real tables.
  for(double e : {1e-3, 1e-2, 0.1, 1.0, 10.0, 20.0})
  {
    REQUIRE_THAT(water.electron_energy_at_range(water.electron_csda_range(e)),
                 WithinRel(e, 1e-10));
    REQUIRE_THAT(pb.electron_energy_at_range(pb.electron_csda_range(e)),
                 WithinRel(e, 1e-10));
  }
}

#endif // NSE_TEST_DATA_DIR
