#pragma once

// Where a run is, and its name - the one enum several view models need and the
// only thing they needed `run_controller.hpp` for.
//
// WHY IT IS ITS OWN HEADER (Phase 9 G6e, taking the housekeeping the G6d review
// recorded and deliberately left). `track_view.hpp` included the controller for
// this enum alone, and `scene_view.hpp` includes `track_view.hpp` - so the
// RENDERER transitively saw the controller's whole interface for six
// enumerators. That was a header-dependency smell rather than an interface one
// while there was one such consumer; G6e adds a second (`heatmap_view`), which
// is the point at which a smell doubles instead of being fixed. A header with
// no dependencies of its own costs one file and is included by the controller
// itself, so nothing that already reads `run_controller.hpp` changes.

namespace nse::app
{

// Where a run is. The three that are not obvious:
//   * `compiling` is a transient the state machine passes through inside
//     RunController::start() - it is what answers "what does a second Run mean"
//     (G5-D5), and a panel sees it only if it looks from another thread, which
//     nothing does;
//   * `cancelling` is Stop pressed and the run not yet over - a real interval,
//     bounded by the chunk in flight, and the reason a panel says "stopping"
//     rather than "stopped";
//   * `failed` is any of G5-D4's failures, with `RunController::message()`
//     saying which.
enum class RunState
{
  idle,
  compiling,
  running,
  cancelling,
  finished,
  failed
};

// The state's name, for a panel to draw and for the headless exit line to
// print (A6). Here rather than in a panel because a panel may format and may
// not derive (G5-D2), and because the smoke run has no panels at all.
const char *run_state_name(RunState state);

} // namespace nse::app
