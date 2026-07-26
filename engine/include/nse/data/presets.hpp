#pragma once

// The preset material catalogue (Phase 9 G1-D1): COMPOSITIONS ONLY.
//
// A Scenario refers to materials by name (docs/scenario_format.md section 4.1),
// so the name -> composition mapping has to live engine-side, where both the
// GUI and the CLI can reach it. This module is that mapping and nothing else
// (SRP): it knows no DataLibrary, no file, no binding policy. make_material()
// is exactly the from_atom_fractions / from_weight_fractions call the
// composition names — the returned Material is UNBOUND. Binding is
// nse::data::DataSet's job.
//
// MaterialComposition is plain, text-writable data on purpose: every field
// round-trips through an inline `[shell.material]` section, which is what lets
// a scenario carry a mixture the catalogue does not have without inventing a
// second representation.
//
// The eight entries are the union of the app's startup preset list and the
// Phase 8 cask harness's hand-written materials, reconciled once (G1-D3) so
// there is exactly one composition per name in the project. Every literal is
// pinned by tests/engine/data/test_presets.cpp, so the catalogue cannot drift
// silently now that the copies are gone.

#include "nse/data/material.hpp"
#include "nse/data/neutron_tables.hpp"

#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace nse::data
{

// Which representation the fractions are given in. The other is derived via
// the atomic weights, exactly as Material's two factories do.
enum class FractionKind
{
  atom,
  weight,
};

struct MaterialComposition
{
  std::string name;
  FractionKind kind = FractionKind::atom;
  // (Z, fraction) pairs, in the order they are declared. Fractions need not
  // be normalised — Material normalises them.
  std::vector<std::pair<int, double>> fractions;
  double density_g_cm3 = 0.0;
  // The bound S(alpha,beta) law this material DECLARES (not binds): the
  // neutron binding honours it when a thermal library is available, and
  // validate() rejects a declared law with no neutron_thermal.bin.
  neutron::ThermalLaw thermal_law = neutron::ThermalLaw::none;

  // Value semantics all the way down — compile() de-duplicates materials by
  // this comparison (G1-D5 step 1) and the scenario round-trip test asserts
  // field equality with it.
  friend bool operator==(const MaterialComposition &,
                         const MaterialComposition &) = default;
};

// The catalogue, in display order. Stable for the process lifetime.
std::span<const MaterialComposition> presets();

// Exact-name lookup (case- and space-sensitive, per the format contract);
// nullptr when the name is not in the catalogue.
const MaterialComposition *find_preset(std::string_view name);

// Build the UNBOUND Material a composition describes. Throws whatever
// Material's factories throw (RangeError / std::invalid_argument) on an empty
// composition, Z outside 1..100, a non-positive fraction, or a non-positive
// density.
Material make_material(const MaterialComposition &composition);

} // namespace nse::data
