#pragma once

// NeutronPhotonProduction (Phase 8 N3, N3-D2/D3) — the cold-bound reader over
// one reaction's photon-production directory (`photon_lines`, data_format 2.14,
// id 8000+MT) plus, when a product is a continuous spectrum, its companion
// `spectrum` table (id 9000+MT). One entry per photon product: a yield table
// (photons per reaction vs incident energy), a line energy, and flags marking
// the continuous-spectrum product and primary photons.
//
// The consuming AbsorptionProcess / InelasticProcess walk the products IN
// DIRECTORY ORDER (N3-D6): per product, count = floor(Y) + Bernoulli(frac(Y))
// from the yield; each discrete photon takes its line energy (a primary adds
// AWR/(AWR+1) E_n, data_format 2.14), each continuous photon samples the 9000+MT
// spectrum. This class only reads / evaluates yields and hands out the
// continuous sampler; the budget rule and emission live in the Process.
//
// SRP sibling of the other neutron readers; lifetime: spans view the
// DataLibrary mapping, which must outlive this object.

#include "nse/data/data_library.hpp"
#include "nse/data/neutron_spectrum_sampler.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>

namespace nse::data
{

class NeutronPhotonProduction
{
public:
  // Read the photon_lines directory (z, lines_table_id). If any product is a
  // continuous spectrum, spectrum_table_id must resolve to its `spectrum`
  // table (FormatError otherwise).
  NeutronPhotonProduction(const DataLibrary &lib, int z, int lines_table_id,
                          int spectrum_table_id);

  std::size_t products() const { return flags_.size(); }
  // Photons per reaction of product p at incident energy E (yield interpolated
  // by its stored INT code, held flat outside the grid).
  double yield(std::size_t p, double energy) const;
  double line_energy(std::size_t p) const { return line_[p]; }
  bool is_continuous(std::size_t p) const;
  bool is_primary(std::size_t p) const;

  bool has_continuous() const { return continuous_.has_value(); }
  const NeutronSpectrumSampler &continuous_spectrum() const
  {
    return *continuous_;
  }

private:
  std::span<const double> product_x(std::size_t p) const;
  std::span<const double> product_y(std::size_t p) const;
  std::string identity() const;

  int z_, table_id_;
  std::span<const std::uint64_t> offsets_; // per-product yield offsets (comp 5)
  std::span<const double> x_;               // concatenated yield grids (comp 6)
  std::span<const double> y_;               // concatenated yields (comp 7)
  std::span<const std::uint64_t> interp_;  // per-product INT (comp 14)
  std::span<const double> line_;            // per-product line energy (comp 19)
  std::span<const std::uint64_t> flags_;   // per-product flags (comp 20)
  std::optional<NeutronSpectrumSampler> continuous_;
};

} // namespace nse::data
