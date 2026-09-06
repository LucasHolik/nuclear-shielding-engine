#pragma once

// StorageCask: the storage-container preset the app opens with.
//
// Since Phase 9 G1 (G1-D11) the app no longer HOLDS a cask description — it
// loads one from `examples/cask.nse`, the same committed file the unit tests
// build their cask from and `nse_cli run` runs in CI. There is exactly one cask
// in the project, and editing that file changes what all three do.
//
// SINCE G5b IT DOES NOT COMPILE ONE EITHER, and that is the whole of this
// file's change (G5-D5). Until A5 the cask compiled a RunSetup at startup and
// the Geometry panel read its cell, surface and material counts off it; the
// moment the RunController compiles its own, the app would have had TWO
// compiled runs - two TallySets, two meshes, two sets of bound Materials
// viewing the same libraries - and the lifetime paragraph that used to sit here
// named "a G5 reload path" as the thing that must not get that wrong. So the
// cask keeps exactly what the RENDERER and the PANEL need, all of which comes
// out of the scenario file with no nuclear data at all, and the controller is
// the one owner of the one compiled run.
//
// WHAT THAT COSTS, said out loud: the app no longer reports a scenario that
// cannot BIND until Run is pressed. That is a load the app has no reason to
// make - it needs no compiled run to draw a wireframe - and the reason arrives
// through the controller's message the moment a user asks for a run, which is
// G5-D4's fence and the only place an engine failure is allowed to surface.
//
// Non-fatal throughout, exactly as before: an unreadable or unparsable scenario
// file leaves `cells` empty and `error` set, and the window still opens.

#include "nse/sim/scenario.hpp"

#include <array>
#include <filesystem>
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

  // The scenario as loaded, verbatim. The editable model in G5d starts here,
  // and the RunController is handed a copy of it.
  nse::sim::Scenario scenario;
  std::vector<Cell> cells;

  // Why there is nothing to draw, in the user's terms. Empty when the file
  // parsed.
  std::string error;

  bool loaded() const { return error.empty(); }
};

// Load `scenario_path`. Never throws: on a failure the cask carries no cells
// and `error` explains why.
//
// IT TAKES NO DataSet, AND THAT IS THE POINT of A5's ownership move: nothing
// here binds, compiles or reads a library, so the wireframe and the cell
// listing are available in exactly the configuration the app-smoke job's second
// arm runs in - a data directory that does not exist.
StorageCask make_storage_cask(const std::filesystem::path &scenario_path);

} // namespace nse::app
