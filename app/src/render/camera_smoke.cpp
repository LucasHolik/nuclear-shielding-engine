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

void CameraSmoke::input(ViewportRequest &request) const
{
  request.input = {};
  auto &in = request.input;
  in.hovered = in.owns_item = in.focused = true;
  if(step_ == 0 || step_ == 9)
    in.reset = true;
  // The track stages move the CAMERA and nothing else, which is the half
  // "uniforms only" is about: a wheel notch acts in one frame, where an orbit
  // needs a press frame and a motion frame.
  if(step_ == 16)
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
    require(picture.track_pixels == 0,
            "a dropped payload left its tracks on screen");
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
} // namespace nse::app
