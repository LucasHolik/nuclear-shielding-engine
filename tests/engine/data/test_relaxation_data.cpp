// Phase 6 D1: RelaxationData views over relaxation.bin (docs/data_format.md
// section 3.3) — synthetic-fixture structure/validation tests plus
// committed-binary spot checks (Pb K binding ~88.0 keV, ascending
// designators, per-vacancy probabilities positive and summing to ~1) — and
// the Material per-subshell photoelectric queries the cascade consumes.

#include "nsdb_builder.hpp"

#include "nse/data/data_library.hpp"
#include "nse/data/errors.hpp"
#include "nse/data/material.hpp"
#include "nse/data/relaxation_data.hpp"
#include "nse/data/relaxation_tables.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cstdint>
#include <filesystem>
#include <vector>

using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using nse::data::DataLibrary;
using nse::data::FormatError;
using nse::data::MappedFile;
using nse::data::RangeError;
using nse::data::RelaxationData;
using nse::test::NsdbBuilder;

namespace
{

DataLibrary from_builder(const NsdbBuilder &b)
{
  return DataLibrary::from_file(
      MappedFile::from_buffer(b.build(), "<synthetic>"));
}

// A three-subshell toy element: K (10 keV), "L" (2 keV), "M" (0.4 keV),
// with one radiative transition per inner vacancy and no table for the
// outermost — the known cascade the sampler tests reuse.
NsdbBuilder toy_element(std::uint16_t z = 50)
{
  const std::vector<std::uint64_t> designators = {1, 2, 3};
  const std::vector<double> binding = {0.010, 0.002, 0.0004};
  const std::vector<double> occupancy = {2.0, 8.0, 18.0};
  NsdbBuilder b;
  b.u64(z, 1, 2, designators);
  b.f64(z, 2, 2, binding);
  b.f64(z, 3, 2, occupancy);
  // K vacancy: one radiative transition filled from subshell 2.
  b.u64(z, 101, 1, std::vector<std::uint64_t>{2});
  b.u64(z, 101, 2, std::vector<std::uint64_t>{0});
  b.f64(z, 101, 3, std::vector<double>{0.0075});
  b.f64(z, 101, 4, std::vector<double>{1.0});
  // Subshell-2 vacancy: one radiative transition filled from subshell 3.
  b.u64(z, 102, 1, std::vector<std::uint64_t>{3});
  b.u64(z, 102, 2, std::vector<std::uint64_t>{0});
  b.f64(z, 102, 3, std::vector<double>{0.0018});
  b.f64(z, 102, 4, std::vector<double>{1.0});
  return b;
}

} // namespace

TEST_CASE("RelaxationData: toy element views", "[data][relaxation]")
{
  const DataLibrary lib = from_builder(toy_element());
  const RelaxationData relax(lib);

  REQUIRE(relax.has_element(50));
  REQUIRE_FALSE(relax.has_element(51));
  REQUIRE_THROWS_AS(relax.element(51), RangeError);

  const RelaxationData::Element &el = relax.element(50);
  REQUIRE(el.z() == 50);
  REQUIRE(el.designators().size() == 3);
  REQUIRE(el.has_subshell(1));
  REQUIRE(el.has_subshell(3));
  REQUIRE_FALSE(el.has_subshell(4));
  REQUIRE(el.binding_energy(1) == 0.010);
  REQUIRE(el.binding_energy(3) == 0.0004);
  REQUIRE_THROWS_AS(el.binding_energy(4), RangeError);
  REQUIRE(el.occupancies()[1] == 8.0);

  const auto k = el.transitions(1);
  REQUIRE(k.size() == 1);
  REQUIRE(k.filling[0] == 2);
  REQUIRE(k.ejected[0] == nse::data::kRadiativeTransition);
  REQUIRE(k.energy[0] == 0.0075);
  REQUIRE(k.probability[0] == 1.0);
  // Outermost shell: no evaluated transitions -> empty view, not an error.
  REQUIRE(el.transitions(3).empty());
  // Unknown designator -> empty view too (the sampler's closure rule
  // handles it).
  REQUIRE(el.transitions(7).empty());
}

