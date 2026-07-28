#include "nse/data/presets.hpp"

#include <algorithm>

namespace nse::data
{

namespace
{

using neutron::ThermalLaw;

// The eight catalogue entries. Compositions and densities are the reconciled
// union of the two pre-Phase-9 copies (app/src/model/preset_materials.cpp and
// tests/engine/transport/cask_harness.hpp); the one difference found by the
// G1-D3 sweep was Air, resolved in favour of the NIST dry-air mixture (see
// docs/edge_cases.txt).
//
// PROVENANCE, checked against the external source rather than against the
// copies these were merged from (a shared transcription error would agree with
// itself). NIST here means the composition tables of NIST SRD 126 (X-ray mass
// attenuation coefficients).
//
//   Water, Aluminium, Iron, Lead   elemental / stoichiometric; densities
//                                  1.00, 2.70 (NIST 2.6989), 7.874, 11.35.
//   Concrete                       NIST "Concrete, Portland", digit for digit,
//                                  at its 2.3 g/cm^3. The ten weight fractions
//                                  sum to 0.999999 as published; Material
//                                  normalises.
//   Air                            NIST "Air, dry (near sea level)" is
//                                  C 0.000124, N 0.755267, O 0.231781,
//                                  Ar 0.012827 at 1.20479e-3 g/cm^3. Ours is
//                                  that, rounded to three decimals with the
//                                  trace carbon dropped, which is why the
//                                  three fractions sum to exactly 1.000.
//   Steel                          a modelling choice, not a reference
//                                  material: plain carbon steel, 1 wt% C.
//   Borated resin                  derived, not tabulated: 5 wt% B in
//                                  polyethylene. CH2 splits by A into
//                                  H 0.143719 / C 0.856281, and 0.95 of that
//                                  is H 0.13653 / C 0.81347 - the literals
//                                  below to four decimals.
//
// Water and Concrete declare H-in-H2O, Borated resin H-in-CH2 — the thermal
// laws the app already carried. A declared law is honoured only when the
// thermal library is present; validate() says so rather than letting the bind
// throw.
const std::vector<MaterialComposition> &catalogue()
{
  static const std::vector<MaterialComposition> entries = {
      {"Water",
       FractionKind::atom,
       {{1, 2.0}, {8, 1.0}},
       1.0,
       ThermalLaw::h_in_h2o},
      {"Aluminium", FractionKind::atom, {{13, 1.0}}, 2.70, ThermalLaw::none},
      {"Iron", FractionKind::atom, {{26, 1.0}}, 7.874, ThermalLaw::none},
      {"Lead", FractionKind::atom, {{82, 1.0}}, 11.35, ThermalLaw::none},
      // NIST/ICRU "ordinary concrete" weight fractions — a representative
      // structural mix, good enough for a baseline demo, not a certified
      // reference.
      {"Concrete",
       FractionKind::weight,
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
       2.3,
       ThermalLaw::h_in_h2o},
      // Plain carbon steel (1 wt% C).
      {"Steel",
       FractionKind::weight,
       {{6, 0.01}, {26, 0.99}},
       7.85,
       ThermalLaw::none},
      // NIST dry air (N/O/Ar). The neutron pipeline's preset table lists Ar
      // for Air, so this binds for photon, neutron and electron alike.
      {"Air",
       FractionKind::weight,
       {{7, 0.755}, {8, 0.232}, {18, 0.013}},
       1.205e-3,
       ThermalLaw::none},
      // 5 wt% borated polyethylene — the cask neutron shield.
      {"Borated resin",
       FractionKind::weight,
       {{1, 0.1365}, {5, 0.05}, {6, 0.8135}},
       0.95,
       ThermalLaw::h_in_ch2},
  };
  return entries;
}

} // namespace

std::span<const MaterialComposition> presets() { return catalogue(); }

const MaterialComposition *find_preset(std::string_view name)
{
  const std::vector<MaterialComposition> &entries = catalogue();
  const auto it = std::find_if(
      entries.begin(), entries.end(),
      [name](const MaterialComposition &c) { return c.name == name; });
  return it == entries.end() ? nullptr : &*it;
}

Material make_material(const MaterialComposition &composition)
{
  return composition.kind == FractionKind::atom
             ? Material::from_atom_fractions(composition.name,
                                             composition.fractions,
                                             composition.density_g_cm3)
             : Material::from_weight_fractions(composition.name,
                                               composition.fractions,
                                               composition.density_g_cm3);
}

} // namespace nse::data
