// TrackView (Phase 9 G6d S8/S9), driven with no window, no GL and - for all
// but the last case - no run at all.
//
// WHAT IS PINNED HERE, and why each of them is a case rather than a paragraph:
//
//   * A SEGMENT'S ENERGY IS ITS END VERTEX'S (D-R2), with the first-vertex
//     reading asserted as the CONTROL the way the engine's own case does it.
//     The engine proves that reading against a binned flux tally; this proves
//     the picture inherits it, because a line strip with per-vertex colour
//     would paint the outgoing segment partly at the incoming one's energy;
//   * TRACK BOUNDARIES ARE INDEPENDENT. The flat buffer is what makes joining
//     two tracks impossible, so the case asserts that no segment's two ends
//     ever come from different tracks - over budgets of 0, one, a prefix and
//     more than the whole set;
//   * AN UNREPRESENTABLE VERTEX REFUSES AND CLEARS THE WHOLE BUFFER, which is
//     the rule `set_cylinders` already keeps for the shells: a representable
//     subset shown as the whole picture is the defect B-D3 names;
//   * THE COLOURS AND THE INTENSITY ARE ONE DEFINITION serving the legend and
//     the GPU alike, with every degenerate range answered rather than avoided;
//   * A PAYLOAD NEVER MOVES THE CAMERA (D-D5). `ViewportState::resolve` treats
//     any bounds change as a presentation change - it refits and drops the
//     pose - so the framing union is a PER-RUN CONSTANT, asserted directly
//     because "it cannot happen" is what the two previous parts each said
//     about something a review then found;
//   * THE UPLOAD KEY MOVES ONLY WHEN THE PICTURE DOES, counted rather than
//     argued, which is what "fade and camera are uniforms only" rests on;
//   * THE DERIVED PANEL STATE names every picture a run can have, including
//     the two the payload alone cannot answer: a collected run cancelled
//     before the freeze (whose `complete` reads false) and a run that threw;
//   * AND A REAL RECORDED RUN, driven through the controller as the frame loop
//     drives it, whose built picture is compared with `write_tracks_csv`'s own
//     rows - an identity against the engine's writer, which is C-D5's
//     precedent one seam over, and what keeps the app's species spelling and
//     the exported file's from drifting apart.

#include "track_view.hpp"

#include "app_run_fixture.hpp"
#include "track_state.hpp"
#include "viewport_input.hpp"

#include "nse/sim/report.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using nse::app::advance_track_fade;
using nse::app::build_track_segments;
using nse::app::RenderMapping;
using nse::app::RunSnapshot;
using nse::app::RunState;
using nse::app::SceneBounds;
using nse::app::SceneGeometry;
using nse::app::SceneSelection;
using nse::app::SnapshotRequest;
using nse::app::track_display_cost;
using nse::app::track_fade_uniform;
using nse::app::track_intensity;
using nse::app::track_intensity_range;
using nse::app::TrackIntensityRange;
using nse::app::TrackPicture;
using nse::app::tracks_view;
using nse::app::TracksSnapshot;
using nse::app::TracksView;
using nse::app::TrackUploadKey;
using nse::transport::ParticleType;
using nse::transport::TrackEnd;

namespace
{

// The identity mapping, so a case's expected positions are the metres it wrote.
constexpr RenderMapping kUnit{{0, 0, 0}, 1.0};

// A payload built by hand, so the vertex energies and species are the case's
// own rather than whatever a run happened to produce.
struct TrackBuilder
{
  TracksSnapshot payload;

  void add(ParticleType species, std::vector<nse::transport::TrackVertex> vs,
           TrackEnd end = TrackEnd::escaped, bool truncated = false)
  {
    TracksSnapshot::Track track;
    track.history = payload.tracks.size();
    track.species = species;
    track.end = end;
    track.truncated = truncated;
    track.start_weight =
        1.0 + 0.25 * static_cast<double>(payload.tracks.size());
    track.first_vertex = payload.vertices.size();
    track.vertex_count = vs.size();
    payload.tracks.push_back(track);
    for(const auto &v : vs)
      payload.vertices.push_back(v);
    payload.total_tracks = payload.tracks.size();
    payload.total_vertices = payload.vertices.size();
  }
};

// A photon that scatters: three vertices, so there are two segments booked at
// two different energies with the collision between them.
TracksSnapshot scattering_photon()
{
  TrackBuilder b;
  b.add(ParticleType::photon,
        {{{0, 0, 0}, 1.0}, {{0, 0, 1}, 1.0}, {{0, 1, 1}, 0.25}});
  b.payload.complete = true;
  return b.payload;
}

} // namespace

