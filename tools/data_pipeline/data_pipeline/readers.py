"""Thin wrappers over openmc.data — the ONLY module that touches ENDF-6.

Dependency Inversion, load-bearing: everything downstream consumes plain
numpy arrays and dicts returned from here. Nothing outside this module
imports openmc (a unit test greps for that), and nothing in this project —
here included — hand-parses an evaluated format: openmc's ``Evaluation`` /
record readers do all the decoding of the 80-column ENDF-6 representation.
If openmc.data's API shifts, this one file changes.

Everything is returned in the units the evaluations use (eV, barns, inverse
ångströms); unit fixing happens once, in the extract_* modules.
"""

from __future__ import annotations

import io

import numpy as np
from openmc.data import ATOMIC_SYMBOL, IncidentPhoton, atomic_weight
from openmc.data.endf import (
    get_evaluations,
    get_head_record,
    get_list_record,
    get_tab1_record,
    get_tab2_record,
)

# EADL subshell designators, index == designator (1 = K, 2 = L1, ...).
# This is evaluated-library nomenclature (data), not format parsing.
SUBSHELL_LABELS = (
    None,
    "K",
    "L1",
    "L2",
    "L3",
    "M1",
    "M2",
    "M3",
    "M4",
    "M5",
    "N1",
    "N2",
    "N3",
    "N4",
    "N5",
    "N6",
    "N7",
    "O1",
    "O2",
    "O3",
    "O4",
    "O5",
    "O6",
    "O7",
    "O8",
    "O9",
    "P1",
    "P2",
    "P3",
    "P4",
    "P5",
    "P6",
    "P7",
    "P8",
    "P9",
    "P10",
    "P11",
    "Q1",
    "Q2",
    "Q3",
)
DESIGNATOR = {label: d for d, label in enumerate(SUBSHELL_LABELS) if label}


# Conventional atomic weights (amu) for elements with no naturally occurring
# isotopes, where no standard atomic weight exists: the mass of the customary
# reference isotope, as used by NIST XCOM. Using the same convention as XCOM
# matters for the acceptance gate — mass attenuation (cm^2/g) scales with
# 1/A, and the EPICS2017 evaluations declare a *different* reference isotope
# for Tc (98 vs 99), Pu (239 vs 244) and Es (252 vs 254), which would show up
# as a constant per-element pseudo-error of up to 2%.
_CONVENTIONAL_WEIGHT_AMU = {
    43: 97.9072,  # Tc-98
    61: 144.9127,  # Pm-145
    84: 208.9824,  # Po-209
    85: 209.9871,  # At-210
    86: 222.0176,  # Rn-222
    87: 223.0197,  # Fr-223
    88: 226.0254,  # Ra-226
    89: 227.0278,  # Ac-227
    93: 237.0482,  # Np-237
    94: 239.0522,  # Pu-239
    95: 243.0614,  # Am-243
    96: 247.0703,  # Cm-247
    97: 247.0703,  # Bk-247
    98: 251.0796,  # Cf-251
    99: 252.0829,  # Es-252
    100: 257.0951,  # Fm-257
}


def element_symbol(z: int) -> str:
    return ATOMIC_SYMBOL[z]


def _evaluations_by_z(path) -> dict[int, object]:
    evs = {}
    for ev in get_evaluations(str(path)):
        evs[ev.target["atomic_number"]] = ev
    return evs


def _tab1_arrays(tab1) -> tuple[np.ndarray, np.ndarray]:
    return (np.asarray(tab1.x, dtype=np.float64), np.asarray(tab1.y, dtype=np.float64))


def read_photoatomic(epdl_path) -> dict[int, dict]:
    """EPDL: per element Z, cross sections and scattering factors.

    Returns {Z: {"xs": {MT: (E_eV, sigma_barns)},
                 "factor": {MT: (x_invA, value)},
                 "atomic_weight_amu": float}}
    where the factor for MT=502 is the coherent form factor and for MT=504
    the incoherent scattering function.

    The atomic weight is openmc's standard atomic weight where one exists;
    for elements with no naturally occurring isotopes (Tc, Pm, Z >= 84,
    minus Th/Pa/U) it falls back to the conventional reference-isotope mass.
    """
    out = {}
    for z, ev in _evaluations_by_z(epdl_path).items():
        photon = IncidentPhoton.from_endf(ev)
        xs = {}
        factor = {}
        for mt, rx in photon.reactions.items():
            xs[mt] = _tab1_arrays(rx.xs)
            if rx.scattering_factor is not None:
                factor[mt] = _tab1_arrays(rx.scattering_factor)
        try:
            weight = atomic_weight(ATOMIC_SYMBOL[z])
        except ValueError:
            weight = _CONVENTIONAL_WEIGHT_AMU[z]
        out[z] = {"xs": xs, "factor": factor, "atomic_weight_amu": weight}
    return out


