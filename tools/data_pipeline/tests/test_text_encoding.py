"""Text I/O names its encoding, so no result depends on the host's locale.

WHY (Phase 10 P3-D3). A text read or write with no `encoding=` uses the
LOCALE's codec: UTF-8 on Linux and macOS, cp1252 on a stock en-GB/en-US
Windows host. The committed header's "—" is three UTF-8 bytes that cp1252
decodes without complaint into three wrong characters, so on Windows
`test_emit_header` reported the header STALE and told the reader to regenerate
it - a platform difference presented as a data defect, which is Phase 10 P1's
trap exactly - and `emit-header` itself would have written that dash as the
single byte 0x97 into a header the C++ build compiles. `docs/data_format.md`
section 6 already says the manifests are UTF-8; the code honoured that only by
accident of locale.

So every text READ names `encoding=`, every text WRITE also names `newline=`
(generated artefacts are LF on every platform, or an autocrlf=false Windows
checkout sees a whole-file diff), and a `subprocess` call in text mode names
its encoding.

WHY A STATIC SCAN (P3-D4). No runtime check sees this on Linux or macOS - both
have UTF-8 locales - so after P3 the only runners that could catch the next
unencoded read are the Windows ones. ruff's PLW1514 is preview-only under the
pinned 0.16.1, and `-W error::EncodingWarning` fires inside numpy and blames
`pathlib.py` rather than the caller on 3.11. This scan fires on every platform
on every ordinary `pytest`, on `test_canonical_arithmetic.py`'s model, and it
is a SEPARATE file from that one because the two rules change for different
reasons: the binary contract's arithmetic, and the host's text defaults.

WHAT IS FLAGGED, with file:line:

  * builtin `open(` and any `.open(` in TEXT mode without `encoding=`. A call
    is binary only when its mode is a string LITERAL containing "b" - given
    as `mode=`, or positionally where the mode sits: second for builtin
    `open(file, mode)`, first for `Path.open(mode)`, which is the `.open(`
    this package means. A mode the scan cannot read (a variable, an f-string,
    another library's signature) is treated as text: a false positive costs
    one exemption, a false negative costs the rule;
  * the same in a literal WRITE mode ("w", "a", "x" or "+") without `newline=`;
  * `.read_text(` without `encoding=`, `.write_text(` without `encoding=` or
    without `newline=`;
  * any call with `text=True` or `universal_newlines=True` without `encoding=`
    (the subprocess family, however it was imported).

`encoding=None` and `encoding="locale"` name the locale, not an encoding, and
count as absent. So, on a WRITE, does `newline=None`: it is the default that
translates "\n" to `os.linesep`, i.e. CRLF on Windows - the one value the
newline rule exists to exclude. (On a read, `newline=None` is universal
newlines and harmless, and a read needs no `newline=` at all.)

A call that is flagged but genuinely is not text I/O goes in `EXEMPT`, keyed by
its exact source text with the reason; an exemption that no longer matches
anything is itself a failure, so the table cannot rot. Scope is every `.py`
under `data_pipeline/` AND `tests/` - the failure P3-D3 reproduced was in a
TEST. Reading its own source, this file reads its case strings as data, so they
flag nothing.
"""

from __future__ import annotations

import ast
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[1]
SCANNED_DIRS = ("data_pipeline", "tests")

# (path relative to tools/data_pipeline, exact source text) -> why it may stay.
EXEMPT = {
    (
        "data_pipeline/cli.py",
        'tarfile.open(fileobj=fileobj, mode="r|xz", bufsize=_TAR_READ)',
    ): "an archive handle: tarfile has no text mode, and its `mode=` is an "
    "archive mode, which the scan's `.open(` rule reads as a file mode",
    (
        "tests/test_neutron_extract.py",
        'tarfile.open(fileobj=buf, mode="w:xz")',
    ): "an archive handle, as above: builds the test's in-memory .tar.xz",
}

_WRITE_MODE_CHARS = set("wax+")


