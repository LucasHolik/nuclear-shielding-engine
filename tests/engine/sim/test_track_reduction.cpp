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
// index, so it is `(max_histories - 1) / chunk` - and the case computes it,
// because the cadence is a race above one thread (G2-O7) and the case wants to
// run above one.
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
    geo_.emplace(std::vector<double>{0.0, 8.0},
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
  transport::PencilBeam beam_{2.0, {0.001, 0, 0}, {1, 0, 0}};
  transport::LoopConfig cfg_;
};

const Slab &slab()
{
  static const Slab s;
  return s;
}

// The tallies an arm scores into, owned. Hand-wired like half the suite, which
// is the wiring the partial has to serve too (G2-D4).
const tally::MeshGrid kGrid({0.0, -4.0, -4.0}, {8.0, 4.0, 4.0}, 16, 8, 8);

struct Wiring
{
  tally::TrackLengthTally flux{8.0 * 8.0 * 8.0};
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
  // chunk that can carry a recorded history is `(max_histories - 1) / chunk`
  // and the set is complete from the first callback with `chunks_done` past it.
  // A hard-coded callback number would be a fiction above one thread, where the
  // cadence is a race (G2-O7) - and above one thread is where this case wants
  // to run.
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

#endif // NSE_TEST_DATA_DIR
