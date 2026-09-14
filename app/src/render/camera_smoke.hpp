#pragma once

#include "render/scene_view.hpp"

namespace nse::app
{
// Deterministic windowed acceptance instrument. Drives the production request,
// camera and renderer; reads bounded pixel regions rather than a driver golden.
class CameraSmoke
{
public:
  CameraSmoke();
  const SceneGeometry &fixture() const { return fixture_; }
  void input(ViewportRequest &request) const;
  void check(const SceneView &scene, const ResolvedViewport &view,
             const ViewportRequest &request);
  bool resize_due() const { return step_ == 11; }
  bool complete() const { return step_ >= 15; }

private:
  struct Picture
  {
    double centre_x = 0, centre_y = 0, width = 0;
    std::size_t pixels = 0;
  };
  SceneGeometry fixture_;
  int step_ = 0;
  ViewportTarget initial_size_;
  Picture initial_, orbited_, panned_;
  std::size_t initial_uploads_ = 0;
};
} // namespace nse::app
