"""Neutron pipeline gates (N1.5), run against the committed neutron.bin.

Two independent legs, both reading the actual committed bytes through the
binfmt reader (never the in-memory tables that produced them):

- **Spot checks**: 2200 m/s (0.0253 eV) cross sections against the
  committed Atlas reference table (tests/references/
  neutron_thermal_reference.json, provenance alongside), plus the B10
  1/v shape check below 1 eV.
- **Distribution sanity**: every stored angular / spectrum / energy-angle
  pdf normalises to 1 within tolerance under its own stored interpolation
  rule, mu stays in [-1, 1], Kalbach r in [0, 1], ragged offsets are
  consistent.

The gate has no openmc dependency — it graduates into CI against the
committed binaries (tests/test_committed_neutron.py wraps it).
"""

from __future__ import annotations

import json
from pathlib import Path

import numpy as np

from . import binfmt, extract_neutron

E0_MEV_PER_EV = 1.0e-6

# A tabulated pdf integrates to 1 to this tolerance under its stored
# interpolation rule (ACE-derived pdfs are normalised by construction;
# the margin covers single-precision ACE ancestry).
PDF_NORM_TOL = 5.0e-3
# Discrete-cosine sets (thermal mu, photon line sets) carry probabilities
# summing to <= 1 (+ rounding).
PROB_SUM_TOL = 5.0e-3


class _Neutron:
    """Minimal index-aware view over neutron.bin for validation."""

    def __init__(self, bin_path: Path):
        self.f = binfmt.BinFile(bin_path)
        self.za = self.f.get(0, extract_neutron.DIR_ZA, binfmt.COMP_VALUE)
        self.index_by_za = {int(z): i + 1 for i, z in enumerate(self.za)}

    def grid(self, index: int) -> np.ndarray:
        return self.f.get(index, extract_neutron.TABLE_GRID, binfmt.COMP_E)

    def sigma_at(self, index: int, mt: int, e_mev: float) -> float:
        table_id = extract_neutron.XS_BASE + mt
        sigma = self.f.get(index, table_id, binfmt.COMP_VALUE)
        thr = int(self.f.get(index, table_id, binfmt.COMP_THRESHOLD)[0])
        grid = self.grid(index)[thr:]
        if e_mev < grid[0]:
            return 0.0
        return float(np.interp(e_mev, grid, sigma))


def _integral(x: np.ndarray, p: np.ndarray, code: int) -> float:
    if x.size == 1:
        return float(p[0])  # single point: stored as a probability
    dx = np.diff(x)
    if code == 1:  # histogram
        return float(np.sum(p[:-1] * dx))
    # lin-lin trapezoid (2); INT 5 never occurs on pdfs
    return float(0.5 * np.sum((p[1:] + p[:-1]) * dx))


def _check_ragged_pdf(
    f: binfmt.BinFile, key, report: dict, *, is_mu: bool, n_discrete=None
) -> None:
    """Normalisation + domain of one first-level ragged pdf table."""
    z, table_id, _ = key
    e = f.get(z, table_id, binfmt.COMP_E)
    offsets = f.get(z, table_id, binfmt.COMP_OFFSETS)
    out = f.get(z, table_id, binfmt.COMP_EOUT)
    pdf = f.get(z, table_id, binfmt.COMP_PDF)
    interp = f.get(z, table_id, binfmt.COMP_INTERP)
    assert offsets.size == e.size + 1 and offsets[0] == 0
    assert int(offsets[-1]) == out.size == pdf.size
    assert interp.size == e.size
    for i in range(e.size):
        lo, hi = int(offsets[i]), int(offsets[i + 1])
        x, p = out[lo:hi], pdf[lo:hi]
        if is_mu and (x[0] < -1.0 - 1e-9 or x[-1] > 1.0 + 1e-9):
            report["failures"].append(f"({z},{table_id}) dist {i}: mu domain")
            continue
        nd = 0 if n_discrete is None else int(n_discrete[i])
        total = float(np.sum(p[:nd])) + (
            _integral(x[nd:], p[nd:], int(interp[i])) if hi - lo > nd else 0.0
        )
        dev = abs(total - 1.0)
        report["worst_norm"] = max(report["worst_norm"], dev)
        if dev > PDF_NORM_TOL:
            report["failures"].append(
                f"({z},{table_id}) dist {i}: pdf integral {total:.6f}"
            )
        report["counts"]["distributions_checked"] += 1


def _check_tabulated_ae_mu(f: binfmt.BinFile, z, table_id, report) -> None:
    mu_off = f.get(z, table_id, binfmt.COMP_MU_OFFSETS)
    mu = f.get(z, table_id, binfmt.COMP_MU)
    mu_pdf = f.get(z, table_id, binfmt.COMP_MU_PDF)
    mu_kind = f.get(z, table_id, binfmt.COMP_MU_KIND)
    assert int(mu_off[-1]) == mu.size == mu_pdf.size
    assert mu_kind.size == mu_off.size - 1
    if mu.size and (mu.min() < -1.0 - 1e-9 or mu.max() > 1.0 + 1e-9):
        report["failures"].append(f"({z},{table_id}): mu outside [-1, 1]")
    for j in range(mu_kind.size):
        lo, hi = int(mu_off[j]), int(mu_off[j + 1])
        x, p = mu[lo:hi], mu_pdf[lo:hi]
        code = int(mu_kind[j])
        total = float(np.sum(p)) if code == 0 else _integral(x, p, code)
        dev = abs(total - 1.0)
        report["worst_mu_norm"] = max(report["worst_mu_norm"], dev)
        if dev > max(PDF_NORM_TOL, PROB_SUM_TOL):
            report["failures"].append(f"({z},{table_id}) mu[{j}]: total {total:.6f}")
    report["counts"]["distributions_checked"] += 1


