#pragma once

// PhysicsPanel: the physics and variance-reduction switches (Phase 9 G5d A11,
// D13).
//
// IT EXPOSES THE SWITCHES THAT ALREADY EXIST, with the defaults the plan
// already decided: kerma is the default coupling and neutron transport is off
// in the cask preset, both toggleable. Nothing here invents a mode.
//
// THE PHASE 7 ELECTRON SET IS A NAMED PRESET AND NOT A DEFAULT (D13), which is
// the Phase 7 close-out's own answer to "should the recommended set flip on by
// default": the ENGINE defaults stay as they are, so every committed regression
// keeps its meaning, and the recommended production set becomes a button. The
// button's ACTION is a core function with a case that asserts it field by
// field; what is here is the button.
//
// TWO CUTS AND A STEP CAP ADMIT +INF, and each has a switch rather than a typed
// "inf": `read_double` refuses a non-finite everywhere, because no scenario
// file can carry one in any OTHER field, and the three that can are exactly the
// three the format lists. A checkbox is also the honest control - "restricted"
// is a mode, and the number only means something inside it.

#include "edit_model.hpp"

namespace nse::app
{

class PhysicsPanel
{
public:
  // Returns whether the BODY ran (G5-D8's coverage counter).
  bool draw(EditModel &model, bool *p_open = nullptr);

private:
  NumberBoxes boxes_;
};

} // namespace nse::app
