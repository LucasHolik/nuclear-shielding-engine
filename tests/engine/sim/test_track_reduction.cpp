// THE RECORDER SEEN FROM A RUN (Phase 9 G4c, T7 and T8).
//
// test_track_recorder.cpp drives the recorder on synthetic tracks;
// test_track_flight.cpp and test_track_electron.cpp drive the loops that push
// into one; test_chunk_partial.cpp drives the fold on a hand-built partial
// sequence. This file is the level above all three: a REAL RUN, through
// Simulation's chunked reduction, at several thread counts and several chunk
// sizes - which is the only level at which the two claims G4c exists to make
// can be made at all.
//
// V-P9e, IN THE FORM G4-D4 AND G4-D6 REFINED IT:
//   * the recorded polyline IS the segments the flux tally booked, THROUGH THE
//     REDUCTION - total length to 1e-12 and the witness mesh voxel for voxel.
//     G4b pinned this at the loop level with a recorder handed over by hand;
//     what this file adds is the fold, where the polyline arrives as a
//     concatenation of per-chunk pieces;
//   * the recorded set is IDENTICAL across thread counts AND across chunk
//     sizes. Both axes, named separately, because the second is the one a case
//     written to V-P9a's thread-count shape would silently omit while the total
//     cap quietly became a function of the chunk (G4-O3). No tally is
//     chunk-invariant - the chunk selects a tally's summation order - and the
//     recorder is, which makes it the one thing in the project where that
//     comparison is even meaningful.
//
// AND THE PROPERTY A LIVE TRACK PANEL RESTS ON (T7, G4-D15): an observer
// reading the run's recorder at every callback sees a track set that is
// COMPLETE AND UNCHANGING from the first callback after the last recording
// chunk merged. That moment is arithmetic rather than a callback number -
// recording is gated on `history < max_histories` and chunks merge in ascending
// index, so it is `(min(max_histories, n_histories) - 1) / chunk`
// (run_options.hpp is where that formula is spelled) - and the cases compute
// it, because the cadence is a race above one thread (G2-O7) and they want to
// run above one. BOTH BRANCHES OF THE `min` ARE DRIVEN, and they are two
// different pictures rather than one: a run LONGER than its gate freezes
// mid-run, which is what makes the read a LIVE one, and a run SHORTER than its
// gate records to its last chunk and freezes with the final callback. The
// second is the branch the G4c review's correction is about, and a case that
// only drove the first would have left the corrected half a promise with
// nothing behind it.
//
// THE CAPS ARE CHOSEN, NOT DEFAULTED, and that is the point RP3 makes: at the
// default caps every recorded history lands in chunk 0, so a case built on them
// would compare two single-partial runs at two chunk sizes and go green having
// exercised neither the ordered concatenation nor the prefix truncation. See
// kRecorded and the two chunk sizes below.
//
// V-P9i RIDES ALONG IN DEBUG. The strict per-history energy audit is asserted
// inside the worker, and until this file no Debug case had ever run it with a
// recorder live - the driver stored the wiring and handed it to nobody before
// T6. Every run below is that arm.

#include "nse/sim/simulation.hpp"

#include "../transport/track_state.hpp"

#include "nse/data/data_library.hpp"
#include "nse/data/material.hpp"
#include "nse/geometry/slab_geometry.hpp"
#include "nse/physics/process_manager.hpp"
#include "nse/sim/run_options.hpp"
#include "nse/tally/mesh_grid.hpp"
#include "nse/tally/mesh_tally.hpp"
#include "nse/tally/track_length_tally.hpp"
#include "nse/transport/source.hpp"
#include "nse/transport/track_recorder.hpp"
#include "nse/transport/transport_loop.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <vector>

using namespace nse;
using nse_test::same_state;
using nse_test::score_history_into;
using nse_test::track_state_difference;
using transport::Instrumentation;
using transport::TrackCaps;
using transport::TrackRecorder;

