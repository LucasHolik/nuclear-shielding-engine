// Phase 9 G4a T2: TrackRecorder, on synthetic tracks and nothing else.
//
// Nothing in the engine calls this class yet - the two push sites are G4b's -
// so every case here hands the recorder its vertices by hand. That is the
// point of the part boundary: the recorder's own arithmetic is got right
// against a list a test wrote, before a hot loop is asked to produce one.
//
// The properties under test are the ones the reduction will rest on:
//
//   * TRUNCATION KEEPS A PREFIX, and a partial truncated at the total cap
//     merges IDENTICALLY to one that was not (G4-D6). This is what makes a
//     partial's own cap a memory bound rather than a second policy, and it is
//     what makes the recorded set a function of the caps alone - invariant
//     under the chunk size as well as the thread count, which no tally is.
//   * THE COUNTERS ARE ADDITIVE, the merge adding whatever it refused itself,
//     so a truncated picture says so however the work was divided.
//   * AN OPEN TRACK IS REFUSED at the merge door, exactly as a dirty tally is
//     (G2-D5, G4-D8).
//   * A CLEARED RECORDER IS A FRESH ONE - the pool's contract, pinned the way
//     G2 and G3 pinned it for the tallies.

#include "track_state.hpp"

#include "nse/core/vec3.hpp"
#include "nse/transport/particle.hpp"
#include "nse/transport/track_recorder.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

using nse::core::Vec3;
using nse::transport::Particle;
using nse::transport::ParticleType;
using nse::transport::Track;
using nse::transport::TrackCaps;
using nse::transport::TrackEnd;
using nse::transport::TrackRecorder;
using nse::transport::TrackVertex;

// THE THREE HELPERS THIS FILE USED TO OWN NOW LIVE IN track_state.hpp, moved
// there at G4c T6 when the second and third callers appeared: the partial's
// fold and the reduction's eight-way invariance case compare recorders too,
// and "the same tracks" is one claim that must not come to mean three things.
using nse_test::at_history;
using nse_test::record_track;
using nse_test::same_state;

TEST_CASE("TrackRecorder refuses a zero cap rather than recording nothing",
          "[transport][tracks]")
{
  CHECK_THROWS_AS(TrackRecorder(TrackCaps{0, 4, 16}), std::invalid_argument);
  CHECK_THROWS_AS(TrackRecorder(TrackCaps{4, 0, 16}), std::invalid_argument);
  CHECK_THROWS_AS(TrackRecorder(TrackCaps{4, 4, 0}), std::invalid_argument);
  CHECK_NOTHROW(TrackRecorder(TrackCaps{1, 1, 1}));
  CHECK_NOTHROW(TrackRecorder{});
}

TEST_CASE("TrackRecorder records the entry vertex and one per scored move",
          "[transport][tracks]")
{
  TrackRecorder r(TrackCaps{4, 64, 1024});
  record_track(r, 2, 3, TrackEnd::absorbed, ParticleType::neutron);

  REQUIRE(r.tracks_recorded() == 1);
  const Track &t = r.tracks().front();
  CHECK(t.history == 2);
  CHECK(t.species == ParticleType::neutron);
  CHECK(t.end == TrackEnd::absorbed);
  CHECK_FALSE(t.truncated);
  CHECK(t.start_energy == 3.0); // at_history: 1 + history
  CHECK(t.start_weight == 1.0); // at_history: 0.5 + 0.25 * history
  CHECK(t.first_vertex == 0);
  CHECK(t.vertex_count == 4); // entry + three moves
  REQUIRE(r.vertices().size() == 4);
  CHECK(r.vertices()[0].position == Vec3{2, 0, 0});
  CHECK(r.vertices()[3].position == Vec3{2, 0, 3});
  CHECK(r.tracks_dropped() == 0);
  CHECK(r.vertices_dropped() == 0);
}

TEST_CASE("TrackRecorder records only histories below its cap",
          "[transport][tracks]")
{
  TrackRecorder r(TrackCaps{2, 64, 1024});
  for(std::uint64_t h = 0; h < 5; ++h)
    record_track(r, h, 2);

  REQUIRE(r.tracks_recorded() == 2);
  CHECK(r.tracks().front().history == 0);
  CHECK(r.tracks().back().history == 1);
  // A history the caller asked not to record is OUT OF SCOPE, not dropped:
  // counting it would make the drop counters a function of the run's size
  // rather than of the picture's completeness.
  CHECK(r.tracks_dropped() == 0);
  CHECK(r.vertices_dropped() == 0);
}