def _has(f: binfmt.BinFile, z: int, table_id: int, component: int) -> bool:
    """Is (z, table_id, component) one of the arrays this file carries?

    A MODULE-LEVEL FUNCTION AND NOT THE CLOSURE IT REPLACES. The caller below
    used a `has = lambda c: (z, table_id, c) in f.arrays` defined inside the
    loop, which captured `z` and `table_id` BY NAME: it answered about
    whichever iteration was current when it was CALLED, not when it was made.
    That was harmless only because every call happened inside the same
    iteration - one `has` stored, deferred or passed on would have reported
    silently about the wrong table. Taking what it needs as arguments cannot
    go wrong that way, and it costs the call sites four words apiece.
    """
    return (z, table_id, component) in f.arrays


def _check_distributions(f: binfmt.BinFile, report: dict) -> None:
    seen = {(z, t) for (z, t, _c) in f.arrays}
    for z, table_id in sorted(seen):
        if z == 0:
            continue
        base = table_id - (table_id % 1000)
        if not _has(f, z, table_id, binfmt.COMP_OFFSETS):
            continue
        if base in (3000, 5000):  # angular
            _check_ragged_pdf(f, (z, table_id, 0), report, is_mu=True)
        elif base in (2000, 4000) and _has(f, z, table_id, binfmt.COMP_KALBACH_R):
            r = f.get(z, table_id, binfmt.COMP_KALBACH_R)
            if np.any(r < 0) or np.any(r > 1):
                report["failures"].append(f"({z},{table_id}): Kalbach r range")
            _check_ragged_pdf(f, (z, table_id, 0), report, is_mu=False)
        elif base in (2000, 4000) and _has(f, z, table_id, binfmt.COMP_MU_OFFSETS):
            _check_ragged_pdf(f, (z, table_id, 0), report, is_mu=False)
            _check_tabulated_ae_mu(f, z, table_id, report)
        elif base in (2000, 4000, 9000) and _has(f, z, table_id, binfmt.COMP_PDF):
            nd = (
                f.get(z, table_id, binfmt.COMP_N_DISCRETE)
                if _has(f, z, table_id, binfmt.COMP_N_DISCRETE)
                else None
            )
            _check_ragged_pdf(f, (z, table_id, 0), report, is_mu=False, n_discrete=nd)


def validate(bin_path: Path, thermal_path: Path, reference_path: Path) -> dict:
    ref = json.loads(Path(reference_path).read_text(encoding="utf-8"))
    lib = _Neutron(bin_path)
    f = lib.f

    report: dict = {
        "counts": {"compared": 0, "failed": 0, "distributions_checked": 0},
        "worst": [],
        "worst_norm": 0.0,
        "worst_mu_norm": 0.0,
        "failures": [],
        "spot_checks": [],
    }

    # --- 2200 m/s spot checks -------------------------------------------
    e0 = ref["energy_ev"] * E0_MEV_PER_EV
    for row in ref["values"]:
        index = lib.index_by_za[row["za"]]
        sigma = sum(lib.sigma_at(index, mt, e0) for mt in row["mts"])
        rel = sigma / row["sigma_barns"] - 1.0
        entry = {
            "what": f"{row['nuclide']} {row['reaction']}",
            "nuclide": row["nuclide"],
            "sigma_barns": sigma,
            "reference_barns": row["sigma_barns"],
            "rel_diff": rel,
            "tolerance": row["tolerance"],
            "pass": abs(rel) <= row["tolerance"],
        }
        report["spot_checks"].append(entry)
        report["counts"]["compared"] += 1
        if not entry["pass"]:
            report["counts"]["failed"] += 1
            report["failures"].append(
                f"{entry['what']}: {sigma:.6g} b vs {row['sigma_barns']} b"
            )

    # --- B10 1/v shape ---------------------------------------------------
    ov = ref["one_over_v"]
    index = lib.index_by_za[ov["za"]]
    e = np.geomspace(ov["e_lo_ev"] * E0_MEV_PER_EV, ov["e_hi_ev"] * E0_MEV_PER_EV, 40)
    sig = np.array([sum(lib.sigma_at(index, mt, x) for mt in ov["mts"]) for x in e])
    invv = sig * np.sqrt(e)
    dev = float(np.max(np.abs(invv / invv[0] - 1.0)))
    report["one_over_v_max_dev"] = dev
    report["counts"]["compared"] += 1
    if dev > ov["tolerance"]:
        report["counts"]["failed"] += 1
        report["failures"].append(f"B10 1/v shape deviation {dev:.4f}")

    # --- distribution sanity over every stored table ---------------------
    for lib_f in (f, binfmt.BinFile(thermal_path)):
        _check_distributions(lib_f, report)

    report["worst"] = sorted(report["spot_checks"], key=lambda s: -abs(s["rel_diff"]))
    report["pass"] = not report["failures"] and all(
        s["pass"] for s in report["spot_checks"]
    )
    return report


def write_report(report: dict, path: Path) -> None:
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8", newline="\n")