#ifdef NSE_TEST_DATA_DIR
namespace
{

constexpr std::uint64_t kSeed = 0x4B1D7ACE5EEDull;

// ANALOG, DELIBERATELY: no implicit capture, no roulette, no importances, so a
// track's weight is the weight it started with from end to end - which is what
// makes the witness mesh below sound (a vertex carries no weight, G4-D5).
class Slab
{
public:
  Slab()
  {
    water_.bind(lib_);
    geo_.emplace(std::vector<double>{0.0, 20.0},
                 std::vector<const data::Material *>{&water_});
  }

  Slab(const Slab &) = delete;
  Slab &operator=(const Slab &) = delete;

  const geometry::Navigator &navigator() const { return *geo_; }
  const physics::ProcessManager &processes() const { return pm_; }
  const transport::Source &source() const { return beam_; }
  const transport::LoopConfig &config() const { return cfg_; }

private:
  data::DataLibrary lib_ = data::DataLibrary::open(
      std::filesystem::path(NSE_TEST_DATA_DIR) / "processed" / "photon.bin");
  data::Material water_ =
      data::Material::from_atom_fractions("H2O", {{1, 2.0}, {8, 1.0}}, 1.0);
  std::optional<geometry::SlabGeometry> geo_;
  physics::ProcessManager pm_ = physics::make_photon_processes();
  // 1 MeV into twenty centimetres of water is about 1.4 mean free paths, so
  // most histories scatter at least once and a track is a polyline rather than
  // a straight line with two ends - which is what gives the witness mesh and
  // the truncation something to be right about.
  transport::PencilBeam beam_{1.0, {0.001, 0, 0}, {1, 0, 0}};
  transport::LoopConfig cfg_;
};

const Slab &slab()
{
  static const Slab s;
  return s;
}

// The tallies an arm scores into, owned. Hand-wired like half the suite, which
// is the wiring the partial has to serve too (G2-D4).
const tally::MeshGrid kGrid({0.0, -6.0, -6.0}, {20.0, 6.0, 6.0}, 20, 6, 6);

struct Wiring
{
  tally::TrackLengthTally flux{20.0 * 12.0 * 12.0};
  tally::MeshTally mesh{kGrid, tally::MeshResponse{}};

  transport::Tallies view()
  {
    transport::Tallies t;
    t.flux = &flux;
    t.mesh = &mesh;
    return t;
  }
};

// One run of `n` histories, recording into `rec`, at the given thread count and
// chunk size. The recorder is the MASTER's: every pool slot is cloned from it
// and every chunk folds back into it.
sim::RunResult run_arm(Wiring &into, TrackRecorder &rec, std::uint64_t n,
                       std::uint64_t chunk, unsigned threads,
                       sim::RunObserver *observer = nullptr)
{
  const Slab &s = slab();
  const sim::Simulation simulation(s.navigator(), s.processes(), s.source(),
                                   s.config(), into.view(), kSeed, nullptr,
                                   nullptr, Instrumentation{&rec});
  sim::RunOptions opts;
  opts.chunk = chunk;
  opts.threads = threads;
  opts.observer = observer;
  // Zero, or the wall-clock throttle can swallow every callback in a run this
  // short (RP4).
  opts.observer_interval_seconds = 0.0;
  return simulation.run(n, opts);
}

} // namespace

// --- T7: the live read -------------------------------------------------------

namespace
{

// Reads the run's recorder at every callback and records what it saw. It takes
// ONE snapshot - at the first callback after the last recording chunk merged -
// and afterwards compares sizes and counters only, never a copy per call, which
// is G4-O4's mitigation demonstrated in the one place G4 can demonstrate it:
// the callback runs inside the merge critical section, so what it costs is paid
// by every worker waiting to fold.
struct FrozenWatcher : sim::RunObserver
{
  std::uint64_t last_recording_chunk = 0;

  std::size_t calls = 0;
  std::size_t calls_after_freeze = 0;
  bool saw_null = false;
  bool shrank = false;
  bool changed_after_freeze = false;
  std::optional<TrackRecorder> snapshot;
  std::uint64_t snapshot_at_chunk = 0;
  std::size_t tracks_seen = 0;
  std::size_t vertices_seen = 0;

