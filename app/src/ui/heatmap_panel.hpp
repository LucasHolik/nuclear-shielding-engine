#pragma once

// HeatmapPanel: mesh tally setup, mesh-slice view controls, colour legend,
// selected-voxel readout/spectrum, and display cost. Derives `view_` and
// asserts the display voxel ceiling unconditionally before `Begin()` so the 3D
// viewport stays current even when this tab is not active.

#include "edit_model.hpp"
#include "heatmap_view.hpp"
#include "ui/edit_widgets.hpp"
#include "ui/theme.hpp"

namespace nse::app
{

class RunController;

class HeatmapPanel
{
public:
  // Returns whether the docked window body ran this frame.
  bool draw(EditModel &model, RunController &controller,
            const UiFonts &fonts = {}, bool *p_open = nullptr,
            bool *run_requested = nullptr);

  bool has_input_errors(const EditModel &model);

  const HeatmapView &view() const { return view_; }
  HeatmapDisplay &display() { return display_; }
  const HeatmapDisplay &display() const { return display_; }

private:
  HeatmapView view_;
  HeatmapDisplay display_;
  NumberBoxes boxes_;
  EdgeGeneratorState mesh_edges_gen_;
  bool spectrum_log_x_ = true;
  bool spectrum_log_y_ = true;
};

} // namespace nse::app
