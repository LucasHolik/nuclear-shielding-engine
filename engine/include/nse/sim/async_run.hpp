#pragma once

// AsyncRun (Phase 9 G2-D12): a run on a thread of its own, so the caller keeps
// its own. That caller is a GUI first of all - G5's Run button - but nothing
// here knows that: this is engine-side and std-only (G2-D5), no ImGui, no
// callback the engine invented, nothing a headless test cannot drive. It is
// the whole of the engine/GUI boundary for a LIVE run; progress comes back
// through RunOptions::observer exactly as it does for a synchronous one.
//
// IT OWNS ITS CANCEL FLAG, AND A CALLER-SUPPLIED ONE IS REFUSED
// (std::invalid_argument on `RunOptions::cancel`). Two cancel sources behind
// one request_cancel() is a lie about who can stop the run: the caller would
// have a flag the class does not watch and a method the flag does not reach,
// and the failure - a Stop button that works only sometimes - would look like
// a threading bug rather than a wiring one. Accepted-and-refused beats
// ignored, which is the call this project has now made several times.
//
// THE DESTRUCTOR CANCELS AND JOINS, and it never throws and never detaches. A
// detached worker would outlive this object and go on writing through the
// RunSetup and the tallies it holds - a use-after-free rather than a wrong
// number, which is why the destruction-while-running case is one of the ones
// the sanitiser leg runs.
//
// WHAT IT DOES NOT DO. It does not own the RunSetup (held by reference, and
// non-movable anyway), it does not own the observer, and it does not queue:
// one run at a time, and a finished one must be collected with wait() before
// another may start. Anything richer belongs to whoever is orchestrating runs,
// not to the thing that runs one.

#include "nse/sim/run_options.hpp"
#include "nse/sim/simulation.hpp"

#include <atomic>
#include <cstdint>
#include <exception>
#include <thread>

namespace nse::sim
{

class RunSetup;

class AsyncRun
{
public:
  AsyncRun() = default;
  ~AsyncRun();

  // Non-copyable and non-movable: the worker thread captures `this`.
  AsyncRun(const AsyncRun &) = delete;
  AsyncRun &operator=(const AsyncRun &) = delete;
  AsyncRun(AsyncRun &&) = delete;
  AsyncRun &operator=(AsyncRun &&) = delete;

  // Start `n_histories` over `setup` on a new thread.
  //
  // `setup` is held BY REFERENCE and must outlive the run, as must
  // `opts.observer` if there is one. `opts.cancel`, `opts.live`, and
  // `opts.abort` must all be null - AsyncRun supplies its own. Throws
  // std::logic_error if a run is in flight OR if a finished run has not been
  // collected: a result that nobody waited for is not something to overwrite
  // silently.
  void start(RunSetup &setup, std::uint64_t n_histories, RunOptions opts);

  // Ask the run in flight to stop. Polled before each chunk claim (G2-D8), so
  // the run ends on a chunk boundary and its result is the left fold of a
  // prefix - a real result, not a torn one. Safe to call from any thread and
  // safe to call twice; a call with no run in flight does nothing. It does NOT
  // carry over: start() clears the flag, because a cancel belongs to the run
  // it was asked of.
  void request_cancel();

  // Ask the run in flight to abort cooperatively at the next history boundary
  // instead of waiting for the current chunk to finish. Sets both abort and
  // cancel flags so incomplete chunks discard their partials without merging.
  // Safe to call from any thread; does not carry over past start().
  void request_abort() noexcept;

  // Non-blocking snapshot of intra-chunk progress and worker activity. Safe to
  // call concurrently from any thread while running or idle.
  LiveProgress live_progress() const noexcept;

  // True between start() and the worker finishing. It goes false BEFORE the
  // thread is joined, so a caller that polls it still has to call wait().
  bool running() const { return running_.load(std::memory_order_acquire); }

  // Join the worker and hand back what it produced. Rethrows whatever the run
  // threw (G2-D9), in which case there is no result and the master tallies
  // hold however many chunks had merged. Throws std::logic_error if there is
  // nothing to wait for - no run has been started, or one has already been
  // collected. After it returns, this object is idle and may be start()ed
  // again.
  RunResult wait();

private:
  std::thread thread_;
  std::atomic<bool> cancel_{false};
  std::atomic<bool> abort_{false};
  LiveCounters live_;
  std::atomic<bool> running_{false};
  RunResult result_;
  std::exception_ptr error_;
};

} // namespace nse::sim
