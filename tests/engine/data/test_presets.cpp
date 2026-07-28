// The preset catalogue (Phase 9 G1-D1), pinned literal by literal.
//
// This file is the reason the app's build_presets() and cask_harness's
// make_material() could be deleted: every composition, density and thermal law
// below was copied from those pre-merge sources, so the catalogue cannot drift
// away from what Phases 5-8 actually ran. The one deliberate difference is
// Air, resolved by G1-D3 in favour of the NIST dry-air mixture (the app's) —
// asserted here in its merged form, with the retired N/O mixture named in the
// comment so the change stays visible.

#include "nse/data/presets.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <string>
#include <vector>

using Catch::Matchers::WithinRel;
using nse::data::find_preset;
using nse::data::FractionKind;
using nse::data::make_material;
using nse::data::MaterialComposition;
using nse::data::presets;
namespace neutron = nse::data::neutron;

namespace
{
void check(const char *name, FractionKind kind,
           const std::vector<std::pair<int, double>> &fractions, double density,
           neutron::ThermalLaw law)
{
  INFO("preset " << name);
  const MaterialComposition *c = find_preset(name);
  REQUIRE(c != nullptr);
  CHECK(c->name == name);
  CHECK(c->kind == kind);
  CHECK(c->density_g_cm3 == density);
  CHECK(c->thermal_law == law);
  REQUIRE(c->fractions.size() == fractions.size());
  for(std::size_t i = 0; i < fractions.size(); ++i)
  {
    INFO("component " << i);
    CHECK(c->fractions[i].first == fractions[i].first);
    CHECK(c->fractions[i].second == fractions[i].second);
  }
}
} // namespace

TEST_CASE("preset catalogue: the eight entries in display order",
          "[data][presets]")
{
  const auto all = presets();
  REQUIRE(all.size() == 8);
  const char *expected[] = {"Water",    "Aluminium", "Iron", "Lead",
                            "Concrete", "Steel",     "Air",  "Borated resin"};
  for(std::size_t i = 0; i < all.size(); ++i)
    CHECK(all[i].name == expected[i]);
}

TEST_CASE("preset catalogue: every composition literal is pinned",
          "[data][presets][committed]")
{
  // Copied from app/src/model/preset_materials.cpp::build_presets().
  check("Water", FractionKind::atom, {{1, 2.0}, {8, 1.0}}, 1.0,
        neutron::ThermalLaw::h_in_h2o);
  check("Aluminium", FractionKind::atom, {{13, 1.0}}, 2.70,
        neutron::ThermalLaw::none);
  check("Iron", FractionKind::atom, {{26, 1.0}}, 7.874,
        neutron::ThermalLaw::none);
  check("Concrete", FractionKind::weight,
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
        2.3, neutron::ThermalLaw::h_in_h2o);

  // The four cask materials. These literals agreed between the app and
  // cask_harness.hpp before the merge, EXCEPT Air (see below).
  check("Lead", FractionKind::atom, {{82, 1.0}}, 11.35,
        neutron::ThermalLaw::none);
  check("Steel", FractionKind::weight, {{6, 0.01}, {26, 0.99}}, 7.85,
        neutron::ThermalLaw::none);
  check("Borated resin", FractionKind::weight,
        {{1, 0.1365}, {5, 0.05}, {6, 0.8135}}, 0.95,
        neutron::ThermalLaw::h_in_ch2);

  // G1-D3: the NIST dry-air mixture WINS. The retired cask-harness form was
  // atom {N 0.79, O 0.21} at the same density — physically an approximation,
  // and it left two mixtures alive under one name. There is now exactly one.
  check("Air", FractionKind::weight, {{7, 0.755}, {8, 0.232}, {18, 0.013}},
        1.205e-3, neutron::ThermalLaw::none);
}

