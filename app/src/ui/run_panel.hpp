#pragma once

// RunPanel: the Run button, and the button is all it is (Phase 9 G5-D2).
//
// Every number this panel draws comes out of `nse::app::RunController` - the
// state's name, the fraction, the rate, the ETA, the elapsed time, the message
// a failure left - and every one of those is a function in `nse_app_core` with
// a case in `tests/app/`. What is left here is layout: four input boxes, two
// buttons, a bar and some text.
//
// THE REVIEW TEST, since "thin" is not a criterion: `draw()` contains no
// arithmetic on engine data beyond formatting for display, and no branch on run
// state that the controller does not already expose as a named query. A number
// a reviewer cannot trace to a case in tests/app/ is a finding, not a style
// note.

namespace nse::app
{

class RunController;

class RunPanel
{
public:
  // Non-const: the four parameter boxes write to the controller's parameters
  // and the two buttons call start() / request_stop(). Neither can throw -
  // that is what the controller is for (G5-D4).
  // Returns whether the BODY ran (see G5-D8's coverage counter: a docked
  // window that is not the selected tab has Begin return false and never runs
  // its body).
  bool draw(RunController &controller);
};

} // namespace nse::app
