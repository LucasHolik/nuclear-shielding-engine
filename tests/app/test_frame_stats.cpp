// The frame-time accumulator (Phase 9 G5f-D2).
//
// Four cases, one per shape the arithmetic can be wrong in: nothing recorded,
// one frame, fewer frames than the window, and more - where the window has to
// FORGET the oldest and the whole-pass mean has to remember them. The exit
// line in main() prints these three figures and nothing else, so this is the
// whole of what a reviewer has to trace a printed frame time to (G5-D2).

#include "frame_stats.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>

using Catch::Approx;
using nse::app::FrameStats;

TEST_CASE("frame stats: nothing recorded is zeros, not a division",
          "[app][frames]")
{
  const FrameStats stats;
  CHECK(stats.count() == 0);
  CHECK(stats.mean_seconds() == 0.0);
  CHECK(stats.max_seconds() == 0.0);
  CHECK(stats.last_window_mean_seconds() == 0.0);
  CHECK(stats.last_window_count() == 0);
}

TEST_CASE("frame stats: one frame is its own mean, max and window",
          "[app][frames]")
{
  FrameStats stats;
  stats.add(0.0167);
  CHECK(stats.count() == 1);
  CHECK(stats.mean_seconds() == Approx(0.0167));
  CHECK(stats.max_seconds() == Approx(0.0167));
  CHECK(stats.last_window_mean_seconds() == Approx(0.0167));
  CHECK(stats.last_window_count() == 1);
}

TEST_CASE("frame stats: fewer frames than the window share one mean",
          "[app][frames]")
{
  // 1, 2, ..., 10 ms: mean 5.5 ms, max 10 ms, and the window IS the whole
  // run while it is shorter than kWindow.
  FrameStats stats;
  for(std::size_t i = 1; i <= 10; ++i)
    stats.add(static_cast<double>(i) * 1e-3);
  REQUIRE(stats.count() == 10);
  CHECK(stats.mean_seconds() == Approx(5.5e-3));
  CHECK(stats.max_seconds() == Approx(10e-3));
  CHECK(stats.last_window_count() == 10);
  CHECK(stats.last_window_mean_seconds() == Approx(stats.mean_seconds()));
}

TEST_CASE("frame stats: more frames than the window, and the window forgets",
          "[app][frames]")
{
  // kWindow slow frames, then kWindow + 50 fast ones. The whole-pass mean
  // remembers the slow ones and the max is one of them; the window holds only
  // the last kWindow, every one of them fast - so the two means differ, which
  // is the entire reason the exit line prints both (G5f-D2: a pass that starts
  // a run mid-way reports the steady state as well as the whole).
  FrameStats stats;
  constexpr double kSlow = 40e-3;
  constexpr double kFast = 4e-3;
  for(std::size_t i = 0; i < FrameStats::kWindow; ++i)
    stats.add(kSlow);
  for(std::size_t i = 0; i < FrameStats::kWindow + 50; ++i)
    stats.add(kFast);

  const std::size_t total = 2 * FrameStats::kWindow + 50;
  REQUIRE(stats.count() == total);
  CHECK(stats.max_seconds() == Approx(kSlow));
  CHECK(stats.mean_seconds() ==
        Approx((kSlow * static_cast<double>(FrameStats::kWindow) +
                kFast * static_cast<double>(FrameStats::kWindow + 50)) /
               static_cast<double>(total)));
  CHECK(stats.last_window_count() == FrameStats::kWindow);
  CHECK(stats.last_window_mean_seconds() == Approx(kFast));

  // And a window that has wrapped PART WAY still averages exactly its last
  // kWindow: add 30 slow frames and the window mean is (30 slow + 70 fast) /
  // 100, whichever ring slots they landed in.
  for(std::size_t i = 0; i < 30; ++i)
    stats.add(kSlow);
  CHECK(stats.last_window_count() == FrameStats::kWindow);
  CHECK(stats.last_window_mean_seconds() ==
        Approx((30.0 * kSlow + 70.0 * kFast) /
               static_cast<double>(FrameStats::kWindow)));
}
