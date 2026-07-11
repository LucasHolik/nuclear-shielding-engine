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

// Ray-crossing tolerance (D5): candidate distances at or below this are
// treated as "on the surface, moving off it" and excluded, so a particle
// sitting on a boundary never gets a zero step. In cm; fine for cm-scale
// geometries.
inline constexpr double kSurfaceTolerance = 1e-12;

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
