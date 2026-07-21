// Phase 8 N1 (D6): LinearXsTable — lin-lin interpolation over a neutron
// xs_lin table on its nuclide's union grid. Synthetic NSDB fixtures pin
// the mechanics against closed forms: exact grid hits, lin-lin midpoints,
// the below-threshold omission convention (0, not an error), zero-valued
// resonance dips, and the hard RangeError outside the grid.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "nsdb_builder.hpp"
#include "nse/data/data_library.hpp"
#include "nse/data/errors.hpp"
#include "nse/data/linear_xs_table.hpp"
#include "nse/data/neutron_tables.hpp"

#include <vector>

using Catch::Matchers::WithinRel;
using nse::data::DataLibrary;
using nse::data::FormatError;
using nse::data::LinearXsTable;
using nse::data::MappedFile;
using nse::data::RangeError;
using nse::data::VerifyHash;
using nse::test::NsdbBuilder;
namespace neutron = nse::data::neutron;

namespace
{

DataLibrary open_bytes(std::vector<std::byte> bytes)
{
  return DataLibrary::from_file(
      MappedFile::from_buffer(std::move(bytes), "<synthetic>"), VerifyHash::on);
}

// One nuclide (index 1): grid + an xs_lin table with the given threshold.
DataLibrary xs_lin_lib(const std::vector<double> &grid,
                       const std::vector<double> &sigma,
                       std::uint64_t threshold, double q = 0.0,
                       bool with_q = false)
{
  NsdbBuilder b;
  b.f64(1, neutron::table_grid, nse::data::nsdb::comp_e, grid);
  const std::uint16_t tid = 1000 + 102;
  b.f64(1, tid, nse::data::nsdb::comp_value, sigma);
  const std::vector<std::uint64_t> thr = {threshold};
  b.u64(1, tid, neutron::comp_threshold, thr);
  if(with_q)
  {
    const std::vector<double> qv = {q};
    b.f64(1, tid, neutron::comp_scalar, qv);
  }
  return open_bytes(b.build());
}

} // namespace

TEST_CASE("lin-lin interpolation is exact on and between grid points",
          "[neutron][data]")
{
  const std::vector<double> grid = {1.0e-11, 1.0e-5, 2.0e-5, 1.0, 20.0};
  const std::vector<double> sigma = {10.0, 4.0, 8.0, 2.0, 1.0};
  const DataLibrary lib = xs_lin_lib(grid, sigma, 0);
  const LinearXsTable t(lib, 1, 1102);

  REQUIRE(t.size() == 5);
  REQUIRE(t.e_min() == 1.0e-11);
  REQUIRE(t.e_max() == 20.0);
  for(std::size_t i = 0; i < grid.size(); ++i)
    REQUIRE(t.at(grid[i]) == sigma[i]);
  // Lin-lin midpoint between (1e-5, 4) and (2e-5, 8): 6 exactly.
  REQUIRE_THAT(t.at(1.5e-5), WithinRel(6.0, 1e-14));
  // NOT log-log: the value differs from the log-log interpolant.
  REQUIRE_THAT(t.at(10.5), WithinRel(1.5, 1e-14));
}

TEST_CASE("below-threshold coverage is zero, outside the grid is an error",
          "[neutron][data]")
{
  const std::vector<double> grid = {1.0e-11, 1.0e-3, 1.0, 5.0, 20.0};
  const std::vector<double> sigma = {0.0, 3.0, 1.0}; // covers from grid[2]
  const DataLibrary lib = xs_lin_lib(grid, sigma, 2, -1.0, true);
  const LinearXsTable t(lib, 1, 1102);

  REQUIRE(t.e_threshold() == 1.0);
  REQUIRE(t.at(1.0e-11) == 0.0);
  REQUIRE(t.at(0.5) == 0.0);
  REQUIRE(t.at(1.0) == 0.0); // threshold point itself tabulates 0
  REQUIRE_THAT(t.at(3.0), WithinRel(1.5, 1e-14));
  REQUIRE(t.has_q());
  REQUIRE(t.q_value() == -1.0);
  REQUIRE_THROWS_AS(t.at(1.0e-12), RangeError);
  REQUIRE_THROWS_AS(t.at(20.000001), RangeError);
}

TEST_CASE("zero cross sections inside coverage are legal", "[neutron][data]")
{
  // Resonance-dip zeros are data, not errors (docs 2.9).
  const std::vector<double> grid = {1.0e-5, 1.0e-3, 1.0e-1, 10.0};
  const std::vector<double> sigma = {2.0, 0.0, 0.0, 4.0};
  const DataLibrary lib = xs_lin_lib(grid, sigma, 0);
  const LinearXsTable t(lib, 1, 1102);
  REQUIRE(t.at(1.0e-3) == 0.0);
  REQUIRE(t.at(1.0e-2) == 0.0);
}

TEST_CASE("single-point coverage evaluates at the grid top", "[neutron][data]")
{
  // A reaction whose sigma covers exactly the top grid point (threshold ==
  // grid.size()-1, so the covered sub-grid is one point). The lookup must
  // return that point rather than underflow the sub-grid index.
  const std::vector<double> grid = {1.0e-5, 1.0e-3, 1.0, 20.0};
  const std::vector<double> sigma = {7.0}; // covers only grid[3]
  const DataLibrary lib = xs_lin_lib(grid, sigma, 3);
  const LinearXsTable t(lib, 1, 1102);

  REQUIRE(t.size() == 1);
  REQUIRE(t.e_threshold() == 20.0);
  REQUIRE(t.at(20.0) == 7.0);   // the single covered point
  REQUIRE(t.at(1.0) == 0.0);    // below coverage: omission convention
  REQUIRE_THROWS_AS(t.at(20.000001), RangeError);
}

TEST_CASE("structural violations are format errors", "[neutron][data]")
{
  const std::vector<double> grid = {1.0e-5, 1.0, 20.0};
  SECTION("sigma longer than the grid suffix")
  {
    const std::vector<double> sigma = {1.0, 2.0, 3.0, 4.0};
    const DataLibrary lib = xs_lin_lib(grid, sigma, 0);
    REQUIRE_THROWS_AS(LinearXsTable(lib, 1, 1102), FormatError);
  }
  SECTION("missing threshold scalar")
  {
    NsdbBuilder b;
    b.f64(1, neutron::table_grid, nse::data::nsdb::comp_e, grid);
    const std::vector<double> sigma = {1.0, 2.0, 3.0};
    b.f64(1, 1102, nse::data::nsdb::comp_value, sigma);
    const DataLibrary lib = open_bytes(b.build());
    REQUIRE_THROWS_AS(LinearXsTable(lib, 1, 1102), FormatError);
  }
}
