"""The `pipeline` CI job's one command: check the environment, then run pytest.

    python tools/data_pipeline/tests/run_suite.py [pytest args]

EVERY CALLER GOES THROUGH THIS FILE (Phase 10 P3-D5) - ci.yml's `pipeline` job,
`scripts/ci-linux.sh`, `ci-linux-docker.sh`, `ci-mac.sh` and `ci-windows.bat`.
Until P3 the environment checks were written into each runner, and P3 would
have made them four copies in two shell languages. `ci parity` compares job
NAMES and never a job's body, so four copies could drift apart with every
check green - CLAUDE.md's argument for `check_thread_safety_all.py`, and the
rule against re-inlining this into a runner. What stays in a caller is only
what is genuinely the caller's: which interpreter to run (and saying so when it
does not exist), and, in the container, the stale-image check whose remedy is
`--rebuild-image`.

WHAT IT DOES, in order:
  1. refuses an interpreter outside `requires-python`, READ FROM pyproject.toml
     rather than retyped;
  2. refuses a numpy, openmc or endf other than the pinned one, READ FROM the
     same file (openmc's version from its git tag, `@v0.15.3` -> `0.15.3`),
     and a missing pytest. Since Phase 10 P4a the whole dependency set
     installs with no compiler, so the job runs in the environment the package
     declares - all of it (P4-D5). Versions are read with `importlib.metadata`,
     not by importing, so a missing package is a sentence rather than a
     traceback and the check does not depend on a package importing cleanly
     under the interpreter it is about to refuse;
  3. prints ONE line saying what it is about to test: the interpreter's path,
     version and `platform.machine()`, and the pinned packages' versions - so
     an x64 Python emulated on a Windows-on-ARM box says `AMD64` in the log
     (P3-D6);
  4. runs `python -m pytest tools/data_pipeline/tests [args]` from the repo
     root, with an ABSOLUTE `tools/data_pipeline` prepended to PYTHONPATH and
     `PYTHONIOENCODING=utf-8`, and exits with pytest's status.

The refusal is `environment_complaints()`, a pure function (versions in,
sentences out), driven both ways by `test_run_suite.py`.

IT MUST COMPILE AND RUN UP TO THE REFUSAL UNDER OLDER PYTHONS THAN IT ACCEPTS,
or it dies with a SyntaxError or a TypeError where it should refuse with a
remedy: a stock Mac's `python3` is the Command Line Tools' 3.9. So: stdlib
imports that exist on 3.9, `from __future__ import annotations`, no `match`,
no parenthesised context managers, and no `X | Y` outside an annotation.
`test_run_suite.py` parses this file with `feature_version=(3, 9)`, which is a
net and not the proof - the proof is a real 3.9 refused, which is how P3 was
verified.
"""

from __future__ import annotations

import importlib.metadata
import os
import platform
import re
import subprocess
import sys
from pathlib import Path
from typing import NamedTuple

PIPELINE_DIR = Path(__file__).resolve().parents[1]
REPO_ROOT = PIPELINE_DIR.parents[1]
PYPROJECT = PIPELINE_DIR / "pyproject.toml"

_REQUIRES_RE = re.compile(r'^requires-python\s*=\s*"([^"]+)"', re.MULTILINE)
_NUMPY_PIN_RE = re.compile(r'"numpy==([^"]+)"')
_OPENMC_TAG_RE = re.compile(r'"openmc @ git\+[^"@]+@v(\d+(?:\.\d+)*)"')
_ENDF_PIN_RE = re.compile(r'"endf==([^"]+)"')
_CLAUSE_RE = re.compile(r"^\s*(>=|<=|==|!=|>|<)\s*(\d+(?:\.\d+)*)\s*$")
_OPS = {
    ">=": lambda a, b: a >= b,
    "<=": lambda a, b: a <= b,
    "==": lambda a, b: a == b,
    "!=": lambda a, b: a != b,
    ">": lambda a, b: a > b,
    "<": lambda a, b: a < b,
}


class Declared(NamedTuple):
    """What pyproject.toml declares: the Python range and the pinned versions."""

    requires: str
    numpy: str
    openmc: str
    endf: str