TEST_CASE("track view: a segment carries its END vertex's energy",
          "[app][tracks]")
{
  const TracksSnapshot payload = scattering_photon();
  const TrackIntensityRange range = track_intensity_range(1.0, 0.01);
  const auto segments = build_track_segments(payload, kUnit, range);

  REQUIRE(segments.valid);
  REQUIRE(segments.segments() == 2);
  REQUIRE(segments.tracks == 1);
  CHECK(segments.tracks_without_segment == 0);

  // SEGMENT 0 runs from vertex 0 to vertex 1 and is booked at VERTEX 1's
  // energy; segment 1 runs from vertex 1 to vertex 2, across the collision, and
  // is booked at vertex 2's. Both ends of each carry the same number, which is
  // what makes a line strip's interpolation impossible to reproduce here.
  const float first = track_intensity(range, 1.0);
  const float second = track_intensity(range, 0.25);
  CHECK(segments.vertices[0].intensity == first);
  CHECK(segments.vertices[1].intensity == first);
  CHECK(segments.vertices[2].intensity == second);
  CHECK(segments.vertices[3].intensity == second);

  // THE CONTROL, the way test_track_flight.cpp asserts its own: under the
  // FIRST-vertex reading G4-D5 originally wrote, segment 1 would carry vertex
  // 1's energy - the energy the INCOMING segment was booked at. The two
  // readings disagree here, so this is a case rather than a restatement.
  CHECK(first != second);
  CHECK(segments.vertices[2].intensity != first);

  // Positions and vertex order are preserved exactly, under the documented
  // conversion and no second normalisation.
  CHECK(segments.vertices[0].position == std::array<float, 3>{0, 0, 0});
  CHECK(segments.vertices[1].position == std::array<float, 3>{0, 0, 1});
  CHECK(segments.vertices[2].position == std::array<float, 3>{0, 0, 1});
  CHECK(segments.vertices[3].position == std::array<float, 3>{0, 1, 1});

  // A MAPPING CHANGE RE-DERIVES EVERY POSITION and nothing else: the energies,
  // the colours and the ordinals are the payload's, not the view's.
  const auto moved =
      build_track_segments(payload, RenderMapping{{0, 0, 1}, 2.0}, range);
  REQUIRE(moved.segments() == 2);
  CHECK(moved.vertices[0].position == std::array<float, 3>{0, 0, -0.5f});
  CHECK(moved.vertices[3].position == std::array<float, 3>{0, 0.5f, 0});
  for(std::size_t i = 0; i < moved.vertices.size(); ++i)
  {
    CHECK(moved.vertices[i].intensity == segments.vertices[i].intensity);
    CHECK(moved.vertices[i].color == segments.vertices[i].color);
    CHECK(moved.vertices[i].track == segments.vertices[i].track);
  }
}

TEST_CASE("track view: no segment ever spans two tracks", "[app][tracks]")
{
  // All four species, with a one-vertex track and a pair of duplicate
  // positions among them - the three degenerate inputs D-D2 names, present in
  // the same buffer rather than one case each.
  TrackBuilder b;
  b.add(ParticleType::photon, {{{0, 0, 0}, 1.0}, {{0, 0, 1}, 0.9}});
  b.add(ParticleType::electron, {{{1, 0, 0}, 0.5}}); // one vertex, no segment
  b.add(ParticleType::positron,
        {{{2, 0, 0}, 0.4}, {{2, 0, 0}, 0.4}, {{2, 0, 1}, 0.3}},
        TrackEnd::absorbed);
  b.add(
      ParticleType::neutron,
      {{{3, 0, 0}, 2.0}, {{3, 0, 1}, 2.0}, {{3, 0, 2}, 1.5}, {{3, 0, 3}, 1.2}},
      TrackEnd::cutoff, true);
  const TracksSnapshot payload = b.payload;

  const auto segments =
      build_track_segments(payload, kUnit, track_intensity_range(2.0, 0.01));
  REQUIRE(segments.valid);
  CHECK(segments.tracks == 4);
  // The one-vertex track contributes nothing to the buffer and is still
  // counted: 1 + 0 + 2 + 3.
  CHECK(segments.tracks_without_segment == 1);
  REQUIRE(segments.segments() == 6);

  // THE BOUNDARY CANNOT BE CROSSED BY ACCIDENT. Every segment's two ends carry
  // the same track ordinal and the same colour, and every ordinal is one the
  // payload actually holds.
  for(std::size_t s = 0; s < segments.segments(); ++s)
  {
    const auto &a = segments.vertices[2 * s];
    const auto &c = segments.vertices[2 * s + 1];
    CHECK(a.track == c.track);
    CHECK(a.color == c.color);
    CHECK(a.intensity == c.intensity);
    CHECK(a.track < static_cast<float>(segments.tracks));
    const std::size_t ordinal = static_cast<std::size_t>(a.track);
    CHECK(a.color ==
          nse::app::track_species_color(payload.tracks[ordinal].species));
  }
  // The ordinals appear in track order and the one-vertex track's is absent.
  CHECK(segments.vertices.front().track == 0.0f);
  CHECK(segments.vertices.back().track == 3.0f);
  for(const auto &v : segments.vertices)
    CHECK(v.track != 1.0f);

  // A ZERO-LENGTH SEGMENT IS KEPT AS IT IS - it is what the recorder recorded -
  // and must not produce a non-finite attribute.
  for(const auto &v : segments.vertices)
    for(float component : v.position)
      CHECK(std::isfinite(component));

  // THE BUDGET COUNTS TRACKS AND IS THE PAYLOAD'S, NOT THE BUILDER'S: a
  // decimated payload builds a decimated picture with the same rules. Driven
  // over 0, one, a prefix and more than the set.
  const std::size_t budget = GENERATE(std::size_t{0}, 1, 3, 4, 40);
  nse::transport::TrackRecorder recorder(
      nse::transport::TrackCaps{32, 64, 512});
  for(std::uint64_t h = 0; h < 4; ++h)
    nse_test::record_track(recorder, h, static_cast<std::size_t>(h) + 1);
  TracksSnapshot capped;
  nse::app::decimate_tracks(capped, recorder, budget);
  const auto capped_segments =
      build_track_segments(capped, kUnit, track_intensity_range(2.0, 0.01));
  REQUIRE(capped_segments.valid);
  CHECK(capped_segments.tracks == std::min(budget, std::size_t{4}));
  for(std::size_t s = 0; s < capped_segments.segments(); ++s)
    CHECK(capped_segments.vertices[2 * s].track ==
          capped_segments.vertices[2 * s + 1].track);
  CHECK(capped_segments.segments() == track_display_cost(capped).segments);
}

