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

# EVERY openmc IMPORT IN THIS FILE IS FUNCTION-LOCAL, and that is a rule rather
# than a habit (Phase 10 P2-D1). openmc is a heavyweight dependency that a
# checkout need not have installed - it did not install on Windows at all until
# Phase 10 P4a moved it to a pure-Python release (future_work.txt FW-1 Part A) -
# and a module-scope import here made `import data_pipeline.readers` fail
# outright without it. pandas, imported for `_tertiary_designator`, is
# function-local for the same reason. Three test files import this module transitively, so a machine
# with no openmc got three pytest COLLECTION errors rather than three skips -
# and a collection error aborts the whole session, so the other fourteen files
# never ran. conftest.py's `importorskip` never got the chance.
#
# Deferring it here rather than working around it in those three tests is what
# makes the fix hold for the next importer too. The file already did this
# fourteen times over; the two module-scope imports were the exception, and now
# there are none.
#
# WHAT MUST STAY TRUE: openmc is imported HERE AND NOWHERE ELSE in this package
# (tests/test_openmc_isolation.py greps for it, in both directions - no other
# module may import it, and this one still must). A lazy module-level proxy or
# a __getattr__ shim would satisfy the letter of both and is ruled out: it
# hides the one dependency this project keeps deliberately visible.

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
    from openmc.data import ATOMIC_SYMBOL

    return ATOMIC_SYMBOL[z]


def _evaluations_by_z(path) -> dict[int, object]:
    from openmc.data.endf import get_evaluations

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
    from openmc.data import ATOMIC_SYMBOL, IncidentPhoton, atomic_weight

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


def _tertiary_designator(label) -> int:
    """A transition's tertiary subshell as a designator; 0 means radiative.

    A radiative transition has no tertiary subshell, and how pandas spells that
    absence is part of what this reader reads: pandas 2.2.3 gives None, pandas
    3 stores the column as `StringDtype(na_value=nan)` and gives float('nan')
    (Phase 10 P4-D8, measured). Any missing value pandas uses is radiative; a
    known label is its designator; anything else raises the KeyError it always
    did, because an unknown label is a data defect, not a radiative transition.
    NOT `isinstance(label, str)`, which would map any future non-string to
    "radiative" silently.
    """
    import pandas

    if pandas.isna(label):
        return 0
    return DESIGNATOR[label]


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
                [_tertiary_designator(t) for t in df["tertiary"]],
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
    from openmc.data.endf import (
        get_head_record,
        get_list_record,
        get_tab1_record,
        get_tab2_record,
    )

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
                        pairs = np.asarray(values, dtype=np.float64).reshape(n_mu, 2)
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


# ---------------------------------------------------------------------------
# Phase 8 (N1): incident-neutron + thermal S(alpha,beta) readers over the
# pre-processed ENDF/B-VIII.0 HDF5 library. Everything returned is plain
# numpy/dict structure in the SOURCE units (eV, barns, 1/eV); unit fixing
# happens once, in extract_neutron. openmc object knowledge stays here.
# ---------------------------------------------------------------------------

# openmc interpolation nomenclature -> ENDF INT codes (the format stores the
# INT code verbatim; only 1, 2 and 5 occur in the extracted subset).
_TABULAR_INTERPOLATION = {
    "histogram": 1,
    "linear-linear": 2,
    "linear-log": 3,
    "log-linear": 4,
    "log-log": 5,
}


def openmc_version() -> str:
    import openmc

    return openmc.__version__


def natural_isotopes(symbol: str) -> list[tuple[str, int, int, float]]:
    """Naturally occurring isotopes of an element: (name, Z, A, atom
    fraction), ascending A, from openmc's IUPAC abundance table."""
    from openmc.data import ATOMIC_SYMBOL, NATURAL_ABUNDANCE, zam

    out = []
    for name, abundance in NATURAL_ABUNDANCE.items():
        z, a, m = zam(name)
        if ATOMIC_SYMBOL[z] == symbol and m == 0:
            out.append((name, z, a, float(abundance)))
    if not out:
        raise ValueError(f"no naturally occurring isotopes for {symbol!r}")
    return sorted(out, key=lambda t: t[2])


