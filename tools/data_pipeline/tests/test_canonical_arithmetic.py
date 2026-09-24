"""Host-defined arithmetic stays out of the writers (Phase 10 P5-D6b).

The committed binaries are reproducible on any platform only while every number
that reaches them is defined by a standard (plan.txt P5-D2). That is true of the
bytes today; this guard is what keeps it true of the NEXT edit to a writer. On
`test_openmc_isolation.py`'s model it reads source, not behaviour: an AST scan
of every module on the path from an evaluated file to a `.bin`, flagging with
file:line any of

  * a transcendental from numpy, `math` or `cmath` (log, exp, power, the trig
    family, sinc, i0, hypot and math.dist), including NumPy's power-based
    logspace/geomspace grid constructors;
  * `np.interp` or `np.trapezoid` (`np.trapz` before numpy 2), whose C loops
    fix an evaluation order or an expression shape that is the build's
    business rather than a standard's;
  * a floating reduction - `np.sum` and its relatives (trace, the dot and
    matrix-vector family, correlate, cov, polyfit), the same as array
    METHODS (`a.sum()`, or `a.sum` taken as a value), a ufunc's
    `.reduce`/`.accumulate`, builtin `sum` (its algorithm changed in Python
    3.12), `math.fsum`;
  * numpy's linalg, fft and polynomial namespaces whole, and the names that
    reach LAPACK or BLAS under another spelling (roots, poly, polymul, the matrix
    class, whose `*` is a matrix product);
  * the `**` and `@` operators, their `operator` and dunder-method spellings
    and builtin `pow`, which reach libm's pow and a BLAS respectively;
  * ANY name from `scipy` or `statistics`: neither's numerics are defined by
    a standard, and scipy is installed wherever a build runs (openmc needs it).

`canonical.py` is the one module allowed all of these (P5-D3), and it is where
a writer gets a log, an exp, an interpolation or an integral. Every other
module is scanned unless `NOT_ON_THE_BINARY_PATH` names it with the reason, so
a NEW writer module is scanned by default rather than by somebody remembering.
A site that is flagged but genuinely never reaches a stored value goes in
`EXEMPT`, keyed by its exact source text, with the reason; an exemption that
no longer matches anything is itself a failure, so the list cannot rot.

Imports retain their qualified targets, including numpy.linalg and numpy.fft
aliases. Taking a forbidden callable or numerical namespace as a value is
also refused: assigning np.log (or builtin sum) to a callback must not hide
its later call.
This is a syntax policy, not general Python data-flow analysis.
"""

from __future__ import annotations

import ast
from pathlib import Path

import pytest

PACKAGE = Path(__file__).resolve().parents[1] / "data_pipeline"

# Modules that are not on the path to a committed binary, and why.
NOT_ON_THE_BINARY_PATH = {
    "canonical.py": "the one module allowed this arithmetic (P5-D3)",
    "validate_xcom.py": "writes a report, not a binary (P5-D4)",
    "validate_estar.py": "writes a report, not a binary (P5-D4)",
    "validate_neutron.py": "writes a report, not a binary (P5-D4)",
    "annihilation_reference.py": "an analytic validation reference",
    "elastic_reference.py": "an analytic validation reference",
    "landau_reference.py": "an analytic validation reference",
    "moller.py": "an analytic validation reference (D-E2-2)",
    "plot_spotcheck.py": "draws plots for a human",
}

# (module, exact source text of the flagged expression) -> why it may stay.
EXEMPT = {
    (
        "binfmt.py",
        "sum(len(d[0]) for d in dists)",
    ): "an integer count of outgoing points; integer addition is exact",
    (
        "extract_neutron.py",
        "(awr / (awr + 1.0)) ** 2",
    ): "compared with a 1e-6 tolerance to validate stored LevelInelastic "
    "parameters, never stored itself (Phase 10 P1-D5)",
    (
        "readers.py",
        "np.sum(np.asarray(d.p))",
    ): "a normalisation sanity check against a 1e-6 tolerance, never stored",
}

