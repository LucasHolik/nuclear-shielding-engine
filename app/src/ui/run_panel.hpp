#pragma once

// RunPanel: run diagnostics (phase stepper, dual-layer simulated/merged
// progress, live elapsed/rate/ETA, memory budget bar) and non-toolbar run
// parameters (seed, chunk).

#include "edit_model.hpp"
#include "ui/theme.hpp"

namespace nse::app
{

class RunController;

class RunPanel
{
public:
  // Returns whether the docked window body ran this frame.
  bool draw(EditModel &model, RunController &controller,
            const UiFonts &fonts = {}, bool *p_open = nullptr);

private:
  NumberBoxes boxes_;
};

} // namespace nse::app
