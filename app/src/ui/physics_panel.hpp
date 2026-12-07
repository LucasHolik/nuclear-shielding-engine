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
            bool *p_open = nullptr, bool *focus_geometry_requested = nullptr);

  bool has_input_errors(const EditModel &model);

private:
  NumberBoxes boxes_;
};

} // namespace nse::app
