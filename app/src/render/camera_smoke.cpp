#include "render/camera_smoke.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <stdexcept>

namespace nse::app
{
namespace
{
void require(bool condition, const char *message)
{
  if(!condition)
    throw std::runtime_error(std::string("camera smoke: ") + message);
}
} // namespace

namespace
{
// THE SYNTHETIC PAYLOAD, of geometry this file knows exactly (D-D8). A neutron
// straight up the fixture's axis - which no wireframe line occupies, so a lit
// pixel there is the track and nothing else - plus a photon that BENDS, so the
// per-segment colouring is exercised rather than only a straight run, and a
// one-vertex electron that must contribute no segment and break nothing.
std::shared_ptr<const TracksSnapshot> make_smoke_tracks()
{
  auto tracks = std::make_shared<TracksSnapshot>();
  const auto add = [&](transport::ParticleType species,
                       std::vector<transport::TrackVertex> vertices) {
    TracksSnapshot::Track track;
    track.history = tracks->tracks.size();
    track.species = species;
    track.end = transport::TrackEnd::escaped;
    track.start_weight = 1.0;
    track.first_vertex = tracks->vertices.size();
    track.vertex_count = vertices.size();
    tracks->tracks.push_back(track);
    for(const auto &vertex : vertices)
      tracks->vertices.push_back(vertex);
  };
  add(transport::ParticleType::neutron, {{{0, 0, -4}, 2.0},
                                         {{0, 0, -2}, 2.0},
                                         {{0, 0, 0}, 2.0},
                                         {{0, 0, 2}, 2.0},
                                         {{0, 0, 4}, 2.0}});
  add(transport::ParticleType::photon,
      {{{0, 0, 0}, 2.0}, {{1.5, 0, 2}, 0.8}, {{1.5, 1.5, 3}, 0.05}});
  add(transport::ParticleType::electron, {{{-1.5, 0, 0}, 1.0}});
  tracks->total_tracks = tracks->tracks.size();
  tracks->total_vertices = tracks->vertices.size();
  tracks->complete = true;
  return tracks;
}

// The five vertices of the neutron above, plus the midpoints between them: what
// the drawn polyline must cover, checked by projection rather than by a golden
// image.
constexpr double kNeutronZ[] = {-4.0, -3.0, -2.0, -1.0, 0.0,
                                1.0,  2.0,  3.0,  4.0};

// THE SYNTHETIC MESH (Phase 9 F-D9). Four voxels along each axis over the
// fixture's own box, so a plane is 4 x 4 cells wide enough to sample even at
// the grazing angle the default camera sees an x plane from. The VALUES are a
// PERMUTATION of 1..16 per plane and a different permutation per axis -
// `set_heatmap`'s `value_at` says which and why - and every one of them is
// deliberately distinct and NOT symmetric under a transpose or a flip, so a
// picture drawn with its rows and columns exchanged, or with either reversed,
// puts a different colour under every projected cell centre.
constexpr std::size_t kMeshN = 4;

} // namespace

CameraSmoke::CameraSmoke()
{
  fixture_.bounds = {true, {-2, -2, -5}, {2, 2, 5}};
  fixture_.cylinders = {{1, 3, {1, 0.7f, 0.2f}}, {2, 5, {0.5f, 0.8f, 1}}};
  // Top and bottom chosen so the neutron's segments sit at full intensity: the
  // pixel test is about the picture being DRAWN, and dimming it would make the
  // check about the ramp instead.
  intensity_ = track_intensity_range(2.0, 1e-3);
  tracks_ = make_smoke_tracks();
}

SceneSelection CameraSmoke::selection() const
{
  // Run 1 with overlays allowed, which is what admits the payload at all
  // (D-R7): the previous fixture selection was run 0 with overlays OFF, so a
  // track stage would have drawn nothing however right the rest of it was.
  return {&fixture_, 1, true, fixture_.bounds};
}

std::shared_ptr<const TracksSnapshot> CameraSmoke::tracks() const
{
  // EMPTY UNTIL THE TRACK STAGES, so steps 0-14 draw exactly what they drew
  // before this part and their recorded assertions still mean what they meant.
  return step_ >= 15 && step_ < 17 ? tracks_ : nullptr;
}

HeatmapDisplay CameraSmoke::heatmap_display() const
{
  HeatmapDisplay display;
  display.visible = true;
  // OPAQUE, because these stages compare COLOURS: a cell blended over the
  // background would be testing the blend rather than the colour table, and
  // F-D4's transparency is a property of the pass, not of this check.
  display.opacity = 1.0f;
  return display;
}

// THROUGH THE PRODUCTION DERIVATION, not a hand-built value (F-D9). The
// invariants and the slice are synthetic; `heatmap_view()` is the real one, so
// these stages exercise the plane geometry, the cell grid, the range and the
// sampling rule the panel uses.
void CameraSmoke::set_heatmap(sim::MeshAxis axis, std::size_t index)
{
  RunInvariants invariants;
  invariants.has_mesh = true;
  invariants.mesh_nx = invariants.mesh_ny = invariants.mesh_nz = kMeshN;
  invariants.mesh_quantity = "flux_per_cm2_per_history";
  invariants.scene.mesh_bounds = fixture_.bounds;
  invariants.scene.mesh_nx = kMeshN;
  invariants.scene.mesh_ny = kMeshN;
  invariants.scene.mesh_nz = kMeshN;

  const MeshPlaneExtent extent = plane_extent(axis, kMeshN, kMeshN, kMeshN);
  RunSnapshot frame;
  frame.run_id = 1;
  frame.progress.histories_done = 1;
  MeshSliceSnapshot &slice = frame.mesh;
  slice.available = true;
  slice.axis = axis;
  slice.index = index;
  slice.rows = slice.shown_rows = extent.rows;
  slice.cols = slice.shown_cols = extent.cols;
  slice.planes = extent.planes;
  for(std::size_t row = 0; row < extent.rows; ++row)
    slice.row_index.push_back(row);
  for(std::size_t col = 0; col < extent.cols; ++col)
    slice.col_index.push_back(col);
  // EACH PLANE CARRIES A DIFFERENT PERMUTATION OF THE SAME SIXTEEN NUMBERS,
  // and both halves of that are deliberate. A PERMUTATION, so every cell of a
  // plane has its own value and the shown range is the same 1..16 - which puts
  // the sixteen normalised positions a sixteenth apart, far enough that a
  // neighbour's colour cannot be mistaken for a cell's own. A DIFFERENT one per
  // axis, because an offset or a scale would leave the NORMALISED positions
  // identical (the range moves with them), the scalar stream would be the same
  // sixteen floats twice running, and its upload key would rightly decline to
  // move - making the "a new plane is one upload of each stream" assertion
  // below untrue of a correct implementation.
  const auto value_at = [axis](std::size_t k) {
    switch(axis)
    {
    case sim::MeshAxis::x:
      return 1.0 + static_cast<double>(k);
    case sim::MeshAxis::y:
      return 16.0 - static_cast<double>(k);
    case sim::MeshAxis::z:
      break;
    }
    // 5 and 16 are coprime, so this is a permutation of 1..16 too.
    return 1.0 + static_cast<double>((k * 5 + 3) % 16);
  };
  for(std::size_t row = 0; row < extent.rows; ++row)
    for(std::size_t col = 0; col < extent.cols; ++col)
    {
      slice.value.push_back(value_at(row * extent.cols + col));
      slice.relative_error.push_back(0.1);
    }

  SnapshotRequest request;
  request.mesh_axis = axis;
  request.mesh_index = index;
  heatmap_ = heatmap_view(RunState::finished, &invariants, &frame, request,
                          heatmap_display());
}

void CameraSmoke::input(ViewportRequest &request) const
{
  request.input = {};
  auto &in = request.input;
  in.hovered = in.owns_item = in.focused = true;
  if(step_ == 0 || step_ == 9)
    in.reset = true;
  // The track stage's gesture and the heatmap's move the CAMERA and nothing
  // else, which is the half "uniforms only" is about: a wheel notch acts in one
  // frame, where an orbit needs a press frame and a motion frame.
  if(step_ == 16 || step_ == 19)
    in.wheel = -1;
  if(step_ == 1 || step_ == 2)
  {
    in.down[0] = true;
    in.pressed[0] = step_ == 1;
    if(step_ == 2)
    {
      in.dx = 65;
      in.dy = 35;
    }
  }
  if(step_ == 4 || step_ == 5)
  {
    in.down[1] = true;
    in.pressed[1] = step_ == 4;
    if(step_ == 5)
    {
      in.dx = 50;
      in.dy = 25;
    }
  }
  if(step_ == 7)
    in.wheel = 2;
}

void CameraSmoke::check(const SceneView &scene, const ResolvedViewport &view,
                        const ViewportRequest &request)
{
  if(complete() || !request.visible || !request.target.valid)
    return;
  // THE HEATMAP STAGES ARE THEIR OWN CHECK (Phase 9 F-D9): the shells are put
  // away for them, so the rim-projection assertion the stages below rest on
  // would have nothing to sample.
  if(step_ >= 18)
  {
    if(step_ == 18)
      check_draw_counts(view, request);
    check_heatmap(scene, view, request);
    return;
  }
  require(view.camera.valid, "unavailable camera");
  const auto &target = request.target;
  if(step_ == 11 && target.width == initial_size_.width &&
     target.height == initial_size_.height)
    return; // wait within --frames for the platform resize event
  const auto pixels = scene.read_pixels();
  const auto lit = [&](int x, int y) {
    if(x < 0 || y < 0 || x >= target.width || y >= target.height)
      return false;
    const auto i =
        (static_cast<std::size_t>(y) * static_cast<std::size_t>(target.width) +
         static_cast<std::size_t>(x)) *
        4;
    return pixels.at(i) > 80 || pixels.at(i + 1) > 80 || pixels.at(i + 2) > 80;
  };
  // THE NEUTRON'S OWN COLOUR AND NOTHING ELSE'S. The two shells are orange and
  // light blue, the photon track is yellow-white and the background is dark
  // grey - none of them is green-dominant - so this counts the track rather
  // than guessing which lit pixel belongs to what.
  const auto green = [&](int x, int y) {
    if(x < 0 || y < 0 || x >= target.width || y >= target.height)
      return false;
    const auto i =
        (static_cast<std::size_t>(y) * static_cast<std::size_t>(target.width) +
         static_cast<std::size_t>(x)) *
        4;
    const int r = pixels.at(i), g = pixels.at(i + 1), b = pixels.at(i + 2);
    return g > 80 && g > r + 25 && g > b + 25;
  };
  Picture picture;
  int left = target.width, right = 0;
  for(int y = 0; y < target.height; ++y)
    for(int x = 0; x < target.width; ++x)
    {
      if(green(x, y))
        ++picture.track_pixels;
      if(lit(x, y))
      {
        ++picture.pixels;
        picture.centre_x += x;
        picture.centre_y += y;
        left = std::min(left, x);
        right = std::max(right, x);
      }
    }
  if(step_ == 13)
  {
    require(!scene.message().empty() && picture.pixels == 0,
            "unrepresentable inner shell left a misleading partial shield");
    require(scene.uploads() == initial_uploads_ + 2,
            "refused geometry did not replace the previous upload");
    // Recover through the same selection/upload/render path on the next frame.
    fixture_.bounds = {true, {-2, -2, -5}, {2, 2, 5}};
    fixture_.cylinders = {{1, 3, {1, 0.7f, 0.2f}}, {2, 5, {0.5f, 0.8f, 1}}};
    std::printf(
        "camera smoke step 13: entire unrepresentable buffer cleared\n");
    ++step_;
    return;
  }
  require(scene.message().empty(), "unavailable scene");
  require(picture.pixels > 100, "draw produced no meaningful geometry");
  const double count = static_cast<double>(picture.pixels);
  picture.centre_x =
      picture.centre_x / count * request.rect.width / target.width;
  picture.centre_y =
      picture.centre_y / count * request.rect.height / target.height;
  picture.width = (right - left) * request.rect.width / target.width;
  // Known rim vertices must appear in their predicted
  // physical pixel neighbourhoods. Logical projection is scaled exactly once.
  int samples = 0, hits = 0;
  for(const auto &shell : fixture_.cylinders)
    for(int i = 0; i < 32; ++i)
      for(double z : {-shell.half_height, shell.half_height})
      {
        const double a = 2 * std::numbers::pi * i / 32;
        const auto p = project(view.camera, {shell.radius * std::cos(a),
                                             shell.radius * std::sin(a), z});
        require(p.has_value(), "invalid fixture projection");
        const int x =
            static_cast<int>(std::floor((p->x + 1) * 0.5 * target.width));
        const int y =
            static_cast<int>(std::floor((p->y + 1) * 0.5 * target.height));
        if(x < 3 || y < 3 || x >= target.width - 3 || y >= target.height - 3)
          continue;
        ++samples;
        bool found = false;
        for(int dy = -3; dy <= 3; ++dy)
          for(int dx = -3; dx <= 3; ++dx)
            found = found || lit(x + dx, y + dy);
        hits += found ? 1 : 0;
      }
  require(samples >= 60 && hits >= samples * 9 / 10,
          "geometry missed its projected pixel regions (stale transform or "
          "upload)");
  if(step_ == 0)
  {
    initial_size_ = target;
    initial_ = picture;
    initial_uploads_ = scene.uploads();
  }
  else if(step_ < 12)
    require(scene.uploads() == initial_uploads_,
            "camera motion rebuilt geometry");
  else
    require(scene.uploads() == initial_uploads_ + (step_ == 12 ? 1 : 3),
            "mapping change or recovery did not replace the upload");
  if(step_ == 3)
  {
    orbited_ = picture;
    require(std::abs(picture.width - initial_.width) > 2,
            "orbit did not change the picture");
  }
  if(step_ == 6)
  {
    panned_ = picture;
    require(std::abs(picture.centre_x - orbited_.centre_x - 50) < 8 &&
                std::abs(picture.centre_y - orbited_.centre_y + 25) < 8,
            "pan moved in the wrong direction or used physical input units");
  }
  if(step_ == 8)
    require(picture.width > panned_.width * 1.15,
            "wheel zoom did not enlarge the picture");
  if(step_ == 10)
    require(std::abs(picture.width - initial_.width) < 1 &&
                std::abs(picture.centre_x - initial_.centre_x) < 1,
            "reset did not restore the fixture");
  // --- the track stages (Phase 9 G6d-D8) ------------------------------------
  if(step_ == 14)
  {
    // The baseline the three stages below are measured against: the shells are
    // back, the mapping is back, and no payload has been supplied yet.
    require(picture.track_pixels == 0,
            "a track drew before any payload was supplied");
    track_uploads_ = scene.track_uploads();
  }
  if(step_ >= 15)
  {
    require(scene.track_message().empty(), "refused track buffer");
    // The payload arriving is one upload and the payload going is another; the
    // camera gesture between them is NEITHER, which is the half "uniforms only"
    // is a claim about (D-D4).
    const std::size_t expected = track_uploads_ + (step_ == 17 ? 2 : 1);
    require(scene.track_uploads() == expected,
            step_ == 16 ? "a camera gesture rebuilt the track buffer"
                        : "the track payload did not replace the upload");
  }
  if(step_ == 15 || step_ == 16)
  {
    require(picture.track_pixels > 20,
            "the synthetic tracks did not reach the picture");
    // The drawn polyline must lie where the transform says it does, checked
    // the way the shells above are: projected points, bounded neighbourhoods,
    // and the track's OWN colour rather than any lit pixel.
    int track_samples = 0, track_hits = 0;
    for(double z : kNeutronZ)
    {
      const auto p = project(view.camera, {0, 0, z});
      require(p.has_value(), "invalid track projection");
      const int x =
          static_cast<int>(std::floor((p->x + 1) * 0.5 * target.width));
      const int y =
          static_cast<int>(std::floor((p->y + 1) * 0.5 * target.height));
      if(x < 3 || y < 3 || x >= target.width - 3 || y >= target.height - 3)
        continue;
      ++track_samples;
      bool found = false;
      for(int dy = -3; dy <= 3; ++dy)
        for(int dx = -3; dx <= 3; ++dx)
          found = found || green(x + dx, y + dy);
      track_hits += found ? 1 : 0;
    }
    require(track_samples >= 6 && track_hits >= track_samples * 8 / 10,
            "tracks missed their projected pixel regions (stale transform or "
            "upload)");
  }
  if(step_ == 17)
  {
    require(picture.track_pixels == 0,
            "a dropped payload left its tracks on screen");
    // THE SHELLS GO AWAY FOR THE HEATMAP STAGES, so the only thing in the
    // picture is the slice and a cell's colour is the cell's. The upload
    // counters are taken here, before the first heatmap picture exists.
    fixture_.cylinders.clear();
    heatmap_position_uploads_ = scene.heatmap_position_uploads();
    heatmap_scalar_uploads_ = scene.heatmap_scalar_uploads();
    set_heatmap(sim::MeshAxis::z, 1);
  }
  std::printf("camera smoke step %d: %zu lit pixels, %zu track pixels, "
              "%d/%d projected regions, %dx%d target\n",
              step_, picture.pixels, picture.track_pixels, hits, samples,
              target.width, target.height);
  if(step_ == 11)
  {
    // Same cylinders, different mapping: model the later visible-overlay union
    // without introducing an overlay reader. This still encloses every shell.
    fixture_.bounds = {true, {-4, -3, -6}, {5, 4, 7}};
  }
  if(step_ == 12)
  {
    // Both extents individually satisfy G6a's interval, but the inner shell
    // cannot survive normalisation to float. Put the valid outer shell first
    // to prove that a successful prefix is also discarded on refusal.
    fixture_.bounds = {true, {-1e17, -1e17, -1e17}, {1e17, 1e17, 1e17}};
    fixture_.cylinders = {{1e17, 1e17, {0.5f, 0.8f, 1}},
                          {1e-37, 1e-37, {1, 0.7f, 0.2f}}};
  }
  ++step_;
}

// Exercise draw accounting in the existing windowed check. A separate renderer
// keeps these deliberate refusals out of main's upload keys and displayed FBO.
void CameraSmoke::check_draw_counts(const ResolvedViewport &view,
                                    const ViewportRequest &request) const
{
  SceneView probe;
  const auto tracks =
      build_track_segments(*tracks_, view.camera.mapping, intensity_);
  const auto positions = build_heatmap_positions(heatmap_, view.camera.mapping);
  const auto scalars = build_heatmap_scalars(heatmap_);
  require(tracks.vertices.size() == 12 && positions.vertices.size() == 96 &&
              scalars.vertices.size() == 96,
          "draw-count fixture lost its overlay vertices");
  require(probe.set_track_segments(tracks) &&
              probe.set_heatmap_positions(positions) &&
              probe.set_heatmap_scalars(scalars),
          "draw-count fixture upload was refused");
  const auto counts = [&](GLsizei track, GLsizei heatmap, const char *message) {
    require(probe.drawn_track_vertices() == track &&
                probe.drawn_heatmap_vertices() == heatmap,
            message);
  };
  const auto render = [&] {
    require(probe.render(request.target, view.camera),
            "draw-count fixture render was refused");
  };
  counts(0, 0, "uploads were counted as draws");
  render();
  counts(12, 96, "drawn overlays were not counted");

  probe.set_heatmap_display(false, 1);
  render();
  counts(12, 0, "a hidden slice was counted as drawn");
  probe.set_heatmap_display(true, 1);
  render();
  counts(12, 96, "showing the slice did not restore its drawn count");

  auto invalid_camera = view.camera;
  invalid_camera.valid = false;
  require(!probe.render(request.target, invalid_camera),
          "an invalid camera was accepted");
  counts(0, 0, "a refused camera retained drawn counts");
  render();
  counts(12, 96, "camera recovery did not restore drawn counts");

  auto invalid_target = request.target;
  invalid_target.valid = false;
  require(!probe.render(invalid_target, view.camera),
          "an invalid target was accepted");
  counts(0, 0, "an early target refusal retained drawn counts");
  render();
  counts(12, 96, "target recovery did not restore drawn counts");

  require(!probe.set_cylinders({{-1, 1, {1, 1, 1}}}, view.camera.mapping),
          "an invalid cylinder was accepted");
  require(!probe.render(request.target, view.camera),
          "refused geometry was drawn");
  counts(0, 0, "refused geometry retained drawn counts");
  require(probe.set_cylinders({}, view.camera.mapping),
          "empty geometry was refused");
  render();
  counts(12, 96, "geometry recovery did not restore drawn counts");

  auto mismatched = scalars;
  mismatched.vertices.pop_back();
  require(probe.set_heatmap_scalars(mismatched),
          "mismatched scalar upload was refused");
  render();
  counts(12, 0, "mismatched slice streams were counted as drawn");
  require(probe.set_heatmap_scalars(scalars) && probe.set_track_segments({}),
          "overlay replacement was refused");
  render();
  counts(0, 96, "a cleared track buffer retained its drawn count");
  require(probe.set_heatmap_positions({}) && probe.set_heatmap_scalars({}),
          "empty slice upload was refused");
  render();
  counts(0, 0, "empty overlays retained drawn counts");
  std::printf("camera smoke: draw counts reject hidden, refused, mismatched "
              "and empty overlays, and recover after refusal\n");
}

// --- the heatmap stages (Phase 9 G6f-D9) ------------------------------------
//
// EACH CELL'S OWN COLOUR, AT ITS OWN PROJECTED POSITION, ON ALL THREE AXES.
// The comparison is against `heatmap_color()` of the position the CORE computed
// for that cell - not against a colour spelled here - so a transposed plane, a
// mirrored one and a colormap the shader derives differently from the legend
// are all one assertion rather than three.
void CameraSmoke::check_heatmap(const SceneView &scene,
                                const ResolvedViewport &view,
                                const ViewportRequest &request)
{
  require(view.camera.valid, "unavailable camera");
  require(scene.message().empty(), "unavailable scene");
  require(scene.heatmap_message().empty(), "refused heatmap buffer");

  // THE TWO UPLOAD COUNTERS ARE THE OTHER HALF OF F-D2, and they are counted
  // rather than argued: a picture arriving is one upload of each stream, a new
  // plane is another, the payload going is another - and the CAMERA GESTURE at
  // step 19 is none, which is what "uniforms only" is a claim about.
  const std::size_t pictures = step_ == 18   ? 1
                               : step_ == 19 ? 1
                               : step_ == 20 ? 2
                               : step_ == 21 ? 3
                                             : 4;
  if(scene.heatmap_position_uploads() != heatmap_position_uploads_ + pictures ||
     scene.heatmap_scalar_uploads() != heatmap_scalar_uploads_ + pictures)
  {
    // The numbers are in the message, because "did not replace the upload" on
    // its own sends whoever meets it back to a printf.
    std::fprintf(stderr,
                 "camera smoke step %d: expected %zu position and %zu scalar "
                 "uploads, saw %zu and %zu\n",
                 step_, heatmap_position_uploads_ + pictures,
                 heatmap_scalar_uploads_ + pictures,
                 scene.heatmap_position_uploads(),
                 scene.heatmap_scalar_uploads());
    require(false, step_ == 19
                       ? "a camera gesture rebuilt a heatmap buffer"
                       : "the heatmap picture did not replace the upload");
  }

  const auto &target = request.target;
  const auto pixels = scene.read_pixels();
  // The expected colour as the framebuffer holds it: GL_RGBA8 and no sRGB
  // conversion, so a float channel is its rounded byte.
  const auto expected_byte = [](float channel) {
    return static_cast<int>(std::lround(std::clamp(channel, 0.0f, 1.0f) * 255));
  };
  const auto matches = [&](int x, int y, const std::array<float, 3> &color) {
    if(x < 0 || y < 0 || x >= target.width || y >= target.height)
      return false;
    const auto i =
        (static_cast<std::size_t>(y) * static_cast<std::size_t>(target.width) +
         static_cast<std::size_t>(x)) *
        4;
    for(std::size_t c = 0; c < 3; ++c)
      if(std::abs(static_cast<int>(pixels.at(i + c)) -
                  expected_byte(color[c])) > 4)
        return false;
    return true;
  };

  int cells = 0, hits = 0;
  const MeshPlaneGeometry &plane = heatmap_.plane;
  for(std::size_t row = 0; row < heatmap_.shown_rows; ++row)
    for(std::size_t col = 0; col < heatmap_.shown_cols; ++col)
    {
      const HeatmapSample sample =
          heatmap_.samples.at(row * heatmap_.shown_cols + col);
      require(sample.kind == HeatmapSampleKind::value,
              "the synthetic mesh produced a voxel with no value");
      const auto p = project(view.camera, mesh_voxel_centre(plane, row, col));
      require(p.has_value(), "invalid voxel projection");
      const int x =
          static_cast<int>(std::floor((p->x + 1) * 0.5 * target.width));
      const int y =
          static_cast<int>(std::floor((p->y + 1) * 0.5 * target.height));
      ++cells;
      const auto color = heatmap_color(sample.position);
      bool found = false;
      for(int dy = -1; dy <= 1; ++dy)
        for(int dx = -1; dx <= 1; ++dx)
          found = found || matches(x + dx, y + dy, color);
      hits += found ? 1 : 0;
    }
  require(cells == static_cast<int>(kMeshN * kMeshN),
          "the synthetic plane lost cells");
  if(step_ < 22)
    require(hits == cells,
            "a heatmap cell missed its own colour at its own projected "
            "position (transposed plane, flipped image, or a colour table the "
            "shader and the legend do not share)");
  else
    require(hits == 0, "a dropped heatmap left its slice on screen");

  std::printf("camera smoke step %d: heatmap %s:%zu, %d/%d cells at their own "
              "colour, %zu position uploads, %zu scalar uploads\n",
              step_, heatmap_.axis_name, heatmap_.index, hits, cells,
              scene.heatmap_position_uploads(), scene.heatmap_scalar_uploads());

  // The next stage's picture, set at the end of this one so main draws it on
  // the following frame.
  if(step_ == 19)
    set_heatmap(sim::MeshAxis::y, 2);
  if(step_ == 20)
    set_heatmap(sim::MeshAxis::x, 0);
  ++step_;
}
} // namespace nse::app
