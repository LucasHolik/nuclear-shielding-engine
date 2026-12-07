#pragma once

// How a run is DRIVEN (Phase 9 G2-D6 - G2-D8): the knobs a caller sets, the
// progress a caller watches, and the one interface a GUI implements to watch
// it. Std-only and engine-side, like everything else the GUI boundary is made
// of - no ImGui, no threads in the type, nothing an offline test cannot build.
//
// THE KNOB THAT CHANGES THE ANSWER AND THE ONE THAT DOES NOT. `chunk` selects
// the SUMMATION ORDER: the reduction is a left fold of per-chunk partials in
// ascending chunk index (G2-D3), so the last ulps of every error bar are a
// function of it. `threads` is not: execution order is free and merge order is
// fixed, so the same (seed, N, chunk) gives bit-identical moments at one
// thread and at sixty-four (V-P9a). Neither touches the physics - identical
// per-history scores drawn from identical substreams, added up in a stated
// order.

#include <atomic>
#include <cstdint>

namespace nse::transport
{
struct Tallies;
struct Instrumentation;
} // namespace nse::transport

namespace nse::sim
{

// What a run has done so far, as seen at a merge.
//
// THE CADENCE IS NOT DETERMINISTIC AND NOTHING SHOULD TRY TO MAKE IT ONE
// (G2-O7): how many callbacks a run makes, and what each carries, depends on
// timing - the throttle below is a wall-clock one. Only the FINAL callback is
// pinned: it is made once the run is over and EVERY one of its numbers equals
// the RunResult's - `seconds` is the result's wall clock rather than a later
// reading of the same clock, and `cancelled` is the result's STOPPED-SHORT
// sense rather than the mid-run one below. What IS guaranteed of the stream:
// `histories_done` and `chunks_done` never decrease, and both count MERGED
// chunks only, never in-flight ones. That is fine for a progress bar and wrong
// for anything trying to reconstruct a run from its callbacks.
struct RunProgress
{
  std::uint64_t histories_done = 0;      // merged into the master so far
  std::uint64_t histories_requested = 0; // the run's N
  std::uint64_t chunks_done = 0;         // merged, not claimed
  std::uint64_t chunks_total = 0;
  double seconds = 0.0; // wall clock since the run started
  // A cancel has been seen and claiming has stopped - which is NOT quite
  // RunResult::cancelled, and the difference matters only on the final call,
  // where this field carries the result's meaning instead (see above): a
  // cancel raised after the last chunk was already claimed stops no history,
  // so the run is complete and the result is not "cancelled".
  bool cancelled = false;
};

// The progress callback (G2-D5, refined at G2-D7).
//
// CALLED FROM INSIDE THE MERGE CRITICAL SECTION, by whichever worker holds the
// lock - never concurrently with a merge and never concurrently with itself,
// which is what lets an implementation read the tallies here without locking
// of its own. The contract, and all of it matters:
//   * the tallies are valid FOR THE CALL'S DURATION ONLY. They are the run's
//     master tallies - the caller's own objects - mid-fold; do not store the
//     reference, and do not read them after returning;
//   * read-only in fact if not in type. `transport::Tallies` is a struct of
//     non-const pointers because that is what the loops score through; writing
//     through them here corrupts the run;
//   * must not call back into the run (it holds the merge lock);
//   * MAY throw, and a throwing observer is a RUN failure (G2-D9's rules) -
//     the alternative is swallowing an exception while holding the merge lock.
//     Cancel by raising the cancel flag, not by throwing.
// The second parameter is `transport::Tallies` rather than the `TallySet` D5
// first wrote, for G2-D4's reason: a Simulation has no TallySet to hand over.
// A GUI is not worse off - those pointers ARE its TallySet's objects, so it
// reads them through the same typed accessors.
//
// THE THIRD PARAMETER IS THE RUN'S INSTRUMENTS (Phase 9 G4-D15), and it is the
// SAME LOCK AND THE SAME WINDOW, so it is the clauses above again rather than a
// second contract - the two below that repeat them, plus the one the recorder
// brings and the tallies do not:
//   * the recorder is valid FOR THE CALL'S DURATION ONLY. It is the run's
//     master recorder mid-fold - the caller's own object; do not store the
//     pointer and do not read it after returning;
//   * read-only in fact if not in type, for `transport::Tallies`' reason: the
//     struct holds a non-const pointer because that is what the loops write
//     through, and writing through it here corrupts the run;
//   * SNAPSHOT WHAT YOU NEED, DO NOT COPY THE TRACK SET PER CALL (G4-O4). The
//     window is the merge critical section, so the cost of what an observer
//     does here is paid by every worker waiting to fold: a GUI that copied
//     twenty thousand vertices at every callback would turn a progress read
//     into a serialisation point. Read sizes and counters; take the vertices
//     once, when the picture is complete.
// `tracks` is null on every run that wired no recorder, which is most of them,
// and an implementation must handle that rather than assume a recording run.
//
// WHAT IT BUYS, and it is the reason this went in the base interface rather
// than beside it: the recorder's track set is COMPLETE AND UNCHANGING from the
// first callback after the last recording chunk merged - `(min(max_histories,
// n_histories) - 1) / chunk` - because recording is gated on the history index
// and chunks merge in ascending order. The `min` is not pedantry: a run shorter
// than its own history gate records to its last chunk, and there the property
// arrives with the final callback rather than before it. That is the property a
// live track panel rests on, and it is only assertable through this parameter.
class RunObserver
{
public:
  virtual ~RunObserver() = default;
  virtual void on_progress(const RunProgress &progress,
                           const transport::Tallies &tallies,
                           const transport::Instrumentation &instruments) = 0;
};

// Plain value snapshot of intra-chunk progress and worker state, read from
// LiveCounters::snapshot() without taking the merge lock.
struct LiveProgress
{
  std::uint64_t histories_simulated = 0;
  std::uint64_t histories_merged = 0;
  std::uint64_t histories_requested = 0;
  std::uint64_t chunks_claimed = 0;
  std::uint64_t chunks_merged = 0;
  std::uint64_t chunks_total = 0;
  unsigned active_workers = 0;
};

// Non-copyable atomic counters owned by the caller or AsyncRun, updated from
// worker threads and polled concurrently by a UI thread. `histories_merged`
// and `chunks_merged` pair release/acquire with drain() so snapshot() observes
// simulated >= merged and claimed >= merged even under thread preemption.
struct LiveCounters
{
  LiveCounters() = default;
  LiveCounters(const LiveCounters &) = delete;
  LiveCounters &operator=(const LiveCounters &) = delete;
  LiveCounters(LiveCounters &&) = delete;
  LiveCounters &operator=(LiveCounters &&) = delete;

