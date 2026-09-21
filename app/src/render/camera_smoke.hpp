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
// AND SINCE G6f IT CARRIES A HEATMAP TOO (F-D9). Same argument, one part on:
// extending an instrument that is already in every app-smoke runner costs
// nothing, where a second flag would cost four job bodies for one check. The
// picture is SYNTHETIC and its geometry is known here - a mesh of distinct
// per-cell values over the fixture's own box, on ALL THREE axes - so each
// cell's own colour can be read in a projected pixel neighbourhood and compared
// with `heatmap_color()` of the position the core computed for it. That is
// transposition, flip and colormap mismatch caught by one assertion rather than
// three.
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
  // The heatmap main draws in place of the panel's, and the two uniforms it
  // draws it with. Opacity is 1 throughout, deliberately: the pixel test is a
  // COLOUR comparison, and a blended cell would be testing the blend.
  const HeatmapView &heatmap() const { return heatmap_; }
  HeatmapDisplay heatmap_display() const;
  bool heatmap_shown() const { return step_ >= 18 && step_ < 22; }
  void input(ViewportRequest &request) const;
  void check(const SceneView &scene, const ResolvedViewport &view,
             const ViewportRequest &request);
  bool resize_due() const { return step_ == 11; }
  bool complete() const { return step_ >= 23; }

private:
  struct Picture
  {
    double centre_x = 0, centre_y = 0, width = 0;
    std::size_t pixels = 0;
    std::size_t track_pixels = 0;
  };
  // The heatmap stages have their own check, because they are a different
  // subject: the shells are put away for them, so the rim-projection assertion
  // the first fifteen stages rest on has nothing to sample.
  void check_heatmap(const SceneView &scene, const ResolvedViewport &view,
                     const ViewportRequest &request);
  void set_heatmap(sim::MeshAxis axis, std::size_t index);
  void check_draw_counts(const ResolvedViewport &view,
                         const ViewportRequest &request) const;

  SceneGeometry fixture_;
  // A NEUTRON along the fixture's axis, which no wireframe line occupies, and a
  // PHOTON off it. The neutron's colour is the only green in the picture, so
  // "the track drew" is a channel test rather than a guess about which lit
  // pixel belongs to what.
  std::shared_ptr<const TracksSnapshot> tracks_;
  TrackIntensityRange intensity_;
  // Built by `set_heatmap` through the PRODUCTION `heatmap_view()`, so the
  // stages exercise the same derivation the panel does rather than a hand-built
  // value that could agree with nothing.
  HeatmapView heatmap_;
  int step_ = 0;
  ViewportTarget initial_size_;
  Picture initial_, orbited_, panned_;
  std::size_t initial_uploads_ = 0;
  std::size_t track_uploads_ = 0;
  std::size_t heatmap_position_uploads_ = 0;
  std::size_t heatmap_scalar_uploads_ = 0;
};
} // namespace nse::app
