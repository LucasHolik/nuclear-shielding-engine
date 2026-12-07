#pragma once

// TrackView (Phase 9 G6d): the recorded tracks turned into a picture, with the
// window taken off.
//
// WHAT THIS FILE IS FOR. `TracksSnapshot` already carries everything a viewer
// needs - the kept tracks, their vertices, both totals and both recorder drop
// counters - copied once at the freeze by the publisher and re-taken by the
// controller only when the standing copy cannot answer the budget. Nothing here
// copies, reads a recorder, or touches the engine: this is the half BELOW that
// payload - the flat vertex buffer a renderer uploads, the colours and the
// intensity a legend and the GPU must agree about, and the derived state a
// panel formats. Every one of them is a pure function with a case in
// tests/app/, and none of them needs a window (G6-D1, D-D1).
//
// A SEGMENT'S ENERGY IS ITS LAST VERTEX'S, SO THE PICTURE CANNOT BE A LINE
// STRIP (D-R2). track_recorder.hpp corrects G4-D5 on this in its own words and
// test_track_flight.cpp pins it against a binned flux tally: the vertex pushed
// beside segment i's score is that segment's ENDPOINT, so the segment ARRIVING
// at a vertex carries that vertex's energy. A GL_LINE_STRIP with per-vertex
// colour interpolates between two vertices, so after a Compton scatter it would
// paint the outgoing segment partly at the energy the incoming one was booked
// at - the exact reading the engine's own case asserts is wrong. Flat GL_LINES
// pairs with BOTH endpoints carrying the segment's own energy is the shape that
// cannot express the defect, and it is also what makes joining two tracks
// impossible by accident.
//
// INTENSITY IS PRESENTATION AND NEVER A PHYSICAL CLAIM (D-D3): no unit, no
// error bar, and no colour standing in for a number a panel should print. The
// range it is taken over is the RUN's own and is a per-run constant - never a
// function of the payload, so a track cannot change colour because the display
// budget moved.

#include "camera.hpp"
#include "run_snapshot.hpp"
#include "run_state.hpp"

