#pragma once

// PhysicsPanel: photon, neutron, electron transport switches and variance
// reduction parameters with inline validation.

#include "edit_model.hpp"
#include "ui/theme.hpp"

namespace nse::app
{

class PhysicsPanel
{
public:
  // Returns whether the docked window body ran this frame.
  bool draw(EditModel &model, const UiFonts &fonts = {},
            bool *p_open = nullptr);

private:
  NumberBoxes boxes_;
};

} // namespace nse::app
