#pragma once

// NeutronSpectrumSampler (Phase 8 N3, N3-D3) — the cold-bound sampler over one
// neutron-use `spectrum` table (data_format 2.12): a family of outgoing-energy
// distributions, one per incident-energy grid point, used for continuum
// neutron products (uncorrelated energy, id 2000/4000+MT) and for continuous
// photon-production spectra (id 9000+MT). Per-row ENDF INT code 1 (histogram)
// or 2 (lin-lin); anything else is a pipeline-guarantee violation ->
// FormatError.
//
// Photon spectra carry a discrete-line PREFIX (component 10 = per-row count):
// the first n_discrete entries of a row are lines — component 6 the line
// energy, component 7 the line PROBABILITY (not a density) — and the rest is
// the continuous tabulated pdf; the sampler picks line-vs-continuum by stored
// mass. Neutron energy laws have no prefix (n_discrete == 0).
//
// It answers sample(E, rng) AND mean_energy(E) closed-form per segment — the
// evaluated per-collision mean V-N3a compares the sampled photon energy
// against. Incident-energy handling is the statistical bracket the
// SpectrumSampler / NeutronAngularTable use: pick the upper row with the log-E
// fraction, so the sampled mean matches mean_energy exactly.
//
// SRP sibling of SpectrumSampler and NeutronAngularTable — they share only the
// ragged on-disk encoding (the N2-D5 reasoning). The stored `frame` (component
// 13) is exposed; the CM->lab boost of a neutron continuum lives in the
// consuming Process (neutron_kinematics), not here. Lifetime: spans view the
// DataLibrary mapping, which must outlive this object.

#include "nse/data/data_library.hpp"
#include "nse/random/rng.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

namespace nse::data
{

class NeutronSpectrumSampler
{
public:
  NeutronSpectrumSampler(const DataLibrary &lib, int z, int table_id);

  int z() const { return z_; }
  int table_id() const { return table_id_; }
  double e_min() const { return e_.front(); }
  double e_max() const { return e_.back(); }
  std::size_t distributions() const { return e_.size(); }
  bool frame_cm() const { return frame_cm_; }

  // Sample one outgoing energy (MeV) at incident energy E, in the STORED frame.
  double sample(double energy, random::Rng &rng) const;
  // Mean outgoing energy (MeV) at incident energy E in the stored frame — the
  // convex combination of the bracketing rows' means (consistent with the
  // statistical row pick).
  double mean_energy(double energy) const;

private:
  std::span<const double> row_eout(std::size_t i) const;
  std::span<const double> row_pdf(std::size_t i) const;
  std::size_t n_discrete(std::size_t i) const;

  // Per-row: total mass (line probabilities + continuum integral), mean, and
  // one sampled outgoing energy.
  double row_mass(std::size_t i) const;
  double row_mean(std::size_t i) const;
  double row_sample(std::size_t i, random::Rng &rng) const;

  struct Bracket
  {
    std::size_t lo, hi;
    double f; // 0 at lo, 1 at hi (log-E fraction)
  };
  Bracket bracket(double energy) const;
  std::string identity() const;

  int z_, table_id_;
  bool frame_cm_ = false;
  std::span<const double> e_;              // incident grid (comp 1)
  std::span<const std::uint64_t> offsets_; // ragged offsets (comp 5)
  std::span<const double> eout_;           // concatenated outgoing (comp 6)
  std::span<const double> pdf_;            // concatenated densities (comp 7)
  std::span<const std::uint64_t> interp_;  // per-row INT code (comp 14)
  std::span<const std::uint64_t>
      n_disc_; // per-row line count (comp 10; may be empty)
};

} // namespace nse::data