  std::atomic<std::uint64_t> histories_simulated{0};
  std::atomic<std::uint64_t> histories_merged{0};
  std::atomic<std::uint64_t> chunks_claimed{0};
  std::atomic<std::uint64_t> chunks_merged{0};
  std::atomic<std::uint64_t> chunks_total{0};
  std::atomic<std::uint64_t> histories_requested{0};
  std::atomic<unsigned> active_workers{0};

  LiveProgress snapshot() const noexcept
  {
    LiveProgress p;
    // Acquire the merged counts BEFORE reading simulated/claimed so every
    // history and chunk folded into the master is visible in the totals.
    p.histories_merged = histories_merged.load(std::memory_order_acquire);
    p.histories_simulated = histories_simulated.load(std::memory_order_relaxed);
    p.histories_requested = histories_requested.load(std::memory_order_relaxed);
    p.chunks_merged = chunks_merged.load(std::memory_order_acquire);
    p.chunks_claimed = chunks_claimed.load(std::memory_order_relaxed);
    p.chunks_total = chunks_total.load(std::memory_order_relaxed);
    p.active_workers = active_workers.load(std::memory_order_relaxed);
    return p;
  }
};

struct RunOptions
{
  // Histories per chunk - the unit of work AND the summation order (G2-D3).
  // Zero is std::invalid_argument rather than a silent "one chunk": a caller
  // that computed a chunk size and got zero has a bug, and the answer it
  // would get is a different arithmetic from every other run.
  //
  // 1024 IS A COMPATIBILITY CONSTANT, not a tuning knob with a reasonable
  // starting value. A scenario file carries no chunk size and every committed
  // expectation in the suite runs at this default, so changing it would move
  // the last ulps of every error bar in the project at once - a third
  // project-wide shift after G2a's accumulator and G2b's grouping, arriving in
  // a commit that would look like tuning. Change it only deliberately, and
  // measure the cask smoke before and after, the way those two were.
  std::uint64_t chunk = 1024;

  // Worker count INCLUDING the calling thread, so 1 spawns nothing and yet
  // takes no separate code path (G2-D6) - a special-cased sequential path
  // would be a second implementation of the reduction, and the first
  // divergence between them would look exactly like a physics bug. 0 means
  // hardware_concurrency() (floored at 1). Workers are capped at the chunk
  // count: a worker with no chunk to claim is a thread created to do nothing.
  unsigned threads = 1;

  // Polled BEFORE EACH CLAIM, never inside a chunk (G2-D8). Because claims
  // ascend from one counter the claimed set is always a prefix, so a cancelled
  // run's master is the left fold of a prefix and is bit-identical to an
  // uncancelled run of exactly the history count it reports. Exactly which
  // prefix a cancel lands on is a race above one thread, and is not supposed
  // to be otherwise. The flag is the caller's and must outlive the run.
  const std::atomic<bool> *cancel = nullptr;

  // Optional; the caller's, and must outlive the run.
  RunObserver *observer = nullptr;

  // Minimum wall-clock spacing between observer calls. The final callback
  // ignores it. Zero calls the observer at every drain, which is what a test
  // that wants a deterministic cadence at one thread asks for - above one
  // thread the cadence is a race whatever this is set to (G2-O7).
  double observer_interval_seconds = 0.25;

  // Optional live intra-chunk counters; null means zero overhead for callers
  // that only observe merged chunks. The object must outlive the run.
  LiveCounters *live = nullptr;

  // Optional cooperative fast-abort flag, distinct from `cancel`. Polled
  // before each claim and at the top of each history iteration inside a chunk;
  // when raised, workers discard incomplete chunk partials without merging and
  // exit promptly. The flag is the caller's and must outlive the run.
  const std::atomic<bool> *abort = nullptr;
};

} // namespace nse::sim