TEST_CASE("TrackRecorder marks a track truncated at the per-track cap",
          "[transport][tracks]")
{
  TrackRecorder r(TrackCaps{4, 3, 1024});
  record_track(r, 0, 10);

  REQUIRE(r.tracks_recorded() == 1);
  CHECK(r.tracks().front().vertex_count == 3);
  CHECK(r.tracks().front().truncated);
  CHECK(r.vertices_dropped() == 8); // ten moves, three vertices kept
  CHECK(r.tracks_dropped() == 0);
}

TEST_CASE("TrackRecorder counts the tracks the total cap left no room for",
          "[transport][tracks]")
{
  // Budget 7: track 0 takes 3, track 1 takes 3, track 2 gets the last one and
  // is truncated, track 3 gets nothing at all.
  TrackRecorder r(TrackCaps{8, 64, 7});
  for(std::uint64_t h = 0; h < 4; ++h)
    record_track(r, h, 2);

  REQUIRE(r.tracks_recorded() == 3);
  CHECK(r.vertices().size() == 7);
  CHECK(r.tracks()[2].vertex_count == 1);
  CHECK(r.tracks()[2].truncated);
  CHECK(r.tracks_dropped() == 1);
  // Two from track 2, three from track 3 (its entry vertex and both moves).
  CHECK(r.vertices_dropped() == 5);
}

TEST_CASE("TrackRecorder merges three partials in ascending order",
          "[transport][tracks]")
{
  const TrackCaps caps{9, 64, 1024};
  TrackRecorder master(caps);
  std::vector<TrackRecorder> partials;
  for(int chunk = 0; chunk < 3; ++chunk)
  {
    TrackRecorder p = master.clone_empty();
    for(std::uint64_t h = 0; h < 3; ++h)
      record_track(p, static_cast<std::uint64_t>(chunk) * 3 + h, 1);
    partials.push_back(std::move(p));
  }
  for(const TrackRecorder &p : partials)
    master.merge(p);

  REQUIRE(master.tracks_recorded() == 9);
  REQUIRE(master.vertices().size() == 18);
  for(std::size_t i = 0; i < 9; ++i)
  {
    INFO("track " << i);
    const Track &t = master.tracks()[i];
    // Ascending history order, whatever the chunk size - which is the whole
    // reason a prefix truncation is deterministic.
    CHECK(t.history == i);
    // The index shift landed: each track's range is its own, in order.
    REQUIRE(t.vertex_count == 2);
    CHECK(t.first_vertex == 2 * i);
    CHECK(master.vertices()[t.first_vertex].position ==
          Vec3{static_cast<double>(i), 0, 0});
  }
  CHECK(master.tracks_dropped() == 0);
  CHECK(master.vertices_dropped() == 0);
}

TEST_CASE("TrackRecorder prefix truncation is the same merged or not",
          "[transport][tracks]")
{
  // THE PROPERTY THE WHOLE DESIGN RESTS ON (G4-D6). Two arms produce the same
  // ordered stream of tracks; one records it into partials that carry the
  // total cap themselves, the other into partials that could not truncate at
  // all. Both fold into a master with the real cap, and the results must be
  // identical - state and counters. That is what lets a partial's own cap be
  // nothing but a memory bound.
  const TrackCaps caps{12, 64, 11};
  const TrackCaps uncapped{12, 64, 100000};

  TrackRecorder capped_master(caps);
  TrackRecorder loose_master(caps);
  for(int chunk = 0; chunk < 4; ++chunk)
  {
    TrackRecorder capped(caps);
    TrackRecorder loose(uncapped);
    for(std::uint64_t h = 0; h < 3; ++h)
    {
      const std::uint64_t history = static_cast<std::uint64_t>(chunk) * 3 + h;
      record_track(capped, history, 2);
      record_track(loose, history, 2);
    }
    capped_master.merge(capped);
    loose_master.merge(loose);
  }

  // And a single sequential recorder over the same stream is the third arm -
  // the one that says the merged answer is the answer a one-thread,
  // one-chunk run would have produced.
  TrackRecorder sequential(caps);
  for(std::uint64_t h = 0; h < 12; ++h)
    record_track(sequential, h, 2);

  CHECK(capped_master.vertices().size() == 11);
  CHECK(same_state(capped_master, loose_master));
  CHECK(same_state(capped_master, sequential));
  // ...and the drops were reported, not swallowed, by every arm.
  CHECK(sequential.tracks_dropped() == 8);
  CHECK(capped_master.tracks_dropped() == 8);
  CHECK(loose_master.tracks_dropped() == 8);
  CHECK(sequential.vertices_dropped() == 25);
  CHECK(capped_master.vertices_dropped() == 25);
  CHECK(loose_master.vertices_dropped() == 25);
}