TEST_CASE("track view: an unrepresentable vertex clears the whole picture",
          "[app][tracks]")
{
  // A representable track FIRST, so the case proves a successful prefix is
  // discarded too - the same shape `--camera-smoke` step 13 drives for the
  // shells.
  TrackBuilder b;
  b.add(ParticleType::photon, {{{0, 0, 0}, 1.0}, {{0, 0, 1}, 1.0}});
  b.add(ParticleType::neutron, {{{0, 0, 0}, 1.0}, {{1e300, 0, 0}, 1.0}});
  const auto segments =
      build_track_segments(b.payload, RenderMapping{{0, 0, 0}, 1e-300},
                           track_intensity_range(2.0, 0.01));
  CHECK_FALSE(segments.valid);
  CHECK(segments.vertices.empty());
  CHECK(segments.segments() == 0);
  CHECK_FALSE(segments.message.empty());
  // The track COUNT still says what the payload held, so a panel reporting
  // "2 tracks, nothing drawn" is telling the truth twice over.
  CHECK(segments.tracks == 2);
  CHECK(segments.tracks_without_segment == 0);
}

TEST_CASE("track view: the colours and the intensity are one definition",
          "[app][tracks]")
{
  // FOUR SPECIES, FOUR DISTINCT COLOURS, and the legend's table is the same
  // function the uploaded vertices go through (D-D3).
  const auto table = nse::app::track_species_colors();
  REQUIRE(table.size() == 4);
  for(const auto &entry : table)
  {
    CHECK(nse::app::track_species_color(entry.species) == entry.color);
    CHECK(std::string(nse::app::track_species_name(entry.species)) ==
          entry.name);
    for(float c : entry.color)
      CHECK((c >= 0.0f && c <= 1.0f));
  }
  for(std::size_t i = 0; i < table.size(); ++i)
    for(std::size_t j = i + 1; j < table.size(); ++j)
      CHECK(table[i].color != table[j].color);

  // THE RANGE'S ENDPOINTS, above it and below it.
  const TrackIntensityRange range = track_intensity_range(1.0, 1e-3);
  REQUIRE(range.available);
  CHECK(range.top_MeV == 1.0);
  CHECK(range.bottom_MeV == 1e-3);
  CHECK(track_intensity(range, 1.0) == 1.0f);
  CHECK(track_intensity(range, 1e-3) == 0.0f);
  // LOGARITHMIC, so the geometric middle of the range is the middle of the
  // ramp - three decades, so 1e-1.5 sits at a half.
  CHECK(track_intensity(range, std::pow(10.0, -1.5)) ==
        Catch::Approx(0.5).margin(1e-6));
  // CLAMPED OUTSIDE, and the clamp is real physics rather than defensive
  // programming: a secondary above the source's top and a neutron carried
  // below the cutoff by its data window both happen.
  CHECK(track_intensity(range, 40.0) == 1.0f);
  CHECK(track_intensity(range, 1e-9) == 0.0f);

  // EVERY DEGENERATE RANGE IS ANSWERED, and every one of them draws at full
  // intensity rather than handing GL something that is not a number: equal
  // endpoints, a bottom at zero and below it (the scale is logarithmic), a top
  // under the bottom, and a non-finite either.
  constexpr double nan = std::numeric_limits<double>::quiet_NaN();
  constexpr double inf = std::numeric_limits<double>::infinity();
  for(const auto &[top, bottom] :
      std::vector<std::pair<double, double>>{{1.0, 1.0},
                                             {1.0, 0.0},
                                             {1.0, -1.0},
                                             {0.5, 1.0},
                                             {nan, 1e-3},
                                             {1.0, inf},
                                             {0.0, 0.0}})
  {
    INFO("top " << top << " bottom " << bottom);
    const TrackIntensityRange bad = track_intensity_range(top, bottom);
    CHECK_FALSE(bad.available);
    CHECK_FALSE(bad.note.empty());
    // Echoed back whatever they were, so a panel prints what it read.
    CHECK((bad.top_MeV == top || std::isnan(top)));
    CHECK(track_intensity(bad, 0.5) == 1.0f);
    CHECK(track_intensity(bad, inf) == 1.0f);
    CHECK(track_intensity(bad, nan) == 1.0f);
  }
  // A NON-FINITE ENERGY over a usable range reads as the bottom rather than as
  // a NaN attribute. No recorder should produce one; this must survive it.
  CHECK(track_intensity(range, std::numeric_limits<double>::quiet_NaN()) ==
        0.0f);
  CHECK(track_intensity(range, 0.0) == 0.0f);
  CHECK(track_intensity(range, -1.0) == 0.0f);
}