def _keyword(call: ast.Call, name: str) -> ast.expr | None:
    for kw in call.keywords:
        if kw.arg == name:
            return kw.value
    return None


def _names_encoding(call: ast.Call) -> bool:
    value = _keyword(call, "encoding")
    if value is None:
        return False
    if isinstance(value, ast.Constant) and value.value in (None, "locale"):
        return False
    return True


def _names_newline(call: ast.Call) -> bool:
    """A write's `newline=`; None is os.linesep, which is what it must not be."""
    value = _keyword(call, "newline")
    if value is None:
        return False
    return not (isinstance(value, ast.Constant) and value.value is None)


def _is_true(value: ast.expr | None) -> bool:
    return isinstance(value, ast.Constant) and value.value is True


def _literal_mode(call: ast.Call, position: int) -> str | None:
    """The mode if it is a string literal, else None (unreadable)."""
    mode = _keyword(call, "mode")
    if mode is None and len(call.args) > position:
        mode = call.args[position]
    if mode is None:
        return "r"  # the default is text read
    if isinstance(mode, ast.Constant) and isinstance(mode.value, str):
        return mode.value
    return None


def _check(call: ast.Call) -> str | None:
    """Why `call` breaks the rule, or None."""
    f = call.func
    if (isinstance(f, ast.Name) and f.id == "open") or (
        isinstance(f, ast.Attribute) and f.attr == "open"
    ):
        mode = _literal_mode(call, 1 if isinstance(f, ast.Name) else 0)
        if mode is not None and "b" in mode:
            return None
        if not _names_encoding(call):
            return "a text-mode open() without encoding="
        writes = mode is not None and bool(_WRITE_MODE_CHARS & set(mode))
        if writes and not _names_newline(call):
            return "a text-mode write open() without newline="
        return None
    if isinstance(f, ast.Attribute) and f.attr == "read_text":
        if not _names_encoding(call):
            return ".read_text() without encoding="
        return None
    if isinstance(f, ast.Attribute) and f.attr == "write_text":
        if not _names_encoding(call):
            return ".write_text() without encoding="
        if not _names_newline(call):
            return ".write_text() without newline="
        return None
    text_mode = _is_true(_keyword(call, "text")) or _is_true(
        _keyword(call, "universal_newlines")
    )
    if text_mode and not _names_encoding(call):
        return "a text-mode subprocess call without encoding="
    return None


def scan(source: str, filename: str) -> list[tuple[int, str, str]]:
    """(line, source text, why) for every locale-dependent text I/O call."""
    tree = ast.parse(source, filename=filename)
    found = []
    for node in ast.walk(tree):
        if isinstance(node, ast.Call):
            why = _check(node)
            if why is not None:
                text = ast.get_source_segment(source, node) or "<unavailable>"
                found.append((node.lineno, text, why))
    return sorted(found)


def _scanned_files() -> list[Path]:
    return sorted(p for d in SCANNED_DIRS for p in (ROOT / d).rglob("*.py"))


# --- the real scan ------------------------------------------------------------


def test_text_io_names_its_encoding():
    offenders, used = [], set()
    for path in _scanned_files():
        rel = path.relative_to(ROOT).as_posix()
        for line, text, why in scan(path.read_text(encoding="utf-8"), rel):
            if (rel, text) in EXEMPT:
                used.add((rel, text))
                continue
            offenders.append(f"{rel}:{line}: {why}: {text}")
    assert not offenders, (
        "text I/O that depends on the host's locale - name "
        '`encoding="utf-8"` (and `newline="\\n"` on a write); see '
        "plan.txt P3-D3:\n  " + "\n  ".join(offenders)
    )
    stale = sorted(set(EXEMPT) - used)
    assert not stale, f"exemptions that no longer match anything: {stale}"


