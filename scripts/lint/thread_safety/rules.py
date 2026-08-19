"""thread_safety_rules.txt: the allowlist and the declared blind spots.

ONE REASON TO CHANGE: the FILE FORMAT. What an entry means to the verdict is
`report`'s business; what a line is allowed to look like is this file's.

Every refusal here carries its own code, because "the rules file is wrong" is
not one failure - a missing field, an unknown section, a line range that is not
a range and a file that will not decode as text are four different mistakes
with four different fixes, and a reader who is told which one it is does not
have to re-read the format.
"""

from __future__ import annotations

from dataclasses import dataclass
from pathlib import Path

from .result import die


@dataclass
class Rules:
    """The declared exceptions, as read from thread_safety_rules.txt."""

    # (path, identifier) -> reason
    allowlist: dict[tuple[str, str], str]
    # (path, first, last) -> reason
    unscanned: dict[tuple[str, int, int], str]


def read_text(path: Path) -> str:
    """The file's text, or refuse - THE READ ITSELF IS A WAY TO FAIL.

    A rules file with a stray byte in a reason is not valid UTF-8, and
    `Path.read_text` raises UnicodeDecodeError for it. Uncaught, that ended the
    process on a Python traceback with the FINDINGS exit code, for what is a
    broken rules file - the exact fault this package's own docstring swears off
    ("exit 2 whenever the CHECKER could not run"), surviving in the one place
    nothing drove. Worse under `--format json`: the traceback goes to stderr and
    stdout stays empty, so the one consumer that cannot go looking for prose
    gets nothing at all, under an exit code that blames the engine.

    A CODE OF ITS OWN RATHER THAN `rules-missing`, because a file that is absent
    and a file that will not decode are two mistakes with two fixes. The same
    `except` covers an unreadable file (an OSError), which is a route this
    project will not gate a test on - it needs either a process that is not root
    or a named system path, and the conventions forbid the second - so that arm
    ships covered here and tested through its twin.
    """
    try:
        return path.read_text(encoding="utf-8")
    except (UnicodeDecodeError, OSError) as unreadable:
        die(
            "rules-unreadable",
            f"check_thread_safety.py: {path} could not be read as UTF-8 text: "
            f"{unreadable}\n"
            "  The rules file is the checker's own declarations, so this is the "
            "CHECKER failing to start (exit 2) and not a finding about the "
            "engine. Fix the byte, or restore the file.",
        )
    return ""  # unreachable: die() raises. Written so the type is honest.


def read_rules(path: Path) -> Rules:
    """Parse the file, or refuse. NO FILESYSTEM BEYOND THE READ, so a test can
    write four lines to a temp file and ask about them in a function call."""
    allowlist: dict[tuple[str, str], str] = {}
    unscanned: dict[tuple[str, int, int], str] = {}
    section = None

    def refuse(lineno: int, code: str, why: str) -> None:
        die(code, f"{path}:{lineno}: {why}")

    for lineno, raw in enumerate(read_text(path).splitlines(), 1):
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        if line.startswith("[") and line.endswith("]"):
            section = line[1:-1]
            if section not in ("allowlist", "unscanned"):
                refuse(lineno, "rules-unknown-section", f"unknown section [{section}]")
            continue
        if section is None:
            refuse(lineno, "rules-orphan-entry", "an entry before any [section] header")
        fields = line.split("|")
        if len(fields) != 3:
            refuse(
                lineno,
                "rules-field-count",
                f"want three |-separated fields, got {len(fields)}: {line}",
            )
        first, second, reason = (f.strip() for f in fields)
        if not first or not second or not reason:
            refuse(lineno, "rules-empty-field", f"an empty field: {line}")
        if section == "allowlist":
            key = (first, second)
            if key in allowlist:
                refuse(
                    lineno,
                    "rules-duplicate",
                    f"duplicate allowlist entry for {first} :: {second}",
                )
            allowlist[key] = reason
        else:
            if "-" not in second:
                refuse(
                    lineno,
                    "rules-line-range",
                    f"want <first>-<last> line numbers, got `{second}`",
                )
            lo, _, hi = second.partition("-")
            try:
                span = (first, int(lo), int(hi))
            except ValueError:
                refuse(
                    lineno,
                    "rules-line-range",
                    f"line numbers are not numbers: `{second}`",
                )
            if span in unscanned:
                refuse(
                    lineno,
                    "rules-duplicate",
                    f"duplicate unscanned entry for {first} {second}",
                )
            unscanned[span] = reason

    if not allowlist and not unscanned:
        die("rules-empty", f"{path}: no entries at all - is this the right rules file?")
    return Rules(allowlist=allowlist, unscanned=unscanned)
