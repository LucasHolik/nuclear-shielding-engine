"""Acceptance gate: committed NSDB binaries vs committed NIST XCOM files.

Two independently sourced datasets — EPDL2017 (via the pipeline) and XCOM
(committed under data/photon/ as fixed-column text we chose ourselves, so
parsing it here is allowed) — compared at every XCOM grid point inside the
transport window, using the same log-log interpolation rule the engine will
use, against the *committed bytes* (via the binfmt reader), not the
in-memory tables that produced them.

Pass criteria (Phase 0 gate, step 7): |relative difference|
<= 1% for total-without-coherent and for each process where that process is
dominant or comparable (sigma_i > 1% of the total), with the following
explicit, physics-explained regional exceptions — every one counted in the
machine-readable report, nothing silent:

  * Near-edge exclusion: XCOM and EPDL2017 place absorption edges at
    slightly different energies, so a pointwise comparison within a small
    relative window around either library's edges measures edge *position*,
    not data quality (mismatches up to ~90% just above an edge come from a
    ~1% edge shift). Those points are excluded and listed.
  * Few-keV photoelectric (and therefore total): XCOM (unrenormalised
    Scofield 1973) and EPDL2017 (renormalised, with different low-energy
    physics) genuinely diverge below a few keV, worst amid the M/N-edge
    forest of mid/high-Z elements — the plan's named "known candidate".
    Observed off-edge disagreement reaches ~17% below 5 keV and ~1.3% in
    5-10 keV; the tolerance widens there accordingly.
  * Incoherent: XCOM includes radiative/double-Compton corrections at high
    energy and treats binding slightly differently than EPDL2017's
    S(x,Z)-based tables; observed differences reach ~1.3% (high-Z below
    1 MeV, everything at >= 10 MeV). Tolerance 1.5%.
  * Coherent: EPDL2017 includes anomalous scattering factors, XCOM uses
    plain relativistic form factors; near edges this suppresses the EPDL
    coherent cross section by tens of percent (observed up to ~80%). The
    process is excluded from the 1% gate (a deliberate library-methodology
    choice — EPICS2017 is the locked runtime source) and checked only
    against a 100% sanity envelope that would still catch unit or
    extraction errors. Coherent scattering never changes photon energy and
    is excluded from XCOM's own "total without coherent" for this reason.
  * Immediately above pair-production thresholds the tolerance widens
    (near-threshold pair cross sections are tiny and steeply rising).
"""

from __future__ import annotations

import json
from dataclasses import asdict, dataclass
from pathlib import Path

import numpy as np

from . import binfmt, extract_photon, window

N_AVOGADRO = 6.02214076e23  # 1/mol (SI exact)
BARN_CM2 = 1.0e-24

# Pair-production thresholds, MeV (2 and 4 electron rest masses).
PAIR_NUCLEAR_THRESHOLD = 1.021998
PAIR_ELECTRON_THRESHOLD = 2.043996


@dataclass(frozen=True)
class Config:
    """Tolerance policy. Every deviation from the flat 1% criterion is a
    documented library difference (see module docstring); each has its own
    counter in the report."""

    base_tol: float = 0.01  # the ~1% gate
    dominance_frac: float = 0.01  # compare a process only above this share
    edge_window_rel: float = 0.02  # exclusion window around either library's edges
    pair_widen_tol: float = 0.10  # widened tolerance near pair thresholds
    pair_widen_span: float = 2.0  # widening applies for E < span * threshold
    low_e_bound_mev: float = 5e-3  # few-keV photoelectric region ...
    low_e_tol: float = 0.20  # ... and its tolerance
    mid_e_bound_mev: float = 1e-2  # 5-10 keV photoelectric region ...
    mid_e_tol: float = 0.02  # ... and its tolerance
    incoherent_tol: float = 0.015  # radiative corrections / binding treatment
    coherent_envelope: float = 1.0  # sanity bound only; outside the 1% gate


# XCOM column layout (data/photon/element_ZZZ_S.txt): energy MeV, then
# mass attenuation coefficients in cm^2/g.
_XCOM_COLUMNS = (
    "energy",
    "coherent",
    "incoherent",
    "photoelectric",
    "pair_nuclear",
    "pair_electron",
    "total_w_coherent",
    "total_wo_coherent",
)


def parse_xcom_file(path: Path) -> np.ndarray:
    """Rows of the 8 fixed columns; duplicate edge rows preserved in order."""
    rows = []
    with open(path, encoding="utf-8") as f:
        lines = f.readlines()
    for line in lines[2:]:
        parts = line.split()
        if not parts:
            continue
        if len(parts) != 8:
            raise ValueError(f"{path}: malformed row {line!r}")
        rows.append([float(p) for p in parts])
    if not rows:
        raise ValueError(f"{path}: no data rows")
    return np.asarray(rows, dtype=np.float64)


