#!/usr/bin/env python3
"""The `pipeline` job's environment, checked against what the package DECLARES.

THE RUNNERS' HALF OF `pipeline`, and the reason it is a file rather than a few
lines in each of them: the check is a RULE, and the two Linux runners would
otherwise each carry their own copy of it while `ci parity` - which compares
job NAMES and never a job's BODY - stayed green over the drift. That is the
argument `check_thread_safety_all.py` and `check_cross_thread_csv.cmake` were
extracted for, and this is the same shape.

WHAT IT ENFORCES, and none of these numbers is typed here:

    interpreter   `requires-python` from tools/data_pipeline/pyproject.toml
    numpy         the `numpy==X.Y.Z` pin from its `dependencies`
    pytest        the `pytest>=N` floor from its `[test]` extra

READ FROM THE DECLARATION RATHER THAN RESTATED, because a hand-copied version
in a runner is a fourth place for the pin to live and the first to go stale.
ci.yml installs the pin and docker/Dockerfile bakes it in; both say in a
comment to keep in step with pyproject. This one cannot fall out of step,
because pyproject is where it reads it.

WHY IT LIVES HERE AND NOT IN scripts/, WHERE THE RUNNERS THAT CALL IT ARE.
scripts/ holds runner support, and the two files of that kind
(check_cross_thread_csv.cmake, check_app_draws_result.cmake) are CMake, which
no formatter in this repo reads. The `lint` job formats and lints exactly two
Python directories - tools/data_pipeline and scripts/lint - and a .py dropped
directly into scripts/ would sit in NEITHER, unformatted and unchecked, with
no .ruff.toml above it for ruff to find (scripts/lint has its own precisely
because ruff searches upward and the pipeline's config is no ancestor). The
choice was to widen that scope in four CI files or to put this beside the
pyproject.toml it reads. It is the data pipeline's own environment contract,
so here is also where it belongs on the merits. It is NOT part of the
installed package: `[tool.setuptools] packages = ["data_pipeline"]` names the
inner directory, so nothing ships this.

WHY THE VERSIONS AND NOT JUST THE IMPORTS. A runner's job must reproduce the
ci.yml job of the same name (CLAUDE.md), and for THIS job the arithmetic is the
point: the suite compares the committed binaries' precomputed `ln` columns
against a fresh `np.log` at a 4-ulp tolerance (Phase 10 P1). numpy's float64
log goes through per-CPU SIMD kernels, so the version is part of the claim in
exactly the way a formatter's version is part of the style - and `format.sh`
REFUSES a wrong formatter rather than producing a verdict under it. This
refuses for the same reason. A green run under a numpy CI does not use is not
evidence about the job it claims to reproduce.

IT REFUSES RATHER THAN GUESSES. A declaration it cannot find in pyproject.toml
is an ERROR, not a check quietly skipped: a checker that passed because it read
nothing would report a good environment by having compared nothing, which is
the failure this project refuses everywhere else (no `SUCCEED("not supported
here")`, no parser that reads an empty job set).

Parsed with regexes rather than tomllib on purpose: `requires-python` allows
3.10, and tomllib arrived in 3.11. A dependency on the interpreter being new
enough to read the file that says how new the interpreter may be is a knot not
worth tying.

Usage:  tools/data_pipeline/check_env.py [--pyproject PATH]
Exit:   0 the environment matches the declaration
        1 it does not (the message names the remedy)
        2 the checker could not run (a declaration it could not find)
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

DEFAULT_PYPROJECT = Path(__file__).resolve().parent / "pyproject.toml"


class DeclarationError(Exception):
    """pyproject.toml does not say what this checker needs to read."""


def _search(pattern: str, text: str, what: str, path: Path) -> re.Match:
    match = re.search(pattern, text)
    if match is None:
        raise DeclarationError(
            f"{path}: could not find {what}. This checker reads the versions "
            f"out of that file rather than restating them, so a declaration it "
            f"cannot find is an error - it would otherwise pass by having "
            f"compared nothing. Teach {Path(__file__).name} the new spelling."
        )
    return match


def strip_comments(text: str) -> str:
    """TOML with its `#` comments removed, quoting respected.

    A COMMENT IS NOT A DECLARATION, and the difference is not cosmetic here.
    Searching the raw file would let a line like

        # the pin used to be "numpy==1.25.0"

    stand in for the live pin: both Linux runners would then reject a correct
    environment - or, worse, accept a wrong one that happened to match the
    commented version - while this file's docstring claimed it had read the
    declaration. Reporting on a line nobody executes is the same defect as
    passing by having compared nothing.

    Line-based and quote-aware. TOML's basic and literal strings cannot carry
    a raw newline, so a line is a safe unit for every string this file uses.
    Multi-line strings are the one shape this would mangle and pyproject.toml
    has none; if one ever appeared, a `#` inside it would be stripped from the
    text searched, which can only LOSE a match and never invent one - so the
    failure mode is the error below rather than a confidently wrong answer.
    """
    out = []
    for line in text.splitlines():
        quote = ""
        for i, ch in enumerate(line):
            if quote:
                if ch == quote:
                    quote = ""
            elif ch in "\"'":
                quote = ch
            elif ch == "#":
                line = line[:i]
                break
        out.append(line)
    return "\n".join(out)


def array_body(text: str, key: str, path: Path) -> str:
    """The text inside `key = [ ... ]`, so a match cannot come from elsewhere.

    Scoped rather than file-wide for the reason strip_comments exists: the
    numpy pin lives in `dependencies` and the pytest floor in the `test`
    extra, and a checker that accepted either from anywhere in the file would
    be reading whatever happened to look like one.
    """
    match = re.search(rf"(?m)^\s*{re.escape(key)}\s*=\s*\[", text)
    if match is None:
        raise DeclarationError(
            f"{path}: could not find a `{key} = [...]` array. This checker "
            f"reads the versions out of that file rather than restating them, "
            f"so a declaration it cannot find is an error - it would otherwise "
            f"pass by having compared nothing. Teach {Path(__file__).name} "
            f"the new spelling."
        )
    depth = 0
    for i in range(match.end() - 1, len(text)):
        if text[i] == "[":
            depth += 1
        elif text[i] == "]":
            depth -= 1
            if depth == 0:
                return text[match.end() : i]
    raise DeclarationError(f"{path}: `{key} = [` is never closed.")


def read_declaration(path: Path) -> dict:
    """The three declarations, or DeclarationError naming the missing one."""
    text = strip_comments(path.read_text(encoding="utf-8"))
    requires = _search(
        r'requires-python\s*=\s*"([^"]+)"', text, "requires-python", path
    ).group(1)
    floor = _search(
        r'requires-python\s*=\s*">=\s*(\d+)\.(\d+)',
        text,
        "the requires-python floor",
        path,
    )
    ceiling = _search(
        r'requires-python\s*=\s*">=[^,"]+,\s*<\s*(\d+)\.(\d+)',
        text,
        "the requires-python ceiling",
        path,
    )
    numpy_pin = _search(
        r'"numpy==([0-9][^"]*)"',
        array_body(text, "dependencies", path),
        "the numpy== pin in `dependencies`",
        path,
    ).group(1)
    pytest_floor = _search(
        r'"pytest>=([0-9][^"]*)"',
        array_body(text, "test", path),
        "the pytest>= floor in the `test` extra",
        path,
    ).group(1)
    return {
        "requires_python": requires,
        "python_floor": (int(floor.group(1)), int(floor.group(2))),
        "python_ceiling": (int(ceiling.group(1)), int(ceiling.group(2))),
        "numpy": numpy_pin,
        "pytest": pytest_floor,
    }


def _version_tuple(text: str) -> tuple:
    """Leading numeric components of a version, for an ordered comparison."""
    return tuple(int(p) for p in re.findall(r"\d+", text)[:3])


def complaints(declared: dict) -> list[str]:
    """What is wrong with THIS interpreter's environment, as sentences.

    Empty means it matches the declaration. Separated from the reporting below
    so the rule can be driven with a synthetic declaration rather than only by
    whatever happens to be installed.
    """
    out = []

    running = sys.version_info[:2]
    if not declared["python_floor"] <= running < declared["python_ceiling"]:
        out.append(
            "Python {}.{} is outside the range tools/data_pipeline/pyproject.toml "
            "declares ({}). A suite that runs green outside it is not evidence "
            "about the environment this package declares.\n"
            "    Set PYTHON=<path> to point at one in range.".format(
                running[0], running[1], declared["requires_python"]
            )
        )

    try:
        import numpy
    except ImportError:
        out.append(
            "numpy is not installed.\n    pip install numpy=={} pytest".format(
                declared["numpy"]
            )
        )
    else:
        if numpy.__version__ != declared["numpy"]:
            out.append(
                "numpy is {}, and tools/data_pipeline/pyproject.toml pins {}. "
                "The version is part of the claim here, not a detail: this "
                "suite compares the committed binaries' precomputed logs "
                "against a fresh np.log at a 4-ulp tolerance, and numpy's "
                "float64 log runs through per-CPU SIMD kernels. ci.yml and "
                "docker/Dockerfile both install the pin, so a run under "
                "anything else is not the job it reproduces.\n"
                "    pip install numpy=={}".format(
                    numpy.__version__, declared["numpy"], declared["numpy"]
                )
            )

    try:
        import pytest
    except ImportError:
        out.append(
            "pytest is not installed.\n    pip install numpy=={} pytest".format(
                declared["numpy"]
            )
        )
    else:
        if _version_tuple(pytest.__version__) < _version_tuple(declared["pytest"]):
            out.append(
                "pytest is {}, and tools/data_pipeline/pyproject.toml's [test] "
                "extra declares >= {}.\n"
                "    pip install --upgrade pytest".format(
                    pytest.__version__, declared["pytest"]
                )
            )

    return out


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument(
        "--pyproject",
        type=Path,
        default=DEFAULT_PYPROJECT,
        help="the package declaring the versions (default: the pipeline's)",
    )
    args = parser.parse_args(argv)

    try:
        declared = read_declaration(args.pyproject)
    except DeclarationError as exc:
        print(f"check_env: {exc}", file=sys.stderr)
        return 2
    except OSError as exc:
        print(f"check_env: {exc}", file=sys.stderr)
        return 2

    found = complaints(declared)
    if found:
        print(
            "check_env: this environment is not the one the `pipeline` job runs in:",
            file=sys.stderr,
        )
        for complaint in found:
            print(f"  - {complaint}", file=sys.stderr)
        print(
            "  NOT the package's full dependency set, either way: openmc is "
            "pinned to a git\n"
            "  tag pip must compile, which is future_work.txt FW-1 Part A and "
            "deliberately\n"
            "  not this job's problem.",
            file=sys.stderr,
        )
        return 1

    import numpy
    import pytest

    print(
        "pipeline environment ok: Python {}.{}, numpy {}, pytest {} "
        "(pyproject declares {}, numpy=={}, pytest>={})".format(
            sys.version_info[0],
            sys.version_info[1],
            numpy.__version__,
            pytest.__version__,
            declared["requires_python"],
            declared["numpy"],
            declared["pytest"],
        )
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