  void on_progress(const sim::RunProgress &p, const transport::Tallies &,
                   const transport::Instrumentation &instruments) override
  {
    ++calls;
    if(instruments.tracks == nullptr)
    {
      saw_null = true;
      return;
    }
    const TrackRecorder &r = *instruments.tracks;
    const std::size_t tracks = r.tracks_recorded();
    const std::size_t vertices = r.vertices().size();
    // The master only ever grows: the drain folds, it never unfolds.
    if(tracks < tracks_seen || vertices < vertices_seen)
      shrank = true;
    tracks_seen = tracks;
    vertices_seen = vertices;

    if(p.chunks_done <= last_recording_chunk)
      return;
    ++calls_after_freeze;
    if(!snapshot)
    {
      snapshot.emplace(r);
      snapshot_at_chunk = p.chunks_done;
      return;
    }
    if(tracks != snapshot->tracks_recorded() ||
       vertices != snapshot->vertices().size() ||
       r.tracks_dropped() != snapshot->tracks_dropped() ||
       r.vertices_dropped() != snapshot->vertices_dropped())
      changed_after_freeze = true;
  }
};

} // namespace

TEST_CASE("G4 T7 - an observer sees a track set that stops changing once the "
          "last recording chunk has merged",
          "[sim][reduction][tracks][observer][threads][committed]")
{
  // THE PROPERTY G5's WHOLE TRACK PANEL RESTS ON, and nothing else in the stage
  // would have pinned it (G4-Q1, decided): a panel that draws the recorder
  // while the run is still going needs to know when what it has drawn is final.
  //
  // The moment is COMPUTED rather than hard-coded (RP4). Recording is gated on
  // `history < max_histories` and chunks merge in ascending index, so the last
  // chunk that can carry a recorded history is
  // `(min(max_histories, n_histories) - 1) / chunk` and the set is complete
  // from the first callback with `chunks_done` past it. A hard-coded callback
  // number would be a fiction above one thread, where the cadence is a race
  // (G2-O7) - and above one thread is where this case wants to run.
  //
  // THIS RUN IS LONGER THAN ITS GATE, so the `min` is inert here and the moment
  // falls MID-RUN, which is what makes the read a live one. The case below
  // drives the other branch.
  constexpr std::uint64_t kHistories = 240;
  constexpr std::uint64_t kChunk = 8; // 30 chunks
  constexpr std::uint64_t kRecorded = 20;

  for(unsigned threads : {1u, 4u})
  {
    INFO("threads " << threads);
    Wiring w;
    TrackRecorder rec(TrackCaps{kRecorded, 4096, 200000});
    FrozenWatcher watcher;
    watcher.last_recording_chunk = (kRecorded - 1) / kChunk; // = 2
    const sim::RunResult r =
        run_arm(w, rec, kHistories, kChunk, threads, &watcher);

    REQUIRE(r.histories == kHistories);
    // The run really recorded, and it recorded exactly the scope it was given.
    REQUIRE(rec.tracks_recorded() >= kRecorded);
    REQUIRE_FALSE(rec.open());
    for(const transport::Track &t : rec.tracks())
      REQUIRE(t.history < kRecorded);

    // Every callback carried the instrument, and it was the run's own.
    REQUIRE(watcher.calls > 0);
    REQUIRE_FALSE(watcher.saw_null);
    REQUIRE_FALSE(watcher.shrank);

    // COMPLETE AND UNCHANGING from the computed moment onwards.
    REQUIRE(watcher.calls_after_freeze > 0);
    REQUIRE(watcher.snapshot.has_value());
    REQUIRE_FALSE(watcher.changed_after_freeze);
    INFO(track_state_difference(*watcher.snapshot, rec));
    CHECK(same_state(*watcher.snapshot, rec));

    // AND THE SNAPSHOT WAS TAKEN MID-RUN rather than at the final callback,
    // which is what makes the claim about a LIVE read. Asserted at one thread
    // only: above one the cadence is a race and a case cannot demand a window.
    if(threads == 1)
    {
      REQUIRE(watcher.snapshot_at_chunk ==
              watcher.last_recording_chunk + 1); // a callback per drain
      REQUIRE(watcher.snapshot_at_chunk < r.histories / kChunk);
      // ...and the set was still growing before it: chunk 0 alone cannot hold
      // all twenty recorded histories, so an earlier callback saw fewer.
      REQUIRE(watcher.calls > watcher.calls_after_freeze);
    }
  }
}