def read_relaxation(eadl_path) -> dict[int, dict]:
    """EADL: per element Z, subshell data and vacancy transitions.

    Returns {Z: {"subshells": [designator, ...] ascending,
                 "binding_energy_eV": {designator: float},
                 "num_electrons": {designator: float},
                 "transitions": {designator: (secondary_designator u64 array,
                                              tertiary_designator u64 array
                                                  (0 = radiative),
                                              energy_eV f64 array,
                                              probability f64 array)}}}
    """
    from openmc.data import AtomicRelaxation

    out = {}
    for z, ev in _evaluations_by_z(eadl_path).items():
        relax = AtomicRelaxation.from_endf(ev)
        subshells = sorted(DESIGNATOR[label] for label in relax.binding_energy)
        binding = {
            DESIGNATOR[label]: float(e) for label, e in relax.binding_energy.items()
        }
        num_e = {
            DESIGNATOR[label]: float(n) for label, n in relax.num_electrons.items()
        }
        transitions = {}
        for label, df in relax.transitions.items():
            if len(df) == 0:
                continue
            secondary = np.array(
                [DESIGNATOR[s] for s in df["secondary"]], dtype=np.uint64
            )
            tertiary = np.array(
                [0 if t is None else DESIGNATOR[t] for t in df["tertiary"]],
                dtype=np.uint64,
            )
            energy = np.asarray(df["energy (eV)"], dtype=np.float64)
            prob = np.asarray(df["probability"], dtype=np.float64)
            transitions[DESIGNATOR[label]] = (secondary, tertiary, energy, prob)
        out[z] = {
            "subshells": subshells,
            "binding_energy_eV": binding,
            "num_electrons": num_e,
            "transitions": transitions,
        }
    return out


def read_electroatomic(eedl_path) -> dict[int, dict]:
    """EEDL via openmc's generic ENDF-6 reader (Evaluation + records).

    Returns {Z: {"xs": {MT: (E_eV, sigma_barns)},               # MF=23
                 "energy_transfer": {MT: (E_eV, ET_eV)},        # MF=26 LAW=8
                 "spectrum": {MT: (E_inc_eV (n,),
                                   [(E_out_eV, pdf_per_eV), ...] n entries)},
                                                                # MF=26 LAW=1
                 "angular": {MT: (E_inc_eV (n,),
                                  [(mu, pdf_per_mu), ...] n entries)}}}
                                                                # MF=26 LAW=2
    The angular distributions are the elastic scattering-cosine pdfs f(mu|E)
    (MT=525); mu = cos(theta) is dimensionless and each pdf integrates to 1.
    """
    out = {}
    for z, ev in _evaluations_by_z(eedl_path).items():
        xs = {}
        for mf, mt in ev.section:
            if mf != 23:
                continue
            file_obj = io.StringIO(ev.section[(23, mt)])
            get_head_record(file_obj)
            _, tab1 = get_tab1_record(file_obj)
            xs[mt] = _tab1_arrays(tab1)

        energy_transfer = {}
        spectrum = {}
        angular = {}
        for mf, mt in ev.section:
            if mf != 26:
                continue
            file_obj = io.StringIO(ev.section[(26, mt)])
            items = get_head_record(file_obj)
            n_products = items[4]
            for _ in range(n_products):
                params, _yield = get_tab1_record(file_obj)
                law = params[3]
                if law == 1:
                    tab2_params, _ = get_tab2_record(file_obj)
                    lang, lep, _, n_e = tab2_params[2:6]
                    if lang != 1 or lep != 2:
                        raise NotImplementedError(
                            f"EEDL Z={z} MT={mt}: unexpected LAW=1 flags "
                            f"LANG={lang} LEP={lep}"
                        )
                    e_inc = np.empty(n_e, dtype=np.float64)
                    dists = []
                    for i in range(n_e):
                        items, values = get_list_record(file_obj)
                        e_inc[i] = items[1]
                        n_d, n_a, _, n_ep = items[2:6]
                        if n_d != 0 or n_a != 0:
                            raise NotImplementedError(
                                f"EEDL Z={z} MT={mt}: discrete/angular terms "
                                f"in LAW=1 record (ND={n_d}, NA={n_a})"
                            )
                        pairs = np.asarray(values, dtype=np.float64)
                        pairs = pairs.reshape(n_ep, 2)
                        dists.append((pairs[:, 0].copy(), pairs[:, 1].copy()))
                    spectrum[mt] = (e_inc, dists)
                elif law == 2:
                    # Discrete two-body angular distribution (elastic, MT=525):
                    # a TAB2 over incident energies, then one LIST record per
                    # incident energy. For LANG in {12, 14} the LIST payload is
                    # NL (mu, f(mu)) pairs — a normalised scattering-cosine pdf
                    # (Phase 7 E3). LANG=0 (Legendre) is not used by EEDL
                    # elastic; reject it rather than guess.
                    tab2_params, _ = get_tab2_record(file_obj)
                    n_e = tab2_params[5]
                    e_inc = np.empty(n_e, dtype=np.float64)
                    dists = []
                    for i in range(n_e):
                        items, values = get_list_record(file_obj)
                        e_inc[i] = items[1]
                        lang, n_mu = items[2], items[5]
                        if lang not in (12, 14):
                            raise NotImplementedError(
                                f"EEDL Z={z} MT={mt}: LAW=2 LANG={lang} "
                                "unsupported (expected tabulated 12/14)"
                            )
                        pairs = np.asarray(values, dtype=np.float64).reshape(
                            n_mu, 2
                        )
                        dists.append((pairs[:, 0].copy(), pairs[:, 1].copy()))
                    angular[mt] = (e_inc, dists)
                elif law == 8:
                    _, tab1 = get_tab1_record(file_obj)
                    energy_transfer[mt] = _tab1_arrays(tab1)
                else:
                    raise NotImplementedError(
                        f"EEDL Z={z} MT={mt}: unhandled LAW={law}"
                    )
        out[z] = {
            "xs": xs,
            "energy_transfer": energy_transfer,
            "spectrum": spectrum,
            "angular": angular,
        }
    return out
