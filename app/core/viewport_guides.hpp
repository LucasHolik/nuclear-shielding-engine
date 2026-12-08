#pragma once

// Lightweight 3D viewport guide builders (selected voxel, source marker, mesh
// bounding box, and XYZ axes triad) in GUI-free nse_app_core (D-012).

#include "camera.hpp"
#include "run_snapshot.hpp"

#include "nse/sim/scenario.hpp"

#include <array>
#include <vector>

namespace nse::app
{

struct ViewportGuideLine
{
  std::array<float, 3> a{};
  std::array<float, 3> b{};
  std::array<float, 4> color{};
};

struct ViewportGuides
{
  std::vector<ViewportGuideLine> lines;
  bool has_selected_voxel = false;
  bool has_source = false;
  bool has_mesh_bounds = false;
  bool has_axes_triad = false;
};

// Build normalised render-space guide line segments via `map`, dropping
// unrepresentable or non-finite parts cleanly.
ViewportGuides build_viewport_guides(const sim::Scenario &working,
                                     bool working_preview,
                                     const RunInvariants *invariants,
                                     const RunSnapshot *frame,
                                     const RenderMapping &map);

} // namespace nse::app
