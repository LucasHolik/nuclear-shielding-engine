"""Analytic in-flight annihilation reference (Phase 7 E5, W1).

The committed VALIDATION reference for the positron in-flight annihilation
leg (D-E5-3): the Heitler two-gamma cross section on a free electron at rest
(the EGS/PENELOPE/Geant4 standard closed form — EEDL carries no annihilation
data, so unlike every other channel there is no evaluation to prefer), and
the CSDA in-flight probability integral

    P_flight(E0) = 1 - exp( - int_{E_cut}^{E0} n_e sigma(E) / S_tot(E) dE )

computed from the SAME committed electron.bin stopping tables the engine
binds — the self-consistency target the C++ transported fraction is gated
against (test_electron_e5.cpp). Run as a script it prints P_flight for a few
reference materials.
"""

from __future__ import annotations

import math

import numpy as np

from . import binfmt
from . import extract_electron as ee

ELECTRON_MASS_MEV = 0.51099895
#: pi r_e^2 in barns.
PI_RE2_BARN = math.pi * (2.8179403262e-13) ** 2 / 1e-24
AVOGADRO = 6.02214076e23
BARN_CM2 = 1e-24


def heitler_xs_barns(kinetic_mev: float) -> float:
    """Two-gamma annihilation cross section per free electron at rest, barns.

    gamma = 1 + E/m; Heitler:
      sigma = pi r_e^2/(gamma+1) [ (gamma^2+4 gamma+1)/(gamma^2-1)
                * ln(gamma + sqrt(gamma^2-1)) - (gamma+3)/sqrt(gamma^2-1) ].
    """
    g = 1.0 + kinetic_mev / ELECTRON_MASS_MEV
    g2m1 = g * g - 1.0
    root = math.sqrt(g2m1)
    return (
        PI_RE2_BARN
        / (g + 1.0)
        * ((g * (g + 4.0) + 1.0) / g2m1 * math.log(g + root) - (g + 3.0) / root)
    )


def stopping_power_mev_cm(binfile, z: int, a: float, rho: float, e: float) -> float:
    """Total stopping power S_col + S_rad [MeV/cm] from the committed id 9/10
    tables (log-log interpolated), for a single-element material."""
    n = rho * AVOGADRO * BARN_CM2 / a  # atoms/(barn cm)
    s = 0.0
    for tid in (ee.TABLE_COLLISION_STOPPING, ee.TABLE_RADIATIVE_STOPPING):
        eg = binfile.get(z, tid, binfmt.COMP_E)
        vg = binfile.get(z, tid, binfmt.COMP_VALUE)
        s += n * float(np.exp(np.interp(np.log(e), np.log(eg), np.log(vg))))
    return s


def p_flight(
    binfile, z: int, a: float, rho: float, e0: float, e_cut: float = 1e-3, n: int = 4000
) -> float:
    """CSDA in-flight annihilation probability for a positron slowing from e0
    to e_cut in a single-element material (trapezoid in ln E)."""
    n_e = rho * AVOGADRO * BARN_CM2 / a * z  # electrons/(barn cm)
    ln_e = np.linspace(math.log(e_cut), math.log(e0), n + 1)
    e = np.exp(ln_e)
    f = np.array(
        [
            ei
            * n_e
            * heitler_xs_barns(ei)
            / stopping_power_mev_cm(binfile, z, a, rho, ei)
            for ei in e
        ]
    )
    integral = float(np.trapezoid(f, ln_e))
    return 1.0 - math.exp(-integral)


def main() -> None:
    from pathlib import Path

    processed = Path(__file__).resolve().parents[3] / "data" / "processed"
    f = binfmt.BinFile(processed / "electron.bin")
    for name, z, a, rho in (
        ("Al", 13, 26.9815385, 2.70),
        ("Cu", 29, 63.546, 8.96),
        ("Pb", 82, 207.2, 11.35),
    ):
        for e0 in (0.5, 1.0, 2.0, 5.0):
            print(
                f"{name}  E0={e0:5.2f} MeV  P_flight={p_flight(f, z, a, rho, e0):.5f}"
            )


if __name__ == "__main__":
    main()