_TRANSCENDENTALS = {
    "log", "log2", "log10", "log1p", "exp", "exp2", "expm1", "pow", "power",
    "float_power", "sin", "cos", "tan", "asin", "acos", "atan", "atan2",
    "arcsin", "arccos", "arctan", "arctan2", "sinh", "cosh", "tanh", "asinh",
    "acosh", "atanh", "arcsinh", "arccosh", "arctanh", "hypot", "cbrt",
    "logaddexp", "logaddexp2", "erf", "erfc", "gamma", "lgamma",
    "logspace", "geomspace", "sinc", "i0", "dist",
}  # fmt: skip
_REDUCTIONS = {
    "sum", "nansum", "mean", "nanmean", "average", "prod", "nanprod", "cumsum",
    "cumprod", "nancumsum", "nancumprod", "cumulative_sum", "cumulative_prod",
    "dot", "vdot", "vecdot", "matvec", "vecmat", "inner", "matmul", "einsum",
    "tensordot", "trace", "std", "var", "nanstd", "nanvar", "fsum", "sumprod",
    "trapz", "trapezoid", "interp", "polyval", "polyfit", "convolve",
    "correlate", "cov", "corrcoef",
}  # fmt: skip
_UFUNC_REDUCERS = {"reduce", "accumulate", "reduceat"}
_BANNED = _TRANSCENDENTALS | _REDUCTIONS
# Numerical namespaces refused whole: LAPACK / BLAS / FFT kernels, and
# numpy.polynomial, whose .fit and roots are a LAPACK least-squares and an
# eigensolve.
_REFUSED_NAMESPACES = {"linalg", "fft", "polynomial"}
# numpy names whose work is a LAPACK or BLAS kernel under another name: roots
# (an eigensolve), poly and polymul (eigvals, or convolve's dot loop), and the
# matrix class, whose `*` is a matrix product.
_NUMPY_KERNELS = {"roots", "poly", "polymul", "matrix", "asmatrix", "bmat"}
# The dunder spellings of the ** and @ operators, called as methods.
_DUNDER_OPERATORS = {
    "__pow__", "__rpow__", "__ipow__", "__matmul__", "__rmatmul__", "__imatmul__",
}  # fmt: skip
# Attribute names refused on an object the scan cannot resolve (an array).
_METHODS = _REDUCTIONS | _DUNDER_OPERATORS
# Modules whose names above are checked. cmath is math's complex twin, with
# the same libm underneath.
_NUMERIC_ROOTS = ("numpy", "math", "cmath")
# Libraries refused OUTRIGHT, every name in them: none of scipy's integrators,
# interpolators or special functions is defined by a standard (scipy arrives
# with openmc, so it is installed wherever a build runs), and statistics'
# float routines (fmean, stdev) end in fsum or a host sqrt of a float sum.
_REFUSED_ROOTS = ("scipy", "statistics")
# Builtins that reach host arithmetic, as calls or passed as values.
_BUILTINS = ("sum", "pow")
# `operator`'s spellings of the ** and @ operators.
_OPERATOR_BANNED = {"pow", "ipow", "matmul", "imatmul"}


_WATCHED_ROOTS = _NUMERIC_ROOTS + _REFUSED_ROOTS + ("operator",)


def _aliases(tree: ast.AST) -> dict[str, str]:
    """Imported names mapped to their qualified targets in a watched module."""
    aliases = {}
    for node in ast.walk(tree):
        if isinstance(node, ast.Import):
            for a in node.names:
                if a.name.split(".")[0] in _WATCHED_ROOTS:
                    name = a.asname or a.name.split(".")[0]
                    aliases[name] = a.name if a.asname else a.name.split(".")[0]
        elif (
            isinstance(node, ast.ImportFrom)
            and node.module
            and node.module.split(".")[0] in _WATCHED_ROOTS
        ):
            for a in node.names:
                aliases[a.asname or a.name] = f"{node.module}.{a.name}"
    return aliases


def _qualified(node: ast.AST, aliases: dict[str, str]) -> str:
    if isinstance(node, ast.Name):
        return aliases.get(node.id, "")
    if isinstance(node, ast.Attribute):
        base = _qualified(node.value, aliases)
        return f"{base}.{node.attr}" if base else ""
    return ""


def _forbidden(target: str) -> bool:
    parts = target.split(".")
    if parts[0] in _REFUSED_ROOTS:
        return True
    if parts[0] == "operator":
        return parts[-1] in _OPERATOR_BANNED or "*" in parts
    if parts[0] not in _NUMERIC_ROOTS:
        return False
    # Any component, not only the last: np.log.__call__ is still np.log.
    tail = set(parts[1:])
    return bool(
        "*" in tail
        or tail & (_BANNED | _REFUSED_NAMESPACES)
        or (parts[0] == "numpy" and tail & _NUMPY_KERNELS)
    )


def _root_name(node: ast.AST) -> str | None:
    while isinstance(node, ast.Attribute):
        node = node.value
    return node.id if isinstance(node, ast.Name) else None


