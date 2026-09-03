#pragma once

// TrackRecorder (Phase 9 G4) — the ordered list of positions a particle
// actually visited, kept so that a viewer can draw the thing the numbers are
// about.
//
// IT IS NOT A TALLY, AND ALMOST NOTHING FROM THE TALLY STACK CARRIES OVER.
// Every tally in this project REDUCES: a history's whole journey collapses
// into a number in a bin, and by the time the run is over the journey is gone.
// A track is not a sample of anything, it is a RECORD, and its correctness
// criterion is not statistical but literal - the polyline either is where the
// particle went or it is not. So there is no accumulator here, no variance, no
// normalisation and no settle. What DOES carry over is the SHAPE of the merge
// chain - clone_empty() / merge() / clear() - because that is what lets a
// recorder ride the chunked reduction as a ChunkPartial member exactly as the
// tallies do.
//
// CONCRETE, NOT AN INTERFACE (G4-D1). `vertex()` is called once per scored
// move, which on the cask is millions of times a second; CLAUDE.md's hot-path
// rule allows a virtual call per COLLISION and forbids one per flight step, so
// a polymorphic sink is ruled out by the standing rule rather than by
// preference. The loops hold a raw pointer to this type exactly as they hold
// raw pointers to tallies: OFF IS A NULL POINTER, on is a predictable branch
// and an append into a vector whose capacity was reserved at construction.
// Being concrete also buys the merge chain, which a caller-subclassed sink
// could not have: a sink cannot be cloned per chunk, and the alternative -
// one shared recorder behind a mutex - would put a lock on the hot path and
// make the output order a race.
//
// TWO FLAT ARRAYS (G4-D9). A vector-of-vectors would allocate per track in a
// loop that creates a track per secondary, which is the allocation-per-event
// the hot-path rules exist to keep out. Instead one array of vertices and one
// of tracks, each track naming a RANGE in the vertex array - the data-oriented
// shape, and a merge that is two appends plus one index shift.
//
// WHAT A VERTEX IS (G4-D4): the end of a SCORED MOVE, not of a step and not of
// every position assignment. The loops assign p.position at more places than
// they score at (void hops, the split copy's boundary bump), and every skipped
// assignment moves the particle ALONG ITS CURRENT DIRECTION with no rotation
// before the next scored move - so every skipped position lies ON the segment
// between the two recorded vertices that bracket it, and the polyline stays
// geometrically exact. A track is therefore the entry position and energy at
// begin_track(), then one vertex per scored move, and nothing else.
//
// WHAT A VERTEX CARRIES (G4-D5): position and energy, not weight. Weight
// changes mid-track under implicit capture, roulette and splitting, so a
// per-vertex weight would be honest and would also grow the vertex by a QUARTER
// for a consumer nobody has - 32 bytes to 40, measured at G4e T13, where the
// figure this comment used to give ("a third") was checked against sizeof for
// the first time. The track's START weight is on the track, which is
// what a filter ("show me the tracks that mattered") needs.
//
// A SEGMENT'S ENERGY IS ITS LAST VERTEX'S - and G4-D5 says FIRST, which is one
// off. CORRECTED HERE AT G4b, on the measurement rather than on the reading:
// the substance of D5 is that a segment carries the energy the flux tally
// booked for it, and it gets that by pushing the vertex AT the flux score with
// the energy the score used. But the vertex pushed beside segment i's score is
// segment i's ENDPOINT, not its start, so it is the segment ARRIVING at a
// vertex that shares that vertex's energy. The entry vertex agrees with both
// readings - it carries the particle's entry energy, which is also the first
// segment's - so the difference only appears from the second segment on, where
// it is real: after a Compton scatter the outgoing segment is booked at a lower
// energy than the one that arrived at the same point.
// Pinned, not argued: a BINNED flux tally's per-bin track length is reproduced
// exactly by folding the polyline into the same bins under this reading and
// NOT under the other (test_track_flight.cpp, "a segment carries the energy the
// flux tally booked for it", which asserts the disagreement as its own
// control). G6 therefore colours the segment from vertex i-1 to vertex i by
// VERTEX i's energy.
//
// DETERMINISM, AND IT IS STRONGER THAN ANY TALLY'S (G4-D6). Tracks accumulate
// within a partial in history order and partials merge in ascending chunk
// index, so the merged list is in ascending history order whatever the chunk
// size and whatever the thread count. Truncation keeps a PREFIX of that order,
// so the recorded set is a function of the three caps ALONE - invariant under
// the chunk size as well as the thread count, which no tally is (the chunk
// selects a tally's summation order). It is the one place in the project where
// that is true.

