#pragma once

// SnapshotPublisher (Phase 9 G5-D3): the one object in this stage that two
// threads touch, and therefore the one that has to be right.
//
// It implements `sim::RunObserver`. The worker calls `on_progress` from inside
// the engine's merge critical section; the UI thread calls `take` at frame
// start and owns what it gets for that frame. Nothing else crosses, in either
// direction, except the two REQUESTS the UI writes as atomics.
//
// THE ENGINE'S CONTRACT IS HONOURED EXACTLY (run_options.hpp says it at the
// callback): nothing is stored past the call, nothing is written through the
// pointers, and it never calls back into the run. What it does with the window
// is bounded on purpose, because the window is the merge lock and what happens
// in it is paid for by every worker waiting to fold (G5-O3):
//   * PER CALL: the progress, the per-cell spectra and their moments (~210
//     accumulators on the cask - this is not the expensive one), the dose
//     figures, and the mesh reduced to the ONE SLICE the UI asked for;
//   * ONCE: the track vertices. The recorder's set is complete and unchanging
//     from the first callback after chunk `(min(max_histories, n_histories) -
//     1) / chunk` merged (G4-D15), so the sizes and counters are read every
//     call and the vertices are taken at that callback - not per call, which
//     is the exact cost G4-O4 warns about, and not at the end, which would
//     leave the picture blank for the whole run. THE ONE THING THAT TAKES THEM
//     AGAIN is the UI moving its track BUDGET: the set stops changing, but
//     what the UI asked to SEE of it does not, and a budget answered once and
//     ignored thereafter would be a request in name only. One re-copy, only
//     when the number actually moved.
//
// THREE BUFFERS, NOT TWO, and the third one is the caller's. A publisher that
// swapped two buffers under a mutex would hand the worker the very buffer the
// UI is drawing from the moment the UI kept a reference across the swap. So
// `take` is an EXCHANGE: the UI hands back the buffer it owned last frame and
// gets the newest one, and no buffer is ever owned by two threads at once.
//
// THE COPIED TRACK SET IS SHARED, for the same reason: a snapshot holds a
// `shared_ptr<const TracksSnapshot>`, so publishing it into either buffer
// costs a reference count and the vertices are copied exactly once. That count
// is not an argument, it is a number this class reports (`track_copies()`) and
// a case asserts.
//
// WHAT IT DOES NOT DO. It does not own the run, it does not start or stop one,
// and it does not know what a RunSetup is beyond the invariants it was handed
// (SRP). The controller that owns the run is A4's, and the panels are A5's.

#include "run_snapshot.hpp"

#include "nse/sim/run_options.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>

namespace nse::app
{

class SnapshotPublisher final : public sim::RunObserver
{
public:
  // `invariants` is read from the compiled run BEFORE the run starts
  // (read_invariants), which is the whole of G5-O3's "read once, not per
  // callback".
  explicit SnapshotPublisher(RunInvariants invariants);

  // --- the worker's side ----------------------------------------------------

  // Called from inside the merge critical section, by whichever worker holds
  // the lock, never concurrently with itself. It does not throw: a throwing
  // observer is a RUN failure (G2-D9), and every read below is either
  // total or guarded.
  void on_progress(const sim::RunProgress &progress,
                   const transport::Tallies &tallies,
                   const transport::Instrumentation &instruments) override;

  // --- the UI thread's side -------------------------------------------------

  // Exchange `frame` for the newest published snapshot. Returns false and
  // leaves `frame` alone when nothing has been published since the last call,
  // which is what a panel draws as "the frame you already have".
  //
  // `frame` may be null on the first call; it comes back holding a snapshot.
  bool take(std::unique_ptr<RunSnapshot> &frame);

