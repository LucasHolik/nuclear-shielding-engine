#pragma once

// G6a: spatial data copied before the worker starts. Panels inspect these
// values, never the compiled CSG arrays. Preview needs no nuclear data.
#include "storage_cask.hpp"

#include "nse/core/vec3.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace nse::sim
{
class RunSetup;
}

namespace nse::app
{

struct SceneBounds
{
  bool available = false;
  core::Vec3 lo{}, hi{}; // cm
};

struct SceneCylinder
{
  double radius = 0.0;
  double half_height = 0.0;
  std::array<float, 3> color{};
  bool operator==(const SceneCylinder &) const = default;
};

struct SceneGeometry
{
  std::vector<StorageCask::Cell> shells;
  SceneBounds bounds;
  // Empty on invalid/unrepresentable geometry, so an old picture is cleared.
  std::vector<SceneCylinder> cylinders;
  std::string message;
};

struct CompiledCellView
{
  std::string label;
  std::string material;
  double volume_cm3 = 0.0;
  SceneBounds bounds;
  std::size_t unique_surfaces = 0;
  // One line per postfix token, with surface parameters expanded in place.
  // Linear storage, even when a surface occurs several times in an expression.
  std::vector<std::string> expression;
};

struct RunScene
{
  std::uint64_t id = 0; // controller-local generation, never reused after reset
  std::string name;
  SceneGeometry geometry;
  SceneBounds mesh_bounds;
  std::size_t mesh_nx = 0, mesh_ny = 0, mesh_nz = 0;
  std::size_t unique_surfaces = 0;
  std::size_t materials = 0;
  std::vector<CompiledCellView> cells;
};

SceneGeometry preview_scene(const sim::Scenario &scenario);
RunScene read_run_scene(const sim::RunSetup &setup, std::uint64_t id);

struct SceneSelection
{
  const SceneGeometry *geometry = nullptr;
  std::uint64_t run_id = 0; // zero for a working preview
  bool overlays_allowed = false;
};

// Run geometry is the default even before the first result callback. A
// preview explicitly suppresses overlays rather than moving their coordinates.
SceneSelection select_scene(const RunScene *run, const SceneGeometry &preview,
                            bool working_preview);

} // namespace nse::app
