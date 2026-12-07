#pragma once

// HeatmapPanel: mesh-slice view controls, colour legend, display cost, and
// selected-voxel readout/spectrum. Derives `view_` and asserts the display
// voxel ceiling unconditionally before `Begin()` so the 3D viewport stays
// current even when this tab is not active.

#include "edit_model.hpp"
#include "heatmap_view.hpp"
#include "ui/theme.hpp"

namespace nse::app
{

class RunController;

class HeatmapPanel
{
public:
  // Returns whether the docked window body ran this frame.
  bool draw(EditModel &model, RunController &controller,
            const UiFonts &fonts = {}, bool *p_open = nullptr);

  const HeatmapView &view() const { return view_; }
  HeatmapDisplay &display() { return display_; }
  const HeatmapDisplay &display() const { return display_; }

private:
  HeatmapView view_;
  HeatmapDisplay display_;
  NumberBoxes boxes_;
  bool spectrum_log_x_ = true;
  bool spectrum_log_y_ = true;
};

} // namespace nse::app
