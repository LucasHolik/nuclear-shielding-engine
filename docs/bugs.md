# Known bugs

Open and fixed bugs (`B-001` onwards).

Pre-existing deferred work and known technical debt remain in [docs/future_work.md](future_work.md). Accepted behavioural limitations live in [docs/edge_cases.md](edge_cases.md).

## Open

(None currently recorded.)

## Fixed

- **B-001**: GUI `Stop` let active runs finish when every chunk had already been claimed (for example `examples/cask.nse` with `2,000` histories, `chunk = 1024`, and `threads = 0` claiming both chunks at `t = 0`). `RunController::request_stop()` previously called `AsyncRun::request_cancel()`, which polls only before claiming a new chunk, so claimed chunks ran to completion while `RunPanel` displayed `"Stopping after current chunk..."`.
  - Severity: `high`
  - Where: `app/core/run_controller.cpp`, `app/core/live_run_view.hpp`, `app/src/ui/run_panel.cpp`, `app/src/ui/ui.cpp`
  - Fix: `RunController::request_stop()` now calls `AsyncRun::request_abort()` (`D-008`), stopping workers at the next history boundary while retaining every already-merged chunk as a `V-P9d` prefix-exact result, and updated the Stopped/Stopping UI status badges.
  - Regression test: `controller: request_stop halts a run even when all chunks are already claimed` in [tests/app/test_run_controller.cpp](../tests/app/test_run_controller.cpp).
- **B-002**: `Apply keeps the old scene until collection then selects the new run` (and its `!finish` sibling arm in `New and Open discard scene identity immediately including while stopping`) in `tests/app/test_run_scene.cpp` raced on fast Apple Silicon `engine-headless` runs. Starting the initial run with only `2` histories allowed both worker threads to complete before `RunController::poll()` reached `collect()` inside `wait_compiling()`, leaving `controller.busy() == false` so `request_apply()` took the immediate start path and `REQUIRE(controller.apply_pending())` failed.
  - Severity: `medium`
  - Where: `tests/app/test_run_scene.cpp`
  - Fix: Start the initial in-flight run with `1'000'000` histories (matching `tests/app/test_edit_model.cpp` and `tests/app/test_run_controller.cpp`), assert `REQUIRE(controller.state() == RunState::running)` after `wait_compiling(controller)`, and use `2` histories for the replacement/post-discard runs.
  - Regression test: `Apply keeps the old scene until collection then selects the new run` and `New and Open discard scene identity immediately including while stopping` in [tests/app/test_run_scene.cpp](../tests/app/test_run_scene.cpp) (verified across 50 consecutive iterations).
