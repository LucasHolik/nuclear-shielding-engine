#pragma once

// StorageCask: the Phase 5 "nuclear storage container" preset — nested
// axis-aligned finite cylinders (air source cavity, steel liner, lead gamma
// shield, borated-resin neutron layer (photon-only for now), steel outer
// shell, surrounding air/detector shell) built from the preset Materials.
// This one description is what the scene view renders, the Geometry panel
// lists, and (when the data loaded) the engine geometry is compiled from —
// the GUI and the simulation share it.
//
// Engine tests build their own small geometries and do NOT depend on this
// product preset; equivalently, the cask renders fine with no nuclear data
// (the dimensions are static — only the compiled engine geometry needs
// Materials).

#include "model/preset_materials.hpp"
#include "nse/geometry/csg.hpp"

#include <array>
#include <optional>
#include <string>
#include <vector>

namespace nse::app
{

struct StorageCask
{
  struct Cell
  {
    std::string name;
    std::string material_name;
    // Bound preset Material, or null when the data failed to load (the
    // cask still renders; only the engine geometry needs Materials).
    const nse::data::Material *material = nullptr;
    // Cell importance for geometry splitting (D6/D7) — increasing outward
    // toward the detector shell, the classic factor-of-2-per-mfp
    // heuristic in coarse form. Read-only display this phase.
    double importance = 1.0;
    // Nested finite z-cylinders: this cell is the space inside this
    // cylinder and outside the previous (inner) one.
    double outer_radius_cm = 0.0;
    double half_height_cm = 0.0;
    std::array<float, 3> color{}; // wireframe colour in the scene view
  };

  std::vector<Cell> cells;

  // The engine geometry compiled from the cells (each cell is
  // cylinder_i - cylinder_{i-1}); present only when every cell found its
  // Material. Hand it to CsgNavigator to transport in the cask.
  std::optional<nse::geometry::CompiledGeometry> compiled;

  bool complete() const { return compiled.has_value(); }
};

// Build the cask from the preset materials (missing entries leave the
// affected cells' material null and `compiled` empty — never throws).
StorageCask make_storage_cask(const PresetMaterials &materials);

} // namespace nse::app