TEST_CASE("track view: what the picture costs is the builder's arithmetic",
          "[app][tracks]")
{
  TrackBuilder b;
  b.add(ParticleType::photon, {{{0, 0, 0}, 1.0}});
  b.add(ParticleType::neutron,
        {{{0, 0, 0}, 1.0}, {{0, 0, 1}, 1.0}, {{0, 0, 2}, 1.0}});
  const auto cost = track_display_cost(b.payload);
  const auto segments =
      build_track_segments(b.payload, kUnit, track_intensity_range(1.0, 1e-3));
  CHECK(cost.segments == segments.segments());
  CHECK(cost.staging_bytes ==
        segments.vertices.size() * sizeof(nse::app::TrackSegmentVertex));
  CHECK(cost.gpu_bytes == cost.staging_bytes);
  // An empty payload costs nothing, which is what a cleared picture reports.
  CHECK(track_display_cost({}).segments == 0);
  CHECK(track_display_cost({}).staging_bytes == 0);
}

TEST_CASE("track view: which payload a frame may draw", "[app][tracks]")
{
  SceneGeometry geometry;
  RunSnapshot frame;
  frame.run_id = 7;
  frame.tracks = std::make_shared<TracksSnapshot>(scattering_photon());

  // THE RUN GEOMETRY WITH OVERLAYS ALLOWED is the one case that draws.
  const SceneSelection run{&geometry, 7, true, {}};
  CHECK(nse::app::visible_tracks(run, &frame) == frame.tracks);

  // A WORKING PREVIEW SUPPRESSES OVERLAYS rather than relocating them: a
  // pending edit must never move a recorded track (G6-D2).
  CHECK(nse::app::visible_tracks({&geometry, 0, false, {}}, &frame) == nullptr);
  // A PAYLOAD FROM ANOTHER RUN belongs to another picture.
  CHECK(nse::app::visible_tracks({&geometry, 9, true, {}}, &frame) == nullptr);
  // NO FRAME AT ALL, which is what a New or an Open leaves - and the empty
  // buffer that builds from it is what clears the old tracks.
  CHECK(nse::app::visible_tracks(run, nullptr) == nullptr);
  CHECK(build_track_segments({}, kUnit, track_intensity_range(1.0, 1e-3))
            .vertices.empty());
}

TEST_CASE("track view: the upload key moves only when the picture does",
          "[app][tracks]")
{
  auto first = std::make_shared<const TracksSnapshot>(scattering_photon());
  auto second = std::make_shared<const TracksSnapshot>(scattering_photon());
  TrackUploadKey key;

  // The first call always uploads, including for a null payload - that is the
  // empty buffer a run-less app starts with.
  CHECK(key.update(nullptr, 0, kUnit));
  CHECK_FALSE(key.update(nullptr, 0, kUnit));

  CHECK(key.update(first, 1, kUnit));
  // A PROGRESS-ONLY CALLBACK republishes the SAME shared payload, so the key
  // holds still - which is the whole of G6-R5's warning about D10's "one VBO
  // rebuilt per snapshot".
  CHECK_FALSE(key.update(first, 1, kUnit));
  CHECK_FALSE(key.update(first, 1, kUnit));

  // A PAYLOAD REPLACEMENT moves it, even though the two are field-identical:
  // the key is IDENTITY, not equality.
  CHECK(key.update(second, 1, kUnit));
  CHECK_FALSE(key.update(second, 1, kUnit));
  // A RUN CHANGE and a MAPPING CHANGE each move it.
  CHECK(key.update(second, 2, kUnit));
  CHECK(key.update(second, 2, RenderMapping{{0, 0, 0}, 2.0}));
  CHECK_FALSE(key.update(second, 2, RenderMapping{{0, 0, 0}, 2.0}));
  // A DROPPED RUN clears the picture, which is one more upload and not none.
  CHECK(key.update(nullptr, 0, RenderMapping{{0, 0, 0}, 2.0}));
}

