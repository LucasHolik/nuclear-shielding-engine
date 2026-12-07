#pragma once

// HeatmapPanel (Phase 9 G6f-D5, S12/S13): the slice a user reads, beside the
// slice a user sees.
//
// THE PANEL FORMATS AND CALLS; THE STATE IS DERIVED IN THE CORE (G5-D2). Every
// number below is a field of `nse::app::HeatmapView`, built by `heatmap_view()`
// from the run's state, its invariants, the frame, the standing request and
// this panel's own display controls. The colour table, the scale, the plane's
// geometry, the cell grid and the pick are G6e's and are consumed as they
// stand: a second colour table or a second plane rule would be the defect, not
// the feature.
//
// THE VIEW IS DERIVED ONCE, BEFORE `Begin`, AND SHARED (F-D5). The Tracks panel
// builds its view model AFTER `Begin` and is skipped whenever its tab is not
// selected, which is right there - main builds the track picture from the
// payload and the panel owns only the fade. The heatmap is not that shape: the
// quad's positions are `HeatmapView::cells`, its scalars are
// `HeatmapView::samples`, and the legend, the range and the selection table
// beside them are fields of the SAME value. A derivation behind a `Begin` would
// blank the picture whenever the user selected another tab, and two derivations
// - one in main, one here - would let the legend and the picture disagree by a
// frame, which is the one drift E-D3 and E-D4 exist to prevent. So `draw()`
// derives unconditionally at its top, RETAINS the result, and main reads it
// afterwards for the buffers and for the pick.
//
// AND THIS IS WHERE THE DISPLAY CEILING IS FINALLY ASKED FOR (F-R1).
// `kDisplayVoxelCeiling` has existed and been measured since G6c with no caller
// outside the tests, so the running app still published whole planes. The
// request is made here, through the controller's NAMED call, and it is made
// IDEMPOTENTLY - the panel asks whenever the standing request is not the
// ceiling - so it is self-correcting rather than a one-shot nothing re-asserts.

#include "edit_model.hpp"
#include "heatmap_view.hpp"

namespace nse::app
{

class RunController;

class HeatmapPanel
{
public:
  // Non-const controller: the plane controls and the display budget go through
  // its NAMED request calls, which answer a live run through the publisher and
  // a finished one through `poll()`'s refresh (C-D1, C-D2, D-D7). A panel never
  // touches the publisher, the tallies or `setup()`.
  bool draw(EditModel &model, RunController &controller,
            bool *p_open = nullptr);

  // WHAT MAIN READS AFTER `ui.draw()`: the picture's own data, and the two
  // controls that are uniforms rather than buffer contents (F-D3).
  const HeatmapView &view() const { return view_; }
  const HeatmapDisplay &display() const { return display_; }

private:
  HeatmapView view_;
  HeatmapDisplay display_;
  NumberBoxes boxes_;
};

} // namespace nse::app
