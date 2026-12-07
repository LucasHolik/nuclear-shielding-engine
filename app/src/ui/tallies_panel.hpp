#pragma once

// TalliesPanel: what the run MEASURES, and what that will cost (Phase 9 G5d
// A11).
//
// THE SPEC HALF OF THE HEATMAP AND TRACKS PANELS D9 NAMES, which is the split
// G5-D10 draws: G5 owns every SPEC and every NUMBER, G6 owns every PICTURE. So
// a mesh's extent, resolution, mode and cap are edited here and the heatmap
// that draws it is G6's; the recorder's three caps are edited here and the
// track polylines are G6's.
//
// AND THE RESOLUTION BOX IS WHY G3-O3 MATTERS. `max_accumulators` becomes a
// COMPATIBILITY CONSTANT the moment this ships: changing the default changes
// what committed scenarios mean. G3's close-out re-checked the 2M figure
// against M13's measurements and let it stand; A10 recorded that re-check as
// done, and this panel is the thing it was waiting for.
//
// THE SLICE BOX IS A REQUEST, NOT A RE-SLICE (G5d-D8). It says which plane the
// next callback should fill and which plane an export writes - and after a run
// ends there are no more callbacks, so it moves the export and the LABEL while
// the picture stays the one it was filled at. The panel says so rather than
// pretending the picture moved.

#include "edit_model.hpp"

namespace nse::app
{

class RunController;

class TalliesPanel
{
public:
  // Non-const controller: the slice INDEX box calls `request_mesh_slice`, which
  // is also what records that the user has CHOSEN a plane, so no later
  // recompile overrides it with the middle one - and the AXIS combo calls
  // `request_mesh_axis`, which deliberately records nothing, because turning
  // the mesh a different way up is not picking a plane in it (the second review
  // pass; both went through the first call, so choosing an axis spent the
  // default). What that call DOES do, since the third pass, is re-resolve an
  // unchosen plane for the axis now being looked at - otherwise the index left
  // over from the old axis is one the new one may not have, which the label
  // shows and the export writes as a file with no rows.
  // Returns whether the BODY ran (G5-D8's coverage counter).
  bool draw(EditModel &model, RunController &controller,
            bool *p_open = nullptr);

private:
  NumberBoxes boxes_;
};

} // namespace nse::app