  // What the next callback will answer, AS ONE VALUE (Phase 9 C-D1). Every
  // field is ANSWERED rather than obeyed: an index the mesh does not have comes
  // back as an unavailable slice carrying the plane count, a budget larger than
  // the track set comes back as the whole set, and a voxel this plane does not
  // contain comes back unselected.
  //
  // ONE LOCK, NOT FIVE ATOMICS. The axis, the index and the track budget were
  // three relaxed atomics until G6c, and the axis and index could be read HALF
  // CHANGED for one callback - which answered with a valid slice of the wrong
  // plane, a thing a panel already handles. A display budget and a VOXEL
  // SELECTION cannot join that: a voxel read against the other plane's axis is
  // a voxel belonging to neither, which is exactly the combination G6-D3 says
  // the UI must never be able to see. The window is a struct copy, so the lock
  // is held for a copy and never across a fill, a mesh walk, a track copy or
  // any GL work - and it is a DIFFERENT lock from the publish mutex, so a frame
  // still never waits on a fill and a merge still never waits on a frame. The
  // two are never nested.
  //
  // AND THERE ARE NO PER-FIELD SETTERS BESIDE THEM (Phase 9 D-D7). G6c left
  // `request_mesh_slice` and `request_track_budget` standing as setters only
  // the cases called, and G6d retires them: C-D1 says the request travels as
  // ONE VALUE, and a second way of saying it that only tests use is still a
  // second way of saying it - the drift G6c spent a review pass removing one
  // seam over. Nothing about the behaviour changed with them.
  void set_request(const SnapshotRequest &request);
  SnapshotRequest request() const;
  //
  // A MOVED BUDGET COSTS ONE RE-COPY, and only when it moved. The track set is
  // taken once and then held, so honouring a new budget means taking it again;
  // that is the price of the control being a control, it is bounded by how
  // often a hand moves a slider, and an unchanged budget after the freeze
  // still costs nothing - which is what keeps the ordinary run at exactly one
  // copy (`track_copies()`).
  //
  // AND IT IS THE NEXT CALLBACK, WHICH A FINISHED RUN HAS NONE OF: a budget
  // set after the last callback changes nothing here, and `RunController::poll`
  // is what answers it off the collected run instead (C-D2).

  const RunInvariants &invariants() const { return invariants_; }

  // --- for cases, not for panels --------------------------------------------

  // How many times the track VERTICES have been copied out of the recorder.
  // The copy-once rule is a claim about cost, so it is counted rather than
  // inferred: `== 1` for a recording run that completed.
  std::size_t track_copies() const
  {
    return track_copies_.load(std::memory_order_relaxed);
  }
  // How many callbacks arrived. FOR CASES ONLY: no panel may derive anything
  // from this, or treat two callbacks as a time base - the cadence is not
  // deterministic (G2-O7) and `progress.seconds` is the clock.
  std::uint64_t callbacks() const
  {
    return callbacks_.load(std::memory_order_relaxed);
  }

private:
  RunInvariants invariants_;

  // Touched only by the observer, whose calls the engine serialises against
  // each other with the merge lock - which is what makes plain members here
  // correct rather than lucky. The mutex below covers only the exchange.
  std::unique_ptr<RunSnapshot> scratch_;
  // THE FILL'S SCRATCH AND ITS READ COUNTERS, observer-side for the same
  // reason: a mode-B mesh slice needs a spectrum buffer, and one owned here is
  // one allocation for the run rather than one per voxel per callback (C-D5).
  MeshFillWorkspace work_;
  std::shared_ptr<const TracksSnapshot> tracks_;
  // Has the FROZEN set been taken? Once it has, the same picture is never
  // copied again: the recorder's set is complete and unchanging from that
  // callback on, so a second copy of it would be the per-call cost G4-O4 warns
  // about, arriving late.
  bool frozen_ = false;
  // The budget the standing copy was taken AT, which is what makes "the same
  // picture" a comparison rather than an assumption: a request that did not
  // move costs nothing, and one that did is answered by re-taking the set.
  // Observer-side, like the two above.
  std::size_t copied_budget_ = 0;

  mutable std::mutex mu_;
  std::unique_ptr<RunSnapshot> published_;
  bool have_new_ = false;

  // THE ONLY THING THAT TRAVELS FROM THE UI, behind its own small mutex and
  // never the publish one (C-D1). Copied once at the top of `on_progress`, so
  // the callback works from a value that cannot change under it.
  mutable std::mutex request_mu_;
  SnapshotRequest request_;

  std::atomic<std::size_t> track_copies_;
  std::atomic<std::uint64_t> callbacks_;
};

} // namespace nse::app
