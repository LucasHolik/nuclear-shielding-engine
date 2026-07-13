"""Analytic Moller delta-ray cross section (Phase 7 E2 validation reference).

Moller scattering (e- + e- -> e- + e-) is a closed form, so — like the NIST
XCOM photon data and the ICRU-based ESTAR stopping powers — it is committed
as a VALIDATION-ONLY reference (D-E2-2), never a runtime sampler. The engine
samples hard delta rays from the evaluated EEDL recoil spectra (id 200+d);
this module is what the delta-spectrum acceptance gate compares their SHAPE
against, exactly as XCOM anchors the photon cross sections.

For a primary electron of kinetic energy T ejecting a delta ray of kinetic
energy W (the *slower* of the two outgoing electrons, so 0 < W <= T/2, the
EEDL convention), the Moller singly-differential cross section is

    dsigma/dW = C(T) * [ 1/W^2 + 1/(T-W)^2 - 1/(W (T-W))
                         + (gamma-1)^2 / (gamma^2 T^2)
                         + (1/(gamma^2)) * (1/W + 1/(T-W)) / T ]         (*)

with gamma = 1 + T/(m_e c^2) and C(T) an overall normalisation that drops out
of any shape comparison. The leading 1/W^2 term dominates the hard-delta
region (W >> binding, W << T/2), which is why a monoenergetic delta spectrum
falls as 1/W^2 there — the pin the gate checks the EEDL spectra against.
"""

from __future__ import annotations

import numpy as np

M_E_C2 = 0.51099895  # MeV (core::kElectronMassMeV)


def dsigma_dW(T: float, W: np.ndarray) -> np.ndarray:
    """Moller dsigma/dW (arbitrary units), for delta energies W in (0, T/2].

    Returns the bracket of (*) — the shape; the overall constant C(T) is
    omitted since only ratios / slopes are validated. W above T/2 (outside the
    slower-electron support) returns NaN.
    """
    W = np.asarray(W, dtype=np.float64)
    gamma = 1.0 + T / M_E_C2
    out = np.full_like(W, np.nan)
    ok = (W > 0.0) & (W <= 0.5 * T)
    w = W[ok]
    tw = T - w
    out[ok] = (
        1.0 / w**2
        + 1.0 / tw**2
        - 1.0 / (w * tw)
        + (gamma - 1.0) ** 2 / (gamma**2 * T**2)
        + (1.0 / gamma**2) * (1.0 / w + 1.0 / tw) / T
    )
    return out