TEST_CASE("G4 T7 - a run shorter than its own history gate freezes with the "
          "final callback",
          "[sim][reduction][tracks][observer][threads][committed]")
{
  // THE OTHER BRANCH OF THE `min`, and the reason it is in the formula at all.
  // The G4c review corrected run_options.hpp's freeze moment from
  // `(max_histories - 1) / chunk` to `(min(max_histories, n_histories) - 1) /
  // chunk`, because for a run SHORTER than its gate the first form names a
  // chunk index no run ever reaches - which makes the promise read as vacuous
  // rather than as what actually happens. The correction was prose; this is
  // the case that stands behind it.
  //
  // The caps here are the ordinary ones a caller who just wants "record this
  // run" would write: a gate well above the history count, and vertex budgets
  // nothing comes near. That is exactly the shape the old formula was wrong
  // about, which is why it is worth a case of its own rather than a sentence.
  constexpr std::uint64_t kHistories = 20;
  constexpr std::uint64_t kChunk = 8; // 3 chunks, the last one short
  constexpr std::uint64_t kGate = 200;
  constexpr std::uint64_t kChunks = (kHistories + kChunk - 1) / kChunk;
  static_assert(kGate > kHistories,
                "the gate must be above the run, or this is the case above");
  static_assert((kGate - 1) / kChunk >= kChunks,
                "the UNCORRECTED form must name a chunk index this run never "
                "reaches, or the case is not about the correction: with "
                "last_recording_chunk set from it, chunks_done never passes it "
                "and calls_after_freeze stays 0");

  for(unsigned threads : {1u, 4u})
  {
    INFO("threads " << threads);
    Wiring w;
    TrackRecorder rec(TrackCaps{kGate, 4096, 20000});
    FrozenWatcher watcher;
    watcher.last_recording_chunk =
        (std::min(kGate, kHistories) - 1) / kChunk; // = 2, the LAST chunk
    const sim::RunResult r =
        run_arm(w, rec, kHistories, kChunk, threads, &watcher);

    REQUIRE(r.histories == kHistories);
    REQUIRE_FALSE(rec.open());
    // The gate never bit: every history of the run is in the picture, which is
    // what "shorter than its gate" has to mean before the freeze claim means
    // anything.
    REQUIRE(rec.tracks_dropped() == 0);
    REQUIRE(rec.vertices_dropped() == 0);
    std::vector<bool> seen(kHistories, false);
    for(const transport::Track &t : rec.tracks())
    {
      REQUIRE(t.history < kHistories);
      seen[static_cast<std::size_t>(t.history)] = true;
    }
    for(std::uint64_t h = 0; h < kHistories; ++h)
    {
      INFO("history " << h);
      CHECK(seen[static_cast<std::size_t>(h)]);
    }

    REQUIRE(watcher.calls > 0);
    REQUIRE_FALSE(watcher.saw_null);
    REQUIRE_FALSE(watcher.shrank);

    // AND THE PROPERTY ARRIVES - which is the whole point. Under the
    // uncorrected formula the static_assert above says `chunks_done` never
    // passes the moment, so this is the assertion that goes red on it.
    REQUIRE(watcher.calls_after_freeze > 0);
    REQUIRE(watcher.snapshot.has_value());
    REQUIRE_FALSE(watcher.changed_after_freeze);
    INFO(track_state_difference(*watcher.snapshot, rec));
    CHECK(same_state(*watcher.snapshot, rec));

    // ...WITH THE FINAL CALLBACK AND NOT BEFORE IT, which is the difference
    // from the case above: every chunk of this run is a recording chunk, so
    // the set is complete only once the last one has merged. Asserted at one
    // thread only, for the reason the case above gives - above one the cadence
    // is a race.
    if(threads == 1)
    {
      REQUIRE(watcher.snapshot_at_chunk == kChunks);
      REQUIRE(watcher.calls > watcher.calls_after_freeze);
    }
  }
}