def _single_region_interpolation(tab, what: str) -> int:
    """ENDF INT code of a single-region Tabulated1D / Tabular; hard error
    on multi-region sources (the format stores one code per table)."""
    interp = getattr(tab, "interpolation", None)
    if isinstance(interp, str):
        return _TABULAR_INTERPOLATION[interp]
    interp = np.asarray(interp)
    codes = set(interp.tolist())
    if len(codes) != 1:
        raise NotImplementedError(f"{what}: multi-region interpolation {interp}")
    return int(codes.pop())


def _pair(tab, what: str):
    """(x, y, INT code) of a Tabulated1D; constant Polynomial -> None
    (callers treat None as 'exactly 1')."""
    from openmc.data import Polynomial, Tabulated1D

    if isinstance(tab, Polynomial):
        coeffs = np.asarray(tab.coef, dtype=np.float64)
        if coeffs.size == 1:
            return ("const", float(coeffs[0]))
        raise NotImplementedError(f"{what}: non-constant Polynomial yield")
    if isinstance(tab, Tabulated1D):
        return (
            np.asarray(tab.x, dtype=np.float64),
            np.asarray(tab.y, dtype=np.float64),
            _single_region_interpolation(tab, what),
        )
    raise NotImplementedError(f"{what}: unhandled function {type(tab).__name__}")


def _angle_dict(angle, what: str):
    """AngleDistribution -> {'e_ev', 'dists': [(mu, pdf, INT)]}."""
    dists = []
    for i, mu in enumerate(angle.mu):
        if not hasattr(mu, "x"):
            raise NotImplementedError(
                f"{what}: angular entry {i} is {type(mu).__name__}, expected Tabular"
            )
        dists.append(
            (
                np.asarray(mu.x, dtype=np.float64),
                np.asarray(mu.p, dtype=np.float64),
                _single_region_interpolation(mu, f"{what} mu[{i}]"),
            )
        )
    return {
        "e_ev": np.asarray(angle.energy, dtype=np.float64),
        "dists": dists,
    }


def _tabular_energy_dists(ct, what: str, allow_discrete: bool):
    """ContinuousTabular -> [(eout_ev, pdf_per_ev, INT, n_discrete)].

    Discrete lines (openmc Discrete / Mixture entries) become an entry
    prefix: the first n_discrete (E, p) pairs are line energy +
    line PROBABILITY; the rest are the continuous tabulated pdf. Mixture
    weights are folded in so the total is preserved.
    """
    from openmc.stats import Discrete, Mixture, Tabular

    out = []
    for i, eo in enumerate(ct.energy_out):
        who = f"{what} eout[{i}]"
        if isinstance(eo, Tabular):
            out.append(
                (
                    np.asarray(eo.x, dtype=np.float64),
                    np.asarray(eo.p, dtype=np.float64),
                    _single_region_interpolation(eo, who),
                    0,
                )
            )
            continue
        if not allow_discrete:
            raise NotImplementedError(f"{who}: {type(eo).__name__}")
        if isinstance(eo, Discrete):
            out.append(
                (
                    np.asarray(eo.x, dtype=np.float64),
                    np.asarray(eo.p, dtype=np.float64),
                    2,  # no continuum; code irrelevant but stored valid
                    int(np.asarray(eo.x).size),
                )
            )
            continue
        if isinstance(eo, Mixture):
            # ACE-derived mixtures: the components keep their RAW values —
            # the discrete p already sum to the discrete fraction and the
            # tabular pdf already integrates to the continuum fraction
            # (Mixture.probability just restates those masses). Concatenate
            # verbatim; the flattened distribution totals 1.
            discrete = [d for d in eo.distribution if isinstance(d, Discrete)]
            tabular = [d for d in eo.distribution if isinstance(d, Tabular)]
            if len(discrete) != 1 or len(tabular) != 1 or len(eo.distribution) != 2:
                raise NotImplementedError(f"{who}: unexpected Mixture shape")
            d, t = discrete[0], tabular[0]
            w = np.asarray(eo.probability, dtype=np.float64)
            if abs(float(np.sum(np.asarray(d.p))) - float(w[0])) > 1e-6:
                raise NotImplementedError(
                    f"{who}: Mixture weights are not the component masses"
                )
            e = np.concatenate(
                [np.asarray(d.x, dtype=np.float64), np.asarray(t.x, np.float64)]
            )
            p = np.concatenate(
                [np.asarray(d.p, dtype=np.float64), np.asarray(t.p, dtype=np.float64)]
            )
            out.append(
                (
                    e,
                    p,
                    _single_region_interpolation(t, who),
                    int(np.asarray(d.x).size),
                )
            )
            continue
        raise NotImplementedError(f"{who}: {type(eo).__name__}")
    return out