TEST_CASE("track view: fade is a display clock with a pause and a reset",
          "[app][tracks]")
{
  nse::app::TrackDisplay display;
  // OFF BY DEFAULT (G6-D6), so a frozen set stays readable through a long run.
  CHECK_FALSE(display.fade);
  CHECK_FALSE(track_fade_uniform(display, 10).active);

  advance_track_fade(display, 1.0);
  CHECK(display.seconds == 0.0); // a disabled fade has no clock at all

  display.fade = true;
  display.sweep_seconds = 4.0;
  advance_track_fade(display, 1.0);
  CHECK(display.seconds == 1.0);
  display.paused = true;
  advance_track_fade(display, 1.0);
  CHECK(display.seconds == 1.0);
  display.paused = false;
  // A FRAME DURATION THAT IS NOT ONE never poisons the clock, exactly as
  // `Camera::orbit` refuses its deltas.
  advance_track_fade(display, std::numeric_limits<double>::quiet_NaN());
  advance_track_fade(display, -5.0);
  CHECK(display.seconds == 1.0);

  const auto uniform = track_fade_uniform(display, 8);
  REQUIRE(uniform.active);
  CHECK(uniform.ordinals == 8.0f);
  CHECK(uniform.head == Catch::Approx(2.0f)); // a quarter through the sweep
  CHECK(uniform.span > 0.0f);
  // A SWEEP THAT WRAPS, so a long-running session cannot walk the head off the
  // end of the track order.
  display.seconds = 4.0 * 3 + 2.0;
  CHECK(track_fade_uniform(display, 8).head == Catch::Approx(4.0f));
  // NOTHING TO SWEEP OVER, and a sweep of no time, are answered rather than
  // divided by.
  CHECK_FALSE(track_fade_uniform(display, 0).active);
  display.sweep_seconds = 0.0;
  CHECK_FALSE(track_fade_uniform(display, 8).active);
  display.sweep_seconds = std::numeric_limits<double>::quiet_NaN();
  CHECK_FALSE(track_fade_uniform(display, 8).active);
}

TEST_CASE("track view: the panel state names every picture a run can have",
          "[app][tracks]")
{
  const SnapshotRequest request;
  nse::app::RunInvariants invariants;
  invariants.source_top_MeV = 1.0;
  invariants.energy_cutoff_MeV = 1e-3;
  RunSnapshot frame;

  // NO RUN YET - no invariants and no frame.
  CHECK(tracks_view(RunState::idle, nullptr, nullptr, request).picture ==
        TrackPicture::no_run);
  CHECK_FALSE(tracks_view(RunState::idle, nullptr, nullptr, request).available);
  // A RUN THAT THREW is labelled failed, whatever else is around - and it is
  // the state, never `refresh_pending()`, that says so (D-R9: that flag never
  // clears after a throw, so a label hung on it would be permanent).
  CHECK(tracks_view(RunState::failed, &invariants, &frame, request).picture ==
        TrackPicture::failed);

  // RECORDING OFF - the scenario asked for none. The intensity range is still
  // reported, because it is the scenario's and not the recorder's.
  const TracksView off =
      tracks_view(RunState::finished, &invariants, &frame, request);
  CHECK(off.picture == TrackPicture::recording_off);
  CHECK(off.available);
  CHECK_FALSE(off.recording);
  CHECK(off.intensity.available);

  invariants.has_tracks = true;
  invariants.track_caps = {8, 512, 4096};
  // WAITING - recording on, nothing copied yet.
  const TracksView waiting =
      tracks_view(RunState::running, &invariants, &frame, request);
  CHECK(waiting.picture == TrackPicture::waiting);
  CHECK(waiting.recording);
  CHECK_FALSE(waiting.has_payload);
  CHECK(waiting.history_gate == 8);
  CHECK(waiting.max_vertices_per_track == 512);
  CHECK(waiting.max_vertices == 4096);

  // ARRIVING - a live run before the freeze.
  auto payload = std::make_shared<TracksSnapshot>(scattering_photon());
  payload->complete = false;
  frame.tracks = payload;
  CHECK(tracks_view(RunState::running, &invariants, &frame, request).picture ==
        TrackPicture::arriving);

  // CANCELLED - THE SAME PAYLOAD, a run that has ended. `complete` reads false
  // on a collected run cancelled before the freeze, so a panel reading it raw
  // would say "arriving" about a run nothing is going to add to (D-R9).
  CHECK(tracks_view(RunState::finished, &invariants, &frame, request).picture ==
        TrackPicture::cancelled);

  // COMPLETE, with every quantity distinct and none derived from another.
  payload->complete = true;
  payload->total_tracks = 5;
  payload->total_vertices = 21;
  payload->tracks_dropped = 2;
  payload->vertices_dropped = 9;
  SnapshotRequest budgeted;
  budgeted.max_tracks = 1;
  const TracksView done =
      tracks_view(RunState::finished, &invariants, &frame, budgeted);
  CHECK(done.picture == TrackPicture::complete);
  CHECK(done.has_payload);
  CHECK(done.budget == 1);
  CHECK(done.tracks_recorded == 5);
  CHECK(done.vertices_recorded == 21);
  CHECK(done.tracks_dropped == 2);
  CHECK(done.vertices_dropped == 9);
  CHECK(done.tracks_shown == 1); // the payload's own one track
  CHECK(done.vertices_shown == 3);
  CHECK(done.tracks_omitted == 4);
  CHECK(done.cost.segments == 2);

  // INSPECTION: the entry vertex's energy is the start energy (it is not a
  // field of the payload), and the end reason is the engine's one spelling.
  REQUIRE(done.rows.size() == 1);
  CHECK(done.rows[0].start_energy_MeV == 1.0);
  CHECK(done.rows[0].vertices == 3);
  CHECK(done.rows[0].segments == 2);
  CHECK(std::string(done.rows[0].end_reason) ==
        nse::transport::track_end_name(TrackEnd::escaped));
  CHECK(done.rows[0].color ==
        nse::app::track_species_color(ParticleType::photon));

  // EMPTY - a payload with no tracks at all, every history out of scope. A
  // different sentence from "cancelled", and it is only reached once the set is
  // complete.
  auto none = std::make_shared<TracksSnapshot>();
  none->complete = true;
  frame.tracks = none;
  CHECK(tracks_view(RunState::finished, &invariants, &frame, request).picture ==
        TrackPicture::empty);

  // Every state has a name, and none of them is blank.
  for(TrackPicture picture :
      {TrackPicture::no_run, TrackPicture::recording_off, TrackPicture::waiting,
       TrackPicture::arriving, TrackPicture::empty, TrackPicture::complete,
       TrackPicture::cancelled, TrackPicture::failed})
    CHECK(std::string(nse::app::track_picture_name(picture)).size() > 0);
}

