#include "nse/tally/mesh_tally.hpp"

#include <cmath>
#include <cstdint>

namespace nse::tally
{

namespace
{

// What one accumulator actually costs: its moments, plus the sparse buffer's
// per-bin value and flag. TAKEN FROM THE TYPES rather than remembered — the
// figure D6 carried was wrong by a factor of two and a half, and a sizeof
// written down in prose is exactly how that happens.
constexpr std::size_t kBytesPerAccumulator =
    sizeof(MomentAccumulator) + sizeof(double) + sizeof(unsigned char);

std::string megabytes(std::size_t accumulators)
{
  const double mb = static_cast<double>(accumulators) *
                    static_cast<double>(kBytesPerAccumulator) /
                    (1024.0 * 1024.0);
  return std::to_string(static_cast<std::uint64_t>(mb + 0.5)) + " MB";
}

} // namespace

std::size_t MeshTally::checked_size(const MeshGrid &grid, std::size_t bins,
                                    std::size_t cap)
{
  const std::size_t voxels = grid.voxels();
  if(bins != 0 && voxels > static_cast<std::size_t>(-1) / bins)
    throw std::invalid_argument("MeshTally: " + std::to_string(voxels) +
                                " voxels x " + std::to_string(bins) +
                                " energy bins overflows std::size_t");
  const std::size_t total = voxels * bins;
  if(total <= cap)
    return total;

  // BOTH NUMBERS, because the one a user needs is the second (G3-D6). The pool
  // multiple is REPORTED and not enforced at run level: RunOptions is per-run
  // and a tally is per-setup, so a run-level budget check would be a new
  // cross-seam rule in a stage that is not otherwise touching the reduction.
  // G3-O4 records the enforcement as the GUI's, since the GUI is the thing
  // that can type 512 into a box.
  constexpr std::size_t kIllustrativeThreads = 8;
  constexpr std::size_t kPoolSlack = 2; // simulation.cpp's kSlack
  constexpr std::size_t kPoolCopies =
      kIllustrativeThreads + kPoolSlack + 1; // + the master tally
  throw std::invalid_argument(
      "MeshTally: " + std::to_string(total) + " accumulators (" +
      std::to_string(grid.nx()) + " x " + std::to_string(grid.ny()) + " x " +
      std::to_string(grid.nz()) + " voxels x " + std::to_string(bins) +
      " energy bin" + (bins == 1 ? "" : "s") + ") exceeds the cap of " +
      std::to_string(cap) + ". That is " + megabytes(total) +
      " per tally, and the chunked reduction clones one per pool slot "
      "(threads + " +
      std::to_string(kPoolSlack) + ") beside this one - " +
      megabytes(total * kPoolCopies) + " across a run on " +
      std::to_string(kIllustrativeThreads) +
      " threads. Use fewer voxels or fewer energy bins, or raise the cap "
      "explicitly at construction if that is what you meant.");
}

std::vector<double> MeshTally::checked_edges(std::vector<double> edges)
{
  if(edges.size() < 2)
    throw std::invalid_argument(
        "MeshTally: an energy-binned (mode B) mesh needs at least 2 energy "
        "edges (1 bin), got " +
        std::to_string(edges.size()) +
        ". For an un-binned mesh use the response-weighted constructor with a "
        "default-constructed MeshResponse.");
  for(std::size_t i = 0; i < edges.size(); ++i)
  {
    if(!std::isfinite(edges[i]))
      throw std::invalid_argument("MeshTally: energy edges must be finite");
    if(i > 0 && !(edges[i] > edges[i - 1]))
      throw std::invalid_argument(
          "MeshTally: energy edges must be strictly ascending, but edge " +
          std::to_string(i) + " (" + std::to_string(edges[i]) +
          ") does not exceed edge " + std::to_string(i - 1) + " (" +
          std::to_string(edges[i - 1]) + ")");
  }
  return edges;
}

MeshTally::MeshTally(MeshGrid grid, MeshResponse response,
                     std::size_t accumulator_cap)
    : grid_(std::move(grid)), mode_(MeshMode::ResponseWeighted),
      response_(std::move(response)), bins_(1), cap_(accumulator_cap),
      scores_(checked_size(grid_, 1, accumulator_cap))
{}

MeshTally::MeshTally(MeshGrid grid, std::vector<double> energy_edges,
                     std::size_t accumulator_cap)
    : grid_(std::move(grid)), mode_(MeshMode::EnergyBinned),
      edges_(checked_edges(std::move(energy_edges))), bins_(edges_.size() - 1),
      cap_(accumulator_cap),
      scores_(checked_size(grid_, bins_, accumulator_cap))
{}

} // namespace nse::tally
