"""Analytic Landau/Vavilov thin-slab soft-loss reference (Phase 7 E5, W1).

The committed VALIDATION reference for the sub-threshold straggling leg
(D-E5-2) — closed forms only, the Moller/Highland pattern. The engine's
runtime sampler is moment-matched to the EEDL-derived Omega2, never to these
formulas; this module pins the free-electron limits it must agree with and
names the regime each classical distribution is valid in:

  * xi(E, s)     — the Landau scale parameter, 0.1535 (Z/A) rho s / beta^2
                   [MeV] for a path length s (the Rutherford tail scale);
  * kappa(E, s, w_cut) — the Vavilov significance parameter of the SOFT
                   (< w_cut) channel, xi / w_cut. In a Class II split the
                   soft loss's maximum single transfer is w_cut, so
                   kappa >> 1 (many soft collisions) is the GAUSSIAN regime
                   where the moment-matched sampler's normal branch is the
                   correct limit; kappa << 1 would be Landau's regime — the
                   Class II hard channel resolves those rare large transfers
                   as explicit delta rays instead, which is exactly why the
                   runtime sampler never needs the Landau shape;
  * bohr_restricted_variance — the free-electron (Rutherford) restricted
                   second moment per unit path,
                       Omega2 = 0.1535 (Z/A) rho w_cut / beta^2  [MeV^2/cm],
                   the closed form the EEDL-derived
                   Material::electron_soft_loss_variance is cross-checked
                   against (w_cut well above the shell binding energies).

Constant: 0.1535 MeV cm^2/g = 2 pi r_e^2 m_e c^2 N_A (per unit A), the
standard collision-straggling coefficient.
"""

from __future__ import annotations

import math

#: 2 pi r_e^2 m_e c^2 N_A in MeV cm^2 / g (per unit A).
XI_COEFF_MEV_CM2_G = (
    2.0
    * math.pi
    * (2.8179403262e-13) ** 2
    * 0.51099895
    * 6.02214076e23
)

ELECTRON_MASS_MEV = 0.51099895


def beta2(kinetic_mev: float) -> float:
    """beta^2 of an electron/positron of the given kinetic energy."""
    m = ELECTRON_MASS_MEV
    return kinetic_mev * (kinetic_mev + 2.0 * m) / (kinetic_mev + m) ** 2


def xi(kinetic_mev: float, path_cm: float, z_over_a: float, rho: float) -> float:
    """Landau scale parameter xi [MeV] over a path of `path_cm`."""
    return XI_COEFF_MEV_CM2_G * z_over_a * rho * path_cm / beta2(kinetic_mev)


def kappa_soft(
    kinetic_mev: float, path_cm: float, w_cut_mev: float, z_over_a: float, rho: float
) -> float:
    """Vavilov parameter of the SOFT (< w_cut) channel: xi / w_cut."""
    return xi(kinetic_mev, path_cm, z_over_a, rho) / w_cut_mev


def bohr_restricted_variance(
    kinetic_mev: float, w_cut_mev: float, z_over_a: float, rho: float
) -> float:
    """Free-electron restricted straggling coefficient [MeV^2/cm]:
    int_0^{w_cut} W^2 dSigma/dW dW for the Rutherford 1/W^2 spectrum."""
    return XI_COEFF_MEV_CM2_G * z_over_a * rho * w_cut_mev / beta2(kinetic_mev)


def gaussian_regime(kappa: float) -> bool:
    """Is the soft channel in the Gaussian (large-kappa) validity window?"""
    return kappa >= 10.0