def xcom_files(xcom_dir: Path) -> dict[int, Path]:
    out = {}
    for p in sorted(Path(xcom_dir).glob("element_*_*.txt")):
        out[int(p.stem.split("_")[1])] = p
    if not out:
        raise FileNotFoundError(f"no XCOM files under {xcom_dir}")
    return out


class _XsInterp:
    """Log-log interpolation over one committed cross-section table,
    duplicate-edge aware — the same rule the engine will implement."""

    def __init__(self, binfile: binfmt.BinFile, z: int, table_id: int):
        self.e, self.sigma, self.ln_e, self.ln_sigma = binfile.xs(z, table_id)

    def at(self, energy: float, side: str) -> float | None:
        """sigma at `energy` (barns), or None outside table coverage.
        `side` picks the branch when `energy` sits exactly on a duplicated
        edge energy: 'below' evaluates the pre-edge value, 'above' the
        post-edge value."""
        grid = self.e
        if energy < grid[0] or energy > grid[-1]:
            return None
        if side == "below":
            i = int(np.searchsorted(grid, energy, side="left"))
            i = max(i, 1)
        else:
            i = int(np.searchsorted(grid, energy, side="right"))
            i = min(i, grid.size - 1)
        lo, hi = i - 1, i
        if grid[hi] == grid[lo]:
            return float(self.sigma[hi if side == "above" else lo])
        t = (np.log(energy) - self.ln_e[lo]) / (self.ln_e[hi] - self.ln_e[lo])
        return float(
            np.exp(self.ln_sigma[lo] + t * (self.ln_sigma[hi] - self.ln_sigma[lo]))
        )


def _element_edges(
    binfile: binfmt.BinFile, z: int, xcom_rows: np.ndarray
) -> np.ndarray:
    """Edge energies (MeV) of BOTH datasets: EPDL subshell table starts and
    duplicated energies in the EPDL photoelectric grid, plus XCOM's own
    duplicated rows. The two libraries place edges at slightly different
    energies, so both positions define the smeared near-edge region."""
    edges = set()
    for table_id in binfile.tables(z):
        if table_id >= extract_photon.SUBSHELL_BASE:
            edges.add(float(binfile.get(z, table_id, binfmt.COMP_E)[0]))
    e = binfile.get(z, extract_photon.TABLE_PHOTOELECTRIC, binfmt.COMP_E)
    edges.update(np.asarray(e[:-1][np.diff(e) == 0]).tolist())
    xcom_e = xcom_rows[:, 0]
    edges.update(np.asarray(xcom_e[:-1][np.diff(xcom_e) == 0]).tolist())
    return np.array(sorted(edges))


# THE DEFAULT CONFIG, AS A MODULE-LEVEL SINGLETON rather than a `Config()`
# call in the signature below. The class is a frozen dataclass, so calling it
# in a default argument was never the mutable-default bug B008 is mostly
# about - but a default argument is evaluated ONCE at definition time either
# way, so the signature already meant "this one object", and it now says so.
# Naming it also gives a caller something to copy from with
# `dataclasses.replace(DEFAULT_CONFIG, ...)`.
DEFAULT_CONFIG = Config()


