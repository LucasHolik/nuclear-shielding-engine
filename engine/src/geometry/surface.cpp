#include "nse/geometry/surface.hpp"

#include <cmath>
#include <limits>

namespace nse::geometry
{

namespace
{

constexpr double kInf = std::numeric_limits<double>::infinity();

double component(const core::Vec3 &v, Axis a)
{
  switch(a)
  {
  case Axis::x:
    return v.x;
  case Axis::y:
    return v.y;
  default:
    return v.z;
  }
}

// The two perpendicular components of v relative to axis `a`, as a 2-vector
// packed into (x, y) of the result.
struct Perp
{
  double u, v;
};

Perp perp(const core::Vec3 &p, Axis a)
{
  switch(a)
  {
  case Axis::x:
    return {p.y, p.z};
  case Axis::y:
    return {p.x, p.z};
  default:
    return {p.x, p.y};
  }
}

// Smallest root of a*t^2 + b*t + c = 0 with t > kSurfaceTolerance, or +inf.
// Stable form: q = -(b + sign(b)*sqrt(disc))/2, roots q/a and c/q — the
// subtraction that kills naive quadratics on grazing / on-surface starts
// never happens.
double smallest_positive_root(double a, double b, double c)
{
  if(a == 0.0)
    return kInf; // ray parallel to the quadric's axis: f constant along it
  const double disc = b * b - 4.0 * a * c;
  if(disc <= 0.0)
    return kInf; // miss or exact tangent: no crossing
  const double sqrt_disc = std::sqrt(disc);
  const double q = -0.5 * (b + std::copysign(sqrt_disc, b));
  // q == 0 only if b == 0 and disc == 0, excluded above.
  double t1 = q / a;
  double t2 = c / q;
  if(t1 > t2)
    std::swap(t1, t2);
  if(t1 > kSurfaceTolerance)
    return t1;
  if(t2 > kSurfaceTolerance)
    return t2;
  return kInf;
}

} // namespace

double sense(const Surface &s, const core::Vec3 &pos)
{
  switch(s.kind)
  {
  case Surface::Kind::plane:
    return component(pos, s.axis) - s.offset;
  case Surface::Kind::sphere: {
    const core::Vec3 m = pos - s.center;
    return m.norm2() - s.radius * s.radius;
  }
  default: // cylinder
  {
    const Perp m = perp(pos - s.center, s.axis);
    return m.u * m.u + m.v * m.v - s.radius * s.radius;
  }
  }
}

double distance_to_surface(const Surface &s, const core::Vec3 &pos,
                           const core::Vec3 &dir)
{
  switch(s.kind)
  {
  case Surface::Kind::plane: {
    const double v = component(dir, s.axis);
    if(v == 0.0)
      return kInf; // parallel to the plane
    const double t = (s.offset - component(pos, s.axis)) / v;
    return t > kSurfaceTolerance ? t : kInf;
  }
  case Surface::Kind::sphere: {
    const core::Vec3 m = pos - s.center;
    const double a = dir.norm2();
    const double b = 2.0 * m.dot(dir);
    const double c = m.norm2() - s.radius * s.radius;
    return smallest_positive_root(a, b, c);
  }
  default: // cylinder
  {
    const Perp m = perp(pos - s.center, s.axis);
    const Perp d = perp(dir, s.axis);
    const double a = d.u * d.u + d.v * d.v;
    const double b = 2.0 * (m.u * d.u + m.v * d.v);
    const double c = m.u * m.u + m.v * m.v - s.radius * s.radius;
    return smallest_positive_root(a, b, c);
  }
  }
}

double sense_derivative(const Surface &s, const core::Vec3 &pos,
                        const core::Vec3 &dir)
{
  switch(s.kind)
  {
  case Surface::Kind::plane:
    return component(dir, s.axis);
  case Surface::Kind::sphere:
    return 2.0 * (pos - s.center).dot(dir);
  default: // cylinder
  {
    const Perp m = perp(pos - s.center, s.axis);
    const Perp d = perp(dir, s.axis);
    return 2.0 * (m.u * d.u + m.v * d.v);
  }
  }
}

} // namespace nse::geometry
