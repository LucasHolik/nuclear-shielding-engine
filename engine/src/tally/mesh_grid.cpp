#include "nse/tally/mesh_grid.hpp"

#include <string>

namespace nse::tally
{

namespace
{

// A grid whose corner is a NaN or an infinity would make every clip answer
// false and every voxel centre meaningless, and would do it silently: the walk
// would simply never emit. Refused at construction, where there is still a
// caller to name.
bool finite(const core::Vec3 &v)
{
  return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

std::string corner(const core::Vec3 &v)
{
  return "(" + std::to_string(v.x) + ", " + std::to_string(v.y) + ", " +
         std::to_string(v.z) + ")";
}

} // namespace

MeshGrid::MeshGrid(core::Vec3 lo, core::Vec3 hi, std::size_t nx, std::size_t ny,
                   std::size_t nz)
    : lo_(lo), hi_(hi), nx_(nx), ny_(ny), nz_(nz)
{
  if(!finite(lo_) || !finite(hi_))
    throw std::invalid_argument("MeshGrid: the box corners must be finite, got "
                                "lo = " +
                                corner(lo_) + ", hi = " + corner(hi_));
  // Inverted and degenerate are one check on purpose: a zero extent is not a
  // thin mesh, it is a mesh with no volume, and every voxel's flux would be a
  // division by zero.
  if(!(hi_.x > lo_.x) || !(hi_.y > lo_.y) || !(hi_.z > lo_.z))
    throw std::invalid_argument(
        "MeshGrid: the box must have a positive extent on every axis, got "
        "lo = " +
        corner(lo_) + ", hi = " + corner(hi_));
  if(nx_ == 0 || ny_ == 0 || nz_ == 0)
    throw std::invalid_argument(
        "MeshGrid: every voxel count must be at least 1, got " +
        std::to_string(nx_) + " x " + std::to_string(ny_) + " x " +
        std::to_string(nz_));
  // The product is what indexes the accumulator array, so it has to be a real
  // number of voxels rather than a wrapped one. Checked by division, which
  // cannot itself overflow.
  const std::size_t limit = static_cast<std::size_t>(-1);
  if(nx_ > limit / ny_ || nx_ * ny_ > limit / nz_)
    throw std::invalid_argument(
        "MeshGrid: " + std::to_string(nx_) + " x " + std::to_string(ny_) +
        " x " + std::to_string(nz_) +
        " voxels overflows std::size_t. (A mesh anywhere near this size is "
        "refused by MeshTally's accumulator cap long before here.)");

  cell_ = {(hi_.x - lo_.x) / static_cast<double>(nx_),
           (hi_.y - lo_.y) / static_cast<double>(ny_),
           (hi_.z - lo_.z) / static_cast<double>(nz_)};
  // An extent that is positive but smaller than the count can divide to a
  // subnormal or to zero, and a zero-volume voxel is the same division by zero
  // the extent check above exists to stop.
  if(!(cell_.x > 0.0) || !(cell_.y > 0.0) || !(cell_.z > 0.0))
    throw std::invalid_argument(
        "MeshGrid: the box is too small to divide into " + std::to_string(nx_) +
        " x " + std::to_string(ny_) + " x " + std::to_string(nz_) +
        " voxels - at least one voxel edge underflowed to zero");
  // AND THE OTHER END OF THE SAME RULE, which is not the corner check one
  // paragraph up. Both corners can be FINITE and the EXTENT still overflow:
  // lo = -DBL_MAX against hi = +DBL_MAX passes `finite`, passes `hi > lo`,
  // and divides to an infinite voxel edge. Nothing then throws and nothing is
  // right either - voxel_volume() is +inf, so every voxel_flux() reads exactly
  // 0.0 however much was scored into it, and every voxel_centre() is +inf, so
  // no voxel a reader is handed can be placed. That is the mirror of the
  // underflow above (a division by zero there, a division by infinity here)
  // and it is the worse of the two for being SILENT: the run completes and
  // reports a grid of zeros carrying real error bars.
  if(!std::isfinite(cell_.x) || !std::isfinite(cell_.y) ||
     !std::isfinite(cell_.z))
    throw std::invalid_argument(
        "MeshGrid: the box's extent overflows to infinity (lo = " +
        corner(lo_) + ", hi = " + corner(hi_) +
        "), so at least one voxel edge is infinite and every voxel would "
        "report exactly zero however much was scored into it");
  // AND THE QUANTITY THAT IS ACTUALLY DIVIDED BY, which is not the two checks
  // above repeated three times. voxel_flux() divides the mean by
  // cell.x * cell.y * cell.z, and a PRODUCT of three edges that are each
  // finite and strictly positive reaches the same two ends by itself:
  //   * a box of 1e150 cm gives three finite edges whose product overflows to
  //     +inf, so every voxel reads exactly 0.0 however much was scored - the
  //     infinite-edge case above, arrived at by the other route and just as
  //     silent;
  //   * a box of 1e-120 cm gives three positive edges whose product underflows
  //     to 0, and then every voxel reads NaN - worse than the zero, because a
  //     NaN propagates into whatever the CSV is read by.
  // Both were reachable from a scenario file: validate() accepted them and the
  // run completed with exit 0. The rule the two checks above state per EDGE is
  // therefore stated once more over the voxel volume, because that is the
  // number voxel_flux() has in its denominator.
  if(!(voxel_volume() > 0.0) || !std::isfinite(voxel_volume()))
    throw std::invalid_argument(
        "MeshGrid: the voxels of this box are " + std::to_string(cell_.x) +
        " x " + std::to_string(cell_.y) + " x " + std::to_string(cell_.z) +
        " cm, whose volume is not a finite positive number (" +
        std::to_string(voxel_volume()) +
        " cm^3) - every voxel's flux divides by it, so the mesh would report "
        "zeros or NaNs however much was scored. Use a box the geometry fits "
        "in.");
}

} // namespace nse::tally
