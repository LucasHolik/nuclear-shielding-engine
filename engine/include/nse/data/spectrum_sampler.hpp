#pragma once

// SpectrumSampler (Phase 7 E2) — a flat, cold-built sampler over one element's
// ragged `spectrum` table (docs/data_format.md 2.4): the family of
// secondary-energy distributions, one per incident-energy grid point
// (bremsstrahlung photon spectra id 8, ionisation recoil spectra id 200+d).
//
// It answers three questions, all consistently derived from the SAME
// per-distribution data so the Class II split closes (D-E2-1/D-E2-2):
//
//   prob_above(E, t)   — probability a secondary exceeds threshold t at
//                        incident energy E (the fraction of the normalised
//                        spectrum above t): the multiplier that turns a total
//                        channel cross section into a HARD cross section;
//   energy_above(E, t) — the mean secondary energy carried above t per
//                        interaction (E[W·1(W>t)]): the mean the restricted
//                        stopping power subtracts;
//   sample_above(E, t) — one secondary energy W > t, sampled from the
//                        restricted, renormalised distribution.
//
// Incident-energy handling (the plan's "interpolate between the two bracketing
// incident-energy CDFs"): between grid points E0, E1 the two above quantities
// are the convex combination with fraction f = (lnE-lnE0)/(lnE1-lnE0), and
// sample_above picks the bracketing distribution proportional to its
// above-threshold mass — so the sampled distribution's mean and tail
// probability EXACTLY match prob_above / energy_above. This is what keeps
// sigma_hard = sigma·prob_above and the restricted-stopping subtraction
// sigma·energy_above self-consistent.
//
// Within one distribution the pdf is piecewise-linear in the outgoing energy
// (EEDL LEP=2), so every integral (mass, mean, and the inverse CDF) is a
// closed form per segment — no quadrature error, exact restriction at an
// arbitrary threshold. Hot-path discipline (U4): the sampler is consumed at
// bind time (building Material's flat hard-xs tables, cold) and per HARD EVENT
// (rare), never per flight step — a binary search per call is fine. Lifetime:
// like CrossSectionTable, the spans view the DataLibrary mapping, which must
// outlive this object.

#include "nse/data/data_library.hpp"
#include "nse/random/rng.hpp"

#include <cstddef>
#include <span>
#include <string>
#include <vector>

namespace nse::data
{

class SpectrumSampler
{
public:
  // View the spectrum table (z, table_id) of `lib`: components 1 (incident
  // grid), 5 (offsets), 6 (outgoing grids), 7 (pdf) per docs 2.4.
  // FormatError on a malformed / absent table (ragged-index or count
  // violations, non-positive normalisation).
  SpectrumSampler(const DataLibrary &lib, int z, int table_id);

  int z() const { return z_; }
  int table_id() const { return table_id_; }
  double e_min() const { return e_.front(); }
  double e_max() const { return e_.back(); }
  std::size_t distributions() const { return e_.size(); }

  // Probability that a secondary exceeds `cutoff` at incident energy E
  // (E clamped to the incident grid coverage; cutoff <= 0 -> the whole
  // spectrum, prob = 1). Dimensionless in [0, 1].
  double prob_above(double energy, double cutoff) const;

  // Mean secondary energy carried above `cutoff` per interaction,
  // E[W·1(W>cutoff)] (MeV) — NOT conditioned on W>cutoff (multiply
  // prob_above out to get the conditional mean). This is the quantity the
  // restricted stopping power subtracts (sigma·energy_above).
  double energy_above(double energy, double cutoff) const;

  // Sample one secondary energy W > cutoff at incident energy E from the
  // restricted, renormalised distribution. Requires prob_above(E,cutoff) > 0
  // (the caller reaches here only after a hard event was sampled from a
  // cross section proportional to prob_above, so mass is guaranteed).
  double sample_above(double energy, double cutoff, random::Rng &rng) const;

  // The BELOW-cutoff complements (Phase 7 E4, mixed elastic): probability
  // that the outgoing value falls below `cutoff`, and one sample from the
  // distribution restricted, renormalised, to outgoing < cutoff. Same
  // bracket-selection consistency as the above-family. Unlike prob_above,
  // no sign shortcut is applied to `cutoff` — the outgoing axis of an
  // `angular` table is mu = cos(theta) in [-1, 1], where negative cutoffs
  // are legitimate. sample_below requires prob_below(E,cutoff) > 0 (the
  // caller's hard cross section is proportional to it).
  double prob_below(double energy, double cutoff) const;
  double sample_below(double energy, double cutoff, random::Rng &rng) const;

  // SECOND moment below cutoff (Phase 7 E5, soft-loss straggling):
  // E[W^2 . 1(W < cutoff)] per interaction (MeV^2) — NOT conditioned on
  // W < cutoff. This is the quantity the soft-collision straggling
  // coefficient Omega2 integrates (sigma . energy2_below), sitting in the
  // same bracket-selection consistency family as prob/energy_above: at
  // cutoff = +inf it is the distribution's full second moment, at (or
  // below) the support start it is 0, and it is monotone in cutoff.
  double energy2_below(double energy, double cutoff) const;

private:
  // One distribution occupies eout_/pdf_ over [offsets_[i], offsets_[i+1]).
  std::span<const double> dist_eout(std::size_t i) const;
  std::span<const double> dist_pdf(std::size_t i) const;

  // Per-distribution integrals (already normalised by the distribution's own
  // full-support integral, so prob is a genuine probability):
  double dist_prob_above(std::size_t i, double cutoff) const;
  double dist_energy_above(std::size_t i, double cutoff) const;
  double dist_sample_above(std::size_t i, double cutoff,
                           random::Rng &rng) const;
  double dist_prob_below(std::size_t i, double cutoff) const;
  double dist_sample_below(std::size_t i, double cutoff,
                           random::Rng &rng) const;
  double dist_energy2_below(std::size_t i, double cutoff) const;

  // Incident bracket [lo, hi] and the log-E interpolation fraction f for E.
  struct Bracket
  {
    std::size_t lo, hi;
    double f; // 0 at lo, 1 at hi
  };
  Bracket bracket(double energy) const;

  std::string identity() const;

  int z_, table_id_;
  std::span<const double> e_;              // incident grid (comp 1)
  std::span<const std::uint64_t> offsets_; // ragged offsets (comp 5)
  std::span<const double> eout_; // concatenated outgoing grids (comp 6)
  std::span<const double> pdf_;  // concatenated densities (comp 7)
  std::vector<double> norm_;     // per-distribution full-support integral
};

} // namespace nse::data
