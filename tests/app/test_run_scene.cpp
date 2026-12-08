#include "app_run_fixture.hpp"
#include "edit_model.hpp"
#include "file_model.hpp"
#include "run_scene.hpp"

#include "nse/tally/mesh_tally.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cmath>
#include <limits>

using namespace nse::app;
using namespace nse_test_app;

namespace
{
void same_point(const nse::core::Vec3 &a, const nse::core::Vec3 &b)
{
  CHECK(a.x == b.x);
  CHECK(a.y == b.y);
  CHECK(a.z == b.z);
}

void configure(RunController &controller)
{
  controller.parameters().threads = 2;
  controller.parameters().chunk = 1;
}
} // namespace

TEST_CASE("run scene copies compiled cells, bounds and a translated mesh",
          "[app][scene]")
{
  auto scenario = cask_scenario(1);
  auto &mesh = scenario.tallies.mesh;
  mesh.enabled = true;
  mesh.lo_cm = {-3, 2, -7};
  mesh.hi_cm = {5, 8, 11};
  mesh.nx = 2;
  mesh.ny = 3;
  mesh.nz = 4;
  const auto setup = compile_cask(scenario);
  const RunScene scene = read_run_scene(*setup, 42);
  CHECK(scene.id == 42);
  CHECK(scene.name == scenario.name);
  CHECK(scene.unique_surfaces == setup->geometry().num_surfaces());
  CHECK(scene.materials == setup->material_count());
  REQUIRE(scene.cells.size() == setup->geometry().cells.size());
  REQUIRE(scene.geometry.shells.size() == scenario.shells.size());
  REQUIRE(scene.geometry.cylinders.size() == scenario.shells.size());
  REQUIRE(scene.geometry.bounds.available);
  const auto &outer = scenario.shells.back();
  same_point(
      scene.geometry.bounds.lo,
      {-outer.outer_radius_cm, -outer.outer_radius_cm, -outer.half_height_cm});
  same_point(
      scene.geometry.bounds.hi,
      {outer.outer_radius_cm, outer.outer_radius_cm, outer.half_height_cm});
  for(std::size_t i = 0; i < scene.cells.size(); ++i)
  {
    const auto &cell = scene.cells[i];
    const auto &compiled = setup->geometry().cells[i];
    CHECK(cell.label == scenario.shells[i].label);
    CHECK(cell.material == setup->cell_material(i).name());
    CHECK(cell.volume_cm3 == setup->cell_volumes()[i]);
    CHECK(cell.unique_surfaces ==
          compiled.surface_end - compiled.surface_begin);
    same_point(cell.bounds.lo, compiled.aabb_min);
    same_point(cell.bounds.hi, compiled.aabb_max);
    CHECK(scene.geometry.shells[i].outer_radius_cm ==
          scenario.shells[i].outer_radius_cm);
    CHECK(scene.geometry.cylinders[i].radius ==
          static_cast<float>(scenario.shells[i].outer_radius_cm));
    CHECK(cell.expression.size() == compiled.token_end - compiled.token_begin);
  }
  REQUIRE(scene.mesh_bounds.available);
  same_point(scene.mesh_bounds.lo, setup->tallies().mesh()->grid().lo());
  same_point(scene.mesh_bounds.hi, setup->tallies().mesh()->grid().hi());
  CHECK(scene.mesh_nx == 2);
  CHECK(scene.mesh_ny == 3);
  CHECK(scene.mesh_nz == 4);
}

