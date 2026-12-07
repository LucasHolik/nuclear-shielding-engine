#pragma once

#include "run_scene.hpp"

#include <array>
#include <optional>

namespace nse::app
{

using CameraMatrix = std::array<double, 16>; // column-major, GL depth [-1, 1]

struct RenderMapping
{
  core::Vec3 origin{}; // cm
  double scale = 1.0;  // cm per render unit
  bool operator==(const RenderMapping &) const = default;
};

struct CameraFrame
{
  bool valid = false;
  RenderMapping mapping;
  std::array<float, 16> mvp{};
  CameraMatrix inverse{}; // inverse of the exact float matrix sent to GL
};

struct CameraPose
{
  core::Vec3 target{};           // cm
  double distance = 1.0;         // cm
  double yaw = 0.0, pitch = 0.0; // radians, z-up world
  bool operator==(const CameraPose &) const = default;
};

// Mapping depends only on bounds. Missing bounds use a unit default; point
// bounds use a 1 cm radius. Invalid or unrepresentable bounds are unavailable.
std::optional<RenderMapping> render_mapping(const SceneBounds &bounds);
std::optional<std::array<float, 3>> render_position(core::Vec3 cm,
                                                    const RenderMapping &map);
std::optional<core::Vec3> project(const CameraFrame &frame, core::Vec3 cm);
std::optional<core::Vec3> unproject(const CameraFrame &frame, core::Vec3 ndc);

struct CameraRay
{
  core::Vec3 origin{}, direction{}; // cm and unit direction
};
// u/v are image-relative logical fractions, top-left origin. DPI is not used.
std::optional<CameraRay> camera_ray(const CameraFrame &frame, double u,
                                    double v);

enum class CameraPreset
{
  iso,
  xy,
  xz,
  yz
};

class Camera
{
public:
  bool reset(const SceneBounds &bounds, double aspect);
  bool apply_preset(CameraPreset preset, const SceneBounds &bounds,
                    double aspect);
  bool orbit(double dx, double dy); // logical pixels, 0.005 radians per pixel
  bool pan(double dx, double dy, double logical_height);
  bool zoom(double wheel); // fractional notches, exp(-0.15 * wheel)
  CameraFrame frame(const SceneBounds &bounds, double aspect) const;
  const CameraPose &pose() const { return pose_; }

private:
  CameraPose pose_;
  RenderMapping home_;
  double max_distance_ = 1.0; // cm, derived at reset, includes fitted distance
};

} // namespace nse::app
