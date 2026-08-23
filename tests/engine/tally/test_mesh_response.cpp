// MeshResponse (plan G3 M3, G3-D5): the step function a mode-A mesh weights
// its scores with, and the named constructor that builds one from a
// FluxToDoseTable.
//
// The case that carries the design is "a built response IS the fold's own
// coefficients": it compares against a direct call to fold_flux_to_dose rather
// than against a re-typed copy of the geometric-midpoint formula, because a
// second transcription of that rule is exactly what would let mode A and mode
// B drift apart while both looked right.

#include "nse/tally/dose.hpp"
#include "nse/tally/mesh_response.hpp"

#include "flux_to_dose_fixture.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <limits>
#include <stdexcept>
#include <vector>

using Catch::Matchers::WithinRel;
using nse::tally::MeshResponse;
using nse::test::ambient_dose_table;

TEST_CASE("An empty MeshResponse is R = 1 everywhere", "[tally][mesh]")
{
  const MeshResponse null_response;
  REQUIRE(null_response.empty());
  REQUIRE(null_response.bins() == 0);
  // Every energy, including ones no table covers and the degenerate ones: the
  // null response is "do not weight", not "weight by a table of ones".
  for(double e : {1e-11, 1e-3, 0.5, 1.0, 20.0, 1e6})
    REQUIRE(null_response.coefficient_for(e) == 1.0);
  REQUIRE(null_response.coefficient_for(0.0) == 1.0);
  REQUIRE(null_response == MeshResponse());
}

TEST_CASE("A MeshResponse is constant across a bin and zero outside the grid",
          "[tally][mesh]")
{
  const MeshResponse r({1.0, 2.0, 4.0}, {10.0, 30.0});
  REQUIRE_FALSE(r.empty());
  REQUIRE(r.bins() == 2);

  // Constant across the bin, whatever the energy inside it.
  REQUIRE(r.coefficient_for(1.0) == 10.0); // exactly on the bottom edge
  REQUIRE(r.coefficient_for(1.5) == 10.0);
  REQUIRE(r.coefficient_for(2.0) == 30.0); // an interior edge belongs above
  REQUIRE(r.coefficient_for(3.9) == 30.0);
  REQUIRE(r.coefficient_for(4.0) == 30.0); // exactly on the top edge

  // Outside the grid scores zero, at both ends and just outside both
  // endpoints - the TrackLengthTally out-of-range rule, mirrored.
  REQUIRE(r.coefficient_for(0.999999) == 0.0);
  REQUIRE(r.coefficient_for(4.000001) == 0.0);
  REQUIRE(r.coefficient_for(0.0) == 0.0);
  REQUIRE(r.coefficient_for(std::numeric_limits<double>::infinity()) == 0.0);
  REQUIRE(r.coefficient_for(std::numeric_limits<double>::quiet_NaN()) == 0.0);
}

TEST_CASE("A built MeshResponse carries the fold's own coefficients",
          "[tally][mesh]")
{
  const std::vector<double> edges = {0.05, 0.1, 0.3, 0.8, 1.5, 3.0, 8.0};
  const MeshResponse r =
      MeshResponse::from_flux_to_dose(edges, ambient_dose_table());
  REQUIRE(r.bins() == edges.size() - 1);
  REQUIRE(r.edges() == edges);

  for(std::size_t b = 0; b < r.bins(); ++b)
  {
    INFO("bin " << b);
    // A one-hot spectrum makes fold_flux_to_dose return exactly the
    // coefficient it would apply to bin b - no formula is re-typed here.
    std::vector<double> one_hot(r.bins(), 0.0);
    one_hot[b] = 1.0;
    const double folds_with =
        nse::tally::fold_flux_to_dose(edges, one_hot, ambient_dose_table());
    REQUIRE(r.coefficients()[b] == folds_with);
    // And that is what a segment anywhere in the bin is weighted by.
    const double inside = 0.5 * (edges[b] + edges[b + 1]);
    REQUIRE(r.coefficient_for(inside) == folds_with);
  }

  // A whole spectrum folded through the response equals the fold itself, which
  // is V-P9c's arithmetic before any mesh is involved.
  std::vector<double> spectrum(r.bins());
  for(std::size_t b = 0; b < r.bins(); ++b)
    spectrum[b] = 0.25 + 0.5 * static_cast<double>(b);
  double through_response = 0.0;
  for(std::size_t b = 0; b < r.bins(); ++b)
    through_response += spectrum[b] * r.coefficients()[b];
  REQUIRE_THAT(through_response,
               WithinRel(nse::tally::fold_flux_to_dose(edges, spectrum,
                                                       ambient_dose_table()),
                         1e-15));
}