def _neutron_distribution(dist, rx, what: str):
    """One AngleEnergy of a transported reaction's neutron product ->
    neutral dict (see extract_neutron for the consumed shape)."""
    from openmc.data import (
        CorrelatedAngleEnergy,
        KalbachMann,
        UncorrelatedAngleEnergy,
    )
    from openmc.data.energy_distribution import (
        ContinuousTabular,
        Evaporation,
        LevelInelastic,
    )

    frame = "cm" if rx.center_of_mass else "lab"
    if isinstance(dist, KalbachMann):
        dists = []
        for i, eo in enumerate(dist.energy_out):
            who = f"{what} KM eout[{i}]"
            if not hasattr(eo, "x"):
                raise NotImplementedError(f"{who}: {type(eo).__name__}")
            eout = np.asarray(eo.x, dtype=np.float64)
            r_tab = dist.precompound[i]
            a_tab = dist.slope[i]
            if not (
                np.array_equal(np.asarray(r_tab.x), eout)
                and np.array_equal(np.asarray(a_tab.x), eout)
            ):
                raise NotImplementedError(f"{who}: r/a grids differ from eout")
            dists.append(
                (
                    eout,
                    np.asarray(eo.p, dtype=np.float64),
                    _single_region_interpolation(eo, who),
                    np.asarray(r_tab.y, dtype=np.float64),
                    np.asarray(a_tab.y, dtype=np.float64),
                )
            )
        if frame != "cm":
            raise NotImplementedError(f"{what}: Kalbach-Mann in lab frame")
        return {
            "law": "kalbach",
            "frame": frame,
            "e_ev": np.asarray(dist.energy, dtype=np.float64),
            "dists": dists,
        }
    if isinstance(dist, CorrelatedAngleEnergy):
        dists = []
        for i, eo in enumerate(dist.energy_out):
            who = f"{what} CAE eout[{i}]"
            if not hasattr(eo, "x"):
                raise NotImplementedError(f"{who}: {type(eo).__name__}")
            mu_tables = []
            for j, mu in enumerate(dist.mu[i]):
                mu_tables.append(_mu_table(mu, f"{who} mu[{j}]"))
            dists.append(
                (
                    np.asarray(eo.x, dtype=np.float64),
                    np.asarray(eo.p, dtype=np.float64),
                    _single_region_interpolation(eo, who),
                    mu_tables,
                )
            )
        return {
            "law": "tabulated_ae",
            "frame": frame,
            "e_ev": np.asarray(dist.energy, dtype=np.float64),
            "dists": dists,
        }
    if isinstance(dist, UncorrelatedAngleEnergy):
        angle = None if dist.angle is None else _angle_dict(dist.angle, what)
        e = dist.energy
        if e is None:
            energy = None
        elif isinstance(e, LevelInelastic):
            energy = {
                "type": "level",
                "threshold_ev": float(e.threshold),
                "mass_ratio": float(e.mass_ratio),
            }
        elif isinstance(e, ContinuousTabular):
            energy = {
                "type": "tabular",
                "e_ev": np.asarray(e.energy, dtype=np.float64),
                "dists": _tabular_energy_dists(e, what, allow_discrete=False),
            }
        elif isinstance(e, Evaporation):
            theta = _pair(e.theta, f"{what} evaporation theta")
            if isinstance(theta[0], str):
                raise NotImplementedError(f"{what}: constant evaporation theta")
            energy = {
                "type": "evaporation",
                "e_ev": theta[0],
                "theta_ev": theta[1],
                "int": theta[2],
                "u_ev": float(e.u),
            }
        else:
            raise NotImplementedError(f"{what}: energy {type(e).__name__}")
        return {
            "law": "uncorrelated",
            "frame": frame,
            "angle": angle,
            "energy": energy,
        }
    raise NotImplementedError(f"{what}: distribution {type(dist).__name__}")


def _mu_table(mu, what: str):
    """A per-outgoing-point mu entry: Tabular -> (mu, pdf, INT); Discrete
    -> (mu, probabilities, 0)."""
    from openmc.stats import Discrete, Tabular

    if isinstance(mu, Tabular):
        return (
            np.asarray(mu.x, dtype=np.float64),
            np.asarray(mu.p, dtype=np.float64),
            _single_region_interpolation(mu, what),
        )
    if isinstance(mu, Discrete):
        return (
            np.asarray(mu.x, dtype=np.float64),
            np.asarray(mu.p, dtype=np.float64),
            0,
        )
    raise NotImplementedError(f"{what}: {type(mu).__name__}")


