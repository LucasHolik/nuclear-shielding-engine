#pragma once

// TabulatedAESampler (Phase 8 N3, N3-D3) — the cold-bound sampler over one
// `tabulated_ae` energy-angle table (data_format 2.13, ACE LAW=61 continua and
// the thermal S(alpha,beta) incoherent-inelastic law): the `spectrum` ragged
// outgoing-energy layout (components 1/5/6/7/13/14) plus a SECOND ragged level
// giving the mu distribution at every outgoing-energy point (components
// 15/16/17/18). Built here for N3's continuum inelastic and reused verbatim by
// N4's thermal inelastic — one sampler, two stages, by design.
//
// sample(E, rng): statistical incident-energy bracket -> inverse-CDF an
// outgoing energy from the row's pdf (per-row INT 1/2) -> the mu law at the
// bracketing outgoing point (representation 0 = discrete cosines sampled as a
// pmf, else the INT-coded tabulated mu pdf). Returns (E', mu) in the STORED
// frame (component 13); the consuming Process boosts CM->lab when so flagged.
//
// SRP sibling of the other ragged samplers. Lifetime: spans view the
// DataLibrary mapping, which must outlive this object.

#include "nse/data/data_library.hpp"
#include "nse/random/rng.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

namespace nse::data
{

class TabulatedAESampler
{
public:
  struct Sample
  {
    double e_out = 0.0;
    double mu = 0.0;
  };

  TabulatedAESampler(const DataLibrary &lib, int z, int table_id);

  int z() const { return z_; }
  int table_id() const { return table_id_; }
  double e_min() const { return e_.front(); }
  double e_max() const { return e_.back(); }
  std::size_t distributions() const { return e_.size(); }
  bool frame_cm() const { return frame_cm_; }

  Sample sample(double energy, random::Rng &rng) const;

private:
  std::span<const double> row_eout(std::size_t i) const;
  std::span<const double> row_pdf(std::size_t i) const;
  // Inverse-CDF an outgoing energy from row i; report the global outgoing-point
  // index whose mu law applies.
  double row_sample_eout(std::size_t i, random::Rng &rng,
                         std::size_t &global_point) const;
  double sample_mu_at(std::size_t global_point, random::Rng &rng) const;
  std::string identity() const;

  int z_, table_id_;
  bool frame_cm_ = false;
  std::span<const double> e_;              // incident grid (comp 1)
  std::span<const std::uint64_t> offsets_; // first-level offsets (comp 5)
  std::span<const double> eout_;           // concatenated outgoing (comp 6)
  std::span<const double> pdf_;            // outgoing pdf (comp 7)
  std::span<const std::uint64_t> interp_;  // per-row INT (comp 14)
  std::span<const std::uint64_t> mu_off_;  // second-level offsets (comp 15)
  std::span<const double> mu_;             // concatenated mu grids (comp 16)
  std::span<const double> mu_pdf_;         // mu densities / probs (comp 17)
  std::span<const std::uint64_t> mu_kind_; // per-point representation (comp 18)
};

} // namespace nse::data
