#pragma once

// TalliesPanel: per-cell tallies (energy deposition and photon/neutron/electron
// flux and dose) with inline validation and aligned form inputs.

#include "edit_model.hpp"
#include "ui/edit_widgets.hpp"
#include "ui/theme.hpp"

namespace nse::app
{

class TalliesPanel
{
public:
  // Returns whether the docked window body ran this frame.
  bool draw(EditModel &model, const UiFonts &fonts = {},
            bool *p_open = nullptr);

  bool has_input_errors(const EditModel &model);

private:
  NumberBoxes boxes_;
  EdgeGeneratorState photon_gen_;
  EdgeGeneratorState neutron_gen_;
  EdgeGeneratorState electron_gen_;
};

} // namespace nse::app
