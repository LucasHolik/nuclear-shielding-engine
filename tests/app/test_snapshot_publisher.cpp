// SnapshotPublisher (Phase 9 G5a A3), driven by REAL THREADED RUNS.
//
// This is the stage's only race, so nothing here is a mock: every case starts
// an `AsyncRun` over the committed cask with several workers and a reader
// thread taking snapshots while the run folds, which is exactly the
// arrangement the app will be in. The cases carry `[threads]`, which is what
// puts them inside the sanitiser leg's TSan job - the only instrument in this
// project that can see a data race, and the whole reason the app's core is
// built in the app-OFF configuration the leg uses (G5-D1).
//
// What is pinned:
//   * a published snapshot is never TORN - every one a reader takes is
//     internally consistent, and its progress never goes backwards;
//   * the track vertices are copied EXACTLY ONCE, counted by a hook rather
//     than inferred from the design (G5-D3's copy-once rule, on G4-D15's
//     frozen-set formula);
//   * the final published snapshot agrees with the RunResult on the numbers
//     the stream actually pins - histories_done, seconds, and `cancelled` in
//     its stopped-short sense (G2-O7, run_options.hpp).
//
// THE ENERGY AUDIT IS NOT AMONG THEM, deliberately: mean_source_energy and its
// three siblings are the driver's, not any tally's, and no observer is ever
// handed them. They reach the app on the RunResult when the run ends, which is
// where A7 will read the energy-balance readout from. A case asserting "every
// number" would be asserting something the engine does not offer.

#include "snapshot_publisher.hpp"

#include "app_run_fixture.hpp"
#include "track_state.hpp"

#include "nse/sim/async_run.hpp"
#include "nse/transport/track_recorder.hpp"
#include "nse/transport/transport_loop.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using nse::app::read_invariants;
using nse::app::RunInvariants;
using nse::app::RunSnapshot;
using nse::app::SnapshotPublisher;
using nse::sim::AsyncRun;
using nse::sim::RunOptions;
using nse::sim::RunResult;
using nse::sim::RunSetup;
using nse::sim::Scenario;

