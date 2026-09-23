"""Derived electron stopping cross sections (docs/data_format.md 2.5).

Phase 7 stage E1: combine the EEDL cross sections, mean energy transfers and
per-subshell ionisation recoil spectra into total collision and radiative
stopping cross sections per element, in MeV·barns/atom on the union of the
ingredient grids:

    S_col(E) = sigma_exc(E) * W_exc(E)
             + sum_d sigma_ion,d(E) * (E_bind(d) + <E_recoil,d(E)>)
    S_rad(E) = sigma_brems(E) * <k(E)>

The mean recoil energy per subshell is integrated (trapezoid, the lin-lin
rule the spectra are evaluated with) from the MF=26 recoil spectra at each
tabulated incident energy and interpolated log-log in between — the recoil
spectra tabulate the *slower* outgoing electron (support ends at
(E - E_bind)/2; pinned by a pipeline test), so sigma * (E_bind + <E_recoil>)
is exactly the primary's mean energy loss per ionisation event. Subshell
binding energies are the EADL values, keeping electron.bin consistent with
relaxation.bin.

Everything here consumes plain arrays from readers.py and produces plain
arrays in evaluation units (eV, barns) — unit conversion to MeV stays in
extract_electron, exactly once, like every other table.

Every log, exp, interpolation and integral goes through `canonical` (Phase 10
P5): these are the stopping VALUES that electron.bin stores, not only their
logs, so a host's libm or numpy's summation order must not reach them.
"""

from __future__ import annotations

import numpy as np

from . import canonical

_SUBSHELL_MT_LO, _SUBSHELL_MT_HI = 534, 572


def _loglog_interp(x: np.ndarray, xs: np.ndarray, ys: np.ndarray) -> np.ndarray:
    """Log-log interpolation (clamped at the ends), ys > 0 required."""
    return canonical.exp(
        canonical.interp(canonical.log(x), canonical.log(xs), canonical.log(ys))
    )


def mean_secondary_energy(
    e_inc: np.ndarray, distributions: list[tuple[np.ndarray, np.ndarray]]
) -> np.ndarray:
    """Mean of each tabulated distribution: trapz(E*pdf)/trapz(pdf).

    Normalising by the tabulated pdf's own integral keeps the mean exact
    even where the evaluated normalisation is epsilon off 1.
    """
    means = np.empty(e_inc.size, dtype=np.float64)
    for i, (eout, pdf) in enumerate(distributions):
        norm = canonical.trapz(pdf, eout)
        if not norm > 0.0:
            raise ValueError(f"recoil spectrum {i} has non-positive norm {norm}")
        means[i] = canonical.trapz(pdf * eout, eout) / norm
    if not np.all(means > 0.0):
        raise ValueError("non-positive mean secondary energy")
    return means


def _strip_leading_zeros(energy: np.ndarray, sigma: np.ndarray):
    nz = np.flatnonzero(sigma > 0.0)
    return energy[nz[0] :], sigma[nz[0] :]


def _channel_product(
    grid: np.ndarray,
    xs_e: np.ndarray,
    xs_sigma: np.ndarray,
    loss_e: np.ndarray,
    loss_value: np.ndarray,
    loss_interp: str,
) -> np.ndarray:
    """sigma(E) * mean_loss(E) on `grid`, 0 outside the xs coverage.

    The cross section interpolates log-log (the xs rule); the mean loss
    lin-lin for evaluated LAW=8 transfers or log-log for spectrum-derived
    means (both clamped at their grid ends, where the factor is flat).
    """
    xs_e, xs_sigma = _strip_leading_zeros(xs_e, xs_sigma)
    out = np.zeros(grid.size, dtype=np.float64)
    inside = (grid >= xs_e[0]) & (grid <= xs_e[-1])
    if not np.any(inside):
        return out
    sigma = _loglog_interp(grid[inside], xs_e, xs_sigma)
    if loss_interp == "linlin":
        loss = canonical.interp(grid[inside], loss_e, loss_value)
    else:
        loss = _loglog_interp(grid[inside], loss_e, loss_value)
    out[inside] = sigma * loss
    return out


def collision_stopping_xs(
    element: dict, binding_ev: dict[int, float]
) -> tuple[np.ndarray, np.ndarray]:
    """(E_eV, S_col in eV*barns) on the union grid of every open channel.

    `element` is one entry of readers.read_electroatomic; `binding_ev` the
    element's EADL binding energies by subshell designator.
    """
    exc_e, exc_sigma = element["xs"][528]
    exc_loss_e, exc_loss = element["energy_transfer"][528]

    subshells = []
    for mt, (e, sigma) in sorted(element["xs"].items()):
        if not _SUBSHELL_MT_LO <= mt <= _SUBSHELL_MT_HI:
            continue
        d = mt - 533
        if d not in binding_ev:
            raise KeyError(f"no EADL binding energy for subshell designator {d}")
        e_inc, dists = element["spectrum"][mt]
        means = mean_secondary_energy(e_inc, dists)
        subshells.append((d, e, sigma, e_inc, means))

    grids = [_strip_leading_zeros(exc_e, exc_sigma)[0], exc_loss_e]
    grids += [_strip_leading_zeros(e, sigma)[0] for _, e, sigma, _, _ in subshells]
    grids += [e_inc for _, _, _, e_inc, _ in subshells]
    grid = np.unique(np.concatenate(grids))

    total = _channel_product(grid, exc_e, exc_sigma, exc_loss_e, exc_loss, "linlin")
    for d, e, sigma, e_inc, means in subshells:
        total += _channel_product(
            grid, e, sigma, e_inc, binding_ev[d] + means, "loglog"
        )
    return grid, total


def radiative_stopping_xs(element: dict) -> tuple[np.ndarray, np.ndarray]:
    """(E_eV, S_rad in eV*barns) on the union of the two ingredient grids."""
    brems_e, brems_sigma = element["xs"][527]
    loss_e, loss = element["energy_transfer"][527]
    grid = np.unique(
        np.concatenate([_strip_leading_zeros(brems_e, brems_sigma)[0], loss_e])
    )
    return grid, _channel_product(grid, brems_e, brems_sigma, loss_e, loss, "linlin")
