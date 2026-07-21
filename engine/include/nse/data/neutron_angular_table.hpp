#pragma once

// NeutronAngularTable (Phase 8 N2, N2-D5) — the reusable cold-bound sampler
// over one neutron `angular` table (docs/data_format.md 2.7 + the neutron
// components 13/14): a family of scattering-angle-cosine distributions, one
// per incident-energy grid point, each a piecewise pdf over mu = cos(theta)
// in [-1, 1] with its own ENDF interpolation code.
//
// SRP SIBLING of SpectrumSampler, NOT an extension of it (the same reasoning
// that split LinearXsTable from CrossSectionTable): they share only the
// ragged on-disk encoding. This one answers exactly one question —
// sample_mu(E, rng) — for the elastic angular law (id 3002), so it stays a
// small, single-purpose class. The incident-energy bracket follows the
// statistical-interpolation convention SpectrumSampler uses (pick the
// bracketing row by its mass share under the log-E fraction); within the row
// the cosine is drawn by inverse-CDF honouring the per-row INT code
// (1 = histogram, 2 = lin-lin). Anything else stored is a pipeline-guarantee
// violation -> FormatError.
//
// Frame: the table stores its reference frame (component 13). Elastic is
// asserted centre-of-mass at construction (validate_cm = true); the caller
// boosts CM -> lab with neutron_kinematics. Lifetime: the spans view the
// DataLibrary mapping (like every data-layer view) — the library must outlive
// this object.

#include "nse/data/data_library.hpp"
#include "nse/random/rng.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

namespace nse::data
{

class NeutronAngularTable
{
public:
  // View the `angular` table (z = nuclide index, table_id) of `lib`:
  // components 1 (incident grid), 5 (offsets), 6 (mu grids), 7 (pdf),
  // 14 (per-distribution INT code), 13 (frame). When `require_cm` the frame
  // MUST be centre-of-mass (elastic / discrete levels) — a lab frame is a
  // FormatError. Validates ragged consistency, mu in [-1, 1], INT codes in
  // {1, 2}, and positive per-row normalisation.
  NeutronAngularTable(const DataLibrary &lib, int z, int table_id,
                      bool require_cm);

  int z() const { return z_; }
  int table_id() const { return table_id_; }
  double e_min() const { return e_.front(); }
  double e_max() const { return e_.back(); }
  std::size_t distributions() const { return e_.size(); }
  bool is_centre_of_mass() const { return frame_cm_; }

  // Sample a scattering cosine mu at incident energy E (clamped to the grid
  // coverage): pick the incident-energy bracket by the SpectrumSampler
  // convention, then inverse-CDF within the chosen row. One or two uniforms
  // (bracket pick + inversion).
  double sample_mu(double energy, random::Rng &rng) const;

private:
  std::span<const double> dist_mu(std::size_t i) const;
  std::span<const double> dist_pdf(std::size_t i) const;
  // Renormalised inverse-CDF within row i honouring its INT code.
  double sample_row(std::size_t i, random::Rng &rng) const;
  std::string identity() const;

  int z_, table_id_;
  bool frame_cm_ = true;
  std::span<const double> e_;              // incident grid (comp 1)
  std::span<const std::uint64_t> offsets_; // ragged offsets (comp 5)
  std::span<const double> mu_;             // concatenated mu grids (comp 6)
  std::span<const double> pdf_;            // concatenated densities (comp 7)
  std::span<const std::uint64_t> interp_;  // per-distribution INT code (comp 14)
};

} // namespace nse::data