TEST_CASE("run scene expands compiled postfix senses and subtraction in order",
          "[app][scene]")
{
  auto scenario = new_scenario();
  scenario.shells[0].outer_radius_cm = 2;
  scenario.shells[0].half_height_cm = 3;
  add_shell(scenario);
  const auto setup = compile_cask(scenario);
  const auto scene = read_run_scene(*setup, 1);
  const std::vector<std::string> inner{
      "surface 0: infinite cylinder along z, centre (0, 0, 0) cm, radius 2 cm, "
      "negative side (f < 0)",
      "surface 1: plane z = -3 cm, positive side (f >= 0)",
      "AND (combine the last two results)",
      "surface 2: plane z = 3 cm, negative side (f < 0)",
      "AND (combine the last two results)"};
  REQUIRE(scene.cells.size() == 2);
  CHECK(scene.cells[0].expression == inner);
  const auto &outer = scene.cells[1].expression;
  REQUIRE(outer.size() == 12);
  CHECK(std::vector<std::string>(outer.begin() + 5, outer.begin() + 10) ==
        inner);
  CHECK(outer[10] == "NOT (invert the last result)");
  CHECK(outer[11] == "AND (combine the last two results)");
  CHECK_FALSE(scene.mesh_bounds.available);
  CHECK(scene.mesh_nx == 0);
}

TEST_CASE(
    "scene preview refuses invalid graphics and clears the entire picture",
    "[app][scene]")
{
  auto scenario = cask_scenario(1);
  const auto good = preview_scene(scenario);
  REQUIRE(good.message.empty());
  REQUIRE_FALSE(good.cylinders.empty());
  for(double bad : {0.0, -1.0, std::numeric_limits<double>::infinity(),
                    std::numeric_limits<double>::quiet_NaN(),
                    std::numeric_limits<double>::max(),
                    std::numeric_limits<double>::denorm_min()})
  {
    for(bool radius : {false, true})
    {
      auto invalid = scenario;
      if(radius)
        invalid.shells.back().outer_radius_cm = bad;
      else
        invalid.shells.back().half_height_cm = bad;
      const auto refused = preview_scene(invalid);
      CHECK_FALSE(refused.message.empty());
      CHECK(refused.cylinders.empty());
      CHECK_FALSE(refused.bounds.available);
      CHECK(refused.shells.size() == scenario.shells.size());
    }
  }
  scenario.shells[1].outer_radius_cm = scenario.shells[0].outer_radius_cm;
  CHECK_FALSE(preview_scene(scenario).message.empty());
  scenario.shells.clear();
  CHECK(preview_scene(scenario).cylinders.empty());
  CHECK_FALSE(preview_scene(scenario).bounds.available);
}

TEST_CASE("run scene survives pending edits and shares the snapshot identity",
          "[app][scene][threads]")
{
  RunController controller(repo_data_handle());
  configure(controller);
  auto scenario = cask_scenario(2);
  const auto preview = preview_scene(scenario);
  CHECK(controller.scene_selection(preview).geometry == &preview);
  CHECK_FALSE(controller.scene_selection(preview).overlays_allowed);
  REQUIRE(controller.start(scenario));
  REQUIRE(wait_compiling(controller));
  REQUIRE(controller.run_scene() != nullptr); // available after compile poll
  const auto id = controller.run_scene()->id;
  REQUIRE(id != 0);
  scenario.shells.back().outer_radius_cm += 10;
  scenario.shells.back().label = "pending shell";
  const auto edited = preview_scene(scenario);
  auto selected = controller.scene_selection(edited);
  CHECK(selected.run_id == id);
  CHECK(selected.geometry == &controller.run_scene()->geometry);
  CHECK(selected.geometry->shells.back().name != "pending shell");
  CHECK(selected.overlays_allowed);
  controller.show_working_preview(true);
  selected = controller.scene_selection(edited);
  CHECK(selected.geometry == &edited);
  CHECK(selected.run_id == 0);
  CHECK_FALSE(selected.overlays_allowed);
  REQUIRE(drain(controller));
  REQUIRE(controller.frame() != nullptr);
  CHECK(controller.frame()->run_id == id);
  CHECK(controller.invariants()->scene.id == id);
  controller.show_working_preview(false);
  CHECK(controller.scene_selection(edited).run_id == id);
  REQUIRE(controller.start(scenario));
  REQUIRE(wait_compiling(controller));
  CHECK_FALSE(controller.working_preview());
  CHECK(controller.run_scene()->id > id);
  CHECK(controller.run_scene()->geometry.shells.back().name == "pending shell");
  REQUIRE(drain(controller));
  CHECK(controller.frame()->run_id == controller.run_scene()->id);
}

