// Phase 6 D6: kerma-approximation dose helpers — hand-computed fixtures
// for both routes: (a) absorbed dose from deposition, (b) ambient dose
// from an energy-binned flux spectrum folded with the committed
// conversion-coefficient table (tests/references/flux_to_dose_ambient.*).

#include "flux_to_dose_fixture.hpp"

#include "nse/core/constants.hpp"
#include "nse/tally/dose.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <stdexcept>
#include <vector>

using Catch::Matchers::WithinRel;
using nse::tally::dose_gray_per_source_particle;
using nse::tally::FluxToDoseTable;
using nse::tally::fold_flux_to_dose;

TEST_CASE("dose route (a): Gy per source particle from deposition",
          "[tally][dose]")
{
  // 1 MeV per history into 2 kg: 1.602176634e-13 J / 2 kg.
  REQUIRE_THAT(dose_gray_per_source_particle(1.0, 2.0),
               WithinRel(8.01088317e-14, 1e-9));
  // Linear in both arguments.
  REQUIRE_THAT(dose_gray_per_source_particle(3.5, 0.5),
               WithinRel(3.5 * nse::core::kMeVToJoule / 0.5, 1e-15));
  REQUIRE(dose_gray_per_source_particle(0.0, 1.0) == 0.0);
  REQUIRE_THROWS_AS(dose_gray_per_source_particle(1.0, 0.0),
                    std::invalid_argument);
  REQUIRE_THROWS_AS(dose_gray_per_source_particle(-1.0, 1.0),
                    std::invalid_argument);
}

TEST_CASE("dose route (b): coefficient table interpolation", "[tally][dose]")
{
  // A small hand-checkable table: h = E in log-log space (slope 1).
  const FluxToDoseTable linear({0.01, 0.1, 1.0, 10.0},
                               {0.01, 0.1, 1.0, 10.0});
  REQUIRE(linear.coefficient(0.1) == 0.1); // exact grid hit
  // Log-log interpolation reproduces the power law everywhere.
  REQUIRE_THAT(linear.coefficient(0.35), WithinRel(0.35, 1e-12));
  REQUIRE_THAT(linear.coefficient(3.0), WithinRel(3.0, 1e-12));
  // Out of coverage is a hard error, never extrapolation.
  REQUIRE_THROWS_AS(linear.coefficient(0.009), std::out_of_range);
  REQUIRE_THROWS_AS(linear.coefficient(10.1), std::out_of_range);

  // Construction validation.
  REQUIRE_THROWS_AS(FluxToDoseTable({1.0}, {1.0}), std::invalid_argument);
  REQUIRE_THROWS_AS(FluxToDoseTable({1.0, 1.0}, {1.0, 2.0}),
                    std::invalid_argument);
  REQUIRE_THROWS_AS(FluxToDoseTable({1.0, 2.0}, {1.0, -2.0}),
                    std::invalid_argument);

  // The committed reference table: exact values at grid points, sane
  // interpolant between them (0.519 at 0.1 MeV, 4.49 at 1 MeV; the
  // 0.662 MeV Cs-137 line lands between the 0.6 and 0.8 MeV rows).
  const FluxToDoseTable ambient = nse::test::ambient_dose_table();
  REQUIRE(ambient.coefficient(0.1) == 0.519);
  REQUIRE(ambient.coefficient(1.0) == 4.49);
  const double h_cs = ambient.coefficient(0.662);
  REQUIRE(h_cs > 2.91);
  REQUIRE(h_cs < 3.73);
}

TEST_CASE("dose route (b): folding a binned spectrum", "[tally][dose]")
{
  const FluxToDoseTable linear({0.01, 0.1, 1.0, 10.0},
                               {0.01, 0.1, 1.0, 10.0});
  // Two bins with geometric midpoints 0.2 and 0.8: dose = 3*h(0.2) +
  // 5*h(0.8) = 3*0.2 + 5*0.8 (h == E for this table).
  const std::vector<double> edges = {0.1, 0.4, 1.6};
  const std::vector<double> flux = {3.0, 5.0};
  REQUIRE_THAT(fold_flux_to_dose(edges, flux, linear),
               WithinRel(3.0 * 0.2 + 5.0 * 0.8, 1e-12));

  // Shape validation.
  REQUIRE_THROWS_AS(fold_flux_to_dose(edges, std::vector<double>{1.0}, linear),
                    std::invalid_argument);
  REQUIRE_THROWS_AS(
      fold_flux_to_dose(std::vector<double>{}, std::vector<double>{}, linear),
      std::invalid_argument);
}
