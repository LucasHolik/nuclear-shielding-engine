"""ENDF/B-VIII.0 HDF5 (openmc-preprocessed) -> NSDB entries for neutron.bin.

Table ids per docs/data_format.md section 3.4 — the doc is the contract;
this module writes exactly what it describes. Nuclides are addressed by
FILE INDEX (1..N), thermal S(alpha,beta) tables by reserved indices after
them; the z=0 directory maps indices to ZA/AWR/abundance/thermal-law ids.

Everything evaluated is stored verbatim (grids, pdfs, Kalbach parameters,
interpolation codes) with exactly one unit conversion, eV -> MeV, applied
here. The only derived tables are the transport total (the sum of every
stored channel on the union grid — an exact identity, the engine's
flight-step Sigma_t source) and the residual lump (the sum of the real
reactions v1 does not transport, D8).
"""

from __future__ import annotations

import numpy as np

from . import binfmt, window
from .readers import (
    NEUTRON_FAMILY_MTS,
    NEUTRON_PARTIAL_RANGES,
    NEUTRON_PHOTON_SUMMARY_MTS,
    NEUTRON_TRANSPORTED_MTS,
)

# --- table ids (docs/data_format.md 3.4) -----------------------------------
TABLE_GRID = 1
TABLE_RESIDUAL = 2
XS_BASE = 1000  # + MT; pseudo-MT 1 = derived transport total
TABLE_TOTAL = XS_BASE + 1
DIST_BASE = (2000, 4000)  # + MT, per distribution slot
ANGULAR_BASE = (3000, 5000)
APPLICABILITY_BASE = (6000, 7000)
PHOTON_LINES_BASE = 8000
PHOTON_SPECTRUM_BASE = 9000
# thermal indices reuse TABLE_GRID / TABLE_TOTAL for their own grid + bound
# inelastic xs, plus:
THERMAL_INELASTIC_DIST = 2001
THERMAL_ELASTIC_PARAMS = 21

# --- z = 0 directory -------------------------------------------------------
DIR_ZA = 1
DIR_AWR = 2
DIR_ABUNDANCE = 3
DIR_THERMAL_LAWS = 4

THERMAL_LAW_IDS = {"c_H_in_H2O": 1, "c_H_in_CH2": 2}

# The preset materials' element needs (mirrors app/src/model/
# preset_materials.cpp; the pipeline test asserts the subset covers this
# table, and the C++ committed-binary test binds the presets themselves).
PRESET_MATERIAL_ELEMENTS: dict[str, tuple[str, ...]] = {
    "Water": ("H", "O"),
    "Aluminium": ("Al",),
    "Iron": ("Fe",),
    "Lead": ("Pb",),
    "Concrete": ("H", "C", "O", "Na", "Mg", "Al", "Si", "K", "Ca", "Fe"),
    "Steel": ("C", "Fe"),
    "Air": ("N", "O", "Ar"),
    "Borated resin": ("H", "B", "C"),
}

_FRAME = {"lab": binfmt.FRAME_LAB, "cm": binfmt.FRAME_CM}


def _clamp_pdf(pdf: np.ndarray, what: str) -> np.ndarray:
    """Zero out sub-noise negative pdf entries (single-precision ACE
    ancestry leaves values like -2e-28 at distribution tails; the format
    requires pdf >= 0). Anything beyond relative noise is a data error."""
    pdf = np.asarray(pdf, dtype=np.float64)
    if not np.any(pdf < 0.0):
        return pdf
    floor = -1e-12 * float(np.max(np.abs(pdf)))
    if np.any(pdf < floor):
        raise ValueError(f"{what}: genuinely negative pdf values")
    out = pdf.copy()
    out[out < 0.0] = 0.0
    return out