TEST_CASE("G4 T7 - an observer on a run with no recorder is handed a null one",
          "[sim][reduction][tracks][observer]")
{
  // Most runs wire no instrument, so the null is the COMMON case rather than an
  // edge - an implementation that assumed a recorder would fault on the first
  // ordinary run. Pinned here because run_options.hpp promises it.
  struct NullWatcher : sim::RunObserver
  {
    std::size_t calls = 0;
    bool always_null = true;
    void on_progress(const sim::RunProgress &, const transport::Tallies &t,
                     const transport::Instrumentation &instruments) override
    {
      ++calls;
      if(instruments.tracks != nullptr)
        always_null = false;
      // The tallies are still there, and still the master's: the new parameter
      // took nothing away from the two that were already promised.
      REQUIRE(t.flux != nullptr);
    }
  } watcher;

  const Slab &s = slab();
  Wiring w;
  const sim::Simulation simulation(s.navigator(), s.processes(), s.source(),
                                   s.config(), w.view(), kSeed);
  sim::RunOptions opts;
  opts.chunk = 8;
  opts.observer = &watcher;
  opts.observer_interval_seconds = 0.0;
  simulation.run(64, opts);

  REQUIRE(watcher.calls > 0);
  REQUIRE(watcher.always_null);
}

// --- T8: V-P9e in full -------------------------------------------------------

TEST_CASE("G4 T8 - the recorded polyline through the reduction is the segments "
          "the flux tally booked",
          "[sim][reduction][tracks][committed]")
{
  // THE RUN-LEVEL HALF OF V-P9e's FIRST CLAIM. G4b pinned the loop-level half
  // with a recorder handed to one loop by hand and one history at a time; what
  // the fold adds is that the polyline arrives as a CONCATENATION of per-chunk
  // pieces, each written by a different partial and shifted into place by the
  // merge's index arithmetic. A shift computed wrongly would leave every track
  // naming somebody else's vertices - which no total could see, and which the
  // witness mesh sees immediately.
  //
  // EVERY HISTORY OF THE RUN IS RECORDED here (max_histories == the run's N),
  // and that is what makes the comparison possible at all: the run's mesh is
  // scored by every history, so a recorder covering only some of them would
  // have nothing to be compared against. "A chosen history" is the loop-level
  // wording; at run level the assertable generalisation is all of them.
  constexpr std::uint64_t kHistories = 60;
  constexpr std::uint64_t kChunk = 7; // 9 chunks, the last one short
  Wiring w;
  TrackRecorder rec(TrackCaps{kHistories, 8192, 40000});
  const sim::RunResult r = run_arm(w, rec, kHistories, kChunk, 3);
  REQUIRE(r.histories == kHistories);

  // The run is a real one: every history recorded, nothing dropped, every
  // track closed, and the merged list in ascending history order.
  CHECK_FALSE(rec.open());
  CHECK(rec.tracks_dropped() == 0);
  CHECK(rec.vertices_dropped() == 0);
  REQUIRE(rec.tracks_recorded() >= kHistories);
  REQUIRE(rec.vertices().size() > 2 * rec.tracks_recorded());
  std::uint64_t previous = 0;
  for(const transport::Track &t : rec.tracks())
  {
    REQUIRE(t.history >= previous); // the concatenation put them in order
    REQUIRE(t.history < kHistories);
    REQUIRE(t.end != transport::TrackEnd::unknown);
    REQUIRE(t.first_vertex + t.vertex_count <= rec.vertices().size());
    previous = t.history;
  }

  // THE POLYLINE'S TOTAL LENGTH IS THE FLUX TALLY'S TOTAL TRACK LENGTH - the
  // identity in its scalar form, necessary and on its own not sufficient.
  double polyline = 0.0;
  const std::vector<transport::TrackVertex> &v = rec.vertices();
  for(const transport::Track &t : rec.tracks())
    for(std::size_t i = 1; i < t.vertex_count; ++i)
      polyline +=
          (v[t.first_vertex + i].position - v[t.first_vertex + i - 1].position)
              .norm();
  const double booked =
      w.flux.results(0).mean() * static_cast<double>(kHistories);
  REQUIRE(booked > 0.0);
  // A tolerance and not `==`: a segment's length is recomputed here as |b - a|
  // where the loop passed the sampled `d` it already held. Everything about
  // WHERE it went is exact.
  REQUIRE_THAT(polyline, Catch::Matchers::WithinRel(booked, 1e-12));

  // AND IT IS THE SAME LENGTH IN THE SAME PLACES. The witness mesh is scored
  // from the MERGED recorder, one commit per history so the two meshes group
  // their samples the same way, and then compared voxel for voxel.
  tally::MeshTally witness(kGrid, tally::MeshResponse{});
  for(std::uint64_t h = 0; h < kHistories; ++h)
  {
    score_history_into(witness, rec, h);
    witness.commit();
  }
  witness.settle();

  REQUIRE(w.mesh.settled()); // the fold settles the master
  REQUIRE(witness.voxels() == w.mesh.voxels());
  std::size_t touched = 0;
  for(std::size_t voxel = 0; voxel < w.mesh.voxels(); ++voxel)
  {
    const tally::MomentAccumulator &a = w.mesh.voxel_results(voxel);
    const tally::MomentAccumulator &c = witness.voxel_results(voxel);
    INFO("voxel " << voxel);
    REQUIRE(a.count() == c.count());
    if(a.mean() == 0.0 && c.mean() == 0.0)
      continue;
    ++touched;
    REQUIRE_THAT(c.mean(), Catch::Matchers::WithinRel(a.mean(), 1e-9));
  }
  // The comparison had something to compare: a picture of two lit voxels would
  // agree with almost anything.
  REQUIRE(touched > 20);
}

