#pragma once

#include "camera.hpp"

#include <array>
#include <cstdint>

namespace nse::app
{

struct ImageRect
{
  double x = 0, y = 0, width = 0, height = 0; // logical screen units
};
struct GraphicsLimits
{
  int width = 0,
      height = 0; // minimum of texture, renderbuffer and viewport limits
};
struct ViewportTarget
{
  bool valid = false;
  int width = 0, height = 0; // physical framebuffer pixels
};
ViewportTarget viewport_target(const ImageRect &rect, double scale_x,
                               double scale_y, GraphicsLimits limits);

struct ViewportInput
{
  bool hovered = false, owns_item = false, foreign_active = false;
  bool focused = true, blocked = false, shift = false, reset = false;
  // left, right, middle. Presses are accepted only on the image item.
  std::array<bool, 3> pressed{}, down{};
  double dx = 0, dy = 0, wheel = 0;
};
struct ViewportRequest
{
  bool visible = false;
  ImageRect rect;
  double scale_x = 1, scale_y = 1;
  ViewportTarget target;
  ViewportInput input;
};

struct PresentationId
{
  std::uint64_t run = 0, preview_generation = 0;
  bool operator==(const PresentationId &) const = default;
};
PresentationId presentation_id(std::uint64_t run, std::uint64_t generation);

// Retained value-only picking seam. No scene or engine pointer survives a
// frame.
struct ResolvedViewport
{
  CameraFrame camera;
  ImageRect rect;
};
std::optional<CameraRay> viewport_ray(const ResolvedViewport &view,
                                      double screen_x, double screen_y);

// Ownership and reset policy, independent of ImGui. Camera stays in main.
class ViewportState
{
public:
  ResolvedViewport resolve(Camera &camera, PresentationId id,
                           const SceneBounds &bounds,
                           const ViewportRequest &request);
  bool dragging() const { return button_ >= 0; }
  bool fitted() const { return fit_; }

private:
  PresentationId id_;
  SceneBounds bounds_;
  bool initial_ = true, fit_ = true, pending_reset_ = true;
  int button_ = -1;
  bool pan_ = false;
};

// Geometry uploads depend on values and the coordinate mapping, never pose.
class CylinderUploadKey
{
public:
  bool update(const std::vector<SceneCylinder> &cylinders,
              const RenderMapping &mapping);

private:
  bool initial_ = true;
  std::vector<SceneCylinder> cylinders_;
  RenderMapping mapping_;
};

} // namespace nse::app
