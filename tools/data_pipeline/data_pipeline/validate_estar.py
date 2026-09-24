"""Stage E1 acceptance gate: committed electron.bin vs committed NIST ESTAR.

Two independently sourced datasets — the EEDL2017-derived stopping tables
(docs/data_format.md 2.5, built by stopping.py) and NIST ESTAR (ICRU 37
methodology; committed under data/electron/ as fixed-column text we chose
ourselves, so parsing it here is allowed) — compared at every ESTAR grid
point inside [10 keV, 20 MeV]: collision and radiative mass stopping powers
and the CSDA range, the latter integrated from the committed tables with the
same power-law-segment rule the engine uses at bind time. Everything reads
the *committed bytes* (via the binfmt reader), not the in-memory tables that
produced them.

Unlike the XCOM gate this is NOT a ~1% comparison: EEDL2017 electroatomic
data and ESTAR genuinely differ in methodology, and the tolerances below
were calibrated from the observed worst cases (values in the table are the
observed worst; the config rounds up for headroom). Physics-explained
regional/material differences, every one counted in the report:

  * Below ~100 keV the EEDL shell-by-shell model and ICRU 37's Bethe
    formula with shell corrections genuinely diverge; observed worst
    -5.3% (S_col, Fe 12.5 keV) and -9.1% (CSDA, U 10 keV). ESTAR's own
    stated uncertainty below 100 keV is 2-3% (10%+ below 10 keV, which is
    why the gate starts at 10 keV).
  * Above 100 keV most solids agree to ~1% (Al, Pb, W: EEDL's
    condensed-phase evaluation effectively matches ESTAR's density-effect-
    corrected values), but the difference in density-effect / I-value
    treatment reaches +7.4% for Cu, +5.5% for water, +4.2% for Be
    (S_col; CSDA correspondingly up to ~5.4%).
  * Hydrogen is referenced by ESTAR as the H2 GAS: no density-effect
    suppression of the relativistic rise, which the per-atom EEDL soft-
    collision (excitation) term does not carry. Observed S_col deficit
    grows to -14.1% at 20 MeV (CSDA +9.2%). Encoded as a separate
    documented envelope for the gas-phase reference material only — still
    tight enough to catch unit or extraction errors.
  * S_rad agrees to ~3.5% everywhere (both stacks descend from
    Seltzer-Berger bremsstrahlung).
"""

from __future__ import annotations

import json
import re
from dataclasses import asdict, dataclass
from pathlib import Path

import numpy as np

from . import binfmt, extract_electron

N_AVOGADRO = 6.02214076e23  # 1/mol (SI exact)
BARN_CM2 = 1.0e-24


@dataclass(frozen=True)
class Config:
    """Tolerance policy, calibrated 2026-07 from the first W1 build (see
    module docstring for the observed worst cases behind each number)."""

    e_lo_mev: float = 0.01  # gate window: ESTAR's own grid start ...
    e_hi_mev: float = 20.0  # ... to the engine's transport ceiling
    low_e_bound_mev: float = 0.1  # the "below ~100 keV" region
    s_col_low_tol: float = 0.08
    s_col_tol: float = 0.08
    s_rad_tol: float = 0.05
    csda_low_tol: float = 0.10
    csda_tol: float = 0.07
    # Gas-phase reference materials (ESTAR matno): no density-effect
    # suppression of the relativistic rise -> documented wider envelope.
    gas_matnos: tuple[str, ...] = ("001",)
    gas_s_col_tol: float = 0.16
    gas_csda_tol: float = 0.11


# Composition of each committed reference material: ESTAR matno ->
# (weight fractions by Z, or None for "the single element, fraction 1").
# Water's H/O weight fractions are derived from the committed atomic
# weights at validation time (Bragg additivity, the engine's mixture rule).
ELEMENT_FILE_RE = re.compile(r"estar_(\d{3})_(\w+)\.txt$")
WATER_MATNO = "276"


def estar_files(estar_dir: Path) -> dict[str, Path]:
    out = {}
    for p in sorted(Path(estar_dir).glob("estar_*_*.txt")):
        m = ELEMENT_FILE_RE.search(p.name)
        if m:
            out[m.group(1)] = p
    if not out:
        raise FileNotFoundError(f"no ESTAR files under {estar_dir}")
    return out