TEST_CASE("track view: a control never relabels a cancelled run's picture",
          "[app][tracks][committed]")
{
  // WHAT "CANCELLED" IS A CLAIM ABOUT, and why a case rather than a paragraph
  // (found reviewing G6d). The state is read off `TracksSnapshot::complete`,
  // which answers "did the recorder reach its freeze" - a property of the
  // RECORDER, not of the copy taken from it. `RunController::refresh_frame`
  // re-decimates that same recorder when a control moves, and re-decimating
  // cannot make an incomplete set complete: a refresh that stamped the flag
  // relabelled a stopped run's picture "The recorded set is complete" the
  // moment ANY control moved - the track budget, a plane, a voxel - which is a
  // claim about the data changed by a slider.
  nse::sim::Scenario scenario = nse_test_app::cask_scenario(1'000'000);
  scenario.tracks.enabled = true;
  // THE GATE IS PUT OUT OF REACH so the freeze cannot land before the cancel
  // does. A run stopped AFTER the frozen set was copied holds all of it and is
  // rightly complete; this case is about the other one.
  scenario.tracks.caps.max_histories = 1'000'000;
  nse::app::RunController controller(nse_test_app::repo_data_handle());
  controller.parameters().chunk = 4;
  REQUIRE(controller.start(std::move(scenario)));
  // STOPPED WITH SOMETHING ALREADY RECORDED, so the picture under test is a
  // real prefix of a set rather than an empty one: the copy the cancel
  // triggers is of whatever had merged by then, and a run stopped before its
  // first chunk merged would have nothing for a budget to show.
  // The guard is a RUNAWAY guard and not a timeout, and it is asserted ONCE
  // after the loop rather than on every turn of it - `drain`'s own shape, for
  // the reason that file gives.
  const auto started = std::chrono::steady_clock::now();
  bool merged = false;
  while(controller.busy())
  {
    controller.poll();
    if(controller.progress().chunks_done >= 2)
    {
      merged = true;
      break;
    }
    std::this_thread::yield();
    const std::chrono::duration<double> waited =
        std::chrono::steady_clock::now() - started;
    if(waited.count() > 120.0)
      break;
  }
  REQUIRE(merged);
  controller.request_stop();
  REQUIRE(nse_test_app::drain(controller));
  REQUIRE(controller.state() == RunState::finished);
  REQUIRE(controller.result().has_value());
  REQUIRE(controller.result()->cancelled);
  REQUIRE(controller.frame() != nullptr);
  REQUIRE(controller.frame()->has_tracks());
  REQUIRE_FALSE(controller.frame()->tracks->complete);
  REQUIRE(controller.frame()->tracks->total_tracks > 1);

  const auto picture = [&controller] {
    return tracks_view(controller.state(), controller.invariants(),
                       controller.frame(), controller.request())
        .picture;
  };
  REQUIRE(picture() == TrackPicture::cancelled);

  // THE TRACKS PANEL'S OWN CONTROL FIRST - the budget is answered, and the
  // picture it is a budget OF is still the part of a set that was never
  // finished.
  controller.request_track_budget(1);
  controller.poll();
  REQUIRE(controller.frame()->has_tracks());
  CHECK(controller.frame()->tracks->tracks.size() == 1);
  CHECK_FALSE(controller.frame()->tracks->complete);
  CHECK(picture() == TrackPicture::cancelled);

  // ... AND THEN A CONTROL BELONGING TO ANOTHER PANEL ENTIRELY, which is the
  // sharper half: turning the mesh a different way up says nothing about how
  // much of the history gate the run got through.
  controller.request_mesh_axis(nse::sim::MeshAxis::x);
  controller.poll();
  REQUIRE(controller.frame()->has_tracks());
  CHECK(picture() == TrackPicture::cancelled);
}

