#pragma once

#include "render/scene_view.hpp"

#include <memory>

namespace nse::app
{
// Deterministic windowed acceptance instrument. Drives the production request,
// camera and renderer; reads bounded pixel regions rather than a driver golden.
//
// SINCE G6d IT CARRIES A TRACK PAYLOAD AS WELL (D-R7, D-D8). The flag, the job
// bodies and the `ci parity` matrix are unchanged - extending the STAGES of an
// instrument that is already in every app-smoke runner costs nothing, where a
// second flag would cost four job bodies for one check. The committed cask
// records no tracks (`[tracks] enabled = false`), so the smoke supplies its own
// synthetic set of KNOWN geometry and a selection that admits it; the
// tracks-enabled derived fixture is G6g's S14 and is not pre-empted here.
class CameraSmoke
{
public:
  CameraSmoke();
  const SceneGeometry &fixture() const { return fixture_; }
  // The selection main uses in place of the controller's, which is what lets
  // the synthetic payload be drawn at all: run 1, overlays allowed, and the
  // fixture's own bounds for framing.
  SceneSelection selection() const;
  std::shared_ptr<const TracksSnapshot> tracks() const;
  TrackIntensityRange intensity() const { return intensity_; }
  void input(ViewportRequest &request) const;
  void check(const SceneView &scene, const ResolvedViewport &view,
             const ViewportRequest &request);
  bool resize_due() const { return step_ == 11; }
  bool complete() const { return step_ >= 18; }

private:
  struct Picture
  {
    double centre_x = 0, centre_y = 0, width = 0;
    std::size_t pixels = 0;
    std::size_t track_pixels = 0;
  };
  SceneGeometry fixture_;
  // A NEUTRON along the fixture's axis, which no wireframe line occupies, and a
  // PHOTON off it. The neutron's colour is the only green in the picture, so
  // "the track drew" is a channel test rather than a guess about which lit
  // pixel belongs to what.
  std::shared_ptr<const TracksSnapshot> tracks_;
  TrackIntensityRange intensity_;
  int step_ = 0;
  ViewportTarget initial_size_;
  Picture initial_, orbited_, panned_;
  std::size_t initial_uploads_ = 0;
  std::size_t track_uploads_ = 0;
};
} // namespace nse::app
