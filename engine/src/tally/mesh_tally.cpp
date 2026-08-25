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

// MiB AND IT SAYS MiB. The divisor is 1024^2, which is what a reader will be
// comparing this against - `free`, RSS, a task manager all report that unit -
// and a figure labelled "MB" while carrying 2^20 is off by 5% against its own
// label. This one is quoted in a refusal a user has to act on, so the label
// and the arithmetic agree.
//
// Takes a DOUBLE count, not a size_t, because the second call site multiplies
// by the pool copies: `total * kPoolCopies` in size_t would wrap for a request
// big enough, and the one number in this message a user cannot check by hand is
// exactly the one that would then be nonsense.
std::string mebibytes(double accumulators)
{
  const double mib = accumulators * static_cast<double>(kBytesPerAccumulator) /
                     (1024.0 * 1024.0);
  return std::to_string(static_cast<std::uint64_t>(mib + 0.5)) + " MiB";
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
  //
  // THIS FIGURE IS ILLUSTRATIVE, AND THAT IS WHY IT MAY LIVE HERE (G3c-D11).
  // The one definition of the multiple is sim::reduction_pool_slots(threads,
  // chunks) - what the reduction actually allocates, and what the CLI prints
  // before a meshed run. It cannot be called from this layer: sim depends on
  // tally, not the reverse. It does not need to be, either, because this
  // message is thrown BEFORE ANY RUN EXISTS, where there is no thread count to
  // be right about - so it quotes a worked example at a stated thread count
  // and says so, rather than pretending to know the run's own number.
  constexpr std::size_t kIllustrativeThreads = 8;
  constexpr std::size_t kPoolSlack = 2; // sim::reduction_pool_slots's kSlack
  constexpr std::size_t kPoolCopies =
      kIllustrativeThreads + kPoolSlack + 1; // + the master tally
  throw std::invalid_argument(
      "MeshTally: " + std::to_string(total) + " accumulators (" +
      std::to_string(grid.nx()) + " x " + std::to_string(grid.ny()) + " x " +
      std::to_string(grid.nz()) + " voxels x " + std::to_string(bins) +
      " energy bin" + (bins == 1 ? "" : "s") + ") exceeds the cap of " +
      std::to_string(cap) + ". That is " +
      mebibytes(static_cast<double>(total)) +
      " per tally, and the chunked reduction clones one per pool slot "
      "(threads + " +
      std::to_string(kPoolSlack) + ") beside this one - " +
      mebibytes(static_cast<double>(total) * static_cast<double>(kPoolCopies)) +
      " across a run on " + std::to_string(kIllustrativeThreads) +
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