namespace
{

// What a reader thread checks about every snapshot it is handed. A torn
// snapshot - one swapped out from under a fill - shows up here as a vector
// whose length disagrees with the shape beside it, or as progress that went
// backwards.
//
// Returns the first thing that is wrong, or "" when the snapshot holds
// together.
std::string inconsistency(const RunSnapshot &s, const RunInvariants &inv,
                          std::uint64_t previous_histories)
{
  if(s.progress.histories_done < previous_histories)
    return "histories_done went backwards";
  if(s.progress.histories_done > s.progress.histories_requested)
    return "histories_done past the run's N";
  if(s.progress.chunks_done > s.progress.chunks_total)
    return "chunks_done past the chunk count";
  const auto check = [](const nse::app::SpeciesSnapshot &sp,
                        const char *name) -> std::string {
    if(!sp.enabled)
      return sp.flux.empty() ? std::string()
                             : std::string(name) + ": off but carrying flux";
    if(sp.flux.size() != sp.cells * sp.bins)
      return std::string(name) + ": flux length disagrees with cells x bins";
    if(sp.relative_error.size() != sp.flux.size())
      return std::string(name) + ": error bars and fluxes differ in length";
    if(sp.dose_available && sp.dose.size() != sp.cells)
      return std::string(name) + ": dose column is not one per cell";
    return {};
  };
  if(const std::string bad = check(s.photon, "photon"); !bad.empty())
    return bad;
  if(const std::string bad = check(s.neutron, "neutron"); !bad.empty())
    return bad;
  if(s.mesh.available)
  {
    // AGAINST THE SHOWN EXTENTS, which are the FULL ones at the default no-cap
    // budget and fewer under a display budget (G6c C-D3). A torn snapshot shows
    // up here as a length that disagrees with the shape beside it, whichever of
    // the two shapes it is.
    if(s.mesh.value.size() != s.mesh.shown_rows * s.mesh.shown_cols)
      return "mesh slice length disagrees with its own extents";
    if(s.mesh.relative_error.size() != s.mesh.value.size())
      return "mesh error bars and values differ in length";
    if(s.mesh.row_index.size() != s.mesh.shown_rows ||
       s.mesh.col_index.size() != s.mesh.shown_cols)
      return "the sampled index sets disagree with the shown extents";
    if(s.mesh.shown_rows > s.mesh.rows || s.mesh.shown_cols > s.mesh.cols)
      return "a picture showing more than the plane it is a part of";
    if(s.mesh.index >= s.mesh.planes)
      return "an available slice is out of its own plane count";
  }
  if(inv.has_mesh && s.mesh.planes == 0)
    return "a meshed run published a slice with no planes";
  if(s.has_tracks())
  {
    const nse::app::TracksSnapshot &t = *s.tracks;
    if(t.tracks.size() > t.total_tracks)
      return "more tracks kept than the run recorded";
    std::size_t vertices = 0;
    for(const nse::app::TracksSnapshot::Track &track : t.tracks)
    {
      if(track.first_vertex + track.vertex_count > t.vertices.size())
        return "a track's vertex range is outside the vertex array";
      vertices += track.vertex_count;
    }
    if(vertices != t.vertices.size())
      return "the vertex array holds vertices no track claims";
  }
  return {};
}

// One threaded run with a reader thread on it, which is the app's arrangement
// with the panels taken off. `prepare` gets the scenario before it is
// compiled; `cancel_after` stops the run once that many histories have been
// seen by the reader (0: never).
struct DrivenRun
{
  std::unique_ptr<RunSetup> setup;
  std::unique_ptr<SnapshotPublisher> publisher;
  RunResult result;
  std::unique_ptr<RunSnapshot> last;
  std::size_t takes = 0;
  std::string failure; // the reader's first complaint, or empty
};

DrivenRun drive(const Scenario &scenario, unsigned threads, std::uint64_t chunk,
                std::uint64_t cancel_after = 0)
{
  DrivenRun run;
  run.setup = nse_test_app::compile_cask(scenario);
  run.publisher = std::make_unique<SnapshotPublisher>(
      read_invariants(*run.setup, scenario.histories, chunk));

  RunOptions opts;
  opts.threads = threads;
  opts.chunk = chunk;
  opts.observer = run.publisher.get();
  // Every drain, so the reader and the worker really do interleave: above one
  // thread the cadence is a race whatever this is set to (G2-O7), which is
  // the point.
  opts.observer_interval_seconds = 0.0;

  AsyncRun async;
  async.start(*run.setup, scenario.histories, opts);

  std::uint64_t seen = 0;
  while(async.running())
  {
    if(run.publisher->take(run.last))
    {
      ++run.takes;
      if(run.failure.empty())
        run.failure =
            inconsistency(*run.last, run.publisher->invariants(), seen);
      seen = run.last->progress.histories_done;
      if(cancel_after != 0 && seen >= cancel_after)
        async.request_cancel();
    }
    std::this_thread::yield();
  }
  run.result = async.wait();

  // The FINAL callback is made after the last merge, so it is published by the
  // time wait() returns - take it, and it is the one the assertions below are
  // about.
  if(run.publisher->take(run.last) && run.failure.empty())
    run.failure = inconsistency(*run.last, run.publisher->invariants(), seen);
  return run;
}

} // namespace

TEST_CASE("publisher: a threaded run publishes snapshots a reader can take",
          "[app][publisher][threads]")
{
  const unsigned threads = GENERATE(unsigned{2}, 4);
  Scenario scenario = nse_test_app::cask_scenario(96);
  const DrivenRun run = drive(scenario, threads, 8);

  INFO("reader complaint: " << run.failure);
  REQUIRE(run.failure.empty());
  REQUIRE(run.last != nullptr);
  // The reader saw something: a case that took no snapshot at all would assert
  // consistency over nothing, which is the vacuous half every guard in this
  // project is required to rule out.
  CHECK(run.publisher->callbacks() > 0);

  // THE LAST WORD IS THE RUN'S OWN (G2-O7). These three are what the stream
  // pins, and they are pinned by equality: `seconds` is the result's wall
  // clock rather than a later reading of the same clock, and `cancelled` is
  // the result's stopped-short sense rather than the mid-run one.
  CHECK(run.last->progress.histories_done == run.result.histories);
  CHECK(run.last->progress.seconds == run.result.seconds);
  CHECK(run.last->progress.cancelled == run.result.cancelled);
  CHECK(run.last->progress.histories_requested == scenario.histories);
  CHECK(run.last->progress.histories_done == scenario.histories);

  // And the numbers arrived: a snapshot of a finished cask run has a spectrum
  // in it.
  REQUIRE(run.last->neutron.enabled);
  CHECK(run.last->neutron.cells == run.setup->cell_volumes().size());
  CHECK(run.last->mesh.available);
}