def scan(source: str, filename: str) -> list[tuple[int, str, str]]:
    """(line, source text, why) for every host-defined operation in `source`."""
    tree = ast.parse(source, filename=filename)
    aliases = _aliases(tree)
    parents = {
        child: node for node in ast.walk(tree) for child in ast.iter_child_nodes(node)
    }
    found = []

    def flag(node: ast.AST, why: str) -> None:
        text = ast.get_source_segment(source, node) or "<unavailable>"
        found.append((node.lineno, text, why))

    for node in ast.walk(tree):
        if isinstance(node, ast.ImportFrom) and node.module:
            if node.module.split(".")[0] in _WATCHED_ROOTS:
                for a in node.names:
                    if _forbidden(f"{node.module}.{a.name}"):
                        flag(node, f"imports {node.module}.{a.name}")
        elif isinstance(node, ast.BinOp) and isinstance(
            node.op, (ast.Pow, ast.MatMult)
        ):
            flag(node, "the ** / @ operator (libm pow / a BLAS)")
        elif isinstance(node, ast.AugAssign) and isinstance(
            node.op, (ast.Pow, ast.MatMult)
        ):
            flag(node, "the **= / @= operator (libm pow / a BLAS)")
        elif isinstance(node, ast.Call):
            f = node.func
            target = _qualified(f, aliases)
            if _forbidden(target):
                flag(node, f"{ast.unparse(f)}()")
                continue
            if isinstance(f, ast.Name):
                if f.id in _BUILTINS:
                    flag(node, f"builtin {f.id}()")
            elif isinstance(f, ast.Attribute):
                root = _root_name(f)
                if root == "canonical" and not target:
                    continue  # the allowed place, whatever the function is called
                if f.attr in _UFUNC_REDUCERS:
                    flag(node, f"a ufunc .{f.attr}()")
                elif not target and f.attr in _METHODS:
                    flag(node, f"the .{f.attr}() array method")
        elif isinstance(node, (ast.Name, ast.Attribute)) and isinstance(
            node.ctx, ast.Load
        ):
            # Refuse taking a forbidden callable (or numerical namespace) as
            # a value, so assignment, callback and container aliases cannot
            # hide the subsequent call. Report direct calls only at the Call
            # node above, keeping exact-source exemptions and diagnostics stable.
            parent = parents.get(node)
            if isinstance(parent, ast.Attribute) or (
                isinstance(parent, ast.Call) and parent.func is node
            ):
                continue
            target = _qualified(node, aliases)
            if _forbidden(target):
                flag(node, f"reference to {target}")
            elif isinstance(node, ast.Name) and not target and node.id in _BUILTINS:
                flag(node, f"reference to builtin {node.id}")
            elif (
                isinstance(node, ast.Attribute)
                and not target
                and node.attr in _METHODS
                and _root_name(node) != "canonical"
            ):
                # `total = arr.sum` hides the later call exactly as `np.sum`
                # taken as a value would.
                flag(node, f"reference to the .{node.attr} array method")
    return sorted(found)


def _scanned_modules() -> list[Path]:
    return [
        p for p in sorted(PACKAGE.glob("*.py")) if p.name not in NOT_ON_THE_BINARY_PATH
    ]


# --- the real scan ------------------------------------------------------------


def test_writers_use_only_canonical_arithmetic():
    offenders, used = [], set()
    for path in _scanned_modules():
        for line, text, why in scan(path.read_text(encoding="utf-8"), path.name):
            if (path.name, text) in EXEMPT:
                used.add((path.name, text))
                continue
            offenders.append(f"{path.name}:{line}: {why}: {text}")
    assert not offenders, (
        "host-defined arithmetic on the path to a committed binary - use "
        "data_pipeline/canonical.py (plan.txt P5-D2/D3):\n  " + "\n  ".join(offenders)
    )
    stale = sorted(set(EXEMPT) - used)
    assert not stale, f"exemptions that no longer match anything: {stale}"


def test_the_scan_covers_the_writers():
    """Not vacuous: the modules P5-D4 enumerated are among those scanned."""
    names = {p.name for p in _scanned_modules()}
    assert {"binfmt.py", "stopping.py", "window.py", "readers.py"} <= names
    assert {p.name for p in PACKAGE.glob("extract_*.py")} <= names


def test_every_exclusion_names_a_real_module():
    missing = sorted(n for n in NOT_ON_THE_BINARY_PATH if not (PACKAGE / n).exists())
    assert not missing, f"NOT_ON_THE_BINARY_PATH names absent modules: {missing}"


# --- the scan itself, both ways -----------------------------------------------

