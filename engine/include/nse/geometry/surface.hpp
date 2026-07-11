#pragma once

// Surface kernels (hot path; SOLID relaxed). The compiled CSG runtime only
// ever intersects three surface species — axis-aligned plane, sphere,
// axis-aligned infinite cylinder (D2/D3 in the Phase 5 plan): a box lowers to
// 6 planes and a finite cylinder to an infinite cylinder + 2 cap planes.
// Surface is a flat record (type enum + coefficients) and the kernels are
// plain free functions switching on the enum — no virtual dispatch per
// flight step.
//
// Sign convention (documented per D5, relied on by find_cell): the signed
// surface function f(pos) is
//   plane     f = pos[axis] - offset
//   sphere    f = |pos - center|^2 - radius^2
//   cylinder  f = |perp(pos - center)|^2 - radius^2   (perp: drop the axis
//                                                      component)
// and a point with f >= 0 lies on the POSITIVE side (exactly-on-surface
// resolves positive). "Inside" a primitive is the negative side.

#include "nse/core/vec3.hpp"

#include <cstdint>

namespace nse::geometry
{

enum class Axis : std::uint8_t
{
  x = 0,
  y = 1,
  z = 2,
};

// The `a` component of `v` — the Axis enum used as a Vec3 accessor. Shared
// by the surface kernels and the CSG lowering (one switch, not per-file
// copies).
inline double component(const core::Vec3 &v, Axis a)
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

// `v` with its `a` component replaced by `value` (the setter half).
inline core::Vec3 with_component(core::Vec3 v, Axis a, double value)
{
  switch(a)
  {
  case Axis::x:
    v.x = value;
    break;
  case Axis::y:
    v.y = value;
    break;
  default:
    v.z = value;
    break;
  }
  return v;
}

struct Surface
{
  enum class Kind : std::uint8_t
  {
    plane,    // axis-aligned: pos[axis] = offset
    sphere,   // |pos - center| = radius
    cylinder, // infinite, axis-aligned through center
  };

  Kind kind = Kind::plane;
  Axis axis = Axis::x; // plane normal / cylinder axis (ignored: sphere)
  core::Vec3 center{}; // sphere / cylinder axis point (ignored: plane)
  double radius = 0.0; // sphere / cylinder (ignored: plane)
  double offset = 0.0; // plane coordinate along `axis` (ignored otherwise)
};

// ---------------------------------------------------------------------
// Boundary tolerances. All of the geometry layer's near-boundary bands
// live HERE so their relative ordering — which the boundary robustness
// guarantees depend on — is visible in one place:
//
//   kSurfaceTolerance  <<  kOnSurfaceDistance  <=  kAabbSlack
//
// and transport's boundary bump (transport_loop.hpp, 1e-9 cm) sits at the
// kAabbSlack scale: a bumped point must clear kSurfaceTolerance by orders
// of magnitude (so the just-crossed surface is never re-reported at a
// sub-tolerance distance) and must not be rejected by an AABB early-out.
// All values are in cm and sized for cm-scale geometries.
// ---------------------------------------------------------------------

// Ray-crossing tolerance (D5): candidate distances at or below this are
// treated as "on the surface, moving off it" and excluded, so a particle
// sitting on a boundary never gets a zero step.
inline constexpr double kSurfaceTolerance = 1e-12;

// "Is f within rounding noise of the surface?" — the half-width IN DISTANCE
// of the band inside which the position-only sign of f is unreliable and
// the direction of motion decides instead (cell_contains_along). Orders
// above double rounding at cm scale, orders below any physical feature.
inline constexpr double kOnSurfaceDistance = 1e-10;

// AABB early-out slack: crossing iterations evaluate membership at points
// computed to lie exactly ON a face, which rounding can land a hair outside
// the exact box. Far below any feature size, far above rounding.
inline constexpr double kAabbSlack = 1e-9;

// The signed surface function f(pos) (see the sign convention above).
double sense(const Surface &s, const core::Vec3 &pos);

// Smallest ray distance t > kSurfaceTolerance with f(pos + t*dir) = 0, or
// +infinity when the ray never crosses (miss, tangent, parallel). Quadratics
// use the numerically stable root form, so grazing and from-on-the-surface
// starts do not lose precision to cancellation.
double distance_to_surface(const Surface &s, const core::Vec3 &pos,
                           const core::Vec3 &dir);

// Directional derivative d/dt f(pos + t*dir) at t = 0. Used to resolve
// which side of a just-crossed surface the ray is moving toward (the
// on-surface sense the position-only f cannot answer reliably).
double sense_derivative(const Surface &s, const core::Vec3 &pos,
                        const core::Vec3 &dir);

} // namespace nse::geometry