def declared(pyproject_text: str) -> Declared:
    """The range and the pins as pyproject.toml states them.

    A regex over one line each, not `tomllib`: that is 3.11+, and this has to
    run far enough on 3.9 to refuse it.
    """
    found = [
        rx.search(pyproject_text)
        for rx in (_REQUIRES_RE, _NUMPY_PIN_RE, _OPENMC_TAG_RE, _ENDF_PIN_RE)
    ]
    if any(m is None for m in found):
        raise ValueError(
            "run_suite.py could not find `requires-python`, a `numpy==` pin, an "
            "`openmc @ git+...@vX.Y.Z` tag and an `endf==` pin in "
            f"{PYPROJECT} - the file this job reads its environment from"
        )
    return Declared(*(m.group(1) for m in found))


def _version_tuple(text: str) -> tuple[int, ...]:
    parts = tuple(int(p) for p in text.split("."))
    return parts + (0,) * (3 - len(parts))


def python_in_range(version: tuple[int, ...], requires: str) -> bool:
    """Whether `version` satisfies a requires-python string of plain clauses.

    Only the comparison operators with numeric versions; anything else (`~=`,
    wildcards) raises rather than being guessed at, because a checker that
    misreads its range quietly is the failure it exists to prevent.
    """
    have = tuple(version[:3]) + (0,) * (3 - len(version[:3]))
    for clause in requires.split(","):
        m = _CLAUSE_RE.match(clause)
        if m is None:
            raise ValueError(
                f"run_suite.py cannot read the requires-python clause "
                f"{clause.strip()!r}; teach it the operator rather than "
                "letting it guess"
            )
        if not _OPS[m.group(1)](have, _version_tuple(m.group(2))):
            return False
    return True


INSTALL = 'pip install -e "tools/data_pipeline[test]"'

# Said once, in every OS's remedy, rather than left to pip's "Cannot find
# command 'git'" (plan.txt P4-O6).
_GIT_NOTE = (
    "  pip builds openmc from a git tag (it is not on PyPI), so `git` must be on "
    "PATH; no C compiler is needed."
)


def remedy(system: str, pins: Declared) -> str:
    """How to get an interpreter this job accepts, for the host's OS.

    The same install on every OS since P4a: the package's own dependency list,
    so the pins exist in one place (pyproject.toml) and nowhere here.
    """
    if system == "Darwin":
        text = (
            "Either activate an environment that already satisfies this (a "
            f"conda env with Python 3.12, numpy {pins.numpy}, openmc "
            f"{pins.openmc} and endf {pins.endf} will do), or build a venv from "
            "the repo root - Homebrew's Python is externally managed (PEP 668), "
            "so pip will not install into it directly:\n"
            "      brew install python@3.12\n"
            f"      python3.12 -m venv .venv && .venv/bin/{INSTALL}\n"
            "      PYTHON=.venv/bin/python scripts/ci-mac.sh pipeline"
        )
    elif system == "Windows":
        text = (
            "From the repo root:\n"
            "      py -3.12 -m venv .venv\n"
            f"      .venv\\Scripts\\{INSTALL}\n"
            "      set PYTHON=.venv\\Scripts\\python.exe\n"
            "  On Windows on ARM there is no arm64 numpy "
            f"{pins.numpy} wheel: install the x64 Python 3.12, which runs "
            "emulated and tests the x64 C runtime rather than arm64's."
        )
    else:
        text = (
            "Into a Python 3.12, chosen with PYTHON=<path> - a venv from the repo "
            "root is simplest:\n"
            f"      python3.12 -m venv .venv && .venv/bin/{INSTALL}\n"
            "      PYTHON=.venv/bin/python scripts/ci-linux.sh pipeline"
        )
    return text + "\n" + _GIT_NOTE


def _version_complaint(name: str, have: str | None, want: str, spelled: str):
    if have is None:
        return f"{name} is not installed; the pin is {spelled}."
    if have != want:
        return f"this is {name} {have}, and the pin is {spelled}."
    return None