TEST_CASE("Apply keeps the old scene until collection then selects the new run",
          "[app][scene][threads]")
{
  RunController controller(repo_data_handle());
  configure(controller);
  auto scenario = cask_scenario(1'000'000);
  REQUIRE(controller.start(scenario));
  REQUIRE(wait_compiling(controller));
  REQUIRE(controller.state() == RunState::running);
  REQUIRE(controller.run_scene() != nullptr);
  const auto id = controller.run_scene()->id;
  scenario.histories = 2;
  scenario.shells.back().label = "applied";
  controller.show_working_preview(true);
  controller.request_apply(scenario);
  REQUIRE(controller.apply_pending());
  CHECK(controller.run_scene()->id == id);
  REQUIRE(drain(controller));
  CHECK_FALSE(controller.working_preview());
  CHECK(controller.run_scene()->id > id);
  CHECK(controller.run_scene()->cells.back().label == "applied");
  CHECK(controller.frame()->run_id == controller.run_scene()->id);
}

TEST_CASE(
    "New and Open discard scene identity immediately including while stopping",
    "[app][scene][threads]")
{
  const bool open = GENERATE(false, true);
  const bool finish = GENERATE(false, true);
  auto scenario = cask_scenario(finish ? 2 : 1'000'000);
  EditModel model(repo_data_handle(), scenario);
  RunController controller(repo_data_handle());
  configure(controller);
  FileModel files;
  REQUIRE(controller.start(scenario));
  REQUIRE(wait_compiling(controller));
  if(!finish)
    REQUIRE(controller.state() == RunState::running);
  const auto id = controller.run_scene()->id;
  if(finish)
    REQUIRE(drain(controller));
  controller.show_working_preview(true);
  if(open)
    REQUIRE(files.open(std::filesystem::path(NSE_EXAMPLES_DIR) / "cask.nse",
                       model, controller));
  else
    files.create(model, controller);
  CHECK(controller.run_scene() == nullptr);
  CHECK_FALSE(controller.working_preview());
  const auto preview = preview_scene(model.scenario());
  CHECK(controller.scene_selection(preview).geometry == &preview);
  CHECK_FALSE(controller.scene_selection(preview).overlays_allowed);
  REQUIRE(drain(controller));
  CHECK(controller.frame() == nullptr);
  CHECK(controller.invariants() == nullptr);
  scenario.histories = 2;
  REQUIRE(controller.start(scenario));
  REQUIRE(wait_compiling(controller));
  CHECK(controller.run_scene()->id > id);
  REQUIRE(drain(controller));
  const auto replacement_id = controller.run_scene()->id;
  CHECK_FALSE(
      files.open(std::filesystem::path(NSE_EXAMPLES_DIR) / "missing-scene.nse",
                 model, controller));
  CHECK(controller.run_scene()->id == replacement_id);
}

TEST_CASE("failed compile drops scene and no-data preview remains usable",
          "[app][scene][threads]")
{
  auto scenario = cask_scenario(2);
  RunController controller(repo_data_handle());
  configure(controller);
  REQUIRE(controller.start(scenario));
  REQUIRE(drain(controller));
  controller.show_working_preview(true);
  auto invalid = scenario;
  invalid.shells[0].outer_radius_cm = -1;
  CHECK_FALSE(controller.start(invalid));
  CHECK(controller.state() == RunState::failed);
  CHECK(controller.run_scene() == nullptr);
  CHECK(controller.frame() == nullptr);
  CHECK_FALSE(controller.working_preview());
  const auto empty_data = std::make_shared<const nse::data::DataSet>(
      std::filesystem::path(NSE_TEST_WORK_DIR) / "missing-scene-data");
  RunController missing(empty_data);
  CHECK_FALSE(missing.start(scenario));
  CHECK(missing.run_scene() == nullptr);
  const auto preview = preview_scene(scenario);
  REQUIRE_FALSE(preview.cylinders.empty());
  CHECK(missing.scene_selection(preview).geometry == &preview);
  CHECK_FALSE(missing.scene_selection(preview).overlays_allowed);
}
