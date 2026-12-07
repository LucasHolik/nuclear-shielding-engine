#pragma once

// RunPanel: run diagnostics (phase stepper, dual-layer simulated/merged
// progress, live elapsed/rate/ETA, memory budget bar) and all run settings
// (histories, threads, seed, chunk).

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
            const UiFonts &fonts = {}, bool *open_settings_requested = nullptr,
            bool *p_open = nullptr);

  bool has_input_errors(const EditModel &model);

private:
  NumberBoxes boxes_;
};

} // namespace nse::app