#include "nse/transport/particle.hpp"
#include "nse/transport/track_recorder.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace nse::app
{

// --- the colours, said once (D-D3) -----------------------------------------

// ONE TABLE, READ BY THE LEGEND AND BY THE UPLOADED VERTICES ALIKE - G6-D7's
// rule for the heatmap's colour table, inherited here rather than reinvented.
// Two tables would be two tables free to disagree, which is exactly the drift
// the mesh slice's axis rule spent a review pass removing one seam over.
//
// THE NAME IS HERE TOO, AND IT IS CHECKED RATHER THAN COORDINATED. The engine's
// own species spelling is a file-local static in report.cpp with no accessor,
// so an app that wanted one either widened an engine surface for four words or
// spelled them itself - and the app already spells them, in the Source panel's
// combo and in the scenario format. It spells them once more here, and the
// identity case against `sim::write_tracks_csv`'s rows (D-D8) is what pins the
// two to agree: a name that drifted fails a test rather than quietly labelling
// a picture differently from the file exported beside it.
struct TrackSpeciesColor
{
  transport::ParticleType species = transport::ParticleType::photon;
  const char *name = "";
  std::array<float, 3> color{};
};
std::span<const TrackSpeciesColor> track_species_colors();
std::array<float, 3> track_species_color(transport::ParticleType species);
const char *track_species_name(transport::ParticleType species);

// --- the intensity rule (D-D3) ---------------------------------------------

// The two ends of the range a segment's energy is shown against, resolved from
// the two plain doubles `read_invariants` takes off the scenario.
//
// DEGENERATE RANGES ARE ANSWERED, NOT AVOIDED. Equal endpoints, a bottom at or
// below zero (the mapping is logarithmic, so zero has no place on it), a top
// below the bottom, and a non-finite either are all real inputs - a scenario
// can be edited into any of them - and every one of them leaves the range
// UNAVAILABLE with a note saying so. An unavailable range draws every segment
// at full intensity, which is a picture that shows the paths and claims nothing
// about their energies; what it may never do is hand GL a non-finite attribute.
struct TrackIntensityRange
{
  bool available = false;
  // Echoed back whether or not the range is usable, so a panel prints what it
  // read rather than a blank.
  double top_MeV = 0.0;
  double bottom_MeV = 0.0;
  std::string note;
};
TrackIntensityRange track_intensity_range(double top_MeV, double bottom_MeV);

// Where `energy_MeV` sits on that range, in [0, 1]. Logarithmic, because the
// range really does span decades (a 1 MeV source against a 1 keV cutoff is
// three of them) and a linear ramp would draw everything below a tenth of the
// source energy as the same near-black.
//
// OUTSIDE THE RANGE IS CLAMPED, AND THE CLAMP IS DOCUMENTED RATHER THAN HIDDEN:
// a secondary above the source's top and a neutron carried below the cutoff by
// its data window are both real. A non-finite energy - which no recorder should
// produce and which this must survive anyway - reads as the bottom.
float track_intensity(const TrackIntensityRange &range, double energy_MeV);

// --- the segment buffer (D-D2) ---------------------------------------------

// One uploaded vertex. The layout IS the GL vertex layout: eight floats,
// asserted below, so the vector is handed to `glBufferData` whole.
//
// THE LAST TWO ARE WHAT "UNIFORMS ONLY" QUIETLY DEPENDS ON (D-D4). A fade over
// track order and an intensity curve are uniforms rather than a rebuild only
// because what they operate on is already in the buffer: each vertex carries
// the segment's normalised intensity and the ORDINAL of the track it belongs
// to.
struct TrackSegmentVertex
{
  std::array<float, 3> position{}; // render units, under the active mapping
  std::array<float, 3> color{};    // the track's species colour
  float intensity = 0.0f;          // the SEGMENT's, from its end vertex
  float track = 0.0f;              // the ordinal of the track it belongs to
};
static_assert(sizeof(TrackSegmentVertex) == 8 * sizeof(float),
              "the segment vertex is uploaded as a flat float array");

struct TrackSegments
{
  // Two entries per segment, in track order and then in vertex order. A
  // GL_LINES array: entries 2k and 2k+1 are segment k's two ends, and no
  // segment ever spans two tracks.
  std::vector<TrackSegmentVertex> vertices;
  // How many tracks the payload held, which is also the number of ordinals the
  // fade sweeps over.
  std::size_t tracks = 0;
  // Tracks that contributed no segment at all. A track with ONE vertex has no
  // segment - the recorder guarantees every kept track has at least that entry
  // vertex - and it is still counted and still inspectable, so the picture says
  // how many of them there are rather than quietly showing fewer paths than the
  // panel lists.
  std::size_t tracks_without_segment = 0;
  // False when a vertex could not be represented under the mapping. The WHOLE
  // buffer is then cleared, never the representable prefix: a subset shown as
  // the whole picture is the defect B-D3 names, and it is the rule
  // `set_cylinders` already keeps for the shells.
  bool valid = true;
  std::string message;

  std::size_t segments() const { return vertices.size() / 2; }
};

// Turn one immutable payload into that buffer under the active mapping (B-D3)
// and nothing else - no second normalisation, no decimation, no reordering.
//
// A ZERO-LENGTH SEGMENT IS KEPT AS IT IS: two successive vertices can land on
// the same point once converted to float, a short scored move being all that
// takes, and what the recorder recorded is what is drawn. It must simply never
// produce a non-finite attribute.
TrackSegments build_track_segments(const TracksSnapshot &tracks,
                                   const RenderMapping &mapping,
                                   const TrackIntensityRange &range);

// What the picture COSTS, from the payload alone - the same arithmetic the
// builder does, said once so the panel and the buffer cannot disagree.
//
// NAMED DISPLAY COST AND NEVER CONFLATED WITH `transport::track_reserved_bytes`
// (D-D6), which is the ENGINE's reservation and is already on the Run panel.
// The two figures are the same number here and are reported separately anyway:
// the staging vector and the GL buffer both exist while an upload is in flight,
// so the picture costs it twice at that moment, and a later change that packed
// one of them differently would have somewhere to say so.
struct TrackDisplayCost
{
  std::size_t segments = 0;
  std::size_t staging_bytes = 0;
  std::size_t gpu_bytes = 0;
};
TrackDisplayCost track_display_cost(const TracksSnapshot &tracks);

// --- what a frame may DRAW (D-D4) -------------------------------------------

// Visibility is a DRAW-time decision and never an upload one. A working
// preview suppresses overlays (G6-D2: pending edits must never relocate a
// recorded track), a payload whose run identity is not the selected scene's
// belongs to another picture, and no run at all draws nothing. Null is the
// answer in all three, and a null payload builds an EMPTY buffer - which is
// what clears old tracks after a New or an Open rather than leaving them
// hanging over the next scenario.
std::shared_ptr<const TracksSnapshot>
visible_tracks(const SceneSelection &selection, const RunSnapshot *frame);

// Rebuild and re-upload when, and only when, this key moves (D-R4).
//
// THE KEY RETAINS THE PAYLOAD, AND THAT IS NOT AN ACCIDENT. `CylinderUploadKey`
// keeps a COPY of the cylinders and compares them, which is right for six
// shells and absurd for a vertex array; the payload is immutable and shared, so
// its IDENTITY is the key. A raw pointer comparison is not identity - a
// released payload's address can be handed straight back by the allocator - so
// the key holds the `shared_ptr` it compared alive.
class TrackUploadKey
{
public:
  bool update(const std::shared_ptr<const TracksSnapshot> &tracks,
              std::uint64_t run_id, const RenderMapping &mapping);

private:
  bool initial_ = true;
  std::shared_ptr<const TracksSnapshot> tracks_;
  std::uint64_t run_id_ = 0;
  RenderMapping mapping_;
};

// --- fade: a display animation and nothing more (G6-D6, D-D4) ---------------

// OFF BY DEFAULT, so a frozen set stays useful throughout a long run, and its
// clock is PRESENTATION time with a pause and a reset - the recorder stores no
// physical time and none is invented here.
struct TrackDisplay
{
  bool visible = true;
  bool fade = false;
  bool paused = false;
  double seconds = 0.0;       // presentation time, not the run's
  double sweep_seconds = 6.0; // one pass over the whole track order
};

// Advance the presentation clock by one frame. A disabled or paused fade holds
// still, and a non-finite or negative frame duration is ignored rather than
// poisoning the clock - the same refusal `Camera::orbit` makes of its deltas.
void advance_track_fade(TrackDisplay &display, double frame_seconds);

// The three numbers the fade costs the shader, and they are UNIFORMS: changing
// any of them rebuilds nothing (D-D4). `active` false is every track fully lit.
struct TrackFadeUniform
{
  bool active = false;
  float head = 0.0f;     // where the sweep is, in track ordinals
  float ordinals = 0.0f; // how many there are, for the wrap
  float span = 0.0f;     // how many ordinals behind the head stay lit
};
TrackFadeUniform track_fade_uniform(const TrackDisplay &display,
                                    std::size_t tracks);

// --- the derived panel state (D-D6) ----------------------------------------

// WHICH PICTURE THIS IS. Every one of these has a case, and two of them exist
// because the payload alone cannot answer:
//   * `TracksSnapshot::complete` reads FALSE on a collected run that was
//     cancelled before the freeze, so a panel reading it raw would say
//     "arriving" about a run that has ended (D-R9). The run STATE is what
//     closes that;
//   * a run that THREW has a payload that is however far the merge got, and it
//     is labelled failed rather than shown as a result.
enum class TrackPicture
{
  no_run,        // before the first Run, or after a compile that failed
  recording_off, // the scenario asked for no tracks
  waiting,       // recording on, nothing copied yet
  arriving,      // a live run before the freeze
  empty,         // a payload with no tracks - every history out of scope
  complete,      // the frozen set
  cancelled,     // the run ended short of the freeze
  failed,        // the run threw
};
const char *track_picture_name(TrackPicture picture);

// One track, as inspection shows it.
struct TrackRow
{
  std::uint64_t history = 0;
  transport::ParticleType species = transport::ParticleType::photon;
  const char *species_name = "";
  // `transport::track_end_name` - the ONE spelling, never a second table and
  // never guessed from the final energy (D-D6).
  const char *end_reason = "unknown";
  bool truncated = false;
  double start_weight = 1.0;
  // THE ENTRY VERTEX'S ENERGY. `TracksSnapshot::Track` carries no start energy,
  // and it does not need one: the recorder's first vertex IS the entry, at the
  // energy the track began with (track_recorder.hpp). Read rather than added.
  double start_energy_MeV = 0.0;
  std::size_t vertices = 0;
  std::size_t segments = 0;
  std::array<float, 3> color{};
};

// What the Tracks panel draws. THE QUANTITIES STAY DISTINCT AND NONE IS DERIVED
// FROM ANOTHER (G4-D7's rule, inherited): a cap that cost the picture vertices
// and a budget that showed fewer tracks are two different sentences.
struct TracksView
{
  // Is there a run to talk about at all? False before the first Run.
  bool available = false;
  TrackPicture picture = TrackPicture::no_run;
  // One sentence saying which picture this is, in the user's terms.
  std::string note;

  bool recording = false;   // the scenario asked for tracks
  bool has_payload = false; // a copy has reached this frame

  // The recorder's three caps, off the invariants.
  std::uint64_t history_gate = 0;
  std::size_t max_vertices_per_track = 0;
  std::size_t max_vertices = 0;

  // The recorder's own totals and its two drop counters.
  std::size_t tracks_recorded = 0;
  std::size_t vertices_recorded = 0;
  std::size_t tracks_dropped = 0;
  std::size_t vertices_dropped = 0;

  // What the DISPLAY budget showed, which the counters above cannot see.
  std::size_t budget = 0;
  std::size_t tracks_shown = 0;
  std::size_t vertices_shown = 0;
  std::size_t tracks_omitted = 0;

  TrackIntensityRange intensity;
  TrackDisplayCost cost;
  std::vector<TrackRow> rows;
};

// Build it from the four things a track picture is made of: the run's state,
// what its numbers MEAN, the frame that carries them, and what the UI asked
// for. The same four-input shape `results_view` has one file over, and for the
// same reason - a panel may format and call, and may not derive.
TracksView tracks_view(RunState state, const RunInvariants *invariants,
                       const RunSnapshot *frame,
                       const SnapshotRequest &request);

} // namespace nse::app