TEST_CASE("track view: a payload never moves the camera", "[app][tracks]")
{
  // D-D5, ASSERTED DIRECTLY rather than reasoned about, because "it cannot
  // happen" is what the two previous parts each said about something a review
  // then found. `ViewportState::resolve` treats ANY bounds change as a
  // presentation change - it refits, cancels the drag in flight and drops the
  // pose - so the framing bounds must not be a function of the payload.
  nse::app::RunScene scene;
  scene.id = 3;
  scene.geometry.bounds = {true, {-2, -2, -5}, {2, 2, 5}};
  scene.mesh_bounds = {true, {-3, -1, -4}, {6, 1, 4}};
  scene.framing =
      nse::app::union_bounds(scene.geometry.bounds, scene.mesh_bounds);
  CHECK(scene.framing.available);
  CHECK(scene.framing.lo.x == -3.0);
  CHECK(scene.framing.hi.x == 6.0);
  CHECK(scene.framing.lo.z == -5.0);
  CHECK(scene.framing.hi.y == 2.0);
  // An unavailable half contributes nothing, and two unavailable halves are
  // unavailable - a scenario whose shells will not draw still has a mesh box.
  CHECK(nse::app::union_bounds({}, scene.mesh_bounds).lo.x == -3.0);
  CHECK(nse::app::union_bounds(scene.geometry.bounds, {}).hi.z == 5.0);
  CHECK_FALSE(nse::app::union_bounds({}, {}).available);

  SceneGeometry preview;
  preview.bounds = {true, {-1, -1, -1}, {1, 1, 1}};
  const SceneSelection run = nse::app::select_scene(&scene, preview, false);
  CHECK(run.framing.lo.x == -3.0);
  CHECK(nse::app::select_scene(&scene, preview, true).framing.hi.x == 1.0);
  CHECK(nse::app::select_scene(nullptr, preview, false).framing.hi.x == 1.0);

  // THE FRAME THE CAMERA SEES IS THE SAME BEFORE AND AFTER A PAYLOAD ARRIVES,
  // GROWS AND IS RE-TAKEN. Driven through the real `ViewportState`.
  nse::app::Camera camera;
  nse::app::ViewportState state;
  nse::app::ViewportRequest vr;
  vr.visible = true;
  vr.rect = {0, 0, 800, 600};
  vr.target = {true, 800, 600};
  vr.input.hovered = vr.input.owns_item = vr.input.focused = true;
  const auto id = nse::app::presentation_id(run.run_id, 0);
  state.resolve(camera, id, run.framing, vr);
  // A gesture the user made, which a refit would throw away.
  vr.input.pressed[0] = vr.input.down[0] = true;
  state.resolve(camera, id, run.framing, vr);
  vr.input.pressed[0] = false;
  vr.input.dx = 40;
  const auto posed = state.resolve(camera, id, run.framing, vr);
  REQUIRE(posed.camera.valid);
  CHECK_FALSE(state.fitted());
  const nse::app::CameraPose pose = camera.pose();

  vr.input.dx = 0;
  RunSnapshot frame;
  frame.run_id = scene.id;
  for(std::size_t growth = 1; growth <= 3; ++growth)
  {
    // A payload arriving, growing and being re-taken - the three moments D-R3
    // names - each through a fresh shared payload, which is exactly what moves
    // the upload key and what must NOT move the camera.
    TrackBuilder b;
    for(std::size_t t = 0; t < growth; ++t)
      b.add(ParticleType::photon,
            {{{0, 0, 0}, 1.0}, {{0, 0, 100.0 * static_cast<double>(t)}, 1.0}});
    frame.tracks = std::make_shared<TracksSnapshot>(b.payload);
    const auto again = state.resolve(camera, id, run.framing, vr);
    CHECK(camera.pose() == pose);
    CHECK_FALSE(state.fitted());
    CHECK(again.camera.mapping == posed.camera.mapping);
    CHECK(again.camera.mvp == posed.camera.mvp);
    // ... and a vertex outside the framing bounds is still DRAWN. It is simply
    // not framed by Reset, which docs/edge_cases.txt carries as a limit.
    const auto segments = build_track_segments(
        *frame.tracks, again.camera.mapping, track_intensity_range(1.0, 1e-3));
    CHECK(segments.valid);
    CHECK(segments.segments() == growth);
  }
}