def subset_elements() -> list[str]:
    """Element symbols the preset materials need, sorted by Z order of use
    (the caller expands to isotopes via readers.natural_isotopes)."""
    symbols: set[str] = set()
    for elements in PRESET_MATERIAL_ELEMENTS.values():
        symbols.update(elements)
    return sorted(symbols)


def _yield_pair(y, grid_mev: np.ndarray, what: str):
    """Reader yield -> (E_mev, value, INT). A constant yield becomes the
    exact two-point lin-lin table over the nuclide grid."""
    if isinstance(y[0], str):  # ("const", c)
        return (
            np.array([grid_mev[0], grid_mev[-1]]),
            np.array([y[1], y[1]]),
            2,
        )
    e_ev, val, code = y
    return (e_ev * window.EV_TO_MEV, np.asarray(val, dtype=np.float64), code)


def _check_level_kinematics(name: str, mt: int, awr: float, q_ev: float, energy):
    """The LevelInelastic parameters are derived, not stored: assert they
    match Q and AWR so the engine's two-body kinematics reproduces them."""
    threshold = (awr + 1.0) / awr * abs(q_ev)
    mass_ratio = (awr / (awr + 1.0)) ** 2
    if abs(energy["threshold_ev"] - threshold) > 1e-4 * max(threshold, 1.0):
        raise ValueError(
            f"{name} MT={mt}: level threshold {energy['threshold_ev']} eV "
            f"!= (A+1)/A |Q| = {threshold} eV"
        )
    if abs(energy["mass_ratio"] - mass_ratio) > 1e-6:
        raise ValueError(f"{name} MT={mt}: level mass ratio mismatch")


def _angular_entries(z, table_id, angle, frame) -> list[binfmt.Entry]:
    return binfmt.neutron_angular_table(
        z,
        table_id,
        angle["e_ev"] * window.EV_TO_MEV,
        [
            (mu, _clamp_pdf(pdf, f"z={z} t={table_id}"), code)
            for (mu, pdf, code) in angle["dists"]
        ],
        frame,
    )


def _mu_tables(mu_tables, what):
    return [(m, _clamp_pdf(p, what), c) for (m, p, c) in mu_tables]


def _energy_dist_entries(z, mt, slot, dist, name) -> list[binfmt.Entry]:
    """One neutron-product distribution slot -> its 2000/3000-block tables."""
    entries: list[binfmt.Entry] = []
    frame = _FRAME[dist["frame"]]
    what = f"{name} MT={mt} slot {slot}"
    if dist["law"] == "kalbach":
        entries += binfmt.correlated_table(
            z,
            DIST_BASE[slot] + mt,
            dist["e_ev"] * window.EV_TO_MEV,
            [
                (
                    eout * window.EV_TO_MEV,
                    _clamp_pdf(pdf, what) / window.EV_TO_MEV,
                    code,
                    r,
                    a,
                )
                for (eout, pdf, code, r, a) in dist["dists"]
            ],
        )
    elif dist["law"] == "tabulated_ae":
        entries += binfmt.tabulated_ae_table(
            z,
            DIST_BASE[slot] + mt,
            dist["e_ev"] * window.EV_TO_MEV,
            [
                (
                    eout * window.EV_TO_MEV,
                    _clamp_pdf(pdf, what) / window.EV_TO_MEV,
                    code,
                    _mu_tables(mu_tables, what),
                )
                for (eout, pdf, code, mu_tables) in dist["dists"]
            ],
            frame,
        )
    elif dist["law"] == "uncorrelated":
        if dist["angle"] is not None:
            entries += _angular_entries(
                z, ANGULAR_BASE[slot] + mt, dist["angle"], frame
            )
        energy = dist["energy"]
        if energy is None or energy["type"] == "level":
            pass  # two-body kinematics from Q + AWR; nothing stored
        elif energy["type"] == "tabular":
            entries += binfmt.neutron_spectrum_table(
                z,
                DIST_BASE[slot] + mt,
                energy["e_ev"] * window.EV_TO_MEV,
                [
                    (
                        eout * window.EV_TO_MEV,
                        _clamp_pdf(pdf, what) / window.EV_TO_MEV,
                        code,
                        0,
                    )
                    for (eout, pdf, code, _nd) in energy["dists"]
                ],
                frame,
            )
        elif energy["type"] == "evaporation":
            entries += binfmt.pair_table(
                z,
                DIST_BASE[slot] + mt,
                energy["e_ev"] * window.EV_TO_MEV,
                energy["theta_ev"] * window.EV_TO_MEV,
                energy["int"],
                frame=frame,
                scalar=energy["u_ev"] * window.EV_TO_MEV,
            )
        else:
            raise ValueError(f"{what}: energy type {energy['type']}")
    else:
        raise ValueError(f"{what}: law {dist['law']}")
    return entries