TEST_CASE("TrackRecorder counters are additive across a merge",
          "[transport][tracks]")
{
  const TrackCaps caps{6, 2, 1024}; // a per-track cap every track will hit
  TrackRecorder a(caps), b(caps);
  record_track(a, 0, 5); // entry + 5 moves wanted, 2 kept: 4 dropped
  record_track(b, 1, 7); // entry + 7 moves wanted, 2 kept: 6 dropped

  TrackRecorder master(caps);
  master.merge(a);
  master.merge(b);

  CHECK(master.tracks_recorded() == 2);
  CHECK(master.vertices_dropped() ==
        a.vertices_dropped() + b.vertices_dropped());
  CHECK(master.vertices_dropped() == 10);
  CHECK(master.tracks_dropped() == 0);
  for(const Track &t : master.tracks())
    CHECK(t.truncated);
}

TEST_CASE("TrackRecorder refuses to merge an open track", "[transport][tracks]")
{
  const TrackCaps caps{4, 64, 1024};
  TrackRecorder master(caps);
  TrackRecorder partial(caps);
  partial.begin_track(at_history(0));
  partial.vertex({0, 0, 1}, 0.9);
  REQUIRE(partial.open());
  CHECK_THROWS_AS(master.merge(partial), std::invalid_argument);

  // Both doors: an open MASTER is a run that is mid-track, and folding a
  // finished chunk into it would interleave two paths into one polyline.
  TrackRecorder finished(caps);
  record_track(finished, 1, 2);
  master.begin_track(at_history(2));
  CHECK_THROWS_AS(master.merge(finished), std::invalid_argument);

  partial.end_track(TrackEnd::cutoff);
  master.end_track(TrackEnd::cutoff);
  CHECK_FALSE(partial.open());
  CHECK_NOTHROW(master.merge(partial));
}

TEST_CASE("TrackRecorder refuses a track begun and never ended",
          "[transport][tracks]")
{
  // THE OTHER HALF OF THE OPEN-TRACK DOOR. `open()` on its own answers about
  // the track open RIGHT NOW, and a loop exit path that returned without
  // end_track() does not leave one open for long - the next particle's
  // begin_track() takes its place. The abandoned track keeps `end == unknown`,
  // which end_track()'s assertion exists to make unrecordable, and the door
  // would have seen a clean recorder and folded it in.
  const TrackCaps caps{4, 64, 1024};

  // (a) the next particle is in scope, so a second track opens over the first.
  TrackRecorder a(caps);
  a.begin_track(at_history(0));
  a.vertex({0, 0, 1}, 0.9);
  record_track(a, 1, 2); // the missing end_track() is between these two lines
  CHECK(a.tracks_recorded() == 2);
  CHECK(a.tracks().front().end == TrackEnd::unknown);
  CHECK(a.open());

  // (b) the next particle is OUT OF SCOPE, which takes begin_track's early
  // return - the path that used to hand the state machine straight back to
  // `closed` with an unfinished track already in the list.
  TrackRecorder b(caps);
  b.begin_track(at_history(0));
  b.vertex({0, 0, 1}, 0.9);
  b.begin_track(at_history(9)); // >= max_histories
  CHECK(b.open());

  TrackRecorder master(caps);
  CHECK_THROWS_AS(master.merge(a), std::invalid_argument);
  CHECK_THROWS_AS(master.merge(b), std::invalid_argument);

  // ...and it is the recorder that is refused, not the pool slot: cleared is
  // still identical to freshly built.
  b.clear();
  CHECK_FALSE(b.open());
  CHECK(same_state(b, TrackRecorder(caps)));
  CHECK_NOTHROW(master.merge(b));
}