def test_the_scan_covers_the_text_io():
    """Not vacuous: the files that held P3-D3's sites are among those scanned."""
    scanned = {p.relative_to(ROOT).as_posix() for p in _scanned_files()}
    package = {
        "manifest.py",
        "emit_header.py",
        "validate_estar.py",
        "validate_neutron.py",
        "validate_xcom.py",
        "cli.py",
    }
    tests = {
        "conftest.py",
        "ulp.py",
        "run_suite.py",
        "test_committed_binaries.py",
        "test_committed_neutron.py",
        "test_determinism.py",
        "test_emit_header.py",
        "test_estar_validation.py",
        "test_neutron_roundtrip.py",
        "test_openmc_isolation.py",
        "test_xcom_validation.py",
    }
    expected = {f"data_pipeline/{n}" for n in package} | {f"tests/{n}" for n in tests}
    assert expected <= scanned, sorted(expected - scanned)


# --- the scan itself, both ways -----------------------------------------------

FLAGGED = [
    "s = path.read_text()",
    "s = Path(p).read_text(errors='strict')",
    "s = path.read_text(encoding=None)",
    "s = path.read_text(encoding='locale')",
    "path.write_text(s)",
    "path.write_text(s, newline='\\n')",
    "path.write_text(s, encoding='utf-8')",
    "path.write_text(s, encoding='utf-8', newline=None)",
    "with open(p) as f:\n    pass",
    "with open(p, 'r') as f:\n    pass",
    "with open(p, mode='w') as f:\n    pass",
    "with open(p, 'w', encoding='utf-8') as f:\n    pass",
    "with open(p, 'a+', encoding='utf-8') as f:\n    pass",
    "with open(p, 'w', encoding='utf-8', newline=None) as f:\n    pass",
    "with open(p, mode) as f:\n    pass",
    "with open(p, f'{m}b') as f:\n    pass",
    "with path.open() as f:\n    pass",
    "with path.open('w') as f:\n    pass",
    "with tarfile.open(p, 'r:xz') as tf:\n    pass",
    "import subprocess\nsubprocess.run(cmd, capture_output=True, text=True)",
    "import subprocess\nsubprocess.check_output(cmd, universal_newlines=True)",
    "from subprocess import run as r\nr(cmd, text=True)",
]

CLEAN = [
    "s = path.read_text(encoding='utf-8')",
    "s = path.read_text(encoding=codec)",
    "path.write_text(s, encoding='utf-8', newline='\\n')",
    "b = path.read_bytes()\npath.write_bytes(b)",
    "with open(p, 'rb') as f:\n    pass",
    "with open(p, 'wb') as f:\n    pass",
    "with open(p, mode='rb') as f:\n    pass",
    "with open(p, encoding='utf-8') as f:\n    pass",
    "with open(p, encoding='utf-8', newline=None) as f:\n    pass",
    "with open(p, 'w', encoding='utf-8', newline='\\n') as f:\n    pass",
    "with open(p, mode, encoding='utf-8') as f:\n    pass",
    "with path.open('rb') as f:\n    pass",
    "with path.open(encoding='utf-8') as f:\n    pass",
    "import subprocess\nsubprocess.run(cmd, capture_output=True)",
    "import subprocess\nsubprocess.run(cmd, text=True, encoding='utf-8')",
    "import subprocess\nsubprocess.run(cmd, text=False)",
    "s = b.decode('utf-8')",
]


@pytest.mark.parametrize("source", FLAGGED)
def test_scan_flags(source):
    assert scan(source, "<case>"), source


@pytest.mark.parametrize("source", CLEAN)
def test_scan_passes(source):
    assert scan(source, "<case>") == [], source


def test_scan_reports_the_line_and_the_text():
    source = "import json\n\n\ndef f(p):\n    return json.loads(p.read_text())\n"
    assert scan(source, "<case>") == [
        (5, "p.read_text()", ".read_text() without encoding=")
    ]


def test_exemptions_are_keyed_to_real_files():
    missing = sorted(rel for rel, _ in EXEMPT if not (ROOT / rel).exists())
    assert not missing, f"EXEMPT names absent files: {missing}"
