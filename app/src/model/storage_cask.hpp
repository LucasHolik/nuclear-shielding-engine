#pragma once

// StorageCask: the storage-container preset the app opens with.
//
// Since Phase 9 G1 (G1-D11) the app no longer HOLDS a cask description — it
// loads one from `examples/cask.nse`, the same committed file the unit tests
// build their cask from and `nse_cli run` runs in CI. There is exactly one cask
// in the project, and editing that file changes what all three do.
//
// What this struct keeps is what the RENDERER and the Geometry panel need and
// the engine has no business knowing: per-shell display colours, plus the shell
// dimensions and labels lifted out of the scenario so the wireframe draws with
// no nuclear data at all. The compiled engine geometry comes from the
// nse::sim::RunSetup, which is present only when the data loaded and the
// scenario compiled.
//
// Non-fatal throughout, exactly as before: a missing library, an unreadable
// scenario file or a compile failure leaves `setup` null and `error` set. The
// cask still renders and the panel still lists it.

#include "model/preset_materials.hpp"
#include "nse/sim/run_setup.hpp"
#include "nse/sim/scenario.hpp"

#include <array>
#include <filesystem>
#include <memory>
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
    // Cell importance for geometry splitting, straight from the scenario.
    double importance = 1.0;
    // Nested finite z-cylinders: this cell is the space inside this cylinder
    // and outside the previous (inner) one.
    double outer_radius_cm = 0.0;
    double half_height_cm = 0.0;
    std::array<float, 3> color{}; // wireframe colour in the scene view
  };

  // The scenario as loaded, verbatim. The editable model in G5 starts here.
  nse::sim::Scenario scenario;
  std::vector<Cell> cells;

  // The compiled run (geometry, bound materials, tallies, source, config), or
  // null when the scenario could not be loaded or compiled. Non-movable, hence
  // the unique_ptr.
  //
  // It holds bound Materials, which are VIEWS into the PresetMaterials' DataSet
  // (the Phase 2 lifetime rule), so this cask must not outlive the
  // PresetMaterials it was compiled against — see make_storage_cask below.
  std::unique_ptr<nse::sim::RunSetup> setup;

  // Why `setup` is null, in the user's terms. Empty when everything worked.
  std::string error;

  bool complete() const { return setup != nullptr; }
};

// Load `scenario_path` and compile it against `materials`' DataSet. Never
// throws: on any failure the cask still carries its cells (when the file
// parsed) and `error` explains the rest.
//
// LIFETIME: `materials` must OUTLIVE the returned cask. The compiled RunSetup
// points into its DataSet's libraries, so destroying (or reloading) the
// PresetMaterials first dangles every bound Material the cask holds. main.cpp
// gets this right by declaration order — `materials` before `cask`, so the
// cask dies first — and a G5 reload path has to keep that order rather than
// re-seat the PresetMaterials under a live cask.
StorageCask make_storage_cask(const PresetMaterials &materials,
                              const std::filesystem::path &scenario_path);

} // namespace nse::app
