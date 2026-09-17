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

  // WHAT RESET FRAMES, AND IT IS A PER-RUN CONSTANT (Phase 9 G6d-D5). B-D4 said
  // a later part widens the reset bounds "by passing the union with visible
  // track/slice bounds through the same bounds input", and read literally
  // against `ViewportState::resolve` - which treats ANY bounds change as a
  // presentation change, refits, cancels the drag in flight and drops the
  // user's pose - that would snatch the camera the moment the first tracks
  // arrived, again when a cancelled run re-copied the set, and again on every
  // budget change. So the union is built HERE, once, from what the compiled run
  // already knows: the shells and the mesh box. It is never a function of a
  // payload.
  //
  // A VERTEX OUTSIDE IT IS DRAWN AND SIMPLY IS NOT FRAMED BY RESET - a source
  // born in unclaimed space is the case that produces one - and that is a
  // documented limit in docs/edge_cases.txt rather than a surprise.
  SceneBounds framing;
};

// The union of two boxes, as `framing` above is built from. An unavailable
// input contributes nothing; two unavailable ones are unavailable. Here rather
// than inline so the rule has a case.
SceneBounds union_bounds(const SceneBounds &a, const SceneBounds &b);

SceneGeometry preview_scene(const sim::Scenario &scenario);
RunScene read_run_scene(const sim::RunSetup &setup, std::uint64_t id);

struct SceneSelection
{
  const SceneGeometry *geometry = nullptr;
  std::uint64_t run_id = 0; // zero for a working preview
  bool overlays_allowed = false;
  // What Reset frames for this selection: the run's per-run union above, or a
  // preview's own shell bounds. Carried BY VALUE so a frame holds no pointer
  // into a scene that a New or an Open can drop underneath it.
  SceneBounds framing;
};

// Run geometry is the default even before the first result callback. A
// preview explicitly suppresses overlays rather than moving their coordinates.
SceneSelection select_scene(const RunScene *run, const SceneGeometry &preview,
                            bool working_preview);

} // namespace nse::app