FLAGGED = [
    "from numpy.linalg import norm\ny = norm(x)",
    "import numpy.linalg as la\ny = la.norm(x)",
    "from numpy import linalg as la\ny = la.norm(x)",
    "import numpy.linalg\ny = numpy.linalg.norm(x)",
    "from numpy.fft import fft as transform\ny = transform(x)",
    "import numpy.fft as ft\ny = ft.fft(x)",
    "import numpy as np\nlog = np.log\ny = log(x)",
    "import math as m\ncallbacks = [m.exp]",
    "import numpy as np\nla = np.linalg\ny = la.norm(x)",
    "from numpy import logspace\ny = logspace(0, 4, 100)",
    "import numpy as np\ny = np.geomspace(1, 4, 100)",
    "import numpy as canonical\ny = canonical.log(x)",
    "import numpy as np\ny = np.log(x)",
    "import numpy as np\ny = np.exp(x)",
    "import numpy as np\ny = np.power(x, 2)",
    "import numpy as np\ny = np.interp(x, xs, ys)",
    "import numpy as np\ny = np.trapz(y, x)",
    "import numpy as np\ny = np.sum(x)",
    "import numpy as np\ny = np.add.reduce(x)",
    "import numpy as np\ny = np.linalg.norm(x) + np.cumsum(x)",
    "from scipy.integrate import trapezoid\ny = trapezoid(v, x)",
    "import scipy.special as sp\ny = sp.expit(x)",
    "import scipy\ny = scipy.interpolate.interp1d(xs, ys)(x)",
    "import cmath\ny = cmath.log(x)",
    "import statistics\ny = statistics.fmean(x)",
    "import operator\ny = operator.pow(x, 2)",
    "from operator import matmul\ny = matmul(a, b)",
    "totals = list(map(sum, rows))",
    "import numpy as np\ny = np.trace(a)",
    "y = a.trace()",
    "import numpy as np\ny = np.sinc(x) + np.i0(x)",
    "import numpy as np\ny = np.polyfit(x, y, 2)",
    "import numpy as np\ny = np.cumulative_sum(x)",
    "import numpy as np\ny = np.correlate(a, b)",
    "import math\nd = math.dist(p, q)",
    "import numpy as np\nr = np.roots(c)",
    "import numpy as np\np = np.poly(r)",
    "import numpy as np\np = np.polymul(a, b)",
    "import numpy as np\nf = np.polynomial.Polynomial.fit(x, y, 3)",
    "from numpy.polynomial import Polynomial\nf = Polynomial.fit(x, y, 3)",
    "import numpy as np\ny = np.asmatrix(a) * np.asmatrix(b)",
    "total = values.sum\ny = total()",
    "f = arr.mean\ny = f()",
    "import numpy as np\ny = np.log.__call__(x)",
    "y = x.__pow__(2)",
    "y = a.__matmul__(b)",
    "import numpy as xp\ny = xp.log10(x)",
    "import math\ny = math.log(x)",
    "import math\ny = math.fsum(x)",
    "from numpy import log\ny = log(x)",
    "from math import exp as e\ny = e(x)",
    "y = x.sum()",
    "y = x.mean(axis=0)",
    "y = sum(values)",
    "y = pow(x, 2)",
    "y = x ** 2",
    "y **= 0.5",
    "y = a @ b",
]

CLEAN = [
    "from numpy import sqrt as root\ny = root(x)",
    "import numpy as np\nroot = np.sqrt\ny = root(x)",
    "from . import canonical\ny = canonical.log(x)",
    "from . import canonical\ny = canonical.exp(canonical.interp(a, b, c))",
    "from . import canonical\nintegrate = canonical.trapz\ny = integrate(v, x)",
    "import numpy as np\ny = np.polyder(c) + np.asarray(m).max()",
    "import numpy as np\ny = np.sqrt(x) + np.abs(x) - np.max(x) * np.diff(x) / 2.0",
    "import numpy as np\nj = np.searchsorted(xs, x); u = np.unique(np.concatenate(a))",
    "import math\ny = math.sqrt(x) + math.nextafter(x, 0.0) + math.isfinite(x)",
    "y = x.max() + x.min()",
    "import operator\ny = operator.add(a, b) * operator.mul(c, d)",
    "y = a * b + c - d / e",
]


@pytest.mark.parametrize("source", FLAGGED)
def test_scan_flags(source):
    assert scan(source, "<case>"), source


@pytest.mark.parametrize("source", CLEAN)
def test_scan_passes(source):
    assert scan(source, "<case>") == [], source


def test_scan_reports_the_line_and_the_text():
    source = "import numpy as np\n\n\ndef f(e):\n    return np.log(e)\n"
    assert scan(source, "<case>") == [(5, "np.log(e)", "np.log()")]
