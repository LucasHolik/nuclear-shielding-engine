"""The vocabulary the other five modules speak: codes, entries, refusals.

NOT A SEAM, AND SAID SO. Every module below imports this one and nothing here
imports any of them; it holds no policy and no behaviour beyond the shape of an
answer. It is a separate file because putting it inside `classify` or `report`
would make the other four depend on that module for a reason unrelated to what
that module owns.

THE CODES ARE THE INTERFACE. Everything else the checker says is prose, and
this project rewords prose until it is right - so the tests read codes, the
renderer owns the English, and a better sentence is never a broken test. A code
is added when a refusal is, and never reused for a second meaning.
"""

from __future__ import annotations

from dataclasses import dataclass, field


# EXIT 2 IS "THE CHECKER COULD NOT RUN", exit 1 is "the tree has findings", and
# keeping them apart is what lets a caller tell a red engine from a broken
# check. A missing libclang, a missing scan root and a malformed rules file are
# all the second kind, and none of them may ever be mistaken for a clean scan.
#
# RAISED RATHER THAN PRINTED, so that ONE place decides how a refusal is
# rendered - the command, which is the only thing that knows whether the caller
# asked for text or for JSON. A refusal that printed to stderr on its own would
# be invisible to `--format json`, which is the one consumer that cannot go
# looking for prose.
class Refusal(Exception):
    """The checker cannot run. Carries the code and the sentence to print."""

    def __init__(self, code: str, message: str) -> None:
        super().__init__(message)
        self.code = code
        self.message = message


def die(code: str, message: str) -> None:
    raise Refusal(code, message)


# ---------------------------------------------------------------------------
# THE CODES, grouped the way the exit status groups them: what the TREE did
# (exit 1) and what stopped the CHECKER (exit 2).
# ---------------------------------------------------------------------------
# What a declaration is, when it is not simply fine. `classify.verdict()`
# returns one of these or None, and that function is the whole classifier: one
# cursor in, one code out.
DECLARATION_CODES = (
    "shared-mutable",
    "thread-local",
    "function-local-static",
    "function-local-static-const",
    "mutable-member",
    "unclassifiable-decl",
    "unclassifiable-scope",
    "anonymous-union-member",
)
# What the rules file says about what was found (exit 1, like the above).
RULES_VERDICT_CODES = (
    "mutable-not-allowlistable",
    "allowlist-unused",
    "allowlist-ambiguous",
    "undeclared-skip",
    "stale-skip",
)
# The checker could not see the tree (exit 2), found while scanning it.
SCAN_ERROR_CODES = (
    "parse-error",
    "foreign-include",
    "unnamable-source",
    "uncovered-source",
    "checker-crash",
)
# The checker could not start (exit 2), refused before or around the scan.
REFUSAL_CODES = (
    "libclang-missing",
    "libclang-incomplete",
    "libclang-unreadable-version",
    "libclang-too-old",
    "clang-not-found",
    "resource-dir-failed",
    "resource-dir-empty",
    "resource-dir-missing",
    "missing-scan-root",
    "directory-symlink",
    "source-floor",
    "rules-missing",
    "rules-unreadable",
    "rules-unknown-section",
    "rules-orphan-entry",
    "rules-field-count",
    "rules-empty-field",
    "rules-line-range",
    "rules-duplicate",
    "rules-empty",
)
CODES = frozenset(
    DECLARATION_CODES + RULES_VERDICT_CODES + SCAN_ERROR_CODES + REFUSAL_CODES
)


@dataclass(frozen=True, order=True)
class Entry:
    """One thing the checker has to say, in the form a test reads it.

    `code` is the interface. `path`/`line`/`column`/`name` locate it. `last` is
    the far end of a line RANGE (a skipped region) and 0 otherwise, `lines`
    every line one allowlist entry excused, and `detail` the single varying
    scrap a message needs (a compiler diagnostic, a traceback, an include
    name). The English is not here at all: it is rendered from the code, which
    is what lets it be reworded without breaking anything.
    """

    code: str
    path: str = ""
    line: int = 0
    column: int = 0
    last: int = 0
    name: str = ""
    detail: str = ""
    lines: tuple[int, ...] = ()


@dataclass(frozen=True, order=True)
class Finding:
    """One declaration that needs an answer, ordered so a report is stable."""

    path: str
    line: int
    column: int
    name: str
    code: str


@dataclass(frozen=True, order=True)
class SkippedRegion:
    path: str
    first: int
    last: int


@dataclass
class Result:
    """What one run of the checker concluded. The report is drawn from this.

    `status` is "clean", "findings" or "error", and the exit code follows from
    it - so a caller that reads the object never has to parse a sentence to
    learn what happened.
    """

    status: str
    entries: list[Entry] = field(default_factory=list)
    sources: int = 0
    units: int = 0
    standalone: int = 0
    clang_version: str = ""
    clang_major: int = 0
    resource_dir: str = ""

    @property
    def exit_code(self) -> int:
        return {"clean": 0, "findings": 1, "error": 2}[self.status]
