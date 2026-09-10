#pragma once

// GeometryPanel: the shell stack, and since G5d it is EDITABLE (Phase 9 A11,
// D11).
//
// WHAT IT EDITS: the nested cylinders the scenario describes - a label, a
// material, an outer radius, a half height and an importance per shell, plus
// add / remove / move. The scenario's own name lives here too, because this is
// the panel a user opens to say what the thing they are building IS.
//
// WHAT IT DOES NOT: derive. Every number it draws comes off the model or off a
// core function with a case in `tests/app/`, every box goes through G5d-D3's
// reader, and the three edits with a rule in them - add, remove and move -
// are functions in `nse_app_core` rather than code in this file (G5-D2, and
// G5-O2's warning that the widget-to-field mapping is the thing a review should
// look hardest at).
//
// THE ENGINE COUNTS ARE THE CONTROLLER'S, as they have been since G5b: there is
// ONE compiled run in the app and it owns it, so before the first Run this says
// so rather than compiling a second one to have something to print.

#include "edit_model.hpp"
#include "storage_cask.hpp"

#include <vector>

namespace nse::app
{

class RunController;

class GeometryPanel
{
public:
  // `cells` are the DERIVED cells - colours and resolved material names -
  // re-derived by the frame loop when the model's shells move (G5d-D9), so the
  // table and the wireframe are always of the same scenario.
  //
  // IT TOOK A `const StorageCask &` UNTIL G5e, for one member - the load's
  // error message - and that message is the file model's now (G5e-D2), drawn
  // by the Files panel beside the path it failed on. A parameter retired
  // rather than one added.
  //
  // Returns whether the BODY ran - ImGui skips a docked window that is not
  // the selected tab, and the coverage counter (G5-D8) counts bodies rather
  // than calls for exactly that reason.
  bool draw(EditModel &model, const std::vector<StorageCask::Cell> &cells,
            const RunController &controller);

private:
  NumberBoxes boxes_;
};

} // namespace nse::app