def parse_estar_file(path: Path) -> np.ndarray:
    """Rows of (E MeV, S_col, S_rad, S_tot MeV cm2/g, CSDA g/cm2)."""
    rows = []
    for line in Path(path).read_text(encoding="utf-8").splitlines():
        parts = line.split()
        if len(parts) == 5 and parts[0][0].isdigit():
            rows.append([float(p) for p in parts])
    if not rows:
        raise ValueError(f"{path}: no data rows")
    return np.asarray(rows, dtype=np.float64)


def composition(matno: str, atomic_weights: dict[int, float]):
    """[(z, weight_fraction), ...] for a reference material."""
    if matno == WATER_MATNO:
        m = 2.0 * atomic_weights[1] + atomic_weights[8]
        return [(1, 2.0 * atomic_weights[1] / m), (8, atomic_weights[8] / m)]
    return [(int(matno), 1.0)]


class _StoppingInterp:
    """Log-log interpolation over one committed stopping table."""

    def __init__(self, binfile: binfmt.BinFile, z: int, table_id: int):
        self.e, self.s, self.ln_e, self.ln_s = binfile.xs(z, table_id)

    def at(self, energy) -> np.ndarray:
        energy = np.asarray(energy, dtype=np.float64)
        if np.any(energy < self.e[0]) or np.any(energy > self.e[-1]):
            raise ValueError("stopping lookup outside table coverage")
        ln = np.interp(np.log(energy), self.ln_e, self.ln_s)
        return np.exp(ln)


def _segment_range_integral(
    e0: np.ndarray, e1: np.ndarray, s0: np.ndarray, s1: np.ndarray
) -> np.ndarray:
    """Exact integral of dE / S over [e0, e1] for S log-log between the
    endpoints (a power law per segment) — the engine's bind-time rule."""
    p = np.log(s1 / s0) / np.log(e1 / e0)
    with np.errstate(divide="ignore", invalid="ignore"):
        general = (e1 * (e1 / e0) ** (-p) - e0) / (s0 * (1.0 - p))
    log_case = e0 / s0 * np.log(e1 / e0)
    return np.where(np.abs(1.0 - p) < 1e-9, log_case, general)


class MaterialStopping:
    """Mass stopping powers + CSDA range of a composition, from the
    committed per-element tables, with the engine's mixture and range
    rules (per-gram basis: densities divide out)."""

    def __init__(
        self,
        binfile: binfmt.BinFile,
        comp: list[tuple[int, float]],
        atomic_weights: dict[int, float],
    ):
        self.parts = []  # (weight per (MeV barn), col interp, rad interp)
        grids = []
        for z, w in comp:
            scale = w * N_AVOGADRO * BARN_CM2 / atomic_weights[z]
            col = _StoppingInterp(binfile, z, extract_electron.TABLE_COLLISION_STOPPING)
            rad = _StoppingInterp(binfile, z, extract_electron.TABLE_RADIATIVE_STOPPING)
            self.parts.append((scale, col, rad))
            grids += [col.e, rad.e]
        lo = max(g[0] for g in grids)
        hi = min(g[-1] for g in grids)
        grid = np.unique(np.concatenate(grids))
        self.grid = grid[(grid >= lo) & (grid <= hi)]
        self.s_tot_grid = self.s_col(self.grid) + self.s_rad(self.grid)
        seg = _segment_range_integral(
            self.grid[:-1],
            self.grid[1:],
            self.s_tot_grid[:-1],
            self.s_tot_grid[1:],
        )
        self.range_grid = np.concatenate([[0.0], np.cumsum(seg)])

    def s_col(self, energy) -> np.ndarray:
        return sum(w * col.at(energy) for w, col, _ in self.parts)

    def s_rad(self, energy) -> np.ndarray:
        return sum(w * rad.at(energy) for w, _, rad in self.parts)

    def csda_range(self, energy: float) -> float:
        """g/cm2 from the table floor up to `energy` (the sub-floor
        residual is physically negligible: the floor is 100 eV)."""
        i = int(np.searchsorted(self.grid, energy, side="right")) - 1
        i = min(max(i, 0), self.grid.size - 2)
        if energy == self.grid[i]:
            return float(self.range_grid[i])
        partial = _segment_range_integral(
            np.asarray(self.grid[i]),
            np.asarray(energy),
            np.asarray(self.s_tot_grid[i]),
            np.asarray(self.s_col(energy) + self.s_rad(energy)),
        )
        return float(self.range_grid[i] + partial)


