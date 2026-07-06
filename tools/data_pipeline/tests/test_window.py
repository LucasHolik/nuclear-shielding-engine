"""Window clipping and table-hygiene policies."""

import numpy as np
import pytest

from data_pipeline import window


def test_clip_keeps_one_point_outside_each_end():
    e = np.array([1e-6, 5e-5, 2e-4, 1.0, 50.0, 99.0, 150.0, 500.0])
    v = np.arange(e.size, dtype=float)
    ce, cv = window.clip(e, v)
    assert ce[0] == 5e-5 and ce[-1] == 150.0
    assert np.array_equal(cv, np.arange(1, 7, dtype=float))


def test_clip_inside_only_grid_unchanged():
    e = np.array([1e-3, 1.0, 10.0])
    ce, = window.clip(e)
    assert np.array_equal(ce, e)


def test_clip_entirely_outside_returns_empty():
    ce, cv = window.clip(np.array([1e-7, 1e-6]), np.array([1.0, 2.0]))
    assert ce.size == 0 and cv.size == 0


def test_clip_duplicate_pair_at_boundary_survives():
    e = np.array([5e-5, 1e-4, 1e-4, 1.0, 200.0])
    v = np.array([1.0, 2.0, 3.0, 4.0, 5.0])
    ce, cv = window.clip(e, v)
    assert np.array_equal(ce, e) and np.array_equal(cv, v)


def test_strip_zeros_leading_threshold():
    e = np.array([1.0, 1.1, 1.2, 2.0])
    v = np.array([0.0, 0.0, 3.0, 4.0])
    se, sv = window.strip_zeros(e, v)
    assert np.array_equal(se, [1.2, 2.0]) and np.array_equal(sv, [3.0, 4.0])


def test_strip_zeros_interior_zero_raises():
    with pytest.raises(ValueError, match="interior"):
        window.strip_zeros(np.array([1.0, 2.0, 3.0]),
                           np.array([1.0, 0.0, 2.0]))


def test_strip_zeros_all_zero_returns_empty():
    se, sv = window.strip_zeros(np.array([1.0, 2.0]), np.array([0.0, 0.0]))
    assert se.size == 0 and sv.size == 0


def test_collapse_removes_exact_duplicates_keeps_edge_pairs():
    e = np.array([1.0, 2.0, 2.0, 2.0, 3.0])
    v = np.array([1.0, 1.5, 2.5, 2.5, 3.0])  # (2.0, 2.5) stored twice
    ce, cv = window.collapse_duplicate_points(e, v)
    assert np.array_equal(ce, [1.0, 2.0, 2.0, 3.0])
    assert np.array_equal(cv, [1.0, 1.5, 2.5, 3.0])  # edge pair intact