def validate(
    photon_bin: Path,
    xcom_dir: Path,
    atomic_weights: dict[int, float],
    config: Config = DEFAULT_CONFIG,
) -> dict:
    """Run the gate; returns the machine-readable report (report["pass"]
    is the go/no-go)."""
    binfile = binfmt.BinFile(photon_bin)
    files = xcom_files(xcom_dir)

    processes = (
        ("photoelectric", extract_photon.TABLE_PHOTOELECTRIC, None),
        ("incoherent", extract_photon.TABLE_INCOHERENT, None),
        ("coherent", extract_photon.TABLE_COHERENT, None),
        ("pair_nuclear", extract_photon.TABLE_PAIR_NUCLEAR, PAIR_NUCLEAR_THRESHOLD),
        ("pair_electron", extract_photon.TABLE_PAIR_ELECTRON, PAIR_ELECTRON_THRESHOLD),
    )
    summed_into_total = ("photoelectric", "incoherent", "pair_nuclear", "pair_electron")

    counts = {
        "compared": 0,
        "failed": 0,
        "out_of_window": 0,
        "near_edge": 0,
        "non_dominant": 0,
        "no_coverage_zero": 0,
    }
    widened_counts = {
        "pair_threshold": 0,
        "low_energy_photoelectric": 0,
        "mid_energy_photoelectric": 0,
        "incoherent": 0,
        "coherent_envelope": 0,
    }
    worst: dict[str, dict] = {}
    elements_report = {}
    all_failures = []

    def tolerance(name: str, energy: float, threshold: float | None):
        """(tol, widening category or None) — the documented policy table."""
        if name == "coherent":
            return config.coherent_envelope, "coherent_envelope"
        if name == "incoherent":
            return config.incoherent_tol, "incoherent"
        if name in ("photoelectric", "total_wo_coherent"):
            if energy < config.low_e_bound_mev:
                return config.low_e_tol, "low_energy_photoelectric"
            if energy < config.mid_e_bound_mev:
                return config.mid_e_tol, "mid_energy_photoelectric"
            return config.base_tol, None
        if threshold is not None and energy < config.pair_widen_span * threshold:
            return config.pair_widen_tol, "pair_threshold"
        return config.base_tol, None

    def consider(z, name, energy, xcom_val, pipe_val, tol, category):
        rel = pipe_val / xcom_val - 1.0
        counts["compared"] += 1
        if category is not None:
            widened_counts[category] += 1
        record = {
            "z": z,
            "energy_mev": energy,
            "xcom": xcom_val,
            "pipeline": pipe_val,
            "rel_diff": rel,
            "tol": tol,
        }
        w = worst.get(name)
        if w is None or abs(rel) > abs(w["rel_diff"]):
            worst[name] = record
        ok = abs(rel) <= tol
        if not ok:
            counts["failed"] += 1
            all_failures.append({"process": name, **record})
        return ok, rel

    for z, path in sorted(files.items()):
        if z not in atomic_weights:
            raise KeyError(f"no atomic weight for Z={z} in the manifest")
        to_cm2g = N_AVOGADRO * BARN_CM2 / atomic_weights[z]
        rows = parse_xcom_file(path)
        interp = {name: _XsInterp(binfile, z, tid) for name, tid, _ in processes}
        edges = _element_edges(binfile, z, rows)
        seen: dict[float, int] = {}
        el_pass = True
        el_near_edge = []
        el_worst_total = None

        for row in rows:
            energy = float(row[0])
            side = "above" if seen.get(energy) else "below"
            seen[energy] = seen.get(energy, 0) + 1
            if not (window.WINDOW_LO <= energy <= window.WINDOW_HI):
                counts["out_of_window"] += 1
                continue
            if (
                edges.size
                and np.min(np.abs(energy / edges - 1.0)) <= config.edge_window_rel
            ):
                counts["near_edge"] += 1
                el_near_edge.append(energy)
                continue

            xcom = {name: float(v) for name, v in zip(_XCOM_COLUMNS, row)}
            pipe = {}
            for name, _tid, threshold in processes:
                sigma = interp[name].at(energy, side)
                pipe[name] = 0.0 if sigma is None else sigma * to_cm2g

                xcom_val = xcom[name]
                if xcom_val == 0.0 and pipe[name] == 0.0:
                    continue
                if xcom_val < config.dominance_frac * xcom["total_w_coherent"]:
                    counts["non_dominant"] += 1
                    continue
                if xcom_val > 0.0 and sigma is None:
                    # dominant but no table coverage: only legitimate right
                    # at a threshold, where the tolerance region applies
                    counts["no_coverage_zero"] += 1
                    ok, _ = consider(
                        z, name, energy, xcom_val, 0.0, config.base_tol, None
                    )
                    el_pass &= ok
                    continue
                tol, category = tolerance(name, energy, threshold)
                ok, _ = consider(z, name, energy, xcom_val, pipe[name], tol, category)
                el_pass &= ok

            total_pipe = sum(pipe[n] for n in summed_into_total)
            tol, category = tolerance("total_wo_coherent", energy, None)
            ok, rel = consider(
                z,
                "total_wo_coherent",
                energy,
                xcom["total_wo_coherent"],
                total_pipe,
                tol,
                category,
            )
            el_pass &= ok
            if el_worst_total is None or abs(rel) > abs(el_worst_total[1]):
                el_worst_total = (energy, rel)

        elements_report[z] = {
            "pass": el_pass,
            "n_rows": int(rows.shape[0]),
            "near_edge_excluded_mev": el_near_edge,
            "worst_total_rel_diff": (
                None
                if el_worst_total is None
                else {"energy_mev": el_worst_total[0], "rel_diff": el_worst_total[1]}
            ),
        }

    report = {
        "config": asdict(config),
        "pass": counts["failed"] == 0,
        "counts": counts,
        "widened_tolerance_counts": widened_counts,
        "worst_per_process": worst,
        "failures": all_failures,
        "n_failures_total": len(all_failures),
        "elements": elements_report,
    }
    return report


def write_report(report: dict, path: Path, max_failures: int = 200) -> None:
    """Write the report; the failure list is capped on disk (the full list
    stays in the in-memory report)."""
    doc = dict(report)
    if len(doc["failures"]) > max_failures:
        doc["failures"] = doc["failures"][:max_failures]
        doc["failures_truncated_to"] = max_failures
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(doc, indent=1) + "\n", encoding="utf-8", newline="\n")
