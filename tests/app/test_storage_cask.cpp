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
// SINCE G5b THE CASK COMPILES NOTHING (A5's ownership move, G5-D5), so the two
// halves that used to be one case are two: the cask is the SCENARIO half, which
// needs no nuclear data at all, and the compiled half belongs to the
// RunController and is driven in test_run_controller.cpp. The pair of them is
// still the same promise - what changed is that the cask now keeps ITS half
// with the data absent as well as present.

#include "preset_materials.hpp"
#include "storage_cask.hpp"

#include "nse/sim/scenario.hpp"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <string>

namespace
{

std::filesystem::path cask_path()
{
  return std::filesystem::path(NSE_EXAMPLES_DIR) / "cask.nse";
}

} // namespace

TEST_CASE("app core: the committed cask loads", "[app][cask]")
{
  const nse::app::StorageCask cask = nse::app::make_storage_cask(cask_path());

  INFO("cask error: " << cask.error);
  REQUIRE(cask.error.empty());
  REQUIRE(cask.loaded());

  // The cells are the scenario's shells, in order and 1:1 - which is what the
  // Geometry panel lists and what the scene view draws, and what a reordering
  // edit in G5d must not be able to break silently.
  REQUIRE(cask.cells.size() == cask.scenario.shells.size());
  REQUIRE_FALSE(cask.cells.empty());
  for(std::size_t i = 0; i < cask.cells.size(); ++i)
  {
    CHECK(cask.cells[i].name == cask.scenario.shells[i].label);
    CHECK(cask.cells[i].outer_radius_cm ==
          cask.scenario.shells[i].outer_radius_cm);
    CHECK(cask.cells[i].half_height_cm ==
          cask.scenario.shells[i].half_height_cm);
    CHECK(cask.cells[i].importance == cask.scenario.shells[i].importance);
  }
}

TEST_CASE("app core: a missing data directory is a message, not a throw",
          "[app][cask]")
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

  // And the cask is UNTOUCHED by any of that, which is what A5's ownership move
  // bought: the shells come out of the scenario file and no longer wait on a
  // library. This is the arm the headless smoke run exercises - the window
  // opens, the wireframe draws, and the panels say why there are no numbers.
  const nse::app::StorageCask cask = nse::app::make_storage_cask(cask_path());
  CHECK(cask.loaded());
  CHECK(cask.error.empty());
  CHECK(cask.cells.size() == cask.scenario.shells.size());
  CHECK_FALSE(cask.cells.empty());
}

TEST_CASE("app core: an unreadable scenario is a message, not a throw",
          "[app][cask]")
{
  const nse::app::StorageCask cask = nse::app::make_storage_cask(
      std::filesystem::path(NSE_EXAMPLES_DIR) / "no-such-file.nse");

  CHECK_FALSE(cask.loaded());
  CHECK_FALSE(cask.error.empty());
  // Nothing parsed, so there is nothing to draw either - and that is the one
  // state the panels have to handle rather than the one they crash in.
  CHECK(cask.cells.empty());
}