#include "nse/core/vec3.hpp"
#include "nse/transport/particle.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace nse::transport
{

// How a track ended, named for what a viewer would want to distinguish rather
// than for how the loop spelled its `break` (G4-D7). `unknown` is the local's
// initial value and never a recorded one: a Debug assertion in end_track()
// turns a loop exit that forgot to name its reason into a failing test rather
// than into a wrong colour, which is the only thing that can police a field no
// total checks (G4-O5 - nothing reads it until G6). The other way a loop could
// leave one behind - a track abandoned rather than ended - is caught in every
// build instead, at the merge door: see `unfinished_`.
enum class TrackEnd : std::uint8_t
{
  unknown = 0,
  escaped,
  absorbed,
  cutoff,    // energy floor, or a material's data window
  rouletted, // low-weight roulette, or an importance-crossing kill
  weight_floor,
  terminal_collision,
};

// The ONE spelling of these reasons, beside the enum, for the reason
// tally_slot_name sits beside the slot list: the CLI's track export and any
// later viewer both need a word for each, and two places that invent one
// independently is how a run's report and its documentation come to disagree.
inline const char *track_end_name(TrackEnd reason)
{
  switch(reason)
  {
  case TrackEnd::unknown:
    return "unknown";
  case TrackEnd::escaped:
    return "escaped";
  case TrackEnd::absorbed:
    return "absorbed";
  case TrackEnd::cutoff:
    return "cutoff";
  case TrackEnd::rouletted:
    return "rouletted";
  case TrackEnd::weight_floor:
    return "weight_floor";
  case TrackEnd::terminal_collision:
    return "terminal_collision";
  }
  return "unknown";
}

struct TrackVertex
{
  core::Vec3 position{}; // cm
  // MeV: the energy the flux tally booked for the segment ARRIVING here - the
  // particle's energy on reaching this point, before whatever happened at it.
  // On the entry vertex, which no segment arrives at, it is the energy the
  // track started with, and that is also the first segment's. See the
  // correction to G4-D5 in the header block above.
  double energy = 0.0;
};

// One particle's path, from the moment a loop received it to the moment it
// died. A HISTORY is a set of tracks - the primary plus every secondary -
// linked by the shared history index; the stack's LIFO drain order fixes the
// order they are recorded in. No parent/child link is recorded, because
// nothing G5 or G6 asks for needs one and a field with no consumer is a field
// with no test (G4-D3).
struct Track
{
  std::uint64_t history = 0;
  ParticleType species = ParticleType::photon;
  TrackEnd end = TrackEnd::unknown;
  // Did this track lose vertices to a cap? Never silent: the recorder's two
  // drop counters say how much went, and this says which tracks it went from.
  bool truncated = false;
  double start_energy = 0.0;
  double start_weight = 1.0;
  // The track's vertices are [first_vertex, first_vertex + vertex_count) in
  // the recorder's vertex array. Always at least one: the entry vertex, which
  // is what makes `max_vertices` a bound on the TRACK count too.
  std::size_t first_vertex = 0;
  std::size_t vertex_count = 0;
};

// The three caps, and they are the whole of what decides what a run records.
//
// DEFAULTS ARE CONSTRUCTIBLE AND USEFUL, on the argument G3-D9 made for the
// mesh: flipping a scenario's `enabled` on a defaulted section should yield a
// usable handful of tracks rather than a refusal. They are also small on
// purpose (G4-O2): a recorder rides the reduction pool, so its footprint is
// multiplied by `sim::reduction_pool_slots()` exactly as a tally's is, and the
// bound below has to stay unremarkable at a realistic thread count.
struct TrackCaps
{
  // Record only particles whose history index is below this. Deterministic by
  // INDEX, so which tracks exist never depends on how the work was divided.
  std::uint64_t max_histories = 8;
  // A track that reaches this stops appending and is marked truncated.
  std::size_t max_vertices_per_track = 2048;
  // The total, across every track. This is the cap that makes the footprint a
  // BOUND rather than a hope, and the one that has to truncate a PREFIX for
  // the output to stay chunk-invariant.
  std::size_t max_vertices = 20000;

  // Three integers ARE a value, so comparing two of them is the operation this
  // type was missing rather than one added for a caller. It arrived at G4d,
  // where sim::TrackSpec holds a TrackCaps whole rather than restating its
  // fields (scenario.hpp) and therefore needs one to compare a scenario by
  // value; the merge door's own gate check compares one field and is unchanged.
  // Declared as a hidden friend, so this stays an aggregate: `TrackCaps{8, 512,
  // 4096}` is how nearly every test spells one.
  friend bool operator==(const TrackCaps &, const TrackCaps &) = default;
};

// What one recorder RESERVES at these caps, in bytes - the constructor's two
// `reserve()` calls said once, in the layer that owns the caps.
//
// IT IS NOT COMPUTED BY ITS CONSUMER, and that is the whole reason it exists.
// The CLI prints this figure before a recording run exactly as it prints a
// mesh's, and the tally layer already answered this question for itself
// (`kBytesPerAccumulator`, mesh_tally.hpp): a byte count spelled once in the
// layer that owns the type and again in the tool that reports it is a figure
// free to disagree the day a record grows a field. Both arrays are reserved to
// `max_vertices` - see the constructor for why the TRACK array is too - so if a
// third array is ever reserved beside them, this is what goes wrong, where a
// literal in a CLI would have stayed quietly right-looking and short.
//
// It is the RESERVATION and not the occupancy: a recorder allocates this much
// at construction whatever it goes on to record, which is what makes the caps a
// memory BOUND rather than a hope (G4-O2).
inline constexpr std::size_t track_reserved_bytes(const TrackCaps &caps)
{
  return caps.max_vertices * (sizeof(Track) + sizeof(TrackVertex));
}

class TrackRecorder final
{
public:
  // Throws std::invalid_argument on a zero cap. A cap of zero records nothing,
  // which is what a scenario's `enabled = false` already says - accepting it
  // here would give the same run two spellings, one of which looks like a
  // recording run and produces nothing.
  explicit TrackRecorder(TrackCaps caps = {}) : caps_(caps)
  {
    if(caps_.max_histories == 0 || caps_.max_vertices_per_track == 0 ||
       caps_.max_vertices == 0)
      throw std::invalid_argument(
          "TrackRecorder: every cap must be at least 1 (max_histories " +
          std::to_string(caps_.max_histories) + ", max_vertices_per_track " +
          std::to_string(caps_.max_vertices_per_track) + ", max_vertices " +
          std::to_string(caps_.max_vertices) +
          "). A zero cap is a recording run that records nothing - turn "
          "recording off instead.");
    // Reserved from the caps, so a recording run allocates ONCE and neither
    // array can reallocate under a push in the hot path. Both are reserved to
    // the total cap because that is the only bound the caps give: every
    // recorded track holds at least its entry vertex, so there can never be
    // more tracks than vertices.
    vertices_.reserve(caps_.max_vertices);
    tracks_.reserve(caps_.max_vertices);
  }

  // --- the hot path (inline, one predictable branch each) -------------------

  // Open a track for `p`, taking its entry position and energy as the first
  // vertex. THE CAPACITY GATE IS READ FROM THE PARTICLE the loop already
  // holds (G4-D3): no driver is involved, no begin_history() exists, and which
  // tracks are recorded is a function of the history index and the caps and of
  // nothing else.
  //
  // A particle at or above `max_histories` is OUT OF SCOPE, not dropped: it is
  // what the caller asked for, and counting it would make the drop counters a
  // function of the run's size rather than of the picture's completeness.
  //
  // ONE begin PER end, AND THE RECORDER REMEMBERS RATHER THAN TRUSTS. A loop
  // exit that returns without calling end_track() leaves a track open, and the
  // next particle would otherwise close the hole behind it: the stale track
  // keeps `end == unknown` - the value end_track()'s assertion exists to make
  // unrecordable - and `open()`, the merge door, goes back to reporting a clean
  // recorder, so the half-drawn path is filed beside whole ones exactly as
  // G4-D8 says it must not be. `unfinished_` is sticky, so the door still
  // refuses the chunk however many tracks were begun after the abandoned one.
  //
  // It is a REMEMBERED FLAG rather than an assertion for the reason the
  // distinctness check on the tally slots is a throw rather than an assertion:
  // a guard that only exists in Debug is one the release build does not have,
  // and this one can be driven by a test in both builds precisely because it
  // does not abort the process.
  void begin_track(const Particle &p)
  {
    if(state_ != State::closed)
      unfinished_ = true;
    if(p.history >= caps_.max_histories)
    {
      state_ = State::closed;
      return;
    }
    if(vertices_.size() >= caps_.max_vertices)
    {
      // In scope and no room: a real drop, counted, including the entry
      // vertex it never got. Its later vertices are counted as they arrive.
      ++tracks_dropped_;
      ++vertices_dropped_;
      state_ = State::dropped;
      return;
    }
    Track t;
    t.history = p.history;
    t.species = p.type;
    t.start_energy = p.energy;
    t.start_weight = p.weight;
    t.first_vertex = vertices_.size();
    t.vertex_count = 1;
    tracks_.push_back(t);
    vertices_.push_back({p.position, p.energy});
    state_ = State::recording;
  }

  // The end of ONE scored move. `energy` is the energy the tally booked for
  // the segment that ENDS here - the move just completed - which is what a
  // caller pushing this beside its flux score already has in hand (G4-D5, as
  // corrected in the header block).
  void vertex(const core::Vec3 &position, double energy)
  {
    if(state_ != State::recording)
    {
      if(state_ == State::dropped)
        ++vertices_dropped_;
      return;
    }
    Track &t = tracks_.back();
    if(t.vertex_count >= caps_.max_vertices_per_track ||
       vertices_.size() >= caps_.max_vertices)
    {
      ++vertices_dropped_;
      t.truncated = true;
      return;
    }
    vertices_.push_back({position, energy});
    ++t.vertex_count;
  }

  // Close the open track, whatever happened to it. Called ONCE per loop exit
  // path (G4-D7: one local `TrackEnd reason` assigned before each break, one
  // call after the loop and one at the early return) and harmless when nothing
  // was opened, which is every out-of-scope particle.
  void end_track(TrackEnd reason)
  {
    assert(reason != TrackEnd::unknown &&
           "a loop exit closed a track without naming its end reason");
    if(state_ == State::recording)
      tracks_.back().end = reason;
    state_ = State::closed;
  }

  // --- reading --------------------------------------------------------------

  const std::vector<Track> &tracks() const { return tracks_; }
  const std::vector<TrackVertex> &vertices() const { return vertices_; }
  const TrackCaps &caps() const { return caps_; }

  // The three counters (G4-D6): drops are counted, never silent.
  //
  // `tracks_recorded` is the track array's own size rather than a counter
  // beside it, and deliberately: a merge that refuses an incoming track has to
  // NOT count it, so a separate counter added straight through would over-
  // report exactly where the report matters most. A size cannot disagree with
  // the list it describes.
  std::size_t tracks_recorded() const { return tracks_.size(); }
  std::size_t tracks_dropped() const { return tracks_dropped_; }
  std::size_t vertices_dropped() const { return vertices_dropped_; }

  // A track was begun and not ended. THE OPEN-TRACK RULE IS THE OPEN-HISTORY
  // RULE (G2-D5, G4-D8): a partial holding one is a chunk that did not finish,
  // and merging it is refused at the same door and for the same reason a dirty
  // tally is. `unfinished_` is the same fact about a track that was abandoned
  // EARLIER rather than the one still open now - without it a loop that skipped
  // one end_track() and then began the next track would present a clean
  // recorder at the door.
  bool open() const { return unfinished_ || state_ != State::closed; }

  // --- the merge chain (G2-D4's shape, none of its arithmetic) --------------

  // A recorder with the same caps and nothing in it.
  TrackRecorder clone_empty() const { return TrackRecorder(caps_); }

  // Fold another recorder's tracks onto the end of this one's, applying THIS
  // recorder's two vertex budgets to whatever arrives and refusing anything
  // gated at a different history cap. Callers merge in ascending chunk index,
  // which is what makes the result a function of the caps alone.
  //
  // THE TWO VERTEX CAPS ARE A BUDGET, AND UNEQUAL ONES ARE NOT REFUSED, on the
  // argument MeshTally's cap makes: a partial capped at the total cap merges
  // IDENTICALLY to one that was not, because the master's own truncation keeps
  // a prefix of the same order either way. That is exactly why a partial's own
  // cap can be the total cap - a memory bound and nothing more. An incoming
  // track can only ever lose vertices here, never gain them, so mixing them
  // degrades the picture rather than corrupting it - AND THE COUNTERS STAY
  // EXACT IN BOTH DIRECTIONS, which is the half that matters: whatever the
  // incoming recorder refused it counted itself, whatever this one cuts it
  // counts below, so kept + dropped is the same number of ATTEMPTED vertices
  // however the budgets were split.
  //
  // `max_histories` IS REFUSED, BECAUSE IT IS NOT A BUDGET. It says WHICH
  // picture this is, which makes it SHAPE - the same line MeshTally draws
  // between its grid (refused) and its accumulator cap (absorbed). Filtering an
  // out-of-scope track at this door fixes only the half that can be seen: the
  // DROP COUNTERS are totals with no history attached, so a master gated at 2
  // that folded in a partial gated at 100 would import drops belonging to
  // histories it does not record, and report a picture that is whole for its
  // scope as truncated - decision 1's failure mode exactly, and the one thing
  // no merge can reconcile afterwards. Two gates are two pictures; the pool
  // never has two, because clone_empty() carries the caps.
  void merge(const TrackRecorder &other)
  {
    if(this == &other)
      throw std::invalid_argument(
          "TrackRecorder::merge: merging with itself. Every track would be "
          "appended to the list it was read from - merge a DISJOINT set of "
          "histories in, or nothing at all.");
    if(open() || other.open())
      throw std::invalid_argument(
          "TrackRecorder::merge: a track is unfinished - either still open, or "
          "begun and then abandoned by the next begin_track() instead of "
          "closed by an end_track(). A partial holding one is a chunk that did "
          "not finish, and merging it would file a half-drawn path beside "
          "whole ones - close every track before folding, the way a tally "
          "commits every history.");
    if(caps_.max_histories != other.caps_.max_histories)
      throw std::invalid_argument(
          "TrackRecorder::merge: the two recorders are pictures of different "
          "history sets (max_histories " +
          std::to_string(caps_.max_histories) + " and " +
          std::to_string(other.caps_.max_histories) +
          "). The two vertex caps are a budget and are absorbed here; the "
          "history gate is not one - it says which histories the picture is "
          "OF, and the drop counters are totals that carry no history, so "
          "folding one gate's totals into another's would report a whole "
          "picture as truncated. Build the partial with clone_empty(), which "
          "carries the caps.");

    // The common case, and the one G4-D9 describes: everything fits, so the
    // whole vertex array is one append and the whole track array is another
    // with one index shift. Two cap comparisons stand in for the per-track
    // work below - each says the incoming recorder could not hold a track this
    // one would have to cut - and the pool satisfies both by construction,
    // because clone_empty() carries the caps. The third cap needs no
    // comparison here: the door above has already made the two gates equal, so
    // no arriving track can be out of this recorder's scope.
    if(vertices_.size() + other.vertices_.size() <= caps_.max_vertices &&
       other.caps_.max_vertices_per_track <= caps_.max_vertices_per_track)
    {
      const std::size_t shift = vertices_.size();
      vertices_.insert(vertices_.end(), other.vertices_.begin(),
                       other.vertices_.end());
      for(Track t : other.tracks_)
      {
        t.first_vertex += shift;
        tracks_.push_back(t);
      }
    }
    else
    {
      for(const Track &t : other.tracks_)
      {
        std::size_t take =
            std::min(t.vertex_count, caps_.max_vertices_per_track);
        bool cut = take < t.vertex_count;
        const std::size_t room = caps_.max_vertices - vertices_.size();
        if(take > room)
        {
          take = room;
          cut = true;
        }
        if(take == 0)
        {
          // No room at all: the track itself is refused, and every vertex it
          // held is a dropped vertex. This is the prefix truncation that keeps
          // the output chunk-invariant.
          ++tracks_dropped_;
          vertices_dropped_ += t.vertex_count;
          continue;
        }
        Track copy = t;
        copy.first_vertex = vertices_.size();
        copy.vertex_count = take;
        copy.truncated = t.truncated || cut;
        vertices_.insert(vertices_.end(),
                         other.vertices_.begin() +
                             static_cast<std::ptrdiff_t>(t.first_vertex),
                         other.vertices_.begin() + static_cast<std::ptrdiff_t>(
                                                       t.first_vertex + take));
        tracks_.push_back(copy);
        vertices_dropped_ += t.vertex_count - take;
      }
    }

    // ...plus whatever the incoming recorder had already refused itself, which
    // is what makes the totals equal a single sequential run's at any chunk
    // size: what it dropped stayed dropped, and what this merge refused is
    // added above.
    tracks_dropped_ += other.tracks_dropped_;
    vertices_dropped_ += other.vertices_dropped_;
  }

  // Empty again, ready for the next chunk. Cleared rather than destroyed, so
  // the pool re-uses the allocation - and a cleared recorder is identical to a
  // freshly built one, including its open/closed state.
  void clear()
  {
    vertices_.clear();
    tracks_.clear();
    tracks_dropped_ = 0;
    vertices_dropped_ = 0;
    state_ = State::closed;
    unfinished_ = false;
  }

private:
  enum class State : std::uint8_t
  {
    closed,    // no track open
    recording, // a track is open and is being written
    dropped,   // a track is open, was in scope, and had no room
  };

  TrackCaps caps_;
  std::vector<TrackVertex> vertices_;
  std::vector<Track> tracks_;
  std::size_t tracks_dropped_ = 0;
  std::size_t vertices_dropped_ = 0;
  State state_ = State::closed;
  // A track was begun and abandoned - opened, then left behind by a second
  // begin_track() instead of closed by an end_track(). Sticky until clear(),
  // because that is the whole point: the state machine above has already moved
  // on to the next track by the time the merge door asks.
  bool unfinished_ = false;
};

} // namespace nse::transport
