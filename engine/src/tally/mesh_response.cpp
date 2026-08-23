#include "nse/tally/mesh_response.hpp"

#include <cmath>
#include <stdexcept>
#include <string>
#include <utility>

namespace nse::tally
{

MeshResponse::MeshResponse(std::vector<double> edges,
                           std::vector<double> coefficients)
    : edges_(std::move(edges)), coefficients_(std::move(coefficients))
{
  if(edges_.size() < 2)
    throw std::invalid_argument(
        "MeshResponse: need at least 2 energy edges (1 bin), got " +
        std::to_string(edges_.size()) +
        ". A response with no bins is not the null response - spell that as a "
        "default-constructed MeshResponse, which is R = 1 everywhere.");
  if(coefficients_.size() != edges_.size() - 1)
    throw std::invalid_argument(
        "MeshResponse: need one coefficient per bin, got " +
        std::to_string(coefficients_.size()) + " for " +
        std::to_string(edges_.size() - 1) + " bins");
  for(std::size_t i = 0; i < edges_.size(); ++i)
  {
    if(!std::isfinite(edges_[i]))
      throw std::invalid_argument("MeshResponse: energy edges must be finite");
    if(i > 0 && !(edges_[i] > edges_[i - 1]))
      throw std::invalid_argument(
          "MeshResponse: energy edges must be strictly ascending, but edge " +
          std::to_string(i) + " (" + std::to_string(edges_[i]) +
          ") does not exceed edge " + std::to_string(i - 1) + " (" +
          std::to_string(edges_[i - 1]) + ")");
  }
  for(double c : coefficients_)
  {
    // Non-negative, not positive: a response of zero over a band is a
    // legitimate way to say "do not score this energy range", while a NEGATIVE
    // coefficient would silently subtract dose from a voxel a real particle
    // crossed, which no conversion table means and no reader could detect.
    //
    // It is NOT what makes add_zeros exact - that was the earlier reading and
    // it is a weaker claim than the truth. add_zeros leaves max_score alone
    // however negative the samples get, because max_score starts at 0.0 and
    // only ever rises, so max(max_score, 0) is max_score whatever was scored
    // (see the derivation at MomentAccumulator::add_zeros). Tying the two
    // together here would make a genuine physical constraint look like a
    // bookkeeping one, and would leave the next person believing add_zeros
    // needs a guarantee it does not.
    if(!(c >= 0.0) || !std::isfinite(c))
      throw std::invalid_argument(
          "MeshResponse: coefficients must be finite and >= 0, got " +
          std::to_string(c));
  }
}

MeshResponse
MeshResponse::from_flux_to_dose(std::span<const double> energy_edges,
                                const FluxToDoseTable &table)
{
  if(energy_edges.size() < 2)
    throw std::invalid_argument(
        "MeshResponse::from_flux_to_dose: need at least 2 energy edges (1 "
        "bin), got " +
        std::to_string(energy_edges.size()));
  std::vector<double> coefficients;
  coefficients.reserve(energy_edges.size() - 1);
  for(std::size_t b = 0; b + 1 < energy_edges.size(); ++b)
    // ONE LINE, calling the one definition of the midpoint rule, so this and
    // fold_flux_to_dose cannot drift apart (G3-D5). Anything else here would
    // be a second transcription of the rule V-P9c's identity rests on.
    coefficients.push_back(table.coefficient(
        bin_midpoint_energy(energy_edges[b], energy_edges[b + 1])));
  return MeshResponse(
      std::vector<double>(energy_edges.begin(), energy_edges.end()),
      std::move(coefficients));
}

} // namespace nse::tally
