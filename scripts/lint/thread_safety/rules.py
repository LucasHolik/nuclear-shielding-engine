"""thread_safety_rules.txt: the allowlist and the declared blind spots.

ONE REASON TO CHANGE: the FILE FORMAT. What an entry means to the verdict is
`report`'s business; what a line is allowed to look like is this file's.

Every refusal here carries its own code, because "the rules file is wrong" is
not one failure - a missing field, an unknown section and a line range that is
not a range are three different mistakes with three different fixes, and a
reader who is told which one it is does not have to re-read the format.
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


def read_rules(path: Path) -> Rules:
    """Parse the file, or refuse. NO FILESYSTEM BEYOND THE READ, so a test can
    write four lines to a temp file and ask about them in a function call."""
    allowlist: dict[tuple[str, str], str] = {}
    unscanned: dict[tuple[str, int, int], str] = {}
    section = None

    def refuse(lineno: int, code: str, why: str) -> None:
        die(code, f"{path}:{lineno}: {why}")

    for lineno, raw in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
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
