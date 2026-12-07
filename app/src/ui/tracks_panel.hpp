#pragma once

// TracksPanel (Phase 9 G6d-D6): what the recorded tracks look like, and what
// the picture is a part of.
//
// THE PANEL FORMATS AND CALLS; THE STATE IS DERIVED IN THE CORE (G5-D2). Every
// number below is a field of `nse::app::TracksView`, built by `tracks_view()`
// from the run's state, its invariants, the frame and the standing request, and
// every one of them has a case in tests/app/. What is left here is a table, a
// legend, three controls and some text.
//
// THE REVIEW TEST, unchanged from the Run panel's: `draw()` contains no
// arithmetic on run data and no branch on run state the core does not already
// expose as a named value. A number a reviewer cannot trace to a case is a
// finding, not a style note.

#include "edit_model.hpp"
#include "track_view.hpp"

namespace nse::app
{

class RunController;

class TracksPanel
{
public:
  // Non-const controller: the budget box goes through
  // `RunController::request_track_budget`, which answers a live run through the
  // publisher and a finished one through `poll()`'s refresh (C-D1, C-D2). A
  // panel never touches the publisher, the recorder or `setup()`.
  bool draw(EditModel &model, RunController &controller,
            bool *p_open = nullptr);

  // THE DISPLAY STATE THE FRAME LOOP READS. Fade is presentation only: main
  // advances its clock and hands the renderer the three uniforms it resolves
  // to, and neither touches the segment buffer (D-D4).
  TrackDisplay &display() { return display_; }
  const TrackDisplay &display() const { return display_; }

private:
  NumberBoxes boxes_;
  TrackDisplay display_;
};

} // namespace nse::app
