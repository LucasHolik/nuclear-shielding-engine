#pragma once

// StorageCask: what the RENDERER and the Geometry table need of a scenario's
// shells, and since G5e that is ALL this file is.
//
// IT HELD A LOADER UNTIL G5e AND IT DOES NOT NOW (G5e-D2). `make_storage_cask`
// was `read_scenario_file` plus a catch plus the derived cells, and it retired
// into `FileModel::open` - the app's ONE loader, so the file the app opens with
// and the file a user opens an hour later arrive down the same path with one
// error surface. What that function did that is still wanted is
// `scenario_cells`, which is below, unchanged.
//
// The struct is what is left: the `Cell` type. Its three members went with the
// loader - `scenario` because the edit model owns THE scenario (G5d-D1),
// `cells` because the frame loop re-derives them whenever the shells move
// (G5d-D9), and `error` because a load's message is the file model's now.
//
// WHAT THE OWNERSHIP MOVES BEFORE THIS ONE BOUGHT, and it still holds: nothing
// here binds, compiles or reads a library, so the wireframe and the cell
// listing are available in exactly the configuration the app-smoke job's second
// arm runs in - a data directory that does not exist. And the app has ONE
// compiled run, which is the RunController's (G5-D5).

#include "nse/sim/scenario.hpp"

#include <array>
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
};

// The cells a scenario describes: one per shell, in scenario order, with the
// display colour that shell index carries. Pure and total - it resolves
// material names and reads fields, and asks nothing of a DataSet.
//
// IT IS A FUNCTION SINCE G5d BECAUSE THE ANSWER MOVES (G5d-D9): the frame loop
// calls it whenever the edit model's shells differ from the ones the picture
// was built from, which is what keeps the wireframe and the table showing the
// scenario the app would run.
std::vector<StorageCask::Cell>
scenario_cells(const nse::sim::Scenario &scenario);

} // namespace nse::app
