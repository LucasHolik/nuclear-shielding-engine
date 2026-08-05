// Phase 6 D6: kerma-approximation dose helpers — hand-computed fixtures
// for both routes: (a) absorbed dose from deposition, (b) ambient dose
// from an energy-binned flux spectrum folded with the committed
// conversion-coefficient table (tests/references/flux_to_dose_ambient.*).

#include "flux_to_dose_fixture.hpp"
#include "flux_to_dose_neutron_fixture.hpp"

#include "nse/core/constants.hpp"
#include "nse/tally/dose.hpp"
#include "nse/tally/dose_tables.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <cstddef>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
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
  const FluxToDoseTable linear({0.01, 0.1, 1.0, 10.0}, {0.01, 0.1, 1.0, 10.0});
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

TEST_CASE("V-N5a: the neutron ambient dose table (ICRP-74 H*(10))",
          "[tally][dose][neutron][validation][committed]")
{
  // The committed neutron reference table (ICRP-74 Table A.42 H*(10), pSv cm^2;
  // tests/references/flux_to_dose_neutron_ambient.*). The dose seam is
  // table-agnostic (N5-D1), so this exercises the SAME FluxToDoseTable /
  // fold_flux_to_dose helper against the neutron coefficients.
  const FluxToDoseTable h = nse::test::ambient_dose_table_neutron();

  // Exact values at grid anchors across the whole range.
  REQUIRE(h.coefficient(2.53e-8) == 10.6); // thermal peak-ish
  REQUIRE(h.coefficient(1.0e-3) == 7.90);  // the ~1 keV minimum
  REQUIRE(h.coefficient(1.0) == 416.0);    // 1 MeV
  REQUIRE(h.coefficient(2.0e1) == 600.0);  // the fast peak
  REQUIRE(h.e_min() == 1.0e-9);
  REQUIRE(h.e_max() == 2.01e2);

  // Hand-computed log-log interpolants between grid points. Between E1 and E2
  // with coefficients h1, h2, the log-log value at E is
  //   h(E) = h1 * (E/E1)^k,  k = ln(h2/h1)/ln(E2/E1).
  const auto loglog = [](double e1, double h1, double e2, double h2, double e) {
    const double k = std::log(h2 / h1) / std::log(e2 / e1);
    return h1 * std::pow(e / e1, k);
  };
  // Between 1.0 MeV (416) and 1.2 MeV (425), at 1.1 MeV.
  REQUIRE_THAT(h.coefficient(1.1),
               WithinRel(loglog(1.0, 416.0, 1.2, 425.0, 1.1), 1e-12));
  // Between the thermal 2.53e-8 (10.6) and 1.0e-7 (12.9) points, at 5e-8.
  REQUIRE_THAT(h.coefficient(5.0e-8),
               WithinRel(loglog(2.53e-8, 10.6, 1.0e-7, 12.9, 5.0e-8), 1e-12));

  // Out of coverage is a hard error, never silent extrapolation — the cask
  // spectrum edges are chosen inside [e_min, e_max] (N5-D1).
  REQUIRE_THROWS_AS(h.coefficient(9.0e-10), std::out_of_range);
  REQUIRE_THROWS_AS(h.coefficient(2.5e2), std::out_of_range);

  // A fold smoke over a toy thermal-to-fast neutron spectrum: two bins, all
  // edges inside coverage, geometric midpoints 1e-6 and 1e-2 MeV. The folded
  // dose is 4*h(1e-6) + 1*h(1e-2) with the table's own coefficients.
  const std::vector<double> edges = {1.0e-8, 1.0e-4, 1.0e0};
  const std::vector<double> flux = {4.0, 1.0};
  const double emid0 = std::sqrt(edges[0] * edges[1]); // 1e-6
  const double emid1 = std::sqrt(edges[1] * edges[2]); // 1e-2
  const double expect = 4.0 * h.coefficient(emid0) + 1.0 * h.coefficient(emid1);
  REQUIRE_THAT(fold_flux_to_dose(edges, flux, h), WithinRel(expect, 1e-12));
}

