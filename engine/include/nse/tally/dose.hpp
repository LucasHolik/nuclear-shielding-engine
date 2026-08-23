#pragma once

// Kerma-approximation dose reporting (Phase 6 D6) — pure post-processing
// helpers over tally results, no transport involvement (SRP; docs section
// "Tallies"). Two routes, matching the roadmap:
//
//   (a) absorbed dose from deposition: Gy per source particle =
//       EnergyDepositionTally cell result [MeV] * MeV->J / cell mass [kg].
//       The mass is supplied by the caller — the cask preset knows its
//       exact analytic cylinder-shell volumes; general CSG volume
//       computation is out of scope.
//
//   (b) ambient dose equivalent from flux: fold the energy-binned
//       track-length flux spectrum with committed photon flux-to-dose
//       conversion coefficients (ICRU-95-style ambient dose per fluence;
//       the reference table lives under tests/references/ with its
//       provenance note). Independent of electron-transport fidelity.

#include <cmath>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace nse::tally
{

// Route (a): absorbed dose in a region, Gy per source particle, from the
// region's mean deposited energy per history (MeV) and its mass (kg).
double dose_gray_per_source_particle(double deposited_MeV_per_history,
                                     double mass_kg);

// Route (b): photon flux-to-dose conversion coefficients h(E) — dose per
// fluence (e.g. pSv cm^2) on an ascending energy grid (MeV). Interpolated
// log-log (both h and E span decades; the convention shielding codes use
// for these tables). Lookup outside the grid is a hard error — dose
// coefficients must never be extrapolated silently.
class FluxToDoseTable
{
public:
  // Throws std::invalid_argument unless: >= 2 points, energies strictly
  // ascending and positive, coefficients positive.
  FluxToDoseTable(std::vector<double> energies_MeV,
                  std::vector<double> coefficients);

  double e_min() const { return e_.front(); }
  double e_max() const { return e_.back(); }
  std::size_t size() const { return e_.size(); }

  // h at `energy_MeV` (same unit as the input coefficients); log-log
  // interpolation, std::out_of_range outside [e_min, e_max].
  double coefficient(double energy_MeV) const;

private:
  std::vector<double> e_, h_, ln_e_, ln_h_;
};

// The energy at which a BIN's dose coefficient is evaluated: the geometric
// midpoint sqrt(lo*hi), the natural centre of the log-spaced bins spectra use.
//
// ONE DEFINITION, AND THAT IS THE POINT (plan G3-D5). Two arrangements of the
// same fold now exist: fold_flux_to_dose below (mode B — tally the spectrum,
// fold it afterwards) and tally::MeshResponse::from_flux_to_dose (mode A —
// fold during scoring, one accumulator per voxel). V-P9c requires the two to
// agree voxel by voxel to round-off, and they only can if the coefficient is
// evaluated at the SAME energy on both routes. Two copies of `sqrt(lo*hi)`
// would agree today and be free to drift; one function cannot.
inline double bin_midpoint_energy(double lo_MeV, double hi_MeV)
{
  return std::sqrt(lo_MeV * hi_MeV);
}

// Fold an energy-binned flux spectrum with h(E): each bin contributes
// flux_per_bin[b] * h(E_mid), with E_mid the bin's geometric midpoint
// (bin_midpoint_energy above).
// Returns dose per source particle in (flux unit) * (coefficient unit) —
// e.g. flux in 1/cm^2 per history and h in pSv cm^2 give pSv per history.
// `energy_edges` (ascending, size bins+1) must lie within the table's
// coverage. Empty spectra are invalid_argument.
double fold_flux_to_dose(std::span<const double> energy_edges,
                         std::span<const double> flux_per_bin,
                         const FluxToDoseTable &conversion);

} // namespace nse::tally