def _photon_products(rx, what: str):
    """Photon products of a reaction -> list of neutral dicts."""
    from openmc.data.energy_distribution import ContinuousTabular
    from openmc.data.product import Product

    out = []
    for p in rx.products:
        if p.particle != "photon":
            continue
        assert isinstance(p, Product)
        who = f"{what} photon[{len(out)}]"
        y = _pair(p.yield_, f"{who} yield")
        if len(p.distribution) != 1:
            raise NotImplementedError(f"{who}: {len(p.distribution)} dists")
        d = p.distribution[0]
        e = getattr(d, "energy", None)
        if type(e).__name__ == "DiscretePhoton" or type(d).__name__ == (
            "DiscretePhoton"
        ):
            dp = e if type(e).__name__ == "DiscretePhoton" else d
            out.append(
                {
                    "type": "line",
                    "energy_ev": float(dp.energy),
                    "primary": int(dp.primary_flag) == 2,
                    "yield": y,
                }
            )
        elif isinstance(e, ContinuousTabular):
            out.append(
                {
                    "type": "continuous",
                    "yield": y,
                    "e_ev": np.asarray(e.energy, dtype=np.float64),
                    "dists": _tabular_energy_dists(e, who, allow_discrete=True),
                }
            )
        else:
            raise NotImplementedError(f"{who}: photon energy {type(e).__name__}")
    return out


# MT classification for the neutron reader (ENDF reaction numbers — library
# nomenclature, not format parsing). Derived/bookkeeping MTs carry KERMA,
# damage, gas production or redundant sums and never enter transport totals.
NEUTRON_TRANSPORTED_MTS = frozenset({2, 91, 102} | set(range(51, 91)))
NEUTRON_FAMILY_MTS = frozenset({103, 104, 105, 106, 107})
NEUTRON_PARTIAL_RANGES = {
    103: range(600, 650),
    104: range(650, 700),
    105: range(700, 750),
    106: range(750, 800),
    107: range(800, 850),
}
NEUTRON_DERIVED_MTS = frozenset(
    {1, 3, 4, 27, 101}
    | set(range(201, 208))
    | set(range(251, 254))
    | {301, 444}
    | set(range(900, 1000))
)
NEUTRON_FISSION_MTS = frozenset({18, 19, 20, 21, 38})
# Summary MTs whose photon-production data ACE-derived files attach the
# inelastic/nonelastic gamma cascades to; stored for N3 even though their
# cross sections are redundant.
NEUTRON_PHOTON_SUMMARY_MTS = frozenset({3, 4})


