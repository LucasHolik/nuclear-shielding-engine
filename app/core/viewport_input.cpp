#include "viewport_input.hpp"

#include <cmath>
#include <limits>

namespace nse::app
{
namespace
{
bool valid_rect(const ImageRect &r)
{
  return std::isfinite(r.x) && std::isfinite(r.y) && std::isfinite(r.width) &&
         std::isfinite(r.height) && r.width > 0 && r.height > 0;
}
bool same_bounds(const SceneBounds &a, const SceneBounds &b)
{
  if(a.available != b.available)
    return false;
  if(!a.available)
    return true;
  // Invalid arithmetic never drives a camera. Treat two invalid bounds as
  // the same unavailable presentation, including NaNs (which compare unequal).
  const auto ma = render_mapping(a), mb = render_mapping(b);
  if(!ma || !mb)
    return !ma && !mb;
  return a.lo == b.lo && a.hi == b.hi;
}
} // namespace

ViewportTarget viewport_target(const ImageRect &rect, double scale_x,
                               double scale_y, GraphicsLimits limits)
{
  if(!valid_rect(rect) || !std::isfinite(scale_x) || !std::isfinite(scale_y) ||
     scale_x <= 0 || scale_y <= 0)
    return {};
  const double w = std::round(rect.width * scale_x);
  const double h = std::round(rect.height * scale_y);
  if(!std::isfinite(w) || !std::isfinite(h) || w < 1 || h < 1 ||
     w > limits.width || h > limits.height ||
     w > std::numeric_limits<int>::max() || h > std::numeric_limits<int>::max())
    return {};
  return {true, static_cast<int>(w), static_cast<int>(h)};
}

PresentationId presentation_id(std::uint64_t run, std::uint64_t generation)
{
  return {run, run == 0 ? generation : 0};
}

std::optional<CameraRay> viewport_ray(const ResolvedViewport &view,
                                      double screen_x, double screen_y)
{
  if(!valid_rect(view.rect))
    return {};
  return camera_ray(view.camera, (screen_x - view.rect.x) / view.rect.width,
                    (screen_y - view.rect.y) / view.rect.height);
}

ResolvedViewport ViewportState::resolve(Camera &camera, PresentationId id,
                                        const SceneBounds &bounds,
                                        const ViewportRequest &request)
{
  ResolvedViewport out{{}, request.rect, {}};
  const bool changed = initial_ || id != id_ || !same_bounds(bounds_, bounds);
  if(changed)
  {
    id_ = id;
    bounds_ = bounds;
    initial_ = false;
    fit_ = pending_reset_ = true;
    preset_ = CameraPreset::iso;
    button_ = -1;
    moved_ = false;
  }
  const auto &in = request.input;
  if(!request.visible || !request.target.valid || !valid_rect(request.rect))
  {
    button_ = -1;
    return out;
  }
  const double aspect = request.rect.width / request.rect.height;
  const bool reset_iso = in.reset || changed || pending_reset_;
  const bool apply_preset = !reset_iso && in.preset.has_value();
  if(reset_iso)
    preset_ = CameraPreset::iso;
  else if(apply_preset)
    preset_ = *in.preset;
  const bool reset = reset_iso || apply_preset;
  if(reset || fit_)
  {
    if(!camera.apply_preset(preset_, bounds, aspect))
    {
      button_ = -1;
      return out;
    }
    pending_reset_ = false;
  }
  if(reset)
  {
    button_ = -1;
    fit_ = true;
  }
  else if(in.blocked || !in.focused)
    button_ = -1;
  else
  {
    if(button_ >= 0 &&
       (!in.down[static_cast<std::size_t>(button_)] || !in.owns_item))
    {
      // THE RELEASE FRAME, WHICH IS THE ONE PLACE A CLICK CAN BE SEEN
      // (Phase 9 G6f-D6). A LEFT gesture that never moved the camera and
      // ended with the pointer still on the image is a click; the end of an
      // orbit, any pan, and a drag that wandered off the item are not. A
      // gesture cancelled by a reset, a popup or the window losing focus never
      // reaches here at all, which is what makes those three not clicks either.
      if(button_ == 0 && !pan_ && !moved_ && in.hovered && !in.down[0] &&
         std::isfinite(in.cursor_x) && std::isfinite(in.cursor_y))
        out.click = {true, in.cursor_x, in.cursor_y};
      button_ = -1;
    }
    bool just_pressed = false;
    if(button_ < 0 && in.hovered && in.owns_item)
      for(std::size_t i = 0; i < in.pressed.size(); ++i)
        if(in.pressed[i] && in.down[i])
        {
          button_ = static_cast<int>(i);
          pan_ = i != 0 || in.shift;
          just_pressed = true;
          moved_ = false;
          break;
        }
    // The press frame's delta may originate on another widget. Motion starts
    // on the following frame; modifier and button are latched until release.
    if(button_ >= 0 && !just_pressed)
    {
      const bool moved = pan_ ? camera.pan(in.dx, in.dy, request.rect.height)
                              : camera.orbit(in.dx, in.dy);
      if(moved)
      {
        fit_ = false;
        moved_ = true;
      }
    }
    if(in.hovered && !in.foreign_active && camera.zoom(in.wheel))
    {
      fit_ = false;
      // A ZOOM IS THE CAMERA MOVING TOO (the G6f review). The click rule above
      // is stated as "a gesture that never moved the camera", and a wheel notch
      // inside a held press moved it - so a press, a scroll and a release was
      // reported as a click on a picture the user had just re-aimed. Set
      // unconditionally: a press CLEARS this, so a zoom before one is not held
      // against the click that follows.
      moved_ = true;
    }
  }
  out.camera = camera.frame(bounds, aspect);
  return out;
}

bool CylinderUploadKey::update(const std::vector<SceneCylinder> &cylinders,
                               const RenderMapping &mapping)
{
  if(!initial_ && cylinders == cylinders_ && mapping == mapping_)
    return false;
  cylinders_ = cylinders;
  mapping_ = mapping;
  initial_ = false;
  return true;
}
} // namespace nse::app