TEST_CASE("track view: a recorded run's picture matches the engine's writer",
          "[app][tracks][committed]")
{
  // THE REAL-RECORDED-RUN ARM (D-R8, D-D8), driven through the controller the
  // way the frame loop drives it. The committed cask records no tracks, so this
  // switches the recorder on and leaves everything else the file's.
  nse::sim::Scenario scenario = nse_test_app::cask_scenario(16);
  scenario.tracks.enabled = true;
  nse::app::RunController controller(nse_test_app::repo_data_handle());
  controller.parameters().chunk = 8;
  REQUIRE(controller.start(scenario));
  REQUIRE(nse_test_app::drain(controller));
  REQUIRE(controller.state() == RunState::finished);
  REQUIRE(controller.frame() != nullptr);
  REQUIRE(controller.frame()->has_tracks());
  REQUIRE(controller.setup() != nullptr);

  const TracksSnapshot &payload = *controller.frame()->tracks;
  REQUIRE(payload.tracks.size() > 1);
  const nse::transport::TrackRecorder *recorder =
      controller.setup()->recorder();
  REQUIRE(recorder != nullptr);

  const TracksView view =
      tracks_view(controller.state(), controller.invariants(),
                  controller.frame(), controller.request());
  REQUIRE(view.picture == TrackPicture::complete);
  CHECK(view.tracks_recorded == recorder->tracks_recorded());
  CHECK(view.vertices_recorded == recorder->vertices().size());
  CHECK(view.tracks_dropped == recorder->tracks_dropped());
  CHECK(view.vertices_dropped == recorder->vertices_dropped());

  // THE BUILT PICTURE'S POSITIONS AND ORDER ARE THE RECORDER'S OWN, under the
  // identity mapping so the comparison is against centimetres.
  const auto segments = build_track_segments(
      payload, kUnit,
      track_intensity_range(controller.invariants()->source_top_MeV,
                            controller.invariants()->energy_cutoff_MeV));
  REQUIRE(segments.valid);
  std::size_t at = 0;
  for(std::size_t t = 0; t < payload.tracks.size(); ++t)
  {
    const auto &track = payload.tracks[t];
    const auto &source = recorder->tracks()[t];
    REQUIRE(track.vertex_count == source.vertex_count);
    for(std::size_t v = 1; v < track.vertex_count; ++v)
    {
      const auto &from = recorder->vertices()[source.first_vertex + v - 1];
      const auto &to = recorder->vertices()[source.first_vertex + v];
      REQUIRE(at + 1 < segments.vertices.size());
      CHECK(segments.vertices[at].position[0] ==
            static_cast<float>(from.position.x));
      CHECK(segments.vertices[at].position[2] ==
            static_cast<float>(from.position.z));
      CHECK(segments.vertices[at + 1].position[0] ==
            static_cast<float>(to.position.x));
      CHECK(segments.vertices[at + 1].position[2] ==
            static_cast<float>(to.position.z));
      CHECK(segments.vertices[at].track == static_cast<float>(t));
      at += 2;
    }
  }
  CHECK(at == segments.vertices.size());

  // AND THE METADATA AGREES WITH `write_tracks_csv`'s OWN ROWS - the engine's
  // second, independent rendering of the same recorder (C-D5's precedent). This
  // is what pins the app's species spelling to the exported file's rather than
  // leaving two tables to drift.
  std::ostringstream csv;
  nse::sim::write_tracks_csv(csv, *controller.setup());
  std::istringstream rows(csv.str());
  std::string line;
  REQUIRE(std::getline(rows, line)); // header
  std::size_t row_index = 0;
  while(std::getline(rows, line))
  {
    std::istringstream fields(line);
    std::string track_s, history_s, species, end_reason, truncated, weight_s,
        vertex_s;
    REQUIRE(std::getline(fields, track_s, ','));
    REQUIRE(std::getline(fields, history_s, ','));
    REQUIRE(std::getline(fields, species, ','));
    REQUIRE(std::getline(fields, end_reason, ','));
    REQUIRE(std::getline(fields, truncated, ','));
    REQUIRE(std::getline(fields, weight_s, ','));
    REQUIRE(std::getline(fields, vertex_s, ','));
    const std::size_t track = std::stoull(track_s);
    if(track >= view.rows.size())
      break; // the display budget showed a prefix; the CSV writes them all
    const nse::app::TrackRow &row = view.rows[track];
    CHECK(row.history == std::stoull(history_s));
    CHECK(std::string(row.species_name) == species);
    CHECK(std::string(row.end_reason) == end_reason);
    CHECK(row.truncated == (truncated == "1"));
    CHECK(row.start_weight == std::stod(weight_s));
    ++row_index;
  }
  CHECK(row_index > 0);
}
