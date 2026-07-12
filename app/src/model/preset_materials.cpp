#include "model/preset_materials.hpp"

#include "nse/data/material.hpp"

#include <exception>
#include <utility>

namespace nse::app
{

namespace
{

using nse::data::Material;

// Standard shielding materials. Elemental metals by Z; water and concrete
// by composition. Concrete is NIST/ICRU "ordinary concrete" weight
// fractions (density 2.3 g/cm^3) — a representative structural mix, good
// enough for a baseline demo, not a certified reference.
std::vector<PresetMaterials::Entry> build_presets()
{
  std::vector<PresetMaterials::Entry> out;
  out.push_back({"Water", Material::from_atom_fractions(
                              "Water", {{1, 2.0}, {8, 1.0}}, 1.0)});
  out.push_back({"Aluminium", Material::from_atom_fractions(
                                  "Aluminium", {{13, 1.0}}, 2.70)});
  out.push_back(
      {"Iron", Material::from_atom_fractions("Iron", {{26, 1.0}}, 7.874)});
  out.push_back(
      {"Lead", Material::from_atom_fractions("Lead", {{82, 1.0}}, 11.35)});
  out.push_back({"Concrete", Material::from_weight_fractions("Concrete",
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
                                                             2.3)});
  // Phase 5 storage-cask materials. Steel is a plain carbon steel (1% C);
  // air is the NIST dry-air mix; the resin is 5 wt% borated polyethylene —
  // a common cask neutron-shield stand-in (photon-only until Phase 8).
  out.push_back({"Steel", Material::from_weight_fractions(
                              "Steel", {{6, 0.01}, {26, 0.99}}, 7.85)});
  out.push_back(
      {"Air", Material::from_weight_fractions(
                  "Air", {{7, 0.755}, {8, 0.232}, {18, 0.013}}, 1.205e-3)});
  out.push_back(
      {"Borated resin",
       Material::from_weight_fractions(
           "Borated resin", {{1, 0.1365}, {5, 0.05}, {6, 0.8135}}, 0.95)});
  return out;
}

} // namespace

PresetMaterials::PresetMaterials(const std::filesystem::path &data_dir)
{
  try
  {
    const std::filesystem::path bin = data_dir / "processed" / "photon.bin";
    library_ = std::make_unique<nse::data::DataLibrary>(
        nse::data::DataLibrary::open(bin));
    entries_ = build_presets();
    for(Entry &e : entries_)
    {
      e.material.bind(*library_);
    }
  }
  catch(const std::exception &ex)
  {
    // Non-fatal: report and stay empty so the panel can display the
    // reason and the window still opens on all platforms.
    library_.reset();
    entries_.clear();
    error_ = ex.what();
  }

  try
  {
    // Atomic relaxation (Phase 6): independent of the photon load and
    // equally non-fatal — without it the process set falls back to pure
    // kerma (relaxation() stays null).
    const std::filesystem::path bin =
        data_dir / "processed" / "relaxation.bin";
    relaxation_library_ = std::make_unique<nse::data::DataLibrary>(
        nse::data::DataLibrary::open(bin));
    relaxation_ =
        std::make_unique<nse::data::RelaxationData>(*relaxation_library_);
  }
  catch(const std::exception &ex)
  {
    relaxation_library_.reset();
    relaxation_.reset();
    relaxation_error_ = ex.what();
  }
}

} // namespace nse::app
