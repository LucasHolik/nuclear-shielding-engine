#pragma once

// The staircase, drawn by ONE function (Phase 9 G6f-D10).
//
// WHY IT MOVED OUT OF results_panel.cpp. `make_spectrum_series` already shares
// the staircase's arrays, the bin centres and the +inf error-bar rule between
// the Results panel's per-cell spectra and the Heatmap panel's selected voxel
// (G6e); the DRAWING of them was still private to one panel, over a
// `SpectrumView` - one species across every cell - with the y label
// "flux /cm^2/history" hard-coded. The heatmap's selected voxel is ONE
// `SpectrumSeries`, and what it is a spectrum OF is the mesh's own quantity,
// which may be a folded dose. Copying the plot would have been a second
// spelling of the one rule one seam over, which is the thing this app has now
// been written once to avoid four times.
//
// THE Y LABEL IS THE CALLER'S, and that is the whole of the split: what a
// spectrum is of is the TALLY's, and a shared drawing unit that named it would
// be inventing a unit for somebody else's numbers (E-D9).

#include "results_view.hpp"

namespace nse::app
{

// Begin a spectrum plot with the axes a spectrum is drawn under, filling the
// remaining space. False when ImPlot declined it, exactly as `BeginPlot` does -
// and then `end_spectrum_plot` must NOT be called.
//
// A LOG AXIS AND AN EMPTY BIN DO NOT MIX, which is why the two scales are
// switches rather than decisions: a flux spectrum spans decades and wants a log
// axis, and a bin no history reached is a real answer a log axis cannot place.
bool begin_spectrum_plot(const char *id, const char *y_label, bool log_x,
                         bool log_y, float min_height = 0.0f);

// One series inside a plot the caller has begun: the staircase over the edges
// the invariants carry, and the error bars at the bin centres.
void plot_spectrum_series(const char *label, const SpectrumSeries &series);

void end_spectrum_plot();

} // namespace nse::app
