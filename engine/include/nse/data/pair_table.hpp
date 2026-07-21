#pragma once

// PairTable (Phase 8 N3, N3-D3) — the kind-2.10 `(x, y)` evaluator: a general
// lin-scale pair table with one explicit ENDF interpolation code (1 histogram,
// 2 lin-lin, 5 log-log). Used for photon-production YIELDS (photons per
// reaction vs incident energy) and multi-law slot-APPLICABILITY weights.
//
// SRP sibling of the ragged samplers (SpectrumSampler / NeutronAngularTable):
// it shares only the on-disk encoding, nothing extends it — the same split as
// LinearXsTable vs CrossSectionTable (N2-D5 reasoning). It ONLY evaluates.
//
// An evaporation-law reaction stores its theta(E) parameter under the same
// `pair` layout (data_format 3.4) with an extra frame scalar and the
// restriction energy U (component 9); this class reads theta(E) via y(), and
// the caller pairs it with the closed-form sampler in neutron_kinematics.hpp.
//
// Lifetime (the CrossSectionTable rule): the spans view the DataLibrary
// mapping, which must outlive this object.

#include "nse/data/data_library.hpp"

#include <cstdint>
#include <span>
#include <string>

namespace nse::data
{

class PairTable
{
public:
  // View the pair table (z, table_id): components 1 (x grid), 2 (values),
  // 14 (scalar INT code). FormatError on a malformed / absent table.
  PairTable(const DataLibrary &lib, int z, int table_id);

  int z() const { return z_; }
  int table_id() const { return table_id_; }
  double x_min() const { return x_.front(); }
  double x_max() const { return x_.back(); }

  // Evaluate y at x per the stored INT code, held flat outside the grid (no
  // extrapolation). Log-log falls back to lin-lin on any non-positive endpoint
  // (the pipeline permits y == 0).
  double y(double x) const;

  // The evaporation restriction energy U (MeV): present only when the table
  // was written with the evaporation scalar (component 9). has_scalar() is
  // false for ordinary yield / applicability tables.
  bool has_scalar() const { return has_scalar_; }
  double scalar() const { return scalar_; }

private:
  std::string identity() const;

  int z_, table_id_;
  std::uint64_t interp_ = 2;
  std::span<const double> x_;
  std::span<const double> y_;
  bool has_scalar_ = false;
  double scalar_ = 0.0;
};

} // namespace nse::data