TEST_CASE("RelaxationData: structural validation -> FormatError",
          "[data][relaxation]")
{
  const std::vector<std::uint64_t> designators = {1, 2};
  const std::vector<double> binding = {0.010, 0.002};
  const std::vector<double> occupancy = {2.0, 8.0};

  SECTION("missing binding table")
  {
    NsdbBuilder b;
    b.u64(9, 1, 2, designators);
    b.f64(9, 3, 2, occupancy);
    const DataLibrary lib = from_builder(b);
    REQUIRE_THROWS_AS(RelaxationData(lib), FormatError);
  }

  SECTION("mismatched designator/binding lengths")
  {
    NsdbBuilder b;
    b.u64(9, 1, 2, designators);
    b.f64(9, 2, 2, std::vector<double>{0.010});
    b.f64(9, 3, 2, occupancy);
    const DataLibrary lib = from_builder(b);
    REQUIRE_THROWS_AS(RelaxationData(lib), FormatError);
  }

  SECTION("non-ascending designators")
  {
    NsdbBuilder b;
    b.u64(9, 1, 2, std::vector<std::uint64_t>{2, 1});
    b.f64(9, 2, 2, binding);
    b.f64(9, 3, 2, occupancy);
    const DataLibrary lib = from_builder(b);
    REQUIRE_THROWS_AS(RelaxationData(lib), FormatError);
  }

  SECTION("designator outside the EADL space")
  {
    NsdbBuilder b;
    b.u64(9, 1, 2, std::vector<std::uint64_t>{1, 40});
    b.f64(9, 2, 2, binding);
    b.f64(9, 3, 2, occupancy);
    const DataLibrary lib = from_builder(b);
    REQUIRE_THROWS_AS(RelaxationData(lib), FormatError);
  }

  SECTION("transition components of unequal length")
  {
    NsdbBuilder b;
    b.u64(9, 1, 2, designators);
    b.f64(9, 2, 2, binding);
    b.f64(9, 3, 2, occupancy);
    b.u64(9, 101, 1, std::vector<std::uint64_t>{2, 2});
    b.u64(9, 101, 2, std::vector<std::uint64_t>{0, 2});
    b.f64(9, 101, 3, std::vector<double>{0.008, 0.006});
    b.f64(9, 101, 4, std::vector<double>{1.0}); // short
    const DataLibrary lib = from_builder(b);
    REQUIRE_THROWS_AS(RelaxationData(lib), FormatError);
  }

  SECTION("inward or self-referential transitions are rejected")
  {
    // A transition filling a K vacancy from the K shell itself (or any
    // inner shell) could cycle the cascade sampler forever; the loader
    // must fail loud instead. All evaluated EADL data moves vacancies
    // strictly outward.
    NsdbBuilder b;
    b.u64(9, 1, 2, designators);
    b.f64(9, 2, 2, binding);
    b.f64(9, 3, 2, occupancy);
    b.u64(9, 101, 1, std::vector<std::uint64_t>{1}); // fills K from K
    b.u64(9, 101, 2, std::vector<std::uint64_t>{0});
    b.f64(9, 101, 3, std::vector<double>{0.008});
    b.f64(9, 101, 4, std::vector<double>{1.0});
    const DataLibrary lib = from_builder(b);
    REQUIRE_THROWS_AS(RelaxationData(lib), FormatError);
  }

  SECTION("inward Auger ejection is rejected")
  {
    NsdbBuilder b;
    b.u64(9, 1, 2, std::vector<std::uint64_t>{1, 2, 3});
    b.f64(9, 2, 2, std::vector<double>{0.010, 0.002, 0.0004});
    b.f64(9, 3, 2, std::vector<double>{2.0, 8.0, 18.0});
    b.u64(9, 102, 1, std::vector<std::uint64_t>{3});
    b.u64(9, 102, 2, std::vector<std::uint64_t>{1}); // ejects from K: inward
    b.f64(9, 102, 3, std::vector<double>{0.001});
    b.f64(9, 102, 4, std::vector<double>{1.0});
    const DataLibrary lib = from_builder(b);
    REQUIRE_THROWS_AS(RelaxationData(lib), FormatError);
  }
}

