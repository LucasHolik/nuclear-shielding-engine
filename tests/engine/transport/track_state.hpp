#pragma once

// WHAT "THE SAME TRACKS" MEANS, spelled once (Phase 9 G4).
//
// Three files need it and they need the SAME one: test_track_recorder.cpp
// compares a merged recorder against a sequential one, test_chunk_partial.cpp
// compares what came out of a fold against what went into it, and
// test_track_reduction.cpp compares eight thread/chunk configurations of a
// whole run against each other. That last one is the G4c gate, and RP3 is the
// reason this is a comparison over the WHOLE STATE rather than over the track
// count: a count matching across two chunk sizes is exactly what a wrong
// prefix would also do.
//
// So "the same" is: the two flat arrays element for element - every vertex's
// position and energy, every track's history, species, end reason, truncated
// flag, start energy, start weight and vertex RANGE - and the three counters.
// The counters are not decoration: a merge that silently lost a drop count
// would pass a comparison over the track list alone, and that is the half of
// "never truncate the picture without saying so" that is easiest to drop.
//
// `track_state_difference` IS THE DEFINITION AND `same_state` READS IT, rather
// than two functions that could drift: a caller comparing eight arms wants to
// be told WHICH field of WHICH track moved, and a caller asserting a pooled
// recorder is a fresh one wants a bool.

#include "nse/transport/particle.hpp"
#include "nse/transport/track_recorder.hpp"

#include <cstddef>
#include <cstdint>
#include <string>

namespace nse_test
{

// The first field that differs, named, or "" when the two recorders hold
// identical state.
inline std::string
track_state_difference(const nse::transport::TrackRecorder &a,
                       const nse::transport::TrackRecorder &b)
{
  using nse::transport::Track;
  const auto at = [](std::size_t i) {
    return " (index " + std::to_string(i) + ")";
  };
  if(a.tracks_recorded() != b.tracks_recorded())
    return "tracks_recorded " + std::to_string(a.tracks_recorded()) + " vs " +
           std::to_string(b.tracks_recorded());
  if(a.tracks_dropped() != b.tracks_dropped())
    return "tracks_dropped " + std::to_string(a.tracks_dropped()) + " vs " +
           std::to_string(b.tracks_dropped());
  if(a.vertices_dropped() != b.vertices_dropped())
    return "vertices_dropped " + std::to_string(a.vertices_dropped()) + " vs " +
           std::to_string(b.vertices_dropped());
  if(a.vertices().size() != b.vertices().size())
    return "vertex count " + std::to_string(a.vertices().size()) + " vs " +
           std::to_string(b.vertices().size());
  for(std::size_t i = 0; i < a.tracks().size(); ++i)
  {
    const Track &x = a.tracks()[i];
    const Track &y = b.tracks()[i];
    if(x.history != y.history)
      return "track history" + at(i);
    if(x.species != y.species)
      return "track species" + at(i);
    if(x.end != y.end)
      return "track end reason" + at(i);
    if(x.truncated != y.truncated)
      return "track truncated flag" + at(i);
    if(x.start_energy != y.start_energy)
      return "track start energy" + at(i);
    if(x.start_weight != y.start_weight)
      return "track start weight" + at(i);
    if(x.first_vertex != y.first_vertex)
      return "track first vertex" + at(i);
    if(x.vertex_count != y.vertex_count)
      return "track vertex count" + at(i);
  }
  for(std::size_t i = 0; i < a.vertices().size(); ++i)
  {
    // `==` on doubles deliberately, here and above: a tolerance would pass
    // exactly the difference these comparisons exist to refuse. Nothing in the
    // reduction recomputes a vertex - a merge copies it - so two runs that
    // recorded the same flight hold the same bits.
    if(!(a.vertices()[i].position == b.vertices()[i].position))
      return "vertex position" + at(i);
    if(a.vertices()[i].energy != b.vertices()[i].energy)
      return "vertex energy" + at(i);
  }
  return {};
}

inline bool same_state(const nse::transport::TrackRecorder &a,
                       const nse::transport::TrackRecorder &b)
{
  return track_state_difference(a, b).empty();
}

// A parent at a distinctive position, so a vertex that came from the wrong
// place is visible rather than plausible.
inline nse::transport::Particle at_history(
    std::uint64_t history,
    nse::transport::ParticleType type = nse::transport::ParticleType::photon)
{
  nse::transport::Particle p;
  p.type = type;
  p.history = history;
  p.energy = 1.0 + static_cast<double>(history);
  p.weight = 0.5 + 0.25 * static_cast<double>(history);
  p.position = {static_cast<double>(history), 0.0, 0.0};
  return p;
}

// One synthetic track for `history`: the entry vertex plus `moves` scored
// moves, each a step of 1 cm in +z losing 0.1 MeV.
inline void record_track(
    nse::transport::TrackRecorder &r, std::uint64_t history, std::size_t moves,
    nse::transport::TrackEnd reason = nse::transport::TrackEnd::escaped,
    nse::transport::ParticleType type = nse::transport::ParticleType::photon)
{
  const nse::transport::Particle p = at_history(history, type);
  r.begin_track(p);
  for(std::size_t i = 0; i < moves; ++i)
    r.vertex({p.position.x, 0.0, static_cast<double>(i + 1)},
             p.energy - 0.1 * static_cast<double>(i + 1));
  r.end_track(reason);
}

} // namespace nse_test
