#include "camera.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <numeric>

namespace nse::app
{
namespace
{
constexpr double pi = std::numbers::pi;
constexpr double half_fov = pi / 8.0;
constexpr double pitch_limit = pi / 2.0 - 0.001;
constexpr double min_zoom = 0.001;  // radii
constexpr double max_pan = 10000.0; // radii from the fitted target

bool finite(core::Vec3 v)
{
  return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

bool checked_float(double d, float &f)
{
  if(!std::isfinite(d) || std::abs(d) > std::numeric_limits<float>::max() ||
     (d != 0.0 && std::abs(d) < std::numeric_limits<float>::min()))
    return false;
  f = static_cast<float>(d);
  return true;
}

struct Basis
{
  core::Vec3 right, up, back;
};
Basis basis(const CameraPose &pose)
{
  const double cy = std::cos(pose.yaw), sy = std::sin(pose.yaw);
  const double cp = std::cos(pose.pitch), sp = std::sin(pose.pitch);
  return {{-sy, cy, 0}, {-cy * sp, -sy * sp, cp}, {cy * cp, sy * cp, sp}};
}

CameraMatrix multiply(const CameraMatrix &a, const CameraMatrix &b)
{
  CameraMatrix out{};
  for(std::size_t c = 0; c < 4; ++c)
    for(std::size_t r = 0; r < 4; ++r)
      for(std::size_t k = 0; k < 4; ++k)
        out[c * 4 + r] += a[k * 4 + r] * b[c * 4 + k];
  return out;
}

std::optional<CameraMatrix> inverse(const CameraMatrix &m)
{
  double a[4][8]{};
  for(std::size_t r = 0; r < 4; ++r)
  {
    for(std::size_t c = 0; c < 4; ++c)
      a[r][c] = m[c * 4 + r];
    a[r][r + 4] = 1.0;
  }
  for(std::size_t k = 0; k < 4; ++k)
  {
    std::size_t pivot = k;
    for(std::size_t r = k + 1; r < 4; ++r)
      if(std::abs(a[r][k]) > std::abs(a[pivot][k]))
        pivot = r;
    if(a[pivot][k] == 0.0 || !std::isfinite(a[pivot][k]))
      return {};
    for(std::size_t c = 0; c < 8; ++c)
      std::swap(a[k][c], a[pivot][c]);
    const double divisor = a[k][k];
    for(double &v : a[k])
      v /= divisor;
    for(std::size_t r = 0; r < 4; ++r)
      if(r != k)
      {
        const double factor = a[r][k];
        for(std::size_t c = 0; c < 8; ++c)
          a[r][c] -= factor * a[k][c];
      }
  }
  CameraMatrix out{};
  for(std::size_t c = 0; c < 4; ++c)
    for(std::size_t r = 0; r < 4; ++r)
    {
      out[c * 4 + r] = a[r][c + 4];
      if(!std::isfinite(out[c * 4 + r]))
        return {};
    }
  return out;
}

template <class Matrix>
std::optional<core::Vec3> transform(const Matrix &m, core::Vec3 p)
{
  const double w = m[3] * p.x + m[7] * p.y + m[11] * p.z + m[15];
  if(!finite(p) || !std::isfinite(w) || w == 0.0)
    return {};
  const core::Vec3 out{(m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12]) / w,
                       (m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13]) / w,
                       (m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14]) / w};
  return finite(out) ? std::optional{out} : std::nullopt;
}
} // namespace

std::optional<RenderMapping> render_mapping(const SceneBounds &bounds)
{
  if(!bounds.available)
    return RenderMapping{};
  if(!finite(bounds.lo) || !finite(bounds.hi) || bounds.lo.x > bounds.hi.x ||
     bounds.lo.y > bounds.hi.y || bounds.lo.z > bounds.hi.z)
    return {};
  const core::Vec3 centre{std::midpoint(bounds.lo.x, bounds.hi.x),
                          std::midpoint(bounds.lo.y, bounds.hi.y),
                          std::midpoint(bounds.lo.z, bounds.hi.z)};
  const auto half = bounds.hi - centre;
  double radius = std::hypot(half.x, half.y, half.z);
  if(radius == 0.0)
    radius = 1.0;
  if(!std::isfinite(radius) || radius < std::numeric_limits<double>::min())
    return {};
  return RenderMapping{centre, radius};
}

std::optional<std::array<float, 3>> render_position(core::Vec3 cm,
                                                    const RenderMapping &map)
{
  if(!finite(map.origin) || !std::isfinite(map.scale) || map.scale <= 0.0)
    return {};
  const auto p = (cm - map.origin) / map.scale;
  std::array<float, 3> out{};
  if(!checked_float(p.x, out[0]) || !checked_float(p.y, out[1]) ||
     !checked_float(p.z, out[2]))
    return {};
  return out;
}

bool Camera::reset(const SceneBounds &bounds, double aspect)
{
  return apply_preset(CameraPreset::iso, bounds, aspect);
}

bool Camera::apply_preset(CameraPreset preset, const SceneBounds &bounds,
                          double aspect)
{
  const auto map = render_mapping(bounds);
  if(!map || !std::isfinite(aspect) || aspect <= 0.0)
    return false;
  const double angle =
      std::min(half_fov, std::atan(std::tan(half_fov) * aspect));
  const double fit = 1.1 / std::sin(angle);
  const double distance = map->scale * fit;
  const double maximum = map->scale * std::max(10000.0, fit * 2.0);
  if(!std::isfinite(distance) || distance <= 0.0 || !std::isfinite(maximum) ||
     map->scale * min_zoom <= 0.0)
    return false;
  double yaw = -pi / 3.0;
  double pitch = 0.45;
  switch(preset)
  {
  case CameraPreset::iso:
    break;
  case CameraPreset::xy:
    yaw = -pi / 2.0;
    pitch = pitch_limit;
    break;
  case CameraPreset::xz:
    yaw = -pi / 2.0;
    pitch = 0.0;
    break;
  case CameraPreset::yz:
    yaw = 0.0;
    pitch = 0.0;
    break;
  }
  const CameraPose candidate{map->origin, distance, yaw, pitch};
  Camera next = *this;
  next.pose_ = candidate;
  next.home_ = *map;
  next.max_distance_ = maximum;
  if(!next.frame(bounds, aspect).valid)
    return false;
  *this = next;
  return true;
}

