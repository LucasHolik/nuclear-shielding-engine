#pragma once

// MeshGrid: the PURE GEOMETRY half of the mesh tally (plan G3-D1). A regular
// Cartesian grid of uniform voxels over an axis-aligned box, the index
// arithmetic that names a voxel, the clip of a flight segment against the box,
// and the 3D-DDA (Amanatides-Woo) walk that hands (voxel, path length in that
// voxel) to a callback.
//
// NO ACCUMULATORS, NO ENERGY, NO WEIGHT, NO STATE. Everything here is const
// after construction and the walk mutates nothing, which is what makes it
// drivable by property tests over random segments with no transport and no
// physics anywhere near it. Its failure mode is a wrong voxel or a lost
// millimetre, and that is the only failure mode it has.
//
// THE SEGMENT IS (origin, direction, length), NOT (p0, p1) — plan G3-D2. The
// transport loops hold exactly those three, and handing them over unchanged is
// what makes "the mesh's total scored length equals the flux tally's total
// track length" an EXACT identity for an un-clipped segment rather than an
// assertion to a tolerance: recovering the length as |p1 - p0| would differ
// from the loop's own `d` in its last ulps. `direction` must be a UNIT vector
// (asserted in Debug); `length` is the distance travelled along it, in cm.

#include "nse/core/vec3.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <limits>
#include <stdexcept>

namespace nse::tally
{

// The part of a segment that lies inside the box, as the parametric interval
// [enter, exit] in distance along `direction` from `origin`. `hit` is false
// when the segment misses the box entirely, and then the two distances carry
// no meaning — a segment wholly outside the mesh costs this test and nothing
// else (D6).
struct MeshSegmentClip
{
  bool hit = false;
  double enter = 0.0;
  double exit = 0.0;
};

class MeshGrid
{
public:
  // `lo`/`hi` are the box corners in cm, `nx`/`ny`/`nz` the voxel counts along
  // each axis. Refuses a non-finite or inverted box, a zero extent on any axis,
  // a zero count on any axis, and a voxel count that would overflow
  // std::size_t. (The cap on how BIG a mesh may be is a tally-level policy —
  // it depends on the energy bins too — and lives in MeshTally, G3-D6.)
  MeshGrid(core::Vec3 lo, core::Vec3 hi, std::size_t nx, std::size_t ny,
           std::size_t nz);

  const core::Vec3 &lo() const { return lo_; }
  const core::Vec3 &hi() const { return hi_; }
  std::size_t nx() const { return nx_; }
  std::size_t ny() const { return ny_; }
  std::size_t nz() const { return nz_; }
  std::size_t voxels() const { return nx_ * ny_ * nz_; }

  // Flat index, i OUTERMOST and k fastest — the same ordering the CSV slice
  // export walks (G3-D11), so "row order" means one thing in this project.
  std::size_t index(std::size_t i, std::size_t j, std::size_t k) const
  {
    return (i * ny_ + j) * nz_ + k;
  }
  void ijk(std::size_t voxel, std::size_t &i, std::size_t &j,
           std::size_t &k) const
  {
    k = voxel % nz_;
    const std::size_t rest = voxel / nz_;
    j = rest % ny_;
    i = rest / ny_;
  }

  const core::Vec3 &voxel_size() const { return cell_; }
  double voxel_volume() const { return cell_.x * cell_.y * cell_.z; }

  core::Vec3 voxel_centre(std::size_t i, std::size_t j, std::size_t k) const
  {
    return {lo_.x + (static_cast<double>(i) + 0.5) * cell_.x,
            lo_.y + (static_cast<double>(j) + 0.5) * cell_.y,
            lo_.z + (static_cast<double>(k) + 0.5) * cell_.z};
  }
  core::Vec3 voxel_centre(std::size_t voxel) const
  {
    std::size_t i = 0, j = 0, k = 0;
    ijk(voxel, i, j, k);
    return voxel_centre(i, j, k);
  }

  // Same box, same counts — compared EXACTLY, for the reason TrackLengthTally
  // compares its volumes exactly: a corner that differs in its last bit is a
  // different grid, and merging two of them would produce a heatmap nobody
  // could attribute to a geometry.
  bool operator==(const MeshGrid &other) const
  {
    return lo_ == other.lo_ && hi_ == other.hi_ && nx_ == other.nx_ &&
           ny_ == other.ny_ && nz_ == other.nz_;
  }