def environment_complaints(
    python_version: tuple[int, ...],
    installed: dict[str, str | None],
    pins: Declared,
    system: str,
) -> list[str]:
    """What is wrong with this interpreter for the job, as sentences.

    `installed` maps numpy, pytest, openmc and endf to their installed
    versions, None meaning not installed. Empty means run. Refused rather than
    run, on format.sh's precedent with a wrong formatter: a green run under
    anything else is not evidence about the environment this package declares
    (P2-D7, P3-D5) - and since P4a that environment includes openmc, whose
    cases would otherwise skip quietly in the one job that exists to run them.
    """
    complaints = []
    shown = ".".join(str(v) for v in python_version[:3])
    if not python_in_range(python_version, pins.requires):
        complaints.append(
            f"this is Python {shown}, and tools/data_pipeline/pyproject.toml "
            f"declares requires-python {pins.requires!r}."
        )
    for name, want, spelled in (
        ("numpy", pins.numpy, f"numpy=={pins.numpy}"),
        ("openmc", pins.openmc, f"openmc v{pins.openmc} (a git tag)"),
        ("endf", pins.endf, f"endf=={pins.endf}"),
    ):
        complaint = _version_complaint(name, installed.get(name), want, spelled)
        if complaint is not None:
            complaints.append(complaint)
    if installed.get("pytest") is None:
        complaints.append("pytest is not installed.")
    if complaints:
        complaints.append(remedy(system, pins))
    return complaints


def child_env(environ: dict[str, str]) -> dict[str, str]:
    """The environment pytest runs in: the tree importable, the log UTF-8.

    PYTHONPATH, not an install: a gate script has no business installing into
    the interpreter it was handed, and it tests the TREE even when an older
    copy of the package is installed (P3-O5).

    PYTHONIOENCODING IS FOR THE LOG, NOT THE DATA. Python writing to a pipe on
    Windows uses the ANSI code page and raises on a character cp1252 lacks,
    which would turn a failure message into an INTERNALERROR at the moment the
    message is needed. Every non-ASCII literal the suite prints today ("—",
    "…") is cp1252-encodable, so this is insurance. It is NOT `PYTHONUTF8`,
    which would change how files are READ and so mask the defect
    test_text_encoding.py exists to catch (P3-D3).

    AN INHERITED `PYTHONUTF8` IS REMOVED, for the same reason. A Windows
    developer who exports it globally would otherwise run the whole suite in
    UTF-8 mode and see green on exactly the locale-dependent read the Windows
    arm exists to find; setting it and inheriting it mask the defect alike.
    """
    env = dict(environ)
    env.pop("PYTHONUTF8", None)
    existing = env.get("PYTHONPATH")
    env["PYTHONPATH"] = (
        str(PIPELINE_DIR) if not existing else str(PIPELINE_DIR) + os.pathsep + existing
    )
    env["PYTHONIOENCODING"] = "utf-8"
    return env


def _installed(name: str) -> str | None:
    try:
        return importlib.metadata.version(name)
    except importlib.metadata.PackageNotFoundError:
        return None


def main(argv: list[str]) -> int:
    pins = declared(PYPROJECT.read_text(encoding="utf-8"))
    installed = {
        name: _installed(name) for name in ("numpy", "pytest", "openmc", "endf")
    }
    complaints = environment_complaints(
        tuple(sys.version_info[:3]), installed, pins, platform.system()
    )
    if complaints:
        print(
            f"run_suite.py: pipeline refuses the interpreter {sys.executable}:",
            file=sys.stderr,
        )
        for complaint in complaints:
            print(f"  {complaint}", file=sys.stderr)
        return 1
    print(
        f"pipeline: {sys.executable} (Python {platform.python_version()}, "
        f"{platform.machine()}, numpy {installed['numpy']}, "
        f"openmc {installed['openmc']}, endf {installed['endf']})",
        flush=True,
    )
    # subprocess and its return code, NOT os.exec*: on Windows the C runtime's
    # exec starts a new process and ends this one, so cmd would receive an exit
    # status before pytest had run.
    cmd = [sys.executable, "-m", "pytest", "tools/data_pipeline/tests", *argv]
    return subprocess.run(
        cmd, cwd=REPO_ROOT, env=child_env(dict(os.environ))
    ).returncode


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