# THE DEFAULT CONFIG, AS A MODULE-LEVEL SINGLETON rather than a `Config()`
# call in the signature below. The class is a frozen dataclass, so calling it
# in a default argument was never the mutable-default bug B008 is mostly
# about - but a default argument is evaluated ONCE at definition time either
# way, so the signature already meant "this one object", and it now says so.
# Naming it also gives a caller something to copy from with
# `dataclasses.replace(DEFAULT_CONFIG, ...)`.
DEFAULT_CONFIG = Config()


def validate(
    electron_bin: Path,
    estar_dir: Path,
    atomic_weights: dict[int, float],
    config: Config = DEFAULT_CONFIG,
) -> dict:
    """Run the gate; returns the machine-readable report (report["pass"]
    is the go/no-go)."""
    binfile = binfmt.BinFile(electron_bin)
    files = estar_files(estar_dir)

    counts = {"compared": 0, "failed": 0, "out_of_window": 0}
    worst: dict[str, dict] = {}
    materials_report = {}
    all_failures = []

    def consider(matno, name, energy, ref, ours, tol):
        energy, ref, ours = float(energy), float(ref), float(ours)
        rel = ours / ref - 1.0
        counts["compared"] += 1
        record = {
            "material": matno,
            "energy_mev": energy,
            "estar": ref,
            "pipeline": ours,
            "rel_diff": rel,
            "tol": tol,
        }
        w = worst.get(name)
        if w is None or abs(rel) > abs(w["rel_diff"]):
            worst[name] = record
        ok = bool(abs(rel) <= tol)
        if not ok:
            counts["failed"] += 1
            all_failures.append({"quantity": name, **record})
        return ok, rel

    for matno, path in sorted(files.items()):
        comp = composition(matno, atomic_weights)
        rows = parse_estar_file(path)
        mat = MaterialStopping(binfile, comp, atomic_weights)
        gas = matno in config.gas_matnos
        mat_pass = True
        mat_worst = None

        for energy, s_col_ref, s_rad_ref, _s_tot, csda_ref in rows:
            if not (config.e_lo_mev <= energy <= config.e_hi_mev):
                counts["out_of_window"] += 1
                continue
            low = energy < config.low_e_bound_mev
            s_col_tol = (
                config.gas_s_col_tol
                if gas
                else (config.s_col_low_tol if low else config.s_col_tol)
            )
            csda_tol = (
                config.gas_csda_tol
                if gas
                else (config.csda_low_tol if low else config.csda_tol)
            )
            checks = (
                ("s_col", s_col_ref, float(mat.s_col(energy)), s_col_tol),
                ("s_rad", s_rad_ref, float(mat.s_rad(energy)), config.s_rad_tol),
                ("csda_range", csda_ref, mat.csda_range(energy), csda_tol),
            )
            for name, ref, ours, tol in checks:
                ok, rel = consider(matno, name, energy, ref, ours, tol)
                mat_pass &= ok
                if mat_worst is None or abs(rel) > abs(mat_worst[2]):
                    mat_worst = (name, energy, rel)

        materials_report[matno] = {
            "file": path.name,
            "pass": mat_pass,
            "n_rows": int(rows.shape[0]),
            "worst": {
                "quantity": mat_worst[0],
                "energy_mev": mat_worst[1],
                "rel_diff": mat_worst[2],
            },
        }

    report = {
        "config": asdict(config),
        "pass": counts["failed"] == 0,
        "counts": counts,
        "worst_per_quantity": worst,
        "failures": all_failures,
        "n_failures_total": len(all_failures),
        "materials": materials_report,
    }
    return report


def write_report(report: dict, path: Path, max_failures: int = 200) -> None:
    doc = dict(report)
    if len(doc["failures"]) > max_failures:
        doc["failures"] = doc["failures"][:max_failures]
        doc["failures_truncated_to"] = max_failures
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(doc, indent=1) + "\n", encoding="utf-8", newline="\n")