TEST_CASE("TrackRecorder merge refuses a partial gated at another history cap",
          "[transport][tracks]")
{
  // WHICH CAPS ARE A BUDGET AND WHICH IS A SHAPE, pinned from both sides. The
  // two vertex caps are a budget: unequal ones are absorbed, they only ever
  // cost vertices, and the counters stay exact because kept + dropped is the
  // same number of ATTEMPTED vertices however the budgets were split.
  // `max_histories` says WHICH picture this is, so it is shape, and it is
  // refused at the door the way MeshTally refuses a grid while absorbing its
  // cap.
  const TrackCaps narrow{3, 64, 1024};
  const TrackCaps wide{100, 64, 1024};

  TrackRecorder master(narrow);
  TrackRecorder partial(wide);
  for(std::uint64_t h = 0; h < 6; ++h)
    record_track(partial, h, 2);
  CHECK_THROWS_AS(master.merge(partial), std::invalid_argument);
  // Refused BEFORE anything was taken: a door that half-folded would be worse
  // than one that took the lot.
  CHECK(master.tracks_recorded() == 0);
  CHECK(master.vertices().empty());

  // ...and in the other direction too, because two gates are two pictures
  // whichever is wider.
  TrackRecorder wide_master(wide);
  TrackRecorder narrow_partial(narrow);
  for(std::uint64_t h = 0; h < 6; ++h)
    record_track(narrow_partial, h, 2);
  CHECK_THROWS_AS(wide_master.merge(narrow_partial), std::invalid_argument);

  // WHAT THE REFUSAL PROTECTS, and it is the counters rather than the tracks.
  // Filtering the out-of-scope tracks at the door would have left this master
  // holding exactly the right three tracks and reporting a drop that belongs
  // to histories 3 and 4 - a picture that is whole for its scope, reported as
  // truncated, which is decision 1's failure mode. The drop counters carry no
  // history, so no merge can attribute them after the fact.
  TrackRecorder tight_partial(TrackCaps{100, 64, 5});
  for(std::uint64_t h = 0; h < 5; ++h)
    record_track(tight_partial, h, 1); // two vertices each, budget 5
  REQUIRE(tight_partial.tracks_dropped() > 0);
  TrackRecorder narrow_master(narrow);
  CHECK_THROWS_AS(narrow_master.merge(tight_partial), std::invalid_argument);

  // The two vertex caps, by contrast, are absorbed in both directions - wider
  // and narrower than the master's - because mixing them can only ever cost
  // vertices, and what it costs it counts.
  const TrackCaps master_caps{4, 3, 9};
  TrackRecorder budget_master(master_caps);
  TrackRecorder generous(TrackCaps{4, 64, 100000}); // both budgets wider
  TrackRecorder stingy(TrackCaps{4, 2, 4});         // both budgets narrower
  for(std::uint64_t h = 0; h < 2; ++h)
    record_track(generous, h, 5);
  for(std::uint64_t h = 2; h < 4; ++h)
    record_track(stingy, h, 5);
  budget_master.merge(generous);
  budget_master.merge(stingy);

  TrackRecorder budget_sequential(master_caps);
  for(std::uint64_t h = 0; h < 2; ++h)
    record_track(budget_sequential, h, 5);
  // The stingy partial threw away vertices this master had room for, so its
  // half of the picture is degraded - the tracks are shorter than a sequential
  // run's. What must NOT differ is the arithmetic: every attempted vertex is
  // either kept or counted.
  CHECK(budget_master.tracks_recorded() == 4);
  CHECK(budget_master.vertices().size() + budget_master.vertices_dropped() ==
        4 * 6);
  CHECK(budget_sequential.vertices().size() +
            budget_sequential.vertices_dropped() ==
        2 * 6);
}

TEST_CASE("TrackRecorder refuses to merge with itself", "[transport][tracks]")
{
  TrackRecorder r(TrackCaps{4, 64, 1024});
  record_track(r, 0, 2);
  CHECK_THROWS_AS(r.merge(r), std::invalid_argument);
}