TEST_CASE("publisher: the track vertices are copied exactly once",
          "[app][publisher][threads][tracks]")
{
  Scenario scenario = nse_test_app::cask_scenario(96);
  scenario.tracks.enabled = true;
  scenario.tracks.caps = nse::transport::TrackCaps{8, 256, 4096};
  // Small chunks, so the freeze chunk is reached well before the end and the
  // copy-once rule has somewhere to be wrong: with one chunk the question
  // would not arise.
  const DrivenRun run = drive(scenario, 4, 8);

  INFO("reader complaint: " << run.failure);
  REQUIRE(run.failure.empty());
  REQUIRE(run.last != nullptr);
  REQUIRE(run.last->has_tracks());

  // COUNTED, NOT INFERRED. The copy-once rule is a claim about what the merge
  // critical section costs (G4-O4), so the publisher counts its copies and
  // this is the assertion: one, however many callbacks arrived.
  CHECK(run.publisher->track_copies() == 1);
  CHECK(run.publisher->callbacks() >= 1);
  CHECK(run.last->tracks->complete);

  // The picture is the recorder's own, first-N in ascending history order.
  const nse::transport::TrackRecorder *recorder = run.setup->recorder();
  REQUIRE(recorder != nullptr);
  const nse::app::TracksSnapshot &tracks = *run.last->tracks;
  CHECK(tracks.total_tracks == recorder->tracks_recorded());
  CHECK(tracks.total_vertices == recorder->vertices().size());
  CHECK(tracks.tracks_dropped == recorder->tracks_dropped());
  CHECK(tracks.vertices_dropped == recorder->vertices_dropped());
  REQUIRE_FALSE(tracks.tracks.empty());
  for(std::size_t t = 0; t < tracks.tracks.size(); ++t)
    CHECK(tracks.tracks[t].history == recorder->tracks()[t].history);
  // Ascending history, which is the property that keeps the picture from
  // reshuffling itself as the run grows.
  for(std::size_t t = 1; t < tracks.tracks.size(); ++t)
    CHECK(tracks.tracks[t - 1].history <= tracks.tracks[t].history);
}

TEST_CASE("publisher: a track budget that moves is answered by the next "
          "callback",
          "[app][publisher][tracks]")
{
  // THE ONE CASE IN THIS FILE THAT IS NOT A THREADED RUN, and G2-O7 is the
  // reason: above one thread the callback cadence is a race, so a claim about
  // WHICH callback answers a request cannot be written against one. The
  // observer's three parameters are handed in by the case instead - a compiled
  // cask's own tallies, a recorder holding twelve synthetic tracks, and a
  // progress the case chooses - which puts the freeze moment and the budget
  // change exactly where they are asserted. No history is run, deliberately:
  // this is about which callback answers a request, not about numbers.
  Scenario scenario = nse_test_app::cask_scenario(8);
  scenario.tracks.enabled = true;
  scenario.tracks.caps = nse::transport::TrackCaps{8, 256, 4096};
  const std::unique_ptr<RunSetup> setup = nse_test_app::compile_cask(scenario);

  constexpr std::uint64_t kChunk = 4;
  SnapshotPublisher publisher(
      read_invariants(*setup, scenario.histories, kChunk));
  // (min(8, 8) - 1) / 4: the set is complete once chunk 1 has MERGED, so the
  // first callback that can copy is the one reporting chunks_done == 2.
  REQUIRE(publisher.invariants().track_freeze_chunk == 1);

  nse::transport::TrackRecorder recorder(
      nse::transport::TrackCaps{32, 64, 4096});
  constexpr std::size_t kTracks = 12;
  for(std::uint64_t h = 0; h < kTracks; ++h)
    nse_test::record_track(recorder, h, 3);
  const nse::transport::Instrumentation instruments{&recorder};

  const auto callback = [&](std::uint64_t chunks_done) {
    nse::sim::RunProgress progress;
    progress.histories_done = chunks_done * kChunk;
    progress.histories_requested = scenario.histories;
    progress.chunks_done = chunks_done;
    progress.chunks_total = 2;
    publisher.on_progress(progress, setup->tallies().view(), instruments);
  };

  std::unique_ptr<RunSnapshot> frame;
  // THE REQUEST TRAVELS AS ONE VALUE (C-D1), and since G6d-D7 that is the only
  // way to say it: the per-field setters this case used to call are retired,
  // because a second way of saying it that only tests use is still a second way
  // of saying it.
  nse::app::SnapshotRequest asked = publisher.request();
  asked.max_tracks = 3;
  publisher.set_request(asked);

  // Before the freeze chunk has merged, nothing is copied - the first half of
  // the copy-once rule, and the reason a panel draws "tracks arriving".
  callback(1);
  REQUIRE(publisher.take(frame));
  CHECK(publisher.track_copies() == 0);
  CHECK_FALSE(frame->has_tracks());

  // At the freeze it is copied once, at the budget standing then.
  callback(2);
  REQUIRE(publisher.take(frame));
  REQUIRE(publisher.track_copies() == 1);
  REQUIRE(frame->has_tracks());
  CHECK(frame->tracks->tracks.size() == 3);
  CHECK(frame->tracks->total_tracks == kTracks);
  CHECK(frame->tracks->complete);

  // A further callback with the budget UNCHANGED copies nothing again, which
  // is the cost rule the threaded case above pins from the other side.
  callback(2);
  REQUIRE(publisher.take(frame));
  CHECK(publisher.track_copies() == 1);
  CHECK(frame->tracks->tracks.size() == 3);

  // AND A BUDGET THAT MOVED IS ANSWERED. A frozen set is a reason not to copy
  // the same picture twice; it is not a reason to leave the slider inert.
  asked.max_tracks = 7;
  publisher.set_request(asked);
  callback(2);
  REQUIRE(publisher.take(frame));
  CHECK(publisher.track_copies() == 2);
  REQUIRE(frame->has_tracks());
  CHECK(frame->tracks->tracks.size() == 7);
  // ... with the totals still the run's own rather than the picture's.
  CHECK(frame->tracks->total_tracks == kTracks);
  CHECK(frame->tracks->total_vertices == recorder.vertices().size());
  CHECK(frame->tracks->complete);
}

