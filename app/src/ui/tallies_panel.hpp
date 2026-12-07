#pragma once

// TalliesPanel: per-cell tallies, mesh tally specification, and track recorder
// caps with inline validation and aligned form inputs.

#include "edit_model.hpp"
#include "ui/theme.hpp"

namespace nse::app
{

class RunController;

class TalliesPanel
{
public:
  // Returns whether the docked window body ran this frame.
  bool draw(EditModel &model, RunController &controller,
            const UiFonts &fonts = {}, bool *p_open = nullptr);

private:
  NumberBoxes boxes_;
};

} // namespace nse::app