def _photon_entries(z, mt, products, grid_mev, name) -> list[binfmt.Entry]:
    """Photon production of one reaction -> photon_lines (+ spectrum)."""
    directory = []
    continuous = None
    for p in products:
        if p["type"] == "line":
            directory.append(
                {
                    "yield": _yield_pair(p["yield"], grid_mev, name),
                    "line_energy_mev": p["energy_ev"] * window.EV_TO_MEV,
                    "flags": binfmt.FLAG_PRIMARY if p["primary"] else 0,
                }
            )
        else:
            if continuous is not None:
                raise ValueError(f"{name} MT={mt}: two continuous photons")
            continuous = p
            directory.append(
                {
                    "yield": _yield_pair(p["yield"], grid_mev, name),
                    "line_energy_mev": 0.0,
                    "flags": binfmt.FLAG_CONTINUOUS,
                }
            )
    entries = binfmt.photon_lines_table(z, PHOTON_LINES_BASE + mt, directory)
    if continuous is not None:
        dists = []
        for eout, pdf, code, n_disc in continuous["dists"]:
            eout = eout * window.EV_TO_MEV
            pdf = _clamp_pdf(pdf, f"{name} MT={mt} photon spectrum")
            # Line prefix entries are probabilities (dimensionless), the
            # continuum a density (per eV -> per MeV): convert segment-wise.
            pdf = np.concatenate([pdf[:n_disc], pdf[n_disc:] / window.EV_TO_MEV])
            dists.append((eout, pdf, code, n_disc))
        entries += binfmt.neutron_spectrum_table(
            z,
            PHOTON_SPECTRUM_BASE + mt,
            continuous["e_ev"] * window.EV_TO_MEV,
            dists,
            binfmt.FRAME_LAB,
        )
    return entries


def _classify(reactions: dict[int, dict], name: str):
    """Split the present reactions into the stored channel sets:
    (transported, absorption channels, residual). Redundant family sums
    (MT 103-107) are dropped when their partials exist."""
    present = {
        mt for mt, rx in reactions.items() if "sigma" in rx
    }  # 3/4 carry only photon data
    transported = sorted(present & NEUTRON_TRANSPORTED_MTS)
    absorption: list[int] = []
    dropped_families: list[int] = []
    for family, partial_range in sorted(NEUTRON_PARTIAL_RANGES.items()):
        partials = sorted(present & set(partial_range))
        if partials:
            absorption += partials
            if family in present:
                dropped_families.append(family)
        elif family in present:
            absorption.append(family)
    claimed = set(transported) | set(absorption) | set(dropped_families)
    residual = sorted(present - claimed)
    return transported, absorption, dropped_families, residual


def _accumulate(total: np.ndarray, rx: dict) -> None:
    thr = rx["threshold_index"]
    total[thr:] += rx["sigma"]