TEST_CASE("A built MeshResponse refuses edges the table does not cover",
          "[tally][mesh]")
{
  // Dose coefficients are never extrapolated silently, so a grid running past
  // the table is a hard error rather than a clamped edge bin.
  const std::vector<double> too_high = {1.0, 5.0, 1e6};
  REQUIRE_THROWS_AS(
      MeshResponse::from_flux_to_dose(too_high, ambient_dose_table()),
      std::out_of_range);
  const std::vector<double> single = {1.0};
  REQUIRE_THROWS_AS(
      MeshResponse::from_flux_to_dose(single, ambient_dose_table()),
      std::invalid_argument);
}

TEST_CASE("MeshResponse refuses a grid it cannot be a step function over",
          "[tally][mesh]")
{
  const double inf = std::numeric_limits<double>::infinity();
  const double nan = std::numeric_limits<double>::quiet_NaN();

  // Fewer than two edges is not the null response - that has its own spelling.
  REQUIRE_THROWS_AS(MeshResponse({}, {}), std::invalid_argument);
  REQUIRE_THROWS_AS(MeshResponse({1.0}, {}), std::invalid_argument);
  // A length mismatch in either direction.
  REQUIRE_THROWS_AS(MeshResponse({1.0, 2.0, 3.0}, {1.0}),
                    std::invalid_argument);
  REQUIRE_THROWS_AS(MeshResponse({1.0, 2.0}, {1.0, 2.0}),
                    std::invalid_argument);
  // Non-ascending, including equal edges (a zero-width bin).
  REQUIRE_THROWS_AS(MeshResponse({1.0, 3.0, 2.0}, {1.0, 1.0}),
                    std::invalid_argument);
  REQUIRE_THROWS_AS(MeshResponse({1.0, 1.0}, {1.0}), std::invalid_argument);
  REQUIRE_THROWS_AS(MeshResponse({1.0, inf}, {1.0}), std::invalid_argument);
  REQUIRE_THROWS_AS(MeshResponse({nan, 1.0}, {1.0}), std::invalid_argument);
  // Negative and non-finite coefficients.
  REQUIRE_THROWS_AS(MeshResponse({1.0, 2.0}, {-1e-30}), std::invalid_argument);
  REQUIRE_THROWS_AS(MeshResponse({1.0, 2.0}, {inf}), std::invalid_argument);
  REQUIRE_THROWS_AS(MeshResponse({1.0, 2.0}, {nan}), std::invalid_argument);

  // Zero IS allowed: a band the caller does not want scored.
  REQUIRE_NOTHROW(MeshResponse({1.0, 2.0, 3.0}, {0.0, 5.0}));
  const MeshResponse r({1.0, 2.0, 3.0}, {0.0, 5.0});
  REQUIRE(r.coefficient_for(1.5) == 0.0);
  REQUIRE(r.coefficient_for(2.5) == 5.0);
}

TEST_CASE("MeshResponse equality is exact", "[tally][mesh]")
{
  const MeshResponse a({1.0, 2.0}, {3.0});
  REQUIRE(a == MeshResponse({1.0, 2.0}, {3.0}));
  // One ulp is a different response: the shape checks in the merge chain are
  // exact for the reason TrackLengthTally's volumes are.
  REQUIRE_FALSE(a == MeshResponse({1.0, 2.0}, {std::nextafter(3.0, 4.0)}));
  REQUIRE_FALSE(a == MeshResponse({1.0, std::nextafter(2.0, 3.0)}, {3.0}));
  REQUIRE_FALSE(a == MeshResponse());
  REQUIRE_FALSE(MeshResponse() == a);
}
