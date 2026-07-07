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

#include "nse/data/cross_section_table.hpp"
#include "nse/data/data_library.hpp"
#include "nse/data/photon_tables.hpp"

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace nse::data {

// Physical constants used only for the barns/atom -> macroscopic
// conversion (SI-exact Avogadro; 1 barn = 1e-24 cm^2). Kept bit-identical
// to the Phase 0 gate (validate_xcom.py) so the C++ XCOM regression
// reproduces its numbers exactly.
inline constexpr double kAvogadro = 6.02214076e23;  // 1/mol
inline constexpr double kBarnCm2 = 1.0e-24;         // cm^2/barn

class Material {
public:
    // (Z, fraction) pairs; fractions need not be pre-normalised.
    using Composition = std::vector<std::pair<int, double>>;

    // Build from atom (number) fractions or from weight (mass) fractions;
    // the other representation is derived via A_i. Fractions are
    // normalised. Throws RangeError/std::invalid_argument on: empty
    // composition, Z outside 1..100, non-positive fraction, non-positive
    // density.
    static Material from_atom_fractions(std::string name,
                                        const Composition& atom_fractions,
                                        double density_g_cm3);
    static Material from_weight_fractions(std::string name,
                                          const Composition& weight_fractions,
                                          double density_g_cm3);

    // Bind per-element CrossSectionTable views for all five photon
    // processes (table ids 1-5). The library must outlive this Material.
    void bind(const DataLibrary& lib);
    bool is_bound() const { return bound_ != nullptr; }

    // --- composition ----------------------------------------------------
    const std::string& name() const { return name_; }
    double density() const { return density_g_cm3_; }
    const std::vector<int>& elements() const { return z_; }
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
    double mu_rho_total_without_coherent(
        double energy, EdgeSide side = EdgeSide::above) const;
    double sigma_macro_total(double energy,
                             EdgeSide side = EdgeSide::above) const;
    double sigma_macro_total_without_coherent(
        double energy, EdgeSide side = EdgeSide::above) const;

private:
    struct Element {
        int z;
        double atom_fraction;   // normalised
        double mass_fraction;   // normalised
        double number_density;  // atoms/(barn*cm)
        // Cross-section tables for processes 1..5, in enum order; filled by
        // bind(). Views into `bound_`.
        std::vector<CrossSectionTable> tables;
    };

    Material() = default;
    const Element& element(int z) const;
    // Per-element mass-attenuation contribution of one process (cm^2/g),
    // 0 below a threshold process's coverage.
    double element_mu_rho(const Element& el, PhotonProcess p, double energy,
                          EdgeSide side) const;

    std::string name_;
    double density_g_cm3_ = 0.0;
    std::vector<Element> components_;
    std::vector<int> z_;  // element list, same order as components_
    const DataLibrary* bound_ = nullptr;

    static Material finalize(std::string name,
                             std::vector<Element> components,
                             double density_g_cm3);
};

}  // namespace nse::data
