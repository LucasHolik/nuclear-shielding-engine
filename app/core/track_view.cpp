#include "track_view.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace nse::app
{
namespace
{

using transport::ParticleType;

// The four species a track can be, with the colours the legend and the GPU
// share. Chosen to stay apart under the intensity ramp and to sit clear of the
// shells' own palette (the storage cask's greys, oranges and blues).
constexpr TrackSpeciesColor kSpeciesColors[] = {
    {ParticleType::photon, "photon", {1.00f, 0.93f, 0.45f}},
    {ParticleType::electron, "electron", {0.35f, 0.75f, 1.00f}},
    {ParticleType::positron, "positron", {1.00f, 0.45f, 0.85f}},
    {ParticleType::neutron, "neutron", {0.35f, 0.95f, 0.45f}},
};

// How much of the track order stays lit behind the fade's head. The whole of
// it, so the sweep is a gradient over the picture rather than a window that
// hides most of it.
constexpr double kFadeSpanFraction = 1.0;

} // namespace

std::span<const TrackSpeciesColor> track_species_colors()
{
  return {kSpeciesColors, std::size(kSpeciesColors)};
}

std::array<float, 3> track_species_color(ParticleType species)
{
  for(const TrackSpeciesColor &entry : kSpeciesColors)
    if(entry.species == species)
      return entry.color;
  // Unreachable for every enumerator above, and a neutral grey rather than a
  // throw if a fifth is ever added: a picture drawn in the wrong colour is a
  // finding, a viewer that aborts mid-frame is an outage.
  return {0.75f, 0.75f, 0.75f};
}

const char *track_species_name(ParticleType species)
{
  for(const TrackSpeciesColor &entry : kSpeciesColors)
    if(entry.species == species)
      return entry.name;
  return "unknown";
}

TrackIntensityRange track_intensity_range(double top_MeV, double bottom_MeV)
{
  TrackIntensityRange range;
  range.top_MeV = top_MeV;
  range.bottom_MeV = bottom_MeV;
  if(!std::isfinite(top_MeV) || !std::isfinite(bottom_MeV))
  {
    range.note = "intensity range unavailable: an endpoint is not a number";
    return range;
  }
  if(bottom_MeV <= 0.0)
  {
    // The mapping is logarithmic and zero has no place on it. A cutoff of zero
    // is a scenario a user can type, so it is answered rather than guarded
    // against downstream.
    range.note = "intensity range unavailable: the transport cutoff is not "
                 "above zero, and the scale is logarithmic";
    return range;
  }
  if(!(top_MeV > bottom_MeV))
  {
    range.note = "intensity range unavailable: the source energy is not above "
                 "the transport cutoff";
    return range;
  }
  range.available = true;
  return range;
}

float track_intensity(const TrackIntensityRange &range, double energy_MeV)
{
  if(!range.available)
    return 1.0f; // full intensity: the paths, with no claim about their energy
  if(!std::isfinite(energy_MeV) || energy_MeV <= 0.0)
    return 0.0f;
  const double span = std::log(range.top_MeV) - std::log(range.bottom_MeV);
  const double at = (std::log(energy_MeV) - std::log(range.bottom_MeV)) / span;
  if(!std::isfinite(at))
    return 0.0f;
  return static_cast<float>(std::clamp(at, 0.0, 1.0));
}

TrackSegments build_track_segments(const TracksSnapshot &tracks,
                                   const RenderMapping &mapping,
                                   const TrackIntensityRange &range)
{
  TrackSegments out;
  out.tracks = tracks.tracks.size();
  // Two ends per segment, and a track of n vertices has n-1 of them.
  std::size_t segments = 0;
  for(const TracksSnapshot::Track &track : tracks.tracks)
    segments += track.vertex_count > 1 ? track.vertex_count - 1 : 0;
  out.vertices.reserve(segments * 2);

  // Each vertex is converted ONCE and used by the segment arriving at it and
  // the one leaving it - a track of n vertices does n conversions, not 2(n-1).
  std::vector<std::array<float, 3>> positions;
  for(std::size_t t = 0; t < tracks.tracks.size(); ++t)
  {
    const TracksSnapshot::Track &track = tracks.tracks[t];
    if(track.vertex_count < 2)
    {
      // No segment, and still counted: the panel lists it and the picture says
      // how many paths it could not draw a line for.
      ++out.tracks_without_segment;
      continue;
    }
    positions.clear();
    positions.reserve(track.vertex_count);
    bool representable = true;
    for(std::size_t v = 0; v < track.vertex_count && representable; ++v)
    {
      const transport::TrackVertex &vertex =
          tracks.vertices[track.first_vertex + v];
      const auto p = render_position(vertex.position, mapping);
      if(!p)
        representable = false;
      else
        positions.push_back(*p);
    }
    if(!representable)
    {
      // REFUSE THE WHOLE BUFFER, never the representable prefix (D-D2). A
      // subset shown as the whole picture is what B-D3 refuses, and it is the
      // rule `set_cylinders` already keeps for the shells.
      out.vertices.clear();
      out.tracks_without_segment = 0;
      out.valid = false;
      out.message = "Track picture unavailable: a recorded vertex cannot be "
                    "represented under this view's coordinate mapping. The "
                    "whole picture is cleared rather than drawn in part.";
      return out;
    }
    const std::array<float, 3> color = track_species_color(track.species);
    const float ordinal = static_cast<float>(t);
    for(std::size_t v = 1; v < track.vertex_count; ++v)
    {
      // THE SEGMENT'S ENERGY IS ITS END VERTEX'S (D-R2), carried by BOTH of its
      // ends, so nothing interpolates an energy across a collision.
      const float intensity = track_intensity(
          range, tracks.vertices[track.first_vertex + v].energy);
      out.vertices.push_back({positions[v - 1], color, intensity, ordinal});
      out.vertices.push_back({positions[v], color, intensity, ordinal});
    }
  }
  return out;
}

TrackDisplayCost track_display_cost(const TracksSnapshot &tracks)
{
  TrackDisplayCost cost;
  for(const TracksSnapshot::Track &track : tracks.tracks)
    cost.segments += track.vertex_count > 1 ? track.vertex_count - 1 : 0;
  cost.staging_bytes = cost.segments * 2 * sizeof(TrackSegmentVertex);
  cost.gpu_bytes = cost.staging_bytes;
  return cost;
}

std::shared_ptr<const TracksSnapshot>
visible_tracks(const SceneSelection &selection, const RunSnapshot *frame)
{
  if(!selection.overlays_allowed || selection.run_id == 0 || frame == nullptr)
    return nullptr;
  // THE RUN IDENTITY IS THE FENCE (G6-D2): a result picture has one run, and a
  // payload from another would put yesterday's tracks inside a different
  // shield.
  if(frame->run_id != selection.run_id)
    return nullptr;
  return frame->tracks;
}

bool TrackUploadKey::update(const std::shared_ptr<const TracksSnapshot> &tracks,
                            std::uint64_t run_id, const RenderMapping &mapping)
{
  if(!initial_ && tracks == tracks_ && run_id == run_id_ && mapping == mapping_)
    return false;
  // RETAINED, not compared and dropped: a released payload's address can be
  // handed straight back by the allocator, so holding it alive is what makes
  // the comparison identity rather than coincidence.
  tracks_ = tracks;
  run_id_ = run_id;
  mapping_ = mapping;
  initial_ = false;
  return true;
}

void advance_track_fade(TrackDisplay &display, double frame_seconds)
{
  if(!display.fade || display.paused)
    return;
  if(!std::isfinite(frame_seconds) || frame_seconds <= 0.0)
    return;
  const double next = display.seconds + frame_seconds;
  // A clock that has run long enough to lose its resolution is reset rather
  // than left to drift: this is an animation, and where in the sweep it
  // restarts is not information.
  display.seconds = std::isfinite(next) && next < 1e12 ? next : 0.0;
}

TrackFadeUniform track_fade_uniform(const TrackDisplay &display,
                                    std::size_t tracks)
{
  TrackFadeUniform out;
  if(!display.fade || tracks == 0)
    return out;
  const double ordinals = static_cast<double>(tracks);
  const double sweep = display.sweep_seconds;
  if(!std::isfinite(sweep) || sweep <= 0.0 || !std::isfinite(display.seconds))
    return out;
  const double phase = std::fmod(display.seconds / sweep, 1.0);
  if(!std::isfinite(phase))
    return out;
  out.active = true;
  out.head = static_cast<float>((phase < 0.0 ? phase + 1.0 : phase) * ordinals);
  out.ordinals = static_cast<float>(ordinals);
  out.span = static_cast<float>(ordinals * kFadeSpanFraction);
  return out;
}

const char *track_picture_name(TrackPicture picture)
{
  switch(picture)
  {
  case TrackPicture::no_run:
    return "no run";
  case TrackPicture::recording_off:
    return "recording off";
  case TrackPicture::waiting:
    return "waiting";
  case TrackPicture::arriving:
    return "arriving";
  case TrackPicture::empty:
    return "empty";
  case TrackPicture::complete:
    return "complete";
  case TrackPicture::cancelled:
    return "cancelled";
  case TrackPicture::failed:
    return "failed";
  }
  return "no run";
}

TracksView tracks_view(RunState state, const RunInvariants *invariants,
                       const RunSnapshot *frame, const SnapshotRequest &request)
{
  TracksView view;
  view.budget = request.max_tracks;

  if(state == RunState::failed)
  {
    // LABELLED FAILED, with no picture claimed for it (D-D6). `refresh_pending`
    // is deliberately not read anywhere here: after a run that threw it never
    // clears, so an "updating" label hung on it would be permanent - which is
    // the G6c carry-over this state closes.
    view.picture = TrackPicture::failed;
    view.note = "The run failed, so there is no track picture to show.";
    return view;
  }
  if(invariants == nullptr || frame == nullptr)
  {
    view.note = "No run yet - press Run to record tracks.";
    return view;
  }

  view.available = true;
  view.recording = invariants->has_tracks;
  view.intensity = track_intensity_range(invariants->source_top_MeV,
                                         invariants->energy_cutoff_MeV);
  view.history_gate = invariants->track_caps.max_histories;
  view.max_vertices_per_track = invariants->track_caps.max_vertices_per_track;
  view.max_vertices = invariants->track_caps.max_vertices;

  if(!view.recording)
  {
    view.picture = TrackPicture::recording_off;
    view.note = "This scenario records no tracks - switch the recorder on in "
                "the Tallies panel and run again.";
    return view;
  }
  if(!frame->has_tracks())
  {
    view.picture = TrackPicture::waiting;
    view.note = "Recording - no tracks copied into a frame yet.";
    return view;
  }

  const TracksSnapshot &payload = *frame->tracks;
  view.has_payload = true;
  view.tracks_recorded = payload.total_tracks;
  view.vertices_recorded = payload.total_vertices;
  view.tracks_dropped = payload.tracks_dropped;
  view.vertices_dropped = payload.vertices_dropped;
  view.tracks_shown = payload.tracks.size();
  view.vertices_shown = payload.vertices.size();
  view.tracks_omitted = payload.total_tracks > payload.tracks.size()
                            ? payload.total_tracks - payload.tracks.size()
                            : 0;
  view.cost = track_display_cost(payload);

  // THE RUN STATE IS READ AS WELL AS THE PAYLOAD (D-R9). `complete` is false on
  // a collected run cancelled before the freeze, so a panel reading it alone
  // would say "arriving" about a run that has ended.
  const bool live = state == RunState::running ||
                    state == RunState::cancelling ||
                    state == RunState::compiling;
  if(live && !payload.complete)
  {
    view.picture = TrackPicture::arriving;
    view.note = "Tracks arriving - the recorded set is complete once the "
                "history gate's chunk has merged.";
  }
  else if(!payload.complete)
  {
    view.picture = TrackPicture::cancelled;
    view.note = "The run ended before the recorded set was complete, so this "
                "is the part of it that was copied.";
  }
  else if(payload.total_tracks == 0)
  {
    view.picture = TrackPicture::empty;
    view.note = "No tracks were recorded - every history this run transported "
                "was outside the recorder's history gate.";
  }
  else
  {
    view.picture = TrackPicture::complete;
    view.note = "The recorded set is complete.";
  }

  view.rows.reserve(payload.tracks.size());
  for(const TracksSnapshot::Track &track : payload.tracks)
  {
    TrackRow row;
    row.history = track.history;
    row.species = track.species;
    row.species_name = track_species_name(track.species);
    row.end_reason = transport::track_end_name(track.end);
    row.truncated = track.truncated;
    row.start_weight = track.start_weight;
    // The ENTRY vertex's energy, read rather than added to the payload.
    row.start_energy_MeV =
        track.vertex_count > 0 && track.first_vertex < payload.vertices.size()
            ? payload.vertices[track.first_vertex].energy
            : 0.0;
    row.vertices = track.vertex_count;
    row.segments = track.vertex_count > 1 ? track.vertex_count - 1 : 0;
    row.color = track_species_color(track.species);
    view.rows.push_back(row);
  }
  return view;
}

} // namespace nse::app