TEST_CASE("V-P9e: the recorded set is identical across thread counts AND "
          "chunk sizes",
          "[sim][reduction][tracks][threads][committed]")
{
  // BOTH AXES, NAMED SEPARATELY (G4-D6, G4-O3). Thread-count invariance is what
  // V-P9a asks of every tally; CHUNK-SIZE invariance is what no tally has - the
  // chunk selects a tally's summation order - and the recorder's whole claim is
  // that its output is a function of the three caps ALONE. A case written to
  // V-P9a's thread-count shape would not see a total cap that had quietly
  // become a function of the chunk, which is the most likely place in this
  // stage for a green suite to hide a real difference.
  //
  // THE CAPS AND THE CHUNK SIZES ARE CHOSEN AGAINST RP3's THREE CONDITIONS,
  // because at the DEFAULT caps every recorded history lands in chunk 0 and a
  // case built on them would compare two single-partial runs having exercised
  // neither the concatenation nor the truncation:
  //   * 3 and 7 are not multiples of one another, so the partial boundaries
  //     genuinely fall in different places;
  //   * the recorded histories span at least three chunks at the smaller size
  //     (asserted below, not assumed), so the ascending-index concatenation is
  //     what puts the list in order rather than one partial having held it all;
  //   * `max_vertices` BITES, so the prefix truncation runs and both drop
  //     counters come back non-zero. A truncation that never happens is the
  //     half of G4-D6 nothing else in the stage tests.
  constexpr std::uint64_t kHistories = 72;
  constexpr std::uint64_t kRecorded = 60;
  constexpr std::uint64_t kSmallChunk = 3;
  constexpr std::uint64_t kLargeChunk = 7;
  static_assert((kRecorded - 1) / kSmallChunk >= 2,
                "the recorded histories must span at least three chunks at the "
                "smaller chunk size, or the concatenation is never exercised");
  static_assert(kLargeChunk % kSmallChunk != 0 &&
                    kSmallChunk % kLargeChunk != 0,
                "the two chunk sizes must not be multiples of one another, or "
                "the partial boundaries fall in the same places");

  // THE TOTAL CAP IS MEASURED RATHER THAN GUESSED. A hard-coded number would be
  // a bet on how many vertices this data library's physics produces - and a bet
  // that lost SILENTLY in the direction that matters, by never truncating. So
  // one roomy run says how many vertices the recorded histories attempt, and
  // the cap is set below it; that it really is below is then asserted.
  std::size_t attempted = 0;
  {
    Wiring probe;
    TrackRecorder roomy(TrackCaps{kRecorded, 8192, 200000});
    run_arm(probe, roomy, kHistories, kSmallChunk, 1);
    REQUIRE(roomy.vertices_dropped() == 0);
    REQUIRE(roomy.tracks_dropped() == 0);
    attempted = roomy.vertices().size();
  }
  REQUIRE(attempted > 100);
  const std::size_t kTotalCap = attempted * 3 / 5;
  REQUIRE(kTotalCap < attempted); // the truncation will bite

  struct Arm
  {
    std::uint64_t chunk;
    unsigned threads;
  };
  const Arm arms[] = {
      {kSmallChunk, 1}, {kSmallChunk, 2}, {kSmallChunk, 3}, {kSmallChunk, 8},
      {kLargeChunk, 1}, {kLargeChunk, 2}, {kLargeChunk, 3}, {kLargeChunk, 8},
  };

  std::vector<std::unique_ptr<TrackRecorder>> recorded;
  std::vector<std::unique_ptr<Wiring>> wirings;
  for(const Arm &arm : arms)
  {
    wirings.push_back(std::make_unique<Wiring>());
    recorded.push_back(
        std::make_unique<TrackRecorder>(TrackCaps{kRecorded, 8192, kTotalCap}));
    const sim::RunResult r = run_arm(*wirings.back(), *recorded.back(),
                                     kHistories, arm.chunk, arm.threads);
    REQUIRE(r.histories == kHistories);
  }

  // THE TRUNCATION HAPPENED, on the first arm and therefore - since the arms
  // are asserted identical below - on all of them. Without this the comparison
  // would be over eight untruncated pictures and G4-D6's prefix rule would go
  // untested at run level.
  REQUIRE(recorded[0]->vertices_dropped() > 0);
  REQUIRE(recorded[0]->tracks_dropped() > 0);
  REQUIRE(recorded[0]->vertices().size() == kTotalCap);
  // AND THE SURVIVING PREFIX SPANS SEVERAL CHUNKS at the smaller size, which is
  // the condition that makes the ordered concatenation the thing being tested.
  const std::uint64_t highest = recorded[0]->tracks().back().history;
  REQUIRE(highest / kSmallChunk >= 2);

  // EVERY ARM, WHOLE STATE: the vertex array position for position and energy
  // for energy, the track array field for field including `truncated` and
  // `end`, and the three counters. A count matching at two chunk sizes is
  // exactly what a wrong prefix would also do (RP3).
  for(std::size_t i = 1; i < recorded.size(); ++i)
  {
    INFO("chunk " << arms[i].chunk << ", threads " << arms[i].threads
                  << " against chunk " << arms[0].chunk << ", threads "
                  << arms[0].threads);
    INFO(track_state_difference(*recorded[i], *recorded[0]));
    REQUIRE(same_state(*recorded[i], *recorded[0]));
  }

  // THE NEGATIVE CONTROL. A gate that compares eight things must be shown to be
  // capable of going red, or it is only a check that eight runs happened: the
  // same comparison against a recorder gated at a DIFFERENT number of histories
  // has to fail. (A different seed would do it too and is not used here - the
  // seed lives in the fixture, and a picture of a different scope is the
  // difference this gate is most nearly blind to.)
  Wiring narrow_wiring;
  TrackRecorder narrow(TrackCaps{kRecorded / 2, 8192, kTotalCap});
  run_arm(narrow_wiring, narrow, kHistories, kSmallChunk, 2);
  REQUIRE_FALSE(same_state(narrow, *recorded[0]));

  // V-P9i, WHICH COULD NOT BE MET BEFORE T6 AND IS MET HERE: in Debug the
  // strict per-history energy audit runs inside the worker, so these nine runs
  // are the arm of it that has a recorder live. It is not a separate assertion
  // because it cannot be - the assertion is in the engine, and this is the case
  // that reaches it.
}

#endif // NSE_TEST_DATA_DIR
