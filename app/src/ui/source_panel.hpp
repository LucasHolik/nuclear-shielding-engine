#pragma once

// SourcePanel: particle source configuration with inline validation and aligned
// form inputs.

#include "edit_model.hpp"
#include "ui/theme.hpp"

namespace nse::app
{

class SourcePanel
{
public:
  // Returns whether the docked window body ran this frame.
  bool draw(EditModel &model, const UiFonts &fonts = {},
            bool *p_open = nullptr);

private:
  NumberBoxes boxes_;
};

} // namespace nse::app
