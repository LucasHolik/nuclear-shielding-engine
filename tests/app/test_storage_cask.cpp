// The app's startup model, with no window anywhere near it (Phase 9 G5-A1).
//
// This is the first case in tests/app/, and the directory's whole premise is
// here: `PresetMaterials` and `StorageCask` are the two files the app already
// had that compute rather than draw, so they are the two that moved into
// `nse_app_core` - a library built in EVERY configuration, linked into
// nse_tests exactly as `nse_cli_io` is one target over. Nothing here opens a
// window, because nothing here can: the core cannot even include a GUI header
// (cmake/no_gui_includes.cmake).
//
// WHAT IT PINS is the app's oldest promise, the NON-FATAL LOAD (G1-D2): the
// window opens whether or not the nuclear data is there, and the reason is a
// string the user can read rather than an exception. The committed cask is the
// happy arm; a data directory that does not exist is the other, and it is the
// arm the app-smoke job runs in CI.
//
// SINCE G5b THE CASK COMPILES NOTHING (A5's ownership move, G5-D5), and SINCE
// G5e IT DOES NOT LOAD EITHER (G5e-D2). `make_storage_cask` was
// `read_scenario_file` plus a catch plus the derived cells, and it retired into
// `FileModel::open` - the app's ONE loader, which is where the non-fatal
// promise is now driven (test_file_model.cpp). What is left in this file is
// `scenario_cells`: the derivation the frame loop re-runs whenever the model's
// shells move, which is the half of that function nothing else does.

#include "preset_materials.hpp"
#include "storage_cask.hpp"

#include "nse/sim/scenario.hpp"
#include "nse/sim/scenario_io.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace
{

nse::sim::Scenario cask()
{
  return nse::sim::read_scenario_file(std::filesystem::path(NSE_EXAMPLES_DIR) /
                                      "cask.nse");
}

} // namespace

TEST_CASE("app core: the committed cask derives one cell per shell",
          "[app][cask]")
{
  const nse::sim::Scenario scenario = cask();
  const std::vector<nse::app::StorageCask::Cell> cells =
      nse::app::scenario_cells(scenario);

  // The cells are the scenario's shells, in order and 1:1 - which is what the
  // Geometry panel lists and what the scene view draws, and what a reordering
  // edit must not be able to break silently.
  REQUIRE(cells.size() == scenario.shells.size());
  REQUIRE_FALSE(cells.empty());
  for(std::size_t i = 0; i < cells.size(); ++i)
  {
    CHECK(cells[i].name == scenario.shells[i].label);
    CHECK(cells[i].outer_radius_cm == scenario.shells[i].outer_radius_cm);
    CHECK(cells[i].half_height_cm == scenario.shells[i].half_height_cm);
    CHECK(cells[i].importance == scenario.shells[i].importance);
  }
}

TEST_CASE("app core: the cells need no nuclear data at all", "[app][cask]")
{
  // Never created, and UNDER THE REPOSITORY'S OWN DATA DIRECTORY rather than
  // in the system temp directory: /tmp is shared, so a name there is one any
  // other process - a crashed earlier run, a parallel CI job, another user on
  // the same runner - can create underneath this REQUIRE. A path inside a
  // directory only this project writes cannot be taken from outside it.
  const std::filesystem::path absent =
      std::filesystem::path(NSE_TEST_DATA_DIR) / "nse-no-such-data-dir";
  REQUIRE_FALSE(std::filesystem::exists(absent));

  const nse::app::PresetMaterials materials(absent);
  CHECK_FALSE(materials.ok());
  CHECK_FALSE(materials.error().empty());
  // The handle is good even when the load was not - a DataSet that could open
  // nothing is still an object, and it is what the controller compiles against
  // and fails with a reason rather than being handed nothing.
  CHECK(materials.data_handle() != nullptr);

  // And the cells are UNTOUCHED by any of that, which is what A5's ownership
  // move bought: the shells come out of the scenario file and no longer wait on
  // a library. This is the arm the headless smoke run exercises - the window
  // opens, the wireframe draws, and the panels say why there are no numbers.
  const nse::sim::Scenario scenario = cask();
  const std::vector<nse::app::StorageCask::Cell> cells =
      nse::app::scenario_cells(scenario);
  CHECK(cells.size() == scenario.shells.size());
  CHECK_FALSE(cells.empty());
}

TEST_CASE("app core: an unknown preset is drawn as the name that was typed",
          "[app][cask]")
{
  // A material name the catalogue does not hold is validate()'s complaint, not
  // this function's: the table shows what the user wrote so they can see what
  // to fix, rather than an empty cell or a substituted material.
  nse::sim::Scenario scenario = cask();
  REQUIRE_FALSE(scenario.shells.empty());
  scenario.shells.front().material.preset = "Unobtainium";
  const std::vector<nse::app::StorageCask::Cell> cells =
      nse::app::scenario_cells(scenario);
  REQUIRE(cells.size() == scenario.shells.size());
  CHECK(cells.front().material_name == "Unobtainium");
}
