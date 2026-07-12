#pragma once

// Material: composition + density + the mixture rule (docs physics write-up,
// mixture eq.). Composition + mixture rule only (SRP): it owns the
// threshold-below-coverage policy for photon cross sections (Step 3/5), but
// interpolation is CrossSectionTable's job and A_i is atomic_weight's.
//
//   Sigma_mat(E)    = sum_i N_i sigma_i(E)       [1/cm]
//   (mu/rho)_mat(E) = sum_i w_i (mu/rho)_i(E)    [cm^2/g]
//
// Lifetime: a bound Material references the DataLibrary (via the
// CrossSectionTable views it holds); the library must outlive it — the same
// documented rule as CrossSectionTable.

#include "nse/core/constants.hpp"
#include "nse/data/cross_section_table.hpp"
#include "nse/data/data_library.hpp"
#include "nse/data/factor_table.hpp"
#include "nse/data/photon_tables.hpp"

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace nse::data
{

// Physical constants used only for the barns/atom -> macroscopic
// conversion. Aliased from nse::core (CLAUDE.md: one definition) — the
// values are unchanged from the Phase 0 gate (validate_xcom.py), so the C++
// XCOM regression still reproduces its numbers bit-for-bit.
inline constexpr double kAvogadro = core::kAvogadro; // 1/mol
inline constexpr double kBarnCm2 = core::kBarnCm2;   // cm^2/barn

class Material
{
public:
  // (Z, fraction) pairs; fractions need not be pre-normalised.
  using Composition = std::vector<std::pair<int, double>>;

  // Build from atom (number) fractions or from weight (mass) fractions;
  // the other representation is derived via A_i. Fractions are
  // normalised. Throws RangeError/std::invalid_argument on: empty
  // composition, Z outside 1..100, non-positive fraction, non-positive
  // density.
  static Material from_atom_fractions(std::string name,
                                      const Composition &atom_fractions,
                                      double density_g_cm3);
  static Material from_weight_fractions(std::string name,
                                        const Composition &weight_fractions,
                                        double density_g_cm3);

  // Bind per-element CrossSectionTable views for all five photon
  // processes (table ids 1-5) plus the incoherent scattering function
  // S(x,Z) (id 6) and coherent form factor F(x,Z) (id 7), plus — Phase 6 —
  // whatever per-subshell photoelectric tables (ids 100+d) the library
  // carries for each element. The library must outlive this Material. The
  // 1-7 binding and all pre-Phase-6 APIs are untouched (Phases 2-5 stay
  // bit-for-bit); the subshell binding only adds the narrow queries the
  // photoelectric cascade needs.
  void bind(const DataLibrary &lib);
  bool is_bound() const { return bound_ != nullptr; }

  // --- composition ----------------------------------------------------
  const std::string &name() const { return name_; }
  double density() const { return density_g_cm3_; }
  const std::vector<int> &elements() const { return z_; }
  double mass_fraction(int z) const;
  // Number density in atoms/(barn*cm), so Sigma = sum N_i * sigma_i
  // (barns) needs no further unit juggling.
  double number_density(int z) const;

  // --- photon cross sections (require bind) ---------------------------
  // mass attenuation (cm^2/g) and macroscopic cross section (1/cm) of one
  // process at energy E (MeV). `side` selects the branch at a duplicated
  // edge energy (CrossSectionTable::at). Threshold processes contribute
  // exactly 0 below their first grid point; every other out-of-window
  // lookup propagates RangeError.
  double mu_rho(PhotonProcess p, double energy,
                EdgeSide side = EdgeSide::above) const;
  double sigma_macro(PhotonProcess p, double energy,
                     EdgeSide side = EdgeSide::above) const;

  // Totals over all five processes; the without-coherent variant is
  // XCOM's "total attenuation without coherent" and Phase 3's attenuation
  // baseline. Summation order is photoelectric, incoherent, pair_nuclear,
  // pair_electron (+ coherent for the with-coherent totals) — matching
  // the Phase 0 gate so the regression reproduces bit-for-bit.
  double mu_rho_total(double energy, EdgeSide side = EdgeSide::above) const;
  double mu_rho_total_without_coherent(double energy,
                                       EdgeSide side = EdgeSide::above) const;
  double sigma_macro_total(double energy,
                           EdgeSide side = EdgeSide::above) const;
  double
  sigma_macro_total_without_coherent(double energy,
                                     EdgeSide side = EdgeSide::above) const;

  // --- per-element quantities (require bind) --------------------------
  // Macroscopic cross section contributed by element z alone for process p
  // (1/cm): Sigma_i = N_i * sigma_i(E). The Compton process walks the
  // cumulative incoherent shares over elements to pick the struck atom (D3);
  // Z is not present -> RangeError.
  double element_sigma_macro(PhotonProcess p, int z, double energy,
                             EdgeSide side = EdgeSide::above) const;

  // --- per-subshell photoelectric xs (require bind; Phase 6 D1) --------
  // EADL designators of the subshells element z has per-subshell
  // photoelectric tables for (ascending; empty when the library carries
  // none for z). Z not present -> RangeError.
  const std::vector<int> &subshell_designators(int z) const;
  // Macroscopic photoelectric cross section of subshell d of element z
  // (1/cm). Below the subshell's edge the channel is closed: absence of
  // coverage is 0, exactly like a threshold process. Unknown designator ->
  // RangeError.
  double element_subshell_sigma_macro(int z, int d, double energy) const;

  // --- momentum-transfer factors (require bind) -----------------------
  // Incoherent scattering function S(x,Z) and coherent form factor
  // F(x,Z), x in inverse angstroms (Compton binding suppression / Rayleigh
  // angular shape). Z must be present in the composition.
  double scattering_function(int z, double x) const;
  double form_factor(int z, double x) const;

private:
  struct Element
  {
    int z;
    double atom_fraction;  // normalised
    double mass_fraction;  // normalised
    double number_density; // atoms/(barn*cm)
    // Cross-section tables for processes 1..5, in enum order; filled by
    // bind(). Views into `bound_`.
    std::vector<CrossSectionTable> tables;
    // Momentum-transfer factor tables (ids 6 and 7), also filled by
    // bind(); std::optional because Element is default-constructed first.
    std::optional<FactorTable> incoherent_sf; // S(x,Z), id 6
    std::optional<FactorTable> coherent_ff;   // F(x,Z), id 7
    // Per-subshell photoelectric tables (ids 100+d) present in the
    // library for this element (Phase 6 D1): designators ascending, and
    // the tables parallel to them.
    std::vector<int> subshell_designators;
    std::vector<CrossSectionTable> subshell_tables;
  };

  Material() = default;
  const Element &element(int z) const;
  // Per-element mass-attenuation contribution of one process (cm^2/g),
  // 0 below a threshold process's coverage.
  double element_mu_rho(const Element &el, PhotonProcess p, double energy,
                        EdgeSide side) const;

  std::string name_;
  double density_g_cm3_ = 0.0;
  std::vector<Element> components_;
  std::vector<int> z_; // element list, same order as components_
  const DataLibrary *bound_ = nullptr;

  static Material finalize(std::string name, std::vector<Element> components,
                           double density_g_cm3);
};

} // namespace nse::data