def read_incident_neutron(path, temperature: str = "294K") -> dict:
    """One nuclide's transport-relevant data at one temperature, as plain
    numpy/dict structure in source units (eV, barns)."""
    from openmc.data import IncidentNeutron

    nuc = IncidentNeutron.from_hdf5(path)
    if temperature not in nuc.energy:
        raise ValueError(
            f"{nuc.name}: temperature {temperature} not in {list(nuc.energy)}"
        )
    grid = np.asarray(nuc.energy[temperature], dtype=np.float64)

    reactions: dict[int, dict] = {}
    for mt_key, rx in nuc.reactions.items():
        mt = int(mt_key)
        if mt in NEUTRON_FISSION_MTS:
            raise NotImplementedError(f"{nuc.name}: fission MT={mt} out of scope")
        if mt in NEUTRON_DERIVED_MTS and mt not in NEUTRON_PHOTON_SUMMARY_MTS:
            continue
        what = f"{nuc.name} MT={mt}"
        xs = rx.xs[temperature]
        entry: dict = {
            "q_value_ev": float(rx.q_value),
            "center_of_mass": bool(rx.center_of_mass),
        }
        if mt not in NEUTRON_PHOTON_SUMMARY_MTS:
            sigma = np.asarray(xs.y, dtype=np.float64)
            _single_region_interpolation(xs, f"{what} xs")
            threshold = grid.size - sigma.size
            if threshold < 0 or not np.array_equal(np.asarray(xs.x), grid[threshold:]):
                raise ValueError(f"{what}: xs grid is not a union-grid suffix")
            entry["threshold_index"] = int(threshold)
            entry["sigma"] = sigma
        if mt in NEUTRON_TRANSPORTED_MTS or any(
            mt in r for r in NEUTRON_PARTIAL_RANGES.values()
        ):
            neutron_products = [p for p in rx.products if p.particle == "neutron"]
            dists = []
            applicability = []
            # `> 1` rather than the nested `if neutron_products:` plus
            # `!= 1` it replaces, which said the same thing: an empty list
            # never reached the inner test, so zero products was always
            # allowed and still is.
            if len(neutron_products) > 1:
                raise NotImplementedError(
                    f"{what}: {len(neutron_products)} neutron products"
                )
            for p in neutron_products:
                y = _pair(p.yield_, f"{what} neutron yield")
                is_const = isinstance(y[0], str)
                yield_one = y[1] == 1.0 if is_const else bool(np.all(y[1] == 1.0))
                if not yield_one:
                    raise NotImplementedError(f"{what}: neutron yield != 1")
                if len(p.distribution) > 2:
                    raise NotImplementedError(
                        f"{what}: {len(p.distribution)} distribution slots"
                    )
                for k, d in enumerate(p.distribution):
                    dists.append(_neutron_distribution(d, rx, f"{what} slot{k}"))
                if len(p.distribution) > 1:
                    for k, app in enumerate(p.applicability):
                        applicability.append(_pair(app, f"{what} applicability[{k}]"))
            entry["neutron_dists"] = dists
            entry["applicability"] = applicability
        entry["photon_products"] = _photon_products(rx, what)
        reactions[mt] = entry

    return {
        "name": nuc.name,
        "Z": int(nuc.atomic_number),
        "A": int(nuc.mass_number),
        "ZA": 1000 * int(nuc.atomic_number) + int(nuc.mass_number),
        "awr": float(nuc.atomic_weight_ratio),
        "grid_ev": grid,
        "reactions": reactions,
    }


def read_thermal(path, temperature: str = "294K") -> dict:
    """One thermal S(alpha,beta) evaluation at one temperature. Only the
    representations of the two v1 laws are supported (format doc 3.4):
    incoherent inelastic (tabulated energy-angle) plus optional incoherent
    elastic in the two-parameter closed form."""
    from openmc.data import ThermalScattering
    from openmc.data.thermal import IncoherentElastic
    from openmc.data.thermal_angle_energy import IncoherentInelasticAE

    t = ThermalScattering.from_hdf5(path)
    out: dict = {
        "name": t.name,
        "awr": float(t.atomic_weight_ratio),
        "cutoff_ev": float(t.energy_max),
        "nuclides": list(t.nuclides),
    }

    if t.elastic is not None:
        xs = t.elastic.xs[temperature]
        if not isinstance(xs, IncoherentElastic):
            raise NotImplementedError(
                f"{t.name}: elastic {type(xs).__name__} unsupported "
                "(extend docs/data_format.md 3.4 first)"
            )
        out["elastic"] = {
            "type": "incoherent_params",
            "bound_xs_barns": float(xs.bound_xs),
            "debye_waller_per_ev": float(xs.debye_waller),
        }
    else:
        out["elastic"] = None

    inel = t.inelastic
    xs = inel.xs[temperature]
    dist = inel.distribution[temperature]
    if not isinstance(dist, IncoherentInelasticAE):
        raise NotImplementedError(
            f"{t.name}: inelastic {type(dist).__name__} unsupported "
            "(extend docs/data_format.md 3.4 first)"
        )
    dists = []
    for i, eo in enumerate(dist.energy_out):
        who = f"{t.name} inelastic eout[{i}]"
        mu_tables = [_mu_table(mu, f"{who} mu[{j}]") for j, mu in enumerate(dist.mu[i])]
        dists.append(
            (
                np.asarray(eo.x, dtype=np.float64),
                np.asarray(eo.p, dtype=np.float64),
                _single_region_interpolation(eo, who),
                mu_tables,
            )
        )
    out["inelastic"] = {
        "xs_e_ev": np.asarray(xs.x, dtype=np.float64),
        "xs_barns": np.asarray(xs.y, dtype=np.float64),
        "xs_int": _single_region_interpolation(xs, f"{t.name} inelastic xs"),
        "dist": {
            "law": "tabulated_ae",
            "frame": "lab",
            "e_ev": np.asarray(dist.energy, dtype=np.float64),
            "dists": dists,
        },
    }
    return out