TEST_CASE("TrackRecorder cleared is identical to freshly built",
          "[transport][tracks]")
{
  const TrackCaps caps{3, 4, 9};
  TrackRecorder pooled(caps);
  // Fill it past every cap, leave a track open, then hand it back to the pool.
  for(std::uint64_t h = 0; h < 5; ++h)
    record_track(pooled, h, 6);
  pooled.begin_track(at_history(0));
  pooled.clear();

  CHECK_FALSE(pooled.open());
  CHECK(same_state(pooled, TrackRecorder(caps)));

  // ...and the re-used slot then records exactly what a fresh one does.
  TrackRecorder fresh(caps);
  for(std::uint64_t h = 0; h < 3; ++h)
  {
    record_track(pooled, h, 2);
    record_track(fresh, h, 2);
  }
  CHECK(same_state(pooled, fresh));
}

TEST_CASE("TrackRecorder clone_empty carries the caps and nothing else",
          "[transport][tracks]")
{
  const TrackCaps caps{5, 7, 11};
  TrackRecorder master(caps);
  record_track(master, 0, 3);
  const TrackRecorder clone = master.clone_empty();

  CHECK(clone.caps().max_histories == caps.max_histories);
  CHECK(clone.caps().max_vertices_per_track == caps.max_vertices_per_track);
  CHECK(clone.caps().max_vertices == caps.max_vertices);
  CHECK(same_state(clone, TrackRecorder(caps)));
}

TEST_CASE("track_reserved_bytes is the constructor's own two reservations",
          "[transport][tracks]")
{
  // THE FIGURE HAS ONE HOME AND NOTHING SAID SO. `track_reserved_bytes()`
  // arrived at G4e with a consumer (the CLI's pre-run footprint line) and no
  // check: its comment says it is "the constructor's two `reserve()` calls
  // said once" and that "if a third array is ever reserved beside them, this
  // is what goes wrong", which is a claim about the CONSTRUCTOR that only the
  // constructor can be asked. A reserve dropped or narrowed to a different cap
  // would leave a CLI reporting a bound the recorder does not hold, at exit 0,
  // with every other case in this file green.
  //
  // WHAT IS ASSERTED IS THE PREMISE, not the formula. Repeating
  // `max_vertices * (sizeof(Track) + sizeof(TrackVertex))` here would be the
  // function's own body written twice and would agree with it however wrong it
  // became; the thing the function cannot check about itself is that BOTH
  // arrays really are reserved to the TOTAL cap, which is the sentence its
  // arithmetic is built on. `>=` rather than equality because a vector may
  // reserve more than it was asked for and still be right - what must not
  // happen is an array reserved to less, which would make the printed figure a
  // hope rather than a bound.
  for(const TrackCaps caps : {TrackCaps{}, TrackCaps{2, 3, 12},
                              TrackCaps{5, 7, 11}, TrackCaps{1, 1, 1}})
  {
    const TrackRecorder recorder(caps);
    INFO("max_vertices " << caps.max_vertices);
    CHECK(recorder.vertices().capacity() >= caps.max_vertices);
    CHECK(recorder.tracks().capacity() >= caps.max_vertices);
    // And the figure covers both of them: a formula that had lost one array
    // would come out at or below what that one array alone occupies.
    CHECK(nse::transport::track_reserved_bytes(caps) >
          caps.max_vertices * sizeof(Track));
    CHECK(nse::transport::track_reserved_bytes(caps) >
          caps.max_vertices * sizeof(TrackVertex));
  }
}

TEST_CASE("TrackEnd names one word per reason, all distinct",
          "[transport][tracks]")
{
  const TrackEnd all[] = {TrackEnd::unknown,           TrackEnd::escaped,
                          TrackEnd::absorbed,          TrackEnd::cutoff,
                          TrackEnd::rouletted,         TrackEnd::weight_floor,
                          TrackEnd::terminal_collision};
  std::set<std::string> names;
  for(const TrackEnd e : all)
  {
    const std::string name = nse::transport::track_end_name(e);
    INFO(name);
    CHECK_FALSE(name.empty());
    names.insert(name);
  }
  CHECK(names.size() == 7);
}
