#pragma once

// Physical constants for photon kinematics and the barns/atom -> macroscopic
// conversion. This is the ONE place these numbers live (CLAUDE.md: "keep one
// definition"): the data layer's Avogadro/barn factors alias the values
// declared here, so a single edit moves every consumer. Header-only, all
// constexpr — the compiler folds them into the hot path.
//
// House units (CLAUDE.md): energy MeV, length cm. Constants below carry the
// unit they are expressed in explicitly in the name or comment.

namespace nse::core
{

// Electron rest energy m_e c^2, MeV. CODATA 2018 (0.51099895000 MeV);
// truncated to the digits the kinematics needs. Used by Compton energy
// kinematics and the pair-production threshold (2 m_e c^2).
inline constexpr double kElectronMassMeV = 0.51099895;

// Classical electron radius r_e, cm. CODATA 2018 (2.8179403262e-13 cm).
// Enters the Klein-Nishina / Thomson differential cross sections; the angle
// samplers do not need it (shape only), but processes that report absolute
// cross sections do.
inline constexpr double kClassicalElectronRadiusCm = 2.8179403262e-13;

// h c in keV.angstrom, for the momentum-transfer conversion used by the
// S(x,Z) / F(x,Z) form-factor tables (data_format.md 2.2; plan section 4):
//
//   x [1/angstrom] = sin(theta/2) / lambda
//                  = (E_photon / hc) * sin(theta/2)
//
// with E in keV and hc in keV.angstrom => x in inverse angstrom, the data
// convention. CODATA hc = 12.398 419 84 keV.angstrom. Unit-tested against a
// known (E, theta) -> x pair (plan section 4).
inline constexpr double kHcKeVAngstrom = 12.39841984;

// Avogadro constant, 1/mol. SI-exact (2019 redefinition). The data layer
// (material.hpp) aliases this so the XCOM regression stays bit-for-bit.
inline constexpr double kAvogadro = 6.02214076e23;

// 1 barn = 1e-24 cm^2. Converts microscopic cross sections (barns/atom) to
// the macroscopic Sigma [1/cm] via number densities.
inline constexpr double kBarnCm2 = 1.0e-24;

// Pair-production threshold in the nuclear field, 2 m_e c^2 (MeV). The
// electron-field (triplet) threshold is 4 m_e c^2; both also live in the
// data grids, this is the physics constant for documentation/asserts.
inline constexpr double kPairThresholdNuclearMeV = 2.0 * kElectronMassMeV;
inline constexpr double kPairThresholdElectronMeV = 4.0 * kElectronMassMeV;

// 1 MeV in joules: the SI-exact elementary charge (1.602176634e-19 C,
// 2019 redefinition) times 1e6. Converts tallied MeV to gray in the dose
// helpers (Phase 6 D6).
inline constexpr double kMeVToJoule = 1.602176634e-13;

} // namespace nse::core
