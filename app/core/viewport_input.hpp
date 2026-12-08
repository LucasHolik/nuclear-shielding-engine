#pragma once

#include "camera.hpp"

#include <array>
#include <cstdint>
#include <optional>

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
  // WHERE THE POINTER IS, in the same logical screen units `rect` is in
  // (Phase 9 G6f-D6). The deltas above say how far it MOVED, which is all an
  // orbit needs and is not enough to aim a ray: picking needs the absolute
  // position, and `viewport_ray` has taken one since G6b with no caller to
  // give it one.
  double cursor_x = 0, cursor_y = 0;
  std::optional<CameraPreset> preset;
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

// A LEFT PRESS THAT ENDED ON THE IMAGE WITHOUT MOTION (Phase 9 G6f-D6). It is
// `ViewportState` that answers this and no one else, because it is the object
// that LATCHES the drag: only it can tell a click from the end of an orbit, and
// only it knows the press was accepted on the image rather than on a widget
// over it. A gesture that moved the camera, one cancelled by a popup or by the
// window losing focus, and one that ended off the item are all not clicks.
struct ViewportClick
{
  bool happened = false;
  double x = 0, y = 0; // logical screen units, where the button was released
};

// Retained value-only picking seam. No scene or engine pointer survives a
// frame.
struct ResolvedViewport
{
  CameraFrame camera;
  ImageRect rect;
  // THE CLICK BELONGS TO THIS FRAME AND THE POSE DOES NOT, which is the trap
  // E-R10 describes: main draws the UI first and resolves the camera
  // afterwards, so the pose a click was AIMED at is the PREVIOUS frame's
  // `ResolvedViewport` - the exact value this call overwrites. main keeps it
  // and picks against that one.
  ViewportClick click;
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
  CameraPreset preset_ = CameraPreset::iso;
  bool initial_ = true, fit_ = true, pending_reset_ = true;
  int button_ = -1;
  bool pan_ = false;
  // Did the latched gesture MOVE the camera? A click is a press that ended
  // without this ever becoming true.
  bool moved_ = false;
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
