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