TEST_CASE("subshell name convention", "[data][relaxation]")
{
  using nse::data::subshell_name;
  REQUIRE(std::string(subshell_name(1)) == "K");
  REQUIRE(std::string(subshell_name(2)) == "L1");
  REQUIRE(std::string(subshell_name(4)) == "L3");
  REQUIRE(std::string(subshell_name(5)) == "M1");
  REQUIRE(std::string(subshell_name(37)) == "Q1");
  REQUIRE(std::string(subshell_name(39)) == "Q3");
  REQUIRE(std::string(subshell_name(0)) == "?");
  REQUIRE(std::string(subshell_name(40)) == "?");
}

#ifdef NSE_TEST_DATA_DIR
namespace
{
DataLibrary open_processed(const char *name)
{
  return DataLibrary::open(std::filesystem::path(NSE_TEST_DATA_DIR) /
                           "processed" / name);
}
} // namespace

TEST_CASE("committed relaxation.bin spot checks",
          "[data][relaxation][committed]")
{
  const DataLibrary lib = open_processed("relaxation.bin");
  const RelaxationData relax(lib); // construction validates every element

  const RelaxationData::Element &pb = relax.element(82);
  // Pb K binding ~88.0 keV (EADL2017).
  REQUIRE_THAT(pb.binding_energy(1), WithinRel(0.0880, 1e-2));
  // Designator list ascending is enforced at construction; K first.
  REQUIRE(pb.designators().front() == 1);

  // Every transition table: probabilities positive, summing to ~1 per
  // vacancy; transition energies below the vacancy's binding energy.
  for(const std::uint64_t d : pb.designators())
  {
    const auto tr = pb.transitions(d);
    if(tr.empty())
      continue;
    double sum = 0.0;
    for(std::size_t i = 0; i < tr.size(); ++i)
    {
      REQUIRE(tr.probability[i] > 0.0);
      // EADL stores a handful of near-degenerate Coster-Kronig rows with
      // transition energy exactly 0 (docs/edge_cases.txt): >= 0, and the
      // production cutoff keeps them out of the emitted spectrum.
      REQUIRE(tr.energy[i] >= 0.0);
      REQUIRE(tr.energy[i] < pb.binding_energy(d));
      sum += tr.probability[i];
    }
    REQUIRE_THAT(sum, WithinAbs(1.0, 1e-2));
  }

  // Hydrogen carries subshell metadata but no evaluated transitions.
  const RelaxationData::Element &h = relax.element(1);
  REQUIRE(h.transitions(1).empty());
}

TEST_CASE("Material per-subshell photoelectric queries",
          "[data][relaxation][material][committed]")
{
  const DataLibrary photon = open_processed("photon.bin");
  nse::data::Material pb =
      nse::data::Material::from_atom_fractions("Pb", {{82, 1.0}}, 11.35);

  REQUIRE_THROWS_AS(pb.subshell_designators(82), std::logic_error);
  pb.bind(photon);

  const std::vector<int> &designators = pb.subshell_designators(82);
  REQUIRE_FALSE(designators.empty());
  REQUIRE(designators.front() == 1); // K present
  REQUIRE(std::is_sorted(designators.begin(), designators.end()));

  // Below the K edge (88.0 keV) the K channel is closed (0, not an
  // error); above it, it dominates the photoelectric total.
  REQUIRE(pb.element_subshell_sigma_macro(82, 1, 0.080) == 0.0);
  const double sigma_k = pb.element_subshell_sigma_macro(82, 1, 0.2);
  REQUIRE(sigma_k > 0.0);

  // The subshell sum tracks the total photoelectric cross section (the
  // shares only need to be correct in RATIO, but EPDL's subshell tables
  // do sum to the total within interpolation noise).
  double sum = 0.0;
  for(const int d : designators)
    sum += pb.element_subshell_sigma_macro(82, d, 0.2);
  const double total =
      pb.sigma_macro(nse::data::PhotonProcess::photoelectric, 0.2);
  REQUIRE_THAT(sum, WithinRel(total, 5e-3));
  REQUIRE(sigma_k / sum > 0.5); // K dominates above its edge

  // Unknown designator -> RangeError; unknown element -> RangeError.
  REQUIRE_THROWS_AS(pb.element_subshell_sigma_macro(82, 39, 0.2), RangeError);
  REQUIRE_THROWS_AS(pb.subshell_designators(26), RangeError);
}
#endif // NSE_TEST_DATA_DIR
