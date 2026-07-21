#pragma once

// KalbachSampler (Phase 8 N3, N3-D3) — the cold-bound sampler over one
// `correlated` Kalbach-Mann energy-angle table (data_format 2.11): the
// `spectrum` ragged outgoing-energy layout plus the tabulated precompound
// fraction r (component 11) and slope a (component 12), one value per
// outgoing-energy point. The frame is always centre-of-mass (asserted at
// construction, the require_cm idiom).
//
// sample(E, rng) draws an outgoing energy E' from the row's tabulated pdf
// (statistical incident-energy bracket, per-row INT 1/2), interpolates (r, a)
// at E', and samples the CM cosine closed-form from the Kalbach kernel
//   p(mu) = a/(2 sinh a) [cosh(a mu) + r sinh(a mu)]
// = the mixture (1-r) cosh(a mu) + r e^{a mu} (both halves normalise to
// 2 sinh(a)/a), inverted branch-by-branch. The consuming Process boosts the
// returned (E', mu) from CM to lab with neutron_kinematics.
//
// SRP sibling of the other ragged samplers (shares only the on-disk encoding).
// Lifetime: spans view the DataLibrary mapping, which must outlive this object.

#include "nse/data/data_library.hpp"
#include "nse/random/rng.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

namespace nse::data
{

class KalbachSampler
{
public:
  struct Sample
  {
    double e_out = 0.0; // outgoing neutron energy, centre-of-mass (MeV)
    double mu = 0.0;    // centre-of-mass scattering cosine
  };

  KalbachSampler(const DataLibrary &lib, int z, int table_id);

  int z() const { return z_; }
  int table_id() const { return table_id_; }
  double e_min() const { return e_.front(); }
  double e_max() const { return e_.back(); }
  std::size_t distributions() const { return e_.size(); }

  Sample sample(double energy, random::Rng &rng) const;

private:
  std::span<const double> row_eout(std::size_t i) const;
  std::span<const double> row_pdf(std::size_t i) const;
  std::span<const double> row_r(std::size_t i) const;
  std::span<const double> row_a(std::size_t i) const;
  // Inverse-CDF a single outgoing energy from row i and report the containing
  // segment index (for the r/a interpolation at the sampled E').
  double row_sample_eout(std::size_t i, random::Rng &rng) const;
  static double sample_mu(double a, double r, random::Rng &rng);
  std::string identity() const;

  int z_, table_id_;
  std::span<const double> e_;              // incident grid (comp 1)
  std::span<const std::uint64_t> offsets_; // ragged offsets (comp 5)
  std::span<const double> eout_;           // concatenated outgoing (comp 6)
  std::span<const double> pdf_;            // concatenated densities (comp 7)
  std::span<const double> kr_;             // Kalbach r (comp 11)
  std::span<const double> ka_;             // Kalbach a (comp 12)
  std::span<const std::uint64_t> interp_;  // per-row INT code (comp 14)
};

} // namespace nse::data