TEST_CASE("publisher: a run with no recorder publishes no tracks",
          "[app][publisher][threads][tracks]")
{
  // The committed cask records nothing, so `instruments.tracks` is null on
  // every callback - which an observer must handle rather than assume a
  // recording run.
  const DrivenRun run = drive(nse_test_app::cask_scenario(48), 3, 8);
  REQUIRE(run.failure.empty());
  REQUIRE(run.last != nullptr);
  CHECK_FALSE(run.last->has_tracks());
  CHECK(run.publisher->track_copies() == 0);
}

TEST_CASE("publisher: a cancelled run's last snapshot is the result's",
          "[app][publisher][threads]")
{
  Scenario scenario = nse_test_app::cask_scenario(512);
  const DrivenRun run = drive(scenario, 4, 8, /*cancel_after=*/8);

  INFO("reader complaint: " << run.failure);
  REQUIRE(run.failure.empty());
  REQUIRE(run.last != nullptr);
  // A cancel lands on a chunk boundary, so the run is a real result over a
  // prefix - and whether it counts as "cancelled" is the RESULT's stopped-short
  // sense, which is what the final callback carries rather than the mid-run
  // "a cancel has been seen" (run_options.hpp says so at RunProgress).
  CHECK(run.last->progress.histories_done == run.result.histories);
  CHECK(run.last->progress.cancelled == run.result.cancelled);
  CHECK(run.last->progress.seconds == run.result.seconds);
  CHECK(run.result.histories <= scenario.histories);
}

TEST_CASE("publisher: the slice a panel asks for is the slice it gets",
          "[app][publisher][threads]")
{
  Scenario scenario = nse_test_app::cask_scenario(64);
  std::unique_ptr<RunSetup> setup = nse_test_app::compile_cask(scenario);
  SnapshotPublisher publisher(read_invariants(*setup, scenario.histories, 8));
  // Asked BEFORE the run, so every callback answers it. Every field is named,
  // which is what C-D1's "one value" buys and what
  // `-Wmissing-field-initializers` is right to insist on: a request half filled
  // in is a combination the UI never asked for.
  nse::app::SnapshotRequest whole;
  whole.mesh_axis = nse::sim::MeshAxis::x;
  whole.mesh_index = 5;
  whole.max_tracks = 3;
  publisher.set_request(whole);

  RunOptions opts;
  opts.threads = 3;
  opts.chunk = 8;
  opts.observer = &publisher;
  opts.observer_interval_seconds = 0.0;
  AsyncRun async;
  async.start(*setup, scenario.histories, opts);
  const RunResult result = async.wait();
  CHECK(result.histories == scenario.histories);

  std::unique_ptr<RunSnapshot> frame;
  REQUIRE(publisher.take(frame));
  REQUIRE(frame->mesh.available);
  CHECK(frame->mesh.axis == nse::sim::MeshAxis::x);
  CHECK(frame->mesh.index == 5);
  CHECK(frame->mesh.rows == publisher.invariants().mesh_ny);
  CHECK(frame->mesh.cols == publisher.invariants().mesh_nz);
  CHECK(frame->mesh.planes == publisher.invariants().mesh_nx);

  // A second take with nothing new published answers false and leaves the
  // caller's frame alone - which is what a panel draws as "the frame you
  // already have".
  const RunSnapshot *before = frame.get();
  CHECK_FALSE(publisher.take(frame));
  CHECK(frame.get() == before);
}