def extract(
    nuclides: list[dict],
    abundances: dict[str, float],
    thermal: list[dict],
) -> tuple[list[binfmt.Entry], list[binfmt.Entry], dict]:
    """(neutron.bin entries, neutron_thermal.bin entries, manifest stats).

    `nuclides` fixes the incident file order (index 1..N); `abundances`
    maps nuclide name -> natural atom fraction of its element; `thermal`
    the thermal evaluations (law ids from THERMAL_LAW_IDS, file order =
    list order).
    """
    entries: list[binfmt.Entry] = []
    za_dir, awr_dir, ab_dir = [], [], []
    stats: dict = {"nuclides": [], "thermal": []}

    for index, raw in enumerate(nuclides, start=1):
        name = raw["name"]
        grid_mev = raw["grid_ev"] * window.EV_TO_MEV
        grid_len = grid_mev.size
        entries += binfmt.grid_table(index, TABLE_GRID, grid_mev)
        za_dir.append(raw["ZA"])
        awr_dir.append(raw["awr"])
        ab_dir.append(abundances.get(name, 0.0))

        transported, absorption, dropped, residual = _classify(raw["reactions"], name)
        total = np.zeros(grid_len)
        family_dev = 0.0
        photonless: list[int] = []

        for mt in transported + absorption:
            rx = raw["reactions"][mt]
            entries += binfmt.xs_lin_table(
                index,
                XS_BASE + mt,
                grid_len,
                rx["threshold_index"],
                rx["sigma"],
                q_mev=rx["q_value_ev"] * window.EV_TO_MEV,
            )
            _accumulate(total, rx)
            if mt in NEUTRON_TRANSPORTED_MTS and mt != 102:
                for slot, dist in enumerate(rx.get("neutron_dists", [])):
                    if (
                        dist["law"] == "uncorrelated"
                        and dist["energy"] is not None
                        and dist["energy"]["type"] == "level"
                    ):
                        _check_level_kinematics(
                            name,
                            mt,
                            raw["awr"],
                            rx["q_value_ev"],
                            dist["energy"],
                        )
                    if mt == 2 or 51 <= mt <= 90:
                        if dist["frame"] != "cm":
                            raise ValueError(f"{name} MT={mt}: expected centre-of-mass")
                    entries += _energy_dist_entries(index, mt, slot, dist, name)
                apps = rx.get("applicability", [])
                if len(rx.get("neutron_dists", [])) > 1:
                    if len(apps) != len(rx["neutron_dists"]):
                        raise ValueError(f"{name} MT={mt}: missing applicability")
                    for slot, app in enumerate(apps):
                        e_ev, val, code = app
                        entries += binfmt.pair_table(
                            index,
                            APPLICABILITY_BASE[slot] + mt,
                            e_ev * window.EV_TO_MEV,
                            val,
                            code,
                        )
            if mt == 102 or mt in NEUTRON_FAMILY_MTS or 600 <= mt <= 849:
                if rx["photon_products"]:
                    entries += _photon_entries(
                        index, mt, rx["photon_products"], grid_mev, name
                    )
                else:
                    photonless.append(mt)

        # Redundant family sums must equal their stored partials (evaluation
        # consistency; where both exist in the source).
        for family in dropped:
            fam = raw["reactions"][family]
            partial_sum = np.zeros(grid_len)
            for mt in absorption:
                if mt in NEUTRON_PARTIAL_RANGES[family]:
                    _accumulate(partial_sum, raw["reactions"][mt])
            fam_full = np.zeros(grid_len)
            _accumulate(fam_full, fam)
            scale = np.maximum(np.abs(fam_full), 1e-10)
            family_dev = max(
                family_dev, float(np.max(np.abs(fam_full - partial_sum) / scale))
            )

        residual_sigma = np.zeros(grid_len)
        for mt in residual:
            _accumulate(residual_sigma, raw["reactions"][mt])
        total += residual_sigma
        if residual:
            thr = int(np.argmax(residual_sigma > 0.0))
            entries += binfmt.xs_lin_table(
                index, TABLE_RESIDUAL, grid_len, thr, residual_sigma[thr:]
            )

        if np.any(total <= 0.0):
            raise ValueError(f"{name}: non-positive transport total")
        entries += binfmt.xs_lin_table(index, TABLE_TOTAL, grid_len, 0, total)

        # Photon tables of the summary reactions (MT 3/4) the evaluation
        # attaches inelastic gamma cascades to (no xs stored).
        for mt in sorted(NEUTRON_PHOTON_SUMMARY_MTS):
            rx = raw["reactions"].get(mt)
            if rx and rx["photon_products"]:
                entries += _photon_entries(
                    index, mt, rx["photon_products"], grid_mev, name
                )

        with np.errstate(invalid="ignore"):
            residual_fraction = float(np.max(residual_sigma / total))
        stats["nuclides"].append(
            {
                "name": name,
                "za": raw["ZA"],
                "awr": raw["awr"],
                "abundance": abundances.get(name, 0.0),
                "grid_points": int(grid_len),
                "transported_mts": transported,
                "absorption_mts": absorption,
                "residual_mts": residual,
                "residual_max_fraction_of_total": residual_fraction,
                "family_sum_max_rel_dev": family_dev,
                "photonless_absorption_mts": photonless,
            }
        )

    thermal_entries: list[binfmt.Entry] = []
    thermal_ids = []
    thermal_awr = []
    for offset, raw in enumerate(thermal):
        index = offset + 1
        law_id = THERMAL_LAW_IDS[raw["name"]]
        thermal_ids.append(law_id)
        thermal_awr.append(raw["awr"])
        inel = raw["inelastic"]
        if inel["xs_int"] != 2:
            raise ValueError(f"{raw['name']}: inelastic xs is not lin-lin")
        grid_mev = inel["xs_e_ev"] * window.EV_TO_MEV
        thermal_entries += binfmt.grid_table(index, TABLE_GRID, grid_mev)
        thermal_entries += binfmt.xs_lin_table(
            index, TABLE_TOTAL, grid_mev.size, 0, inel["xs_barns"]
        )
        dist = inel["dist"]
        thermal_entries += binfmt.tabulated_ae_table(
            index,
            THERMAL_INELASTIC_DIST,
            dist["e_ev"] * window.EV_TO_MEV,
            [
                (
                    eout * window.EV_TO_MEV,
                    _clamp_pdf(pdf, raw["name"]) / window.EV_TO_MEV,
                    code,
                    _mu_tables(mu_tables, raw["name"]),
                )
                for (eout, pdf, code, mu_tables) in dist["dists"]
            ],
            binfmt.FRAME_LAB,
        )
        if raw["elastic"] is not None:
            el = raw["elastic"]
            thermal_entries += binfmt.vector_table(
                index,
                THERMAL_ELASTIC_PARAMS,
                np.array(
                    [
                        el["bound_xs_barns"],
                        el["debye_waller_per_ev"] / window.EV_TO_MEV,
                    ]
                ),
            )
        stats["thermal"].append(
            {
                "name": raw["name"],
                "law_id": law_id,
                "index": index,
                "cutoff_mev": raw["cutoff_ev"] * window.EV_TO_MEV,
                "awr": raw["awr"],
                "bound_nuclides": raw["nuclides"],
                "has_elastic": raw["elastic"] is not None,
            }
        )

    entries += binfmt.vector_table(0, DIR_ZA, np.asarray(za_dir, np.uint64))
    entries += binfmt.vector_table(0, DIR_AWR, np.asarray(awr_dir, np.float64))
    entries += binfmt.vector_table(0, DIR_ABUNDANCE, np.asarray(ab_dir, np.float64))
    thermal_entries += binfmt.vector_table(
        0, DIR_AWR, np.asarray(thermal_awr, np.float64)
    )
    thermal_entries += binfmt.vector_table(
        0, DIR_THERMAL_LAWS, np.asarray(thermal_ids, np.uint64)
    )
    return entries, thermal_entries, stats
