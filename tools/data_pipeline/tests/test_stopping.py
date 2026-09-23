"""Unit tests for the derived stopping cross sections (stopping.py)."""

import numpy as np
import pytest

from data_pipeline import stopping


def _flat_element(sigma_exc=2.0, w_exc=0.5, sigma_ion=3.0, w_ion_mean=1.0):
    """Synthetic readers.read_electroatomic entry with constant tables:
    every channel's product is exact under any interpolation rule."""
    e = np.array([10.0, 1e3, 1e5, 1e11])  # eV
    dist = (np.array([0.0, 2.0 * w_ion_mean]), np.array([0.5, 0.5]))
    return {
        "xs": {
            528: (e, np.full(4, sigma_exc)),
            527: (e, np.full(4, 4.0)),
            534: (e, np.full(4, sigma_ion)),
        },
        "energy_transfer": {
            528: (e, np.full(4, w_exc)),
            527: (e, np.full(4, 0.25)),
        },
        "spectrum": {534: (e, [dist, dist, dist, dist])},
    }


def test_mean_secondary_energy_triangular():
    # pdf ~ E on [0, 1]: mean = 2/3, regardless of normalisation.
    eout = np.linspace(0.0, 1.0, 1001)
    means = stopping.mean_secondary_energy(np.array([1.0]), [(eout, 7.0 * eout)])
    assert means[0] == pytest.approx(2.0 / 3.0, rel=1e-5)


def test_mean_secondary_energy_rejects_zero_norm():
    with pytest.raises(ValueError, match="norm"):
        stopping.mean_secondary_energy(
            np.array([1.0]), [(np.array([0.0, 1.0]), np.array([0.0, 0.0]))]
        )


def test_collision_stopping_constant_tables_exact():
    el = _flat_element(sigma_exc=2.0, w_exc=0.5, sigma_ion=3.0, w_ion_mean=1.0)
    grid, s = stopping.collision_stopping_xs(el, {1: 10.0})
    # sigma_exc*W_exc + sigma_ion*(B + mean): 2*0.5 + 3*(10 + 1) = 34, flat.
    assert np.all(grid[:-1] < grid[1:])
    assert s == pytest.approx(np.full(grid.size, 34.0), rel=1e-12)


def test_radiative_stopping_constant_tables_exact():
    el = _flat_element()
    grid, s = stopping.radiative_stopping_xs(el)
    assert s == pytest.approx(np.full(grid.size, 1.0), rel=1e-12)  # 4 * 0.25


def test_closed_channel_contributes_zero():
    """An ionisation channel is 0 below its cross-section coverage."""
    el = _flat_element()
    # K-shell xs only above 1e3 eV (zeros below get stripped).
    e = np.array([10.0, 1e3, 1e5, 1e11])
    el["xs"][534] = (e, np.array([0.0, 3.0, 3.0, 3.0]))
    grid, s = stopping.collision_stopping_xs(el, {1: 10.0})
    below = grid < 1e3
    assert np.all(s[below] == pytest.approx(1.0))  # excitation only
    assert np.all(s[~below] == pytest.approx(34.0))


def test_missing_binding_energy_raises():
    with pytest.raises(KeyError, match="designator 1"):
        stopping.collision_stopping_xs(_flat_element(), {2: 10.0})


def test_one_positive_threshold_point_contributes_only_at_its_endpoint():
    el = _flat_element()
    e = np.array([10.0, 1e3, 1e5, 1e11])
    el["xs"][534] = (e, np.array([0.0, 0.0, 0.0, 3.0]))
    grid, values = stopping.collision_stopping_xs(el, {1: 10.0})
    assert np.array_equal(grid, e)
    assert values == pytest.approx([1.0, 1.0, 1.0, 34.0], rel=1e-12)


def test_union_grid_covers_all_channels():
    el = _flat_element()
    el["xs"][535] = (np.array([50.0, 777.0, 1e11]), np.full(3, 1.0))
    el["spectrum"][535] = (
        np.array([50.0, 1e11]),
        [(np.array([0.0, 1.0]), np.array([1.0, 1.0]))] * 2,
    )
    grid, _ = stopping.collision_stopping_xs(el, {1: 10.0, 2: 5.0})
    assert 777.0 in grid and 50.0 in grid