  // The parametric slab test. Restricted to [0, length], so it answers "which
  // part of THIS segment is inside the box" rather than "where does the
  // infinite ray meet it".
  MeshSegmentClip clip(const core::Vec3 &origin, const core::Vec3 &direction,
                       double length) const
  {
    MeshSegmentClip c;
    if(!(length > 0.0))
      return c;
    double t_enter = 0.0;
    double t_exit = length;
    if(!clip_axis(origin.x, direction.x, lo_.x, hi_.x, t_enter, t_exit) ||
       !clip_axis(origin.y, direction.y, lo_.y, hi_.y, t_enter, t_exit) ||
       !clip_axis(origin.z, direction.z, lo_.z, hi_.z, t_enter, t_exit))
      return c;
    c.hit = true;
    c.enter = t_enter;
    c.exit = t_exit;
    return c;
  }

  // Walk the segment through the grid, calling `emit(voxel_index, length_cm)`
  // once per voxel entered, in the order the segment enters them. Amanatides
  // and Woo's 3D-DDA: one division per axis up front, then one comparison and
  // one addition per voxel boundary crossed.
  //
  // TEMPLATED ON THE CALLBACK, not a std::function and not a virtual: this
  // runs once per voxel of every flight segment, which is deep inside the hot
  // path CLAUDE.md exempts from the abstraction rules and squarely inside the
  // "no indirection per lookup" one.
  //
  // A ZERO-LENGTH EMISSION IS POSSIBLE AND DELIBERATE. A segment crossing an
  // exact voxel corner leaves one voxel and enters the diagonal neighbour, and
  // the walk still steps ONE axis at a time — so the intervening voxel is
  // emitted with length 0. Keeping it is what makes the emitted sequence
  // face-adjacent (each step changes exactly one of i, j, k by exactly 1),
  // which is the property the walk is tested on; and it costs nothing
  // numerically, because a voxel scored 0.0 in a history is exactly the zero
  // sample settle() would have folded in for it anyway (G3-D3).
  template <class Emit>
  void walk(const core::Vec3 &origin, const core::Vec3 &direction,
            double length, Emit &&emit) const
  {
    assert(std::abs(direction.norm2() - 1.0) < 1e-9 &&
           "MeshGrid::walk: direction must be a unit vector (G3-D2)");
    const MeshSegmentClip c = clip(origin, direction, length);
    // A miss, or a GRAZE: a segment that touches the box at a single point
    // (entering exactly at a corner, or running along the outside of a face)
    // carries no path length, so it emits nothing rather than marking a voxel
    // touched with a zero it would have been given anyway.
    if(!c.hit || !(c.exit > c.enter))
      return;

    const core::Vec3 entry = origin + direction * c.enter;
    std::size_t v[3] = {voxel_of(entry.x, lo_.x, cell_.x, nx_),
                        voxel_of(entry.y, lo_.y, cell_.y, ny_),
                        voxel_of(entry.z, lo_.z, cell_.z, nz_)};

    const double d[3] = {direction.x, direction.y, direction.z};
    const double o[3] = {entry.x, entry.y, entry.z};
    const double origin_lo[3] = {lo_.x, lo_.y, lo_.z};
    const double cell[3] = {cell_.x, cell_.y, cell_.z};
    const std::size_t n[3] = {nx_, ny_, nz_};

    // NAMED FOR WHAT THE INFINITY MEANS, and the name is load-bearing in a way
    // a local constant's name normally is not. It was `kInf`, and this is a
    // HEADER: a local in a header shadows whatever the INCLUDING translation
    // unit happens to have at namespace scope, and MSVC's /W4 says so (C4459,
    // "declaration hides global declaration"), which under this project's
    // warnings-as-errors is a failed build. `kInf` is a name a physics test
    // reaches for unprompted - four files in tests/ define one at file scope -
    // so the collision was not hypothetical: tests/engine/transport/
    // test_electron_e5.cpp declares one and reaches this header through
    // sim/simulation.hpp -> transport_loop.hpp -> mesh_tally.hpp, and
    // build-test failed on it on both Windows runners. GCC and Clang warn
    // about none of this, so it sat green on Linux and macOS from G3 M1 on
    // 2026-08-23 (which introduced this local; the test's has been there since
    // 2026-08-17) until the first Windows dispatch after it, on 2026-09-04.
    // Nothing compiled it on Windows in between: ci.yml runs only on dispatch
    // and on tags, and none of the local runners is a Windows machine.
    // A name a consumer would not independently invent is the fix; keep it
    // that way rather than shortening it back.
    constexpr double kNeverCrossed = std::numeric_limits<double>::infinity();
    int step[3] = {0, 0, 0};
    double t_max[3] = {kNeverCrossed, kNeverCrossed, kNeverCrossed};
    double t_delta[3] = {kNeverCrossed, kNeverCrossed, kNeverCrossed};
    for(int a = 0; a < 3; ++a)
    {
      if(d[a] > 0.0)
      {
        step[a] = 1;
        const double face =
            origin_lo[a] + static_cast<double>(v[a] + 1) * cell[a];
        t_max[a] = c.enter + (face - o[a]) / d[a];
        t_delta[a] = cell[a] / d[a];
      }
      else if(d[a] < 0.0)
      {
        step[a] = -1;
        const double face = origin_lo[a] + static_cast<double>(v[a]) * cell[a];
        t_max[a] = c.enter + (face - o[a]) / d[a];
        t_delta[a] = cell[a] / -d[a];
      }
      // d[a] == 0.0: the segment never leaves this row. step 0, t_max +inf —
      // the axis-parallel case that a `1/d` written without this branch turns
      // into a division by zero (or, when the origin sits exactly on the face,
      // a 0/0 NaN that compares false against everything and walks one voxel).
    }

    double t = c.enter;
    for(;;)
    {
      // The next boundary along the walk, or the segment's own end.
      int axis = -1;
      double t_next = c.exit;
      for(int a = 0; a < 3; ++a)
        if(t_max[a] < t_next)
        {
          t_next = t_max[a];
          axis = a;
        }
      const double in_voxel = t_next - t;
      emit(index(v[0], v[1], v[2]), in_voxel > 0.0 ? in_voxel : 0.0);
      if(axis < 0)
        return; // the segment ended inside this voxel
      // Exactly one index moves, so the emitted sequence is face-adjacent
      // even where two boundaries coincide.
      if(step[axis] < 0 && v[axis] == 0)
        return; // left the box through the low face
      v[axis] = static_cast<std::size_t>(static_cast<std::ptrdiff_t>(v[axis]) +
                                         step[axis]);
      if(v[axis] >= n[axis])
        return; // left the box through the high face
      t_max[axis] += t_delta[axis];
      t = t_next;
    }
  }

private:
  // One axis of the slab test. Returns false as soon as the interval empties.
  static bool clip_axis(double o, double d, double lo, double hi,
                        double &t_enter, double &t_exit)
  {
    if(d == 0.0)
      return o >= lo && o <= hi; // parallel: inside the slab or nowhere
    double t0 = (lo - o) / d;
    double t1 = (hi - o) / d;
    if(t0 > t1)
      std::swap(t0, t1);
    if(t0 > t_enter)
      t_enter = t0;
    if(t1 < t_exit)
      t_exit = t1;
    return t_enter <= t_exit;
  }

  // The voxel a coordinate falls in, clamped into range. The clamp is not
  // slack: the entry point is on the box by construction, so floor() of the
  // scaled coordinate can land exactly on `n` (a segment entering at the high
  // face) or, one ulp out, on -1, and neither is a different answer — it is
  // the same face read from the other side.
  static std::size_t voxel_of(double x, double lo, double cell, std::size_t n)
  {
    const double scaled = std::floor((x - lo) / cell);
    if(!(scaled > 0.0))
      return 0;
    const double top = static_cast<double>(n - 1);
    return static_cast<std::size_t>(scaled < top ? scaled : top);
  }

  core::Vec3 lo_, hi_, cell_;
  std::size_t nx_, ny_, nz_;
};

} // namespace nse::tally