TEST_CASE("publisher: a request is never read as a combination nothing asked "
          "for",
          "[app][publisher][threads]")
{
  // THE DEFECT C-R1 NAMES, DRIVEN. The axis, the index and the track budget
  // were three relaxed atomics until G6c, so a callback landing between two
  // stores read the older axis with the newer index - which answered with a
  // valid slice of a plane nobody asked for, and which a panel could live with.
  // A display budget and a VOXEL cannot join that: a voxel read against the
  // other plane's axis belongs to neither plane, which is exactly what G6-D3
  // says the UI must never be able to see. The request travels as one value
  // under one small lock now, and this is the case that says so.
  //
  // TWO COHERENT REQUESTS AND NOTHING IN BETWEEN: a writer thread alternates
  // between them while a threaded run publishes, and every snapshot a reader
  // takes must be an answer to ONE of the two.
  Scenario scenario = nse_test_app::cask_scenario(256);
  scenario.tallies.mesh.nx = 4;
  scenario.tallies.mesh.ny = 8;
  scenario.tallies.mesh.nz = 16;
  const std::unique_ptr<RunSetup> setup = nse_test_app::compile_cask(scenario);
  SnapshotPublisher publisher(read_invariants(*setup, scenario.histories, 4));

  nse::app::SnapshotRequest a;
  a.mesh_axis = nse::sim::MeshAxis::x;
  a.mesh_index = 3;
  a.max_display_voxels = 12;
  a.voxel = nse::app::MeshVoxelSelection{true, 7, 15};
  nse::app::SnapshotRequest b;
  b.mesh_axis = nse::sim::MeshAxis::z;
  b.mesh_index = 9;
  b.max_display_voxels = 6;
  b.voxel = nse::app::MeshVoxelSelection{true, 3, 7};
  publisher.set_request(a);

  RunOptions opts;
  opts.threads = 3;
  opts.chunk = 4;
  opts.observer = &publisher;
  opts.observer_interval_seconds = 0.0;
  AsyncRun async;
  async.start(*setup, scenario.histories, opts);

  std::atomic<bool> stop{false};
  std::thread writer([&] {
    for(std::size_t i = 0; !stop.load(std::memory_order_relaxed); ++i)
    {
      publisher.set_request(i % 2 == 0 ? a : b);
      std::this_thread::yield();
    }
  });

  std::string complaint;
  std::unique_ptr<RunSnapshot> frame;
  std::size_t taken = 0;
  const auto check = [&] {
    if(!publisher.take(frame))
      return;
    ++taken;
    const nse::app::MeshSliceSnapshot &mesh = frame->mesh;
    // ONE OF THE TWO, WHOLE. The axis decides the plane count, the in-plane
    // extents and what `row`/`col` even mean, so a snapshot mixing one
    // request's axis with the other's index or voxel fails here.
    const nse::app::SnapshotRequest &asked =
        mesh.axis == nse::sim::MeshAxis::x ? a : b;
    if(complaint.empty() && mesh.index != asked.mesh_index)
      complaint = "the plane belongs to the other request";
    if(complaint.empty() &&
       mesh.shown_rows * mesh.shown_cols > asked.max_display_voxels)
      complaint = "more voxels shown than that request budgeted for";
    if(complaint.empty() && mesh.available &&
       (!mesh.selected.available || mesh.selected.row != asked.voxel.row ||
        mesh.selected.col != asked.voxel.col))
      complaint = "the selected voxel belongs to the other request";
  };
  while(async.running())
  {
    check();
    std::this_thread::yield();
  }
  const RunResult result = async.wait();
  check();
  stop.store(true, std::memory_order_relaxed);
  writer.join();

  CHECK(result.histories == scenario.histories);
  INFO("reader complaint: " << complaint);
  CHECK(complaint.empty());
  // Not vacuous: a case that took no snapshot would have checked nothing.
  CHECK(taken > 0);
  CHECK(publisher.callbacks() > 0);
  // AND BOTH ARMS ARE REACHABLE - each is a legal plane of this mesh, which is
  // what makes the two a real alternation rather than one request and one
  // refusal.
  CHECK(a.mesh_index < scenario.tallies.mesh.nx);
  CHECK(b.mesh_index < scenario.tallies.mesh.nz);
}
