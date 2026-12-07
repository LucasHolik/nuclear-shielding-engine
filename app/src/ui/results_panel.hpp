#pragma once

// ResultsPanel: the numbers a finished (or running) scenario produced, and the
// panel is only the drawing of them (Phase 9 G5-D2, G5c A8).
//
// EVERY NUMBER HERE COMES OUT OF `nse::app::results_view()`, which is a pure
// function in `nse_app_core` with a case in `tests/app/` comparing each field
// to the `nse::sim::report` writer that owns it. What is left in this file is
// tables, an ImPlot call and some text - and the export button, which calls
// one core function through the controller.
//
// THE REVIEW TEST, since "thin" is not a criterion: `draw()` contains no
// arithmetic on engine data beyond formatting for display, and no branch on
// run state that the view-model or the controller does not already expose as a
// named query. A number a reviewer cannot trace to a case in `tests/app/` is a
// finding, not a style note. The three "empty rather than zeros" states it
// draws - no run, a tally that is off, a value nothing measured - are FLAGS on
// the view-model, not tests this panel invents.
//
// A SPECTRUM IS A STAIRCASE, NOT A LINE THROUGH THE BIN CENTRES: a bin is a
// measurement over an interval, and a line between centres draws a slope
// nothing measured. The view-model hands over the edges and the values already
// arranged for that, so this file passes two pointers to ImPlot.
//
// AND A LOG AXIS AND A ZERO-FLUX BIN DO NOT MIX, which is why the y-axis scale
// is a switch here rather than a decision made once: an empty bin is a real
// answer that a log axis cannot draw. Whether the axis is log is the panel's;
// which bins are empty is the view-model's.

#include <array>
#include <string>

namespace nse::app
{

class RunController;

class ResultsPanel
{
public:
  // Non-const: the Export button calls `controller.export_results()`, which
  // refuses while a run is in flight (G5c-D6) and cannot throw (G5-D4).
  // Returns whether the BODY ran - a docked window that is not the selected
  // tab has `Begin` return false and never runs its body, which is what the
  // coverage counter counts.
  bool draw(RunController &controller, bool *p_open = nullptr);

private:
  int species_ = 0;   // which spectrum is shown; indexes kSpecies in the .cpp
  bool log_y_ = true; // a flux spectrum spans decades
  bool log_x_ = true; // ... and so does its energy axis
  // The export path, as a fixed buffer because that is what ImGui's InputText
  // takes. There is NO NATIVE FILE DIALOGUE anywhere in this app (G5-D7): it
  // would be a new dependency, and a native modal opened in the scripted
  // headless pass is a HANG rather than a failure.
  std::array<char, 512> export_dir_{};
  // What the last press did, drawn until the next one. It is the CORE's
  // message, not one composed here.
  std::string export_message_;
  bool export_ok_ = false;
};

} // namespace nse::app
