#pragma once

// TracksPanel: recorded particle-track status, display budget, visibility/fade
// presentation controls, and track inspection table.

#include "edit_model.hpp"
#include "track_view.hpp"
#include "ui/theme.hpp"

namespace nse::app
{

class RunController;

class TracksPanel
{
public:
  // Returns whether the docked window body ran this frame.
  bool draw(EditModel &model, RunController &controller,
            const UiFonts &fonts = {}, bool *p_open = nullptr);

  TrackDisplay &display() { return display_; }
  const TrackDisplay &display() const { return display_; }

private:
  NumberBoxes boxes_;
  TrackDisplay display_;
};

} // namespace nse::app