TEST_CASE("preset lookup is exact and total", "[data][presets]")
{
  CHECK(find_preset("Borated resin") != nullptr);
  // Case- and space-sensitive, per docs/scenario_format.md section 4.
  CHECK(find_preset("borated resin") == nullptr);
  CHECK(find_preset("Borated  resin") == nullptr);
  CHECK(find_preset("") == nullptr);
  CHECK(find_preset("Unobtainium") == nullptr);
}

TEST_CASE("make_material builds the composition it names", "[data][presets]")
{
  const MaterialComposition *water = find_preset("Water");
  REQUIRE(water != nullptr);
  const nse::data::Material m = make_material(*water);
  CHECK(m.name() == "Water");
  CHECK(m.density() == 1.0);
  CHECK_FALSE(m.is_bound()); // the catalogue never binds (SRP)
  // Atom fractions 2:1 hydrogen:oxygen — the mass fractions follow from A.
  REQUIRE(m.elements().size() == 2);
  CHECK_THAT(m.mass_fraction(1), WithinRel(0.1119, 1e-3));
  CHECK_THAT(m.mass_fraction(8), WithinRel(0.8881, 1e-3));

  // A weight-fraction preset takes the other factory branch.
  const MaterialComposition *steel = find_preset("Steel");
  REQUIRE(steel != nullptr);
  const nse::data::Material s = make_material(*steel);
  CHECK_THAT(s.mass_fraction(6), WithinRel(0.01, 1e-12));
  CHECK_THAT(s.mass_fraction(26), WithinRel(0.99, 1e-12));
}

TEST_CASE("make_material takes the branch its kind names, for all eight",
          "[data][presets]")
{
  // The case above drives two of the eight. This drives all of them, against
  // the one property that separates the branches: a WEIGHT composition's mass
  // fractions come back as the declared fractions, normalised, whereas an ATOM
  // composition's are re-weighted by A_i and so must NOT - unless the material
  // has a single element, where the two branches necessarily agree. A branch
  // taken on the wrong entry is invisible to a composition-literal check.
  for(const MaterialComposition &c : presets())
  {
    INFO("preset " << c.name);
    const nse::data::Material m = make_material(c);
    CHECK(m.name() == c.name);
    CHECK(m.density() == c.density_g_cm3);
    CHECK_FALSE(m.is_bound()); // the catalogue never binds (SRP)
    REQUIRE(m.elements().size() == c.fractions.size());

    double sum = 0.0;
    for(const auto &[z, fraction] : c.fractions)
      sum += fraction;
    REQUIRE(sum > 0.0);

    bool any_reweighted = false;
    for(const auto &[z, fraction] : c.fractions)
    {
      INFO("Z=" << z);
      const double declared = fraction / sum;
      if(c.kind == FractionKind::weight)
        CHECK_THAT(m.mass_fraction(z), WithinRel(declared, 1e-12));
      else if(std::abs(m.mass_fraction(z) - declared) > 1e-9)
        any_reweighted = true;
      // Whichever branch ran, the mass fractions are a normalised partition.
      CHECK(m.mass_fraction(z) > 0.0);
      CHECK(m.number_density(z) > 0.0);
    }
    if(c.kind == FractionKind::atom && c.fractions.size() > 1)
      CHECK(any_reweighted);

    double mass_sum = 0.0;
    for(const auto &[z, fraction] : c.fractions)
      mass_sum += m.mass_fraction(z);
    CHECK_THAT(mass_sum, WithinRel(1.0, 1e-12));
  }
}

TEST_CASE("MaterialComposition compares by value", "[data][presets]")
{
  MaterialComposition a = *find_preset("Steel");
  MaterialComposition b = *find_preset("Steel");
  CHECK(a == b);
  b.density_g_cm3 = 7.86;
  CHECK_FALSE(a == b);
  b = a;
  b.fractions[0].second = 0.011;
  CHECK_FALSE(a == b);
  b = a;
  b.thermal_law = neutron::ThermalLaw::h_in_ch2;
  CHECK_FALSE(a == b);
}