bool Camera::orbit(double dx, double dy)
{
  if(!std::isfinite(dx) || !std::isfinite(dy) || (dx == 0.0 && dy == 0.0))
    return false;
  pose_.yaw = std::remainder(
      pose_.yaw - std::remainder(dx, 2.0 * pi / 0.005) * 0.005, 2.0 * pi);
  pose_.pitch =
      std::clamp(pose_.pitch + std::clamp(dy, -1000.0, 1000.0) * 0.005,
                 -pitch_limit, pitch_limit);
  return true;
}

bool Camera::pan(double dx, double dy, double logical_height)
{
  if(!std::isfinite(dx) || !std::isfinite(dy) ||
     !std::isfinite(logical_height) || logical_height <= 0.0 ||
     (dx == 0.0 && dy == 0.0))
    return false;
  const auto axes = basis(pose_);
  // Drag moves the picture with the pointer, hence the opposite target shift.
  const double units =
      2.0 * (pose_.distance / home_.scale) * std::tan(half_fov);
  auto offset =
      (pose_.target - home_.origin) / home_.scale +
      (axes.right * (-dx / logical_height) + axes.up * (dy / logical_height)) *
          units;
  const double length = std::hypot(offset.x, offset.y, offset.z);
  if(!std::isfinite(length))
    return false;
  if(length > max_pan)
    offset = offset * (max_pan / length);
  const auto target = home_.origin + offset * home_.scale;
  if(!finite(target))
    return false;
  pose_.target = target;
  return true;
}

bool Camera::zoom(double wheel)
{
  if(!std::isfinite(wheel) || wheel == 0.0)
    return false;
  const double ratio = std::exp(std::clamp(-0.15 * wheel, -20.0, 20.0));
  // Clamp in normalised units, before multiplication can overflow in cm.
  pose_.distance =
      home_.scale * std::clamp((pose_.distance / home_.scale) * ratio, min_zoom,
                               max_distance_ / home_.scale);
  return true;
}

CameraFrame Camera::frame(const SceneBounds &bounds, double aspect) const
{
  CameraFrame out;
  const auto map = render_mapping(bounds);
  if(!map || !std::isfinite(aspect) || aspect <= 0.0)
    return out;
  out.mapping = *map;
  const auto axes = basis(pose_);
  const auto eye = (pose_.target - map->origin) / map->scale +
                   axes.back * (pose_.distance / map->scale);
  if(!finite(eye))
    return out;
  // The mapped enclosing sphere is centred at zero with radius one. Derive
  // clipping from its actual depth after pan/zoom, including zoom inside it.
  const double depth = eye.dot(axes.back);
  const double near = std::max(0.00001, (depth - 1.1) * 0.5);
  const double far = std::max(near * 2.0, depth + 1.1);
  const CameraMatrix view{
      axes.right.x,         axes.up.x,         axes.back.x, 0,
      axes.right.y,         axes.up.y,         axes.back.y, 0,
      axes.right.z,         axes.up.z,         axes.back.z, 0,
      -eye.dot(axes.right), -eye.dot(axes.up), -depth,      1};
  CameraMatrix projection{};
  projection[0] = 1.0 / (std::tan(half_fov) * aspect);
  projection[5] = 1.0 / std::tan(half_fov);
  projection[10] = -(far + near) / (far - near);
  projection[11] = -1.0;
  projection[14] = -2.0 * near * (far / (far - near));
  auto matrix = multiply(projection, view);
  for(std::size_t i = 0; i < 16; ++i)
  {
    if(!checked_float(matrix[i], out.mvp[i]))
      return out;
    matrix[i] = out.mvp[i];
  }
  const auto inv = inverse(matrix);
  if(!inv)
    return out;
  out.inverse = *inv;
  out.valid = true;
  return out;
}

std::optional<core::Vec3> project(const CameraFrame &frame, core::Vec3 cm)
{
  if(!frame.valid)
    return {};
  return transform(frame.mvp,
                   (cm - frame.mapping.origin) / frame.mapping.scale);
}

std::optional<core::Vec3> unproject(const CameraFrame &frame, core::Vec3 ndc)
{
  if(!frame.valid)
    return {};
  const auto p = transform(frame.inverse, ndc);
  if(!p)
    return {};
  const auto cm = frame.mapping.origin + *p * frame.mapping.scale;
  return finite(cm) ? std::optional{cm} : std::nullopt;
}

std::optional<CameraRay> camera_ray(const CameraFrame &frame, double u,
                                    double v)
{
  if(!std::isfinite(u) || !std::isfinite(v) || u < 0 || u > 1 || v < 0 || v > 1)
    return {};
  const auto a = unproject(frame, {2 * u - 1, 1 - 2 * v, -1});
  const auto b = unproject(frame, {2 * u - 1, 1 - 2 * v, 1});
  if(!a || !b)
    return {};
  const auto delta = (*b - *a) / frame.mapping.scale;
  const double length = std::hypot(delta.x, delta.y, delta.z);
  if(!std::isfinite(length) || length == 0.0)
    return {};
  return CameraRay{*a, delta / length};
}

} // namespace nse::app
