"""Analytic screened-Rutherford elastic transport reference (Phase 7 E4).

The independent cross-check behind the E4 elastic data investigation
(plan.txt E4 STEP 1): a Moliere-screened Rutherford single-scatter law,
restricted to EEDL's tabulated support mu <= 0.999999. Like Moller (E2) and
ESTAR/XCOM it is a VALIDATION-ONLY closed form, never a runtime source: the
engine's transport moments come from the evaluated EEDL angular tables
(id 11); this module is what their energy DEPENDENCE is checked against.

Physics: elastic scattering off a screened nucleus is, to leading order,

    f(mu) ~ 1 / (1 - mu + 2 eta)^2

with the Moliere screening parameter

    eta(E, Z) = 1.7e-5 Z^(2/3) / (pc / m_e c^2)^2
                * (1.13 + 3.76 (alpha Z / beta)^2).

The absolute wide-angle magnitude of this law is only factor-level accurate
(EEDL carries Mott + partial-wave physics the formula lacks: the on-grid
ratio EEDL/analytic sits at ~0.1-0.5 below ~0.25 MeV, ~0.9-1.15 at
>= 10 MeV), but its ENERGY EVOLUTION through EEDL's sparse angular grid —
in particular across the 0.256 -> 10 MeV tabulation hole — is what pins the
engine's interpolation policy: the restricted transport moment
<1 - mu>(E) follows a power-law-like decay that LOG-LOG interpolation of
the tabulated endpoint moments tracks to tens of per cent, while
linear-in-value interpolation (including the evaluation's declared
TAB2 INT=2, lin-lin in E) overshoots mid-gap by 2-9x. That overshoot was
the E3 low-Z backscatter residual.
"""

from __future__ import annotations

import numpy as np

M_E_C2 = 0.51099895  # MeV (core::kElectronMassMeV)
ALPHA = 1.0 / 137.035999084
EEDL_MU_MAX = 0.999999  # EEDL large-angle support cut


def eta_moliere(z: int, energy_mev: float) -> float:
    """Moliere screening parameter eta(E, Z), dimensionless."""
    pc2 = energy_mev * (energy_mev + 2.0 * M_E_C2)  # (pc)^2, MeV^2
    beta2 = pc2 / (energy_mev + M_E_C2) ** 2
    return (
        1.7e-5
        * z ** (2.0 / 3.0)
        / (pc2 / M_E_C2**2)
        * (1.13 + 3.76 * (ALPHA * z) ** 2 / beta2)
    )


def one_minus_mu(z: int, energy_mev: float, mu_max: float = EEDL_MU_MAX) -> float:
    """Transport moment <1 - mu> of the screened-Rutherford law normalised on
    [-1, mu_max] — the analytic counterpart of the EEDL id 11 rows (which are
    normalised on the same restricted support). Closed form, exact."""
    a = 2.0 * eta_moliere(z, energy_mev)
    lo, hi = 1.0 - mu_max, 2.0  # t = 1 - mu
    norm = 1.0 / (lo + a) - 1.0 / (hi + a)
    mom = np.log((hi + a) / (lo + a)) + a * (1.0 / (hi + a) - 1.0 / (lo + a))
    return float(mom / norm)
