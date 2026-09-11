#pragma once

// FrameStats (Phase 9 G5f-D2): the frame time as a number a reviewer can trace
// to a case.
//
// WHAT IT IS FOR. The scripted pass (`nse_app --frames N`) is the only thing in
// this project that runs the frame loop unattended, and until G5f it reported
// nothing about how long a frame took - the Stats panel draws a figure a user
// can read by eye during an interactive run, which is not reproducible, is in
// no log, and is the one inline computation in app/src that predates G5-D2.
// The frame loop hands every frame's duration to one of these and the exit
// report prints one line from it, so every hosted smoke leaves the number in
// its log.
//
// WHY IT IS IN THE CORE AND NOT IN main(). G5-D2's review test does not stop at
// the panels: a number a reviewer cannot trace to a case is a finding wherever
// it is printed. A mean, a max and a windowed mean are three chances to be off
// by one, and tests/app/test_frame_stats.cpp is where each is pinned - empty,
// one frame, and a window shorter than and longer than the last-N span.
//
// WHY THREE FIGURES. The mean over the WHOLE pass is dragged by the frames
// before a run starts and by the first frame's layout; the max says whether any
// single frame stalled; and the mean over the LAST hundred is the steady state
// a pass that starts a run mid-way settles into, which is the figure G5-O3
// asks about (the UI thread's cost of a live run).
//
// WHAT THE NUMBER MEANS is stated at the exit line and in docs/edge_cases.txt
// rather than here: under xvfb the absolute figure is the software
// rasteriser's, and the measurement G5f-D2 defines is the DIFFERENCE between
// two passes on one machine, with and without `--autorun`.

#include <array>
#include <cstddef>

namespace nse::app
{

class FrameStats
{
public:
  // The span the windowed mean is over. A hundred frames is a few seconds at
  // any rate a GUI runs at, and half the smoke's budget - long enough to
  // average out a frame, short enough to be the run's steady state rather than
  // the whole pass.
  static constexpr std::size_t kWindow = 100;

  // Record one frame's duration, in seconds. Negative or non-finite values are
  // the caller's bug and are recorded as given: this class measures, and a
  // clock that ran backwards is a thing the report should show, not hide.
  void add(double seconds);

  // How many frames have been recorded.
  std::size_t count() const { return count_; }

  // Mean over every frame recorded. 0 when nothing has been.
  double mean_seconds() const;
  // The longest single frame. 0 when nothing has been recorded.
  double max_seconds() const { return max_; }
  // Mean over the last min(count, kWindow) frames. 0 when nothing has been
  // recorded; equal to `mean_seconds()` while fewer than kWindow frames have.
  double last_window_mean_seconds() const;
  // How many frames the windowed mean is over: min(count, kWindow).
  std::size_t last_window_count() const;

private:
  std::size_t count_ = 0;
  double sum_ = 0.0;
  double max_ = 0.0;
  // The last kWindow durations, as a ring: `next_` is where the next one goes.
  std::array<double, kWindow> ring_{};
  std::size_t next_ = 0;
};

} // namespace nse::app