TEST_CASE("dose route (b): folding a binned spectrum", "[tally][dose]")
{
  const FluxToDoseTable linear({0.01, 0.1, 1.0, 10.0}, {0.01, 0.1, 1.0, 10.0});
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

// ===========================================================================
// G1-D8 - the dose tables are engine-side and name-addressed
// ===========================================================================

TEST_CASE("dose tables are addressable by their scenario names",
          "[tally][dose][committed]")
{
  // A TallySpec names its table as text (docs/scenario_format.md 4.2), so the
  // lookup is the seam between a scenario file and the committed coefficients.
  const FluxToDoseTable *photon = nse::tally::find_dose_table("icru95_photon");
  const FluxToDoseTable *neutron =
      nse::tally::find_dose_table("icrp74_neutron");
  REQUIRE(photon != nullptr);
  REQUIRE(neutron != nullptr);

  // The named tables ARE the ones the fixtures forward to - one set of
  // coefficients in the project, not two.
  REQUIRE(photon == &nse::tally::ambient_dose_photon());
  REQUIRE(neutron == &nse::tally::ambient_dose_neutron());
  REQUIRE(photon->coefficient(1.0) == 4.49);
  REQUIRE(neutron->coefficient(1.0) == 416.0);

  // Exact-match lookup, and an empty name is not a table (a scenario spells
  // "no folding" as an empty value).
  REQUIRE(nse::tally::find_dose_table("") == nullptr);
  REQUIRE(nse::tally::find_dose_table("ICRU95_photon") == nullptr);
  REQUIRE(nse::tally::find_dose_table("icru95") == nullptr);

  // The advertised name list is exactly what resolves.
  const auto names = nse::tally::dose_table_names();
  REQUIRE(names.size() == 2);
  for(std::string_view n : names)
    REQUIRE(nse::tally::find_dose_table(n) != nullptr);
}

// ===========================================================================
// The coefficients themselves, pinned against the reference OF RECORD
// ===========================================================================
//
// Since C5 the tables live in exactly one place in ENGINE code and both test
// fixtures forward to it - so every assertion above compares that one copy to
// itself. The gap that leaves is not theoretical: transposing one digit of the
// ICRU-95 photon coefficient at 0.5 MeV (2.46e0 -> 2.64e0, a 7% error in a
// coefficient the CLI and the Results panel fold at run time) was driven
// through the whole suite and passed 400/400. Only about eight of the 172
// tabulated numbers were pinned by anything.
//
// What follows is a SECOND, deliberate transcription, taken from
// tests/references/flux_to_dose_ambient.json and
// flux_to_dose_neutron_ambient.json - which remain the reference of record -
// and laid out row for row as those files have them, so the two can be diffed
// by eye. It is the mechanism behind dose_tables.hpp's "KEEP THE TWO IN SYNC":
// a number that moves in the engine without moving in the JSON, or the
// reverse, fails here.

namespace
{

// tests/references/flux_to_dose_ambient.json, "energy_MeV" (MeV).
const std::vector<double> kIcru95PhotonE = {
    1.0e-2, 1.5e-2, 2.0e-2, 3.0e-2, 4.0e-2, 5.0e-2, 6.0e-2, 7.0e-2,
    8.0e-2, 1.0e-1, 1.5e-1, 2.0e-1, 3.0e-1, 4.0e-1, 5.0e-1, 6.0e-1,
    8.0e-1, 1.0e0,  1.5e0,  2.0e0,  3.0e0,  4.0e0,  5.0e0,  6.0e0,
    8.0e0,  1.0e1,  1.5e1,  2.0e1,  3.0e1,  4.0e1,  5.0e1};

// ... and its "coefficient_pSv_cm2" (pSv cm^2).
const std::vector<double> kIcru95PhotonH = {
    6.75e-2, 1.53e-1, 2.22e-1, 3.10e-1, 3.45e-1, 3.64e-1, 3.85e-1, 4.11e-1,
    4.43e-1, 5.19e-1, 7.48e-1, 9.98e-1, 1.50e0,  2.00e0,  2.46e0,  2.91e0,
    3.73e0,  4.49e0,  6.13e0,  7.54e0,  9.98e0,  1.21e1,  1.42e1,  1.61e1,
    1.99e1,  2.37e1,  3.33e1,  4.32e1,  6.41e1,  8.63e1,  1.09e2};

// tests/references/flux_to_dose_neutron_ambient.json, "energy_MeV" (MeV).
const std::vector<double> kIcrp74NeutronE = {
    1.00e-9, 1.00e-8, 2.53e-8, 1.00e-7, 2.00e-7, 5.00e-7, 1.00e-6, 2.00e-6,
    5.00e-6, 1.00e-5, 2.00e-5, 5.00e-5, 1.00e-4, 2.00e-4, 5.00e-4, 1.00e-3,
    2.00e-3, 5.00e-3, 1.00e-2, 2.00e-2, 3.00e-2, 5.00e-2, 7.00e-2, 1.00e-1,
    1.50e-1, 2.00e-1, 3.00e-1, 5.00e-1, 7.00e-1, 9.00e-1, 1.00e0,  1.20e0,
    2.00e0,  3.00e0,  4.00e0,  5.00e0,  6.00e0,  7.00e0,  8.00e0,  9.00e0,
    1.00e1,  1.20e1,  1.40e1,  1.50e1,  1.60e1,  1.80e1,  2.00e1,  3.00e1,
    5.00e1,  7.50e1,  1.00e2,  1.25e2,  1.50e2,  1.75e2,  2.01e2};

// ... and its "coefficient_pSv_cm2" (pSv cm^2). Non-monotonic by nature: a
// thermal shoulder, a minimum near 1 keV, the fast peak near 20 MeV.
const std::vector<double> kIcrp74NeutronH = {
    6.60, 9.00, 10.6, 12.9, 13.5, 13.6, 13.3, 12.9, 12.0, 11.3, 10.6,
    9.90, 9.40, 8.90, 8.30, 7.90, 7.70, 8.00, 10.5, 16.6, 23.7, 41.1,
    60.0, 88.0, 132,  170,  233,  322,  375,  400,  416,  425,  420,
    412,  408,  405,  400,  405,  409,  420,  440,  480,  520,  540,
    555,  570,  600,  515,  400,  330,  285,  260,  245,  250,  260};

// Every tabulated point, exactly.
//
// coefficient() compares its argument to the grid BEFORE interpolating, so at
// a grid hit it returns the stored coefficient bit-exactly - exact equality is
// therefore the right assertion here and a tolerance would be a weaker one. A
// wrong ENERGY is caught by the same loop: the lookup then misses the grid and
// interpolates, and an interpolant does not land bit-exactly on the tabulated
// coefficient. Both arms are verified by driving (see the P2 findings entry).
void pin_against_record(const nse::tally::FluxToDoseTable &table,
                        const std::vector<double> &e,
                        const std::vector<double> &h)
{
  REQUIRE(e.size() == h.size());
  REQUIRE(table.size() == e.size());
  REQUIRE(table.e_min() == e.front());
  REQUIRE(table.e_max() == e.back());
  for(std::size_t i = 0; i < e.size(); ++i)
  {
    INFO("point " << i << " at " << e[i] << " MeV");
    REQUIRE(table.coefficient(e[i]) == h[i]);
  }
}

} // namespace

TEST_CASE("the committed dose tables match their references of record",
          "[tally][dose][committed]")
{
  SECTION("ICRU-95 photon, all 31 points")
  {
    pin_against_record(nse::tally::ambient_dose_photon(), kIcru95PhotonE,
                       kIcru95PhotonH);
  }
  SECTION("ICRP-74 neutron, all 55 points")
  {
    pin_against_record(nse::tally::ambient_dose_neutron(), kIcrp74NeutronE,
                       kIcrp74NeutronH);
  }
}

TEST_CASE("dose table coverage is a closed interval, probed from both sides",
          "[tally][dose][committed]")
{
  // What happens exactly AT the first and last tabulated energy is the case a
  // bracketing test never touches. e_max is the interesting one: upper_bound
  // puts it past the end of the grid and a clamp brings it back, so the last
  // point is reached by a different path from every other. Both endpoints must
  // return the TABULATED coefficient rather than an interpolant - which the
  // pin above asserts at i = 0 and i = size-1 - and one ULP outside must be a
  // hard error, never a silent extrapolation.
  const double inf = std::numeric_limits<double>::infinity();

  for(std::string_view name : nse::tally::dose_table_names())
  {
    const FluxToDoseTable *t = nse::tally::find_dose_table(name);
    REQUIRE(t != nullptr);
    INFO("table " << std::string(name));

    REQUIRE_NOTHROW(t->coefficient(t->e_min()));
    REQUIRE_NOTHROW(t->coefficient(t->e_max()));
    REQUIRE_THROWS_AS(t->coefficient(std::nextafter(t->e_min(), 0.0)),
                      std::out_of_range);
    REQUIRE_THROWS_AS(t->coefficient(std::nextafter(t->e_max(), inf)),
                      std::out_of_range);
    // A NaN energy is outside every interval - the guard is written as a
    // negated conjunction precisely so this does not fall through to a lookup.
    REQUIRE_THROWS_AS(t->coefficient(std::numeric_limits<double>::quiet_NaN()),
                      std::out_of_range);
  }
}
