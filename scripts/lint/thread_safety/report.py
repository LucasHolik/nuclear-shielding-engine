"""The findings against the rules, and every sentence the checker says.

TWO JOBS, ONE REASON TO CHANGE: what the reader is told. `judge` decides which
findings survive the rules file - an allowlisted object with a written reason
does not reach the report, an entry that excuses two objects does - and the
renderers turn the result into either English or JSON.

NOTHING ASSERTS AGAINST THE ENGLISH IN THIS FILE. That is the whole reason the
codes exist: this project rewords prose until it is right, and a test that
matched the words could not tell a better sentence from a broken check. The
tests read `Entry.code`; this file is free to say it better tomorrow.
"""

from __future__ import annotations

import json
import sys

from .environment import resource_dir_major
from .result import Entry, Finding, Result, SkippedRegion
from .rules import Rules
from .scan import CXX_STANDARD, SCAN_ROOTS


def judge(
    findings: list[Finding], skipped: set[SkippedRegion], rules: Rules
) -> list[Entry]:
    """The findings, against the rules file. The order here is the report's.

    No clang in it at all: a list of findings, a set of regions and the rules,
    in; the entries a reader will see, out.
    """
    entries: list[Entry] = []

    # 1. The declarations themselves, against the allowlist.
    used: set[tuple[str, str]] = set()
    # Every object each entry excused, so an entry that turns out to excuse more
    # than one of them can say which - see the ambiguity check below.
    excused: dict[tuple[str, str], list[int]] = {}
    seen: set[tuple[str, int, int, str]] = set()
    for finding in sorted(set(findings)):
        key = (finding.path, finding.line, finding.column, finding.name)
        if key in seen:
            continue  # one header, many translation units
        seen.add(key)
        entry = (finding.path, finding.name)
        if finding.code == "mutable-member":
            # A `mutable` member is refused outright. If somebody tried to
            # allowlist one anyway, SAY THAT: marking the entry used is what
            # stops it also being reported as matching nothing in the tree,
            # which was false and sent the reader to delete the wrong thing.
            #
            # ASKED OF THE CODE, not of the message. This was a substring test
            # against the rendered English until the codes existed, which meant
            # rewording one sentence could silently turn the check off.
            if entry in rules.allowlist:
                used.add(entry)
                entries.append(
                    Entry(
                        code="mutable-not-allowlistable",
                        path=finding.path,
                        name=finding.name,
                    )
                )
        elif entry in rules.allowlist:
            used.add(entry)
            excused.setdefault(entry, []).append(finding.line)
            continue
        entries.append(
            Entry(
                code=finding.code,
                path=finding.path,
                line=finding.line,
                column=finding.column,
                name=finding.name,
            )
        )

    # 2. Allowlist entries that no longer match anything.
    for path, name in sorted(set(rules.allowlist) - used):
        entries.append(Entry(code="allowlist-unused", path=path, name=name))

    # 2b. AN ENTRY NAMES A FILE AND AN IDENTIFIER, which is not always one
    # object: two functions in one file may each hold a `static` called
    # `cache`, and a single entry then excused BOTH while its reason described
    # at most one - the second object silently inherited an excuse nobody wrote
    # for it. There is no right guess between them, so the ambiguity is refused.
    for (path, name), lines in sorted(excused.items()):
        if len(lines) > 1:
            entries.append(
                Entry(
                    code="allowlist-ambiguous",
                    path=path,
                    name=name,
                    lines=tuple(sorted(lines)),
                )
            )

    # 3. Regions the preprocessor skipped, against their declarations.
    declared = set(rules.unscanned)
    actual = {(r.path, r.first, r.last) for r in skipped}
    for path, first, last in sorted(actual - declared):
        entries.append(Entry(code="undeclared-skip", path=path, line=first, last=last))
    for path, first, last in sorted(declared - actual):
        entries.append(Entry(code="stale-skip", path=path, line=first, last=last))
    return entries


# ---------------------------------------------------------------------------
# The prose.
# ---------------------------------------------------------------------------
SHARED_OBJECT_ADVICE = (
    "One object shared by every worker thread. If it is per-thread "
    "scratch, make it `static thread_local`; if it is a table, make it "
    "`constexpr` or `const`; if it is neither, it does not belong in a "
    "shared engine."
)
MAGIC_STATIC_ADVICE = (
    "Initialised on FIRST CALL - under threads, by whichever worker gets "
    "there first - so its safety rests on the C++11 magic-static "
    "guarantee, which is worth naming per object. If it is per-thread "
    "scratch, make it `static thread_local`; if it is a constant, make it "
    "`constexpr`; otherwise allowlist it with the reason it is safe."
)
# code -> (what the construct IS, what to do about it). The first half is the
# phrase a reader scans for; the second is the advice.
DECLARATION_PROSE: dict[str, tuple[str, str]] = {
    "shared-mutable": (
        "shared object with no const/constexpr/thread_local",
        SHARED_OBJECT_ADVICE,
    ),
    "thread-local": (
        "thread_local object",
        "Safe by construction - one per thread - but every one of them is "
        "named in the rules file so the count is known and the reason is "
        "written down.",
    ),
    "function-local-static": ("function-local static", MAGIC_STATIC_ADVICE),
    "function-local-static-const": (
        "function-local static const object",
        MAGIC_STATIC_ADVICE,
    ),
    "mutable-member": (
        "`mutable` member",
        "A const method can write it, and every transport call is a "
        "const method on a SHARED object. Make it thread_local, hoist "
        "it to bind time, or give the worker its own copy (G2-D4's "
        "ChunkPartial is the pattern). This one is not allowlistable.",
    ),
    "unclassifiable-decl": (
        "a declaration this checker cannot classify",
        "libclang exposes no model for it - a variable template and a "
        "structured binding are the two shapes that land here - so the "
        "checker cannot ask whether the object is const, and it is at a "
        "scope every worker shares. Give it a shape that can be read (a "
        "plain `constexpr` object, or `static thread_local` scratch), or "
        "allowlist it with the reason it is safe.",
    ),
    "unclassifiable-scope": (
        "a variable whose scope this checker could not classify",
        "It is neither at namespace scope, nor a class static, nor a "
        "function local, and a checker that shrugged here would be "
        "reporting clean for a construct it did not understand.",
    ),
    "anonymous-union-member": (
        "a member of an anonymous union the checker cannot place",
        "An anonymous union injects its members into the enclosing scope, "
        "so this name is a variable and not a member - but the `static` "
        "that would tell a per-call one from a shared one sits on the "
        "UNION, and libclang reports no storage class for the field. Give "
        "the union a name, or declare a plain variable, so the question "
        "can be asked at all.",
    ),
}


def render_entry(entry: Entry) -> str:
    """One entry as one line of the human report."""
    if entry.code in DECLARATION_PROSE:
        kind, advice = DECLARATION_PROSE[entry.code]
        return f"{entry.path}:{entry.line}: {kind} `{entry.name}` -- {advice}"
    if entry.code == "mutable-not-allowlistable":
        return (
            f"{entry.path} :: {entry.name}: a `mutable` member "
            "cannot be allowlisted - the entry does not excuse it. "
            "Remove the entry and fix the member."
        )
    if entry.code == "allowlist-unused":
        return (
            f"{entry.path} :: {entry.name}: allowlist entry matches nothing in "
            "the tree. It was renamed, moved or removed. Delete the entry along "
            "with the construct, or update it - an allowlist nobody prunes stops "
            "describing the code it excuses."
        )
    if entry.code == "allowlist-ambiguous":
        where = ", ".join(f"line {number}" for number in entry.lines)
        return (
            f"{entry.path} :: {entry.name}: this allowlist entry matches "
            f"{len(entry.lines)} different objects ({where}), so its reason "
            "describes at most one of them and the rest are excused by "
            "accident. Give them distinct names, or split them across "
            "files, so each entry answers for one object."
        )
    if entry.code == "undeclared-skip":
        return (
            f"{entry.path}:{entry.line}-{entry.last}: this region was skipped by "
            "the preprocessor, so no AST covers it and nothing in it was checked. "
            "Declare it under [unscanned] in the rules file, with what is "
            "inside it and who has read it - or make it compile on this host. "
            "BUT CHECK WHICH OF TWO THINGS THIS IS FIRST: if the region is the "
            "whole body of a header, the cause is a RE-INCLUSION, not an "
            "inactive `#if`. An include guard that is not the first thing in "
            "the file defeats clang's multiple-include optimisation, so the "
            "second `#include` of that header in one unit is reported here "
            "even though the first was compiled and scanned. Move the guard to "
            "the top of the file, or use `#pragma once` as the rest of the "
            "engine does, rather than declaring a blind spot that is not one."
        )
    if entry.code == "stale-skip":
        return (
            f"{entry.path}:{entry.line}-{entry.last}: [unscanned] entry matches "
            "no skipped region. The `#if` moved, changed shape or went away; a "
            "declared blind spot that is not where it says it is describes "
            "nothing."
        )
    if entry.code == "parse-error":
        return entry.detail
    if entry.code == "foreign-include":
        if entry.detail == "outside-roots":
            return (
                f"{entry.path} includes {entry.name}, a repository file OUTSIDE "
                f"the scan roots ({', '.join(SCAN_ROOTS)}). It is compiled into "
                "the engine, so its declarations are shared by every worker, but "
                "nothing outside the roots is scanned - move it under them, or "
                "extend SCAN_ROOTS in check_thread_safety.py, so it is checked "
                "rather than pruned."
            )
        return (
            f"{entry.path} includes {entry.name}, which sits under a scan root "
            "but resolves outside the repository (a directory symlink?), so the "
            "checker cannot name it and will not pretend to have scanned it."
        )
    if entry.code == "unnamable-source":
        return (
            f"{entry.path}: this file is under a scan root but resolves outside "
            "the scan roots (a symlink?), so the checker cannot name it and "
            "will not pretend to have scanned it."
        )
    if entry.code == "uncovered-source":
        return (
            f"{entry.path}: no translation unit covered this file and it does "
            "not compile on its own, so nothing in it was scanned."
        )
    if entry.code == "checker-crash":
        return (
            f"{entry.path}: the CHECKER failed on this file, which is a bug in "
            "check_thread_safety.py and not a finding about the engine:\n"
            + entry.detail
        )
    # An entry with no rendering is a code somebody added without teaching this
    # function about it, and printing its repr is better than printing nothing.
    return f"{entry.code}: {entry}"  # pragma: no cover


def reach_line(result: Result) -> str:
    """How the tree was covered, said in the verdict either way.

    `units` is the .cpp files, `standalone` the headers no unit included, which
    are parsed on their own. A number that drifts upward is a header nothing
    uses.
    """
    reach = f"{result.sources} engine sources ({result.units} translation units"
    return reach + (
        f", {result.standalone} parsed standalone)" if result.standalone else ")"
    )


def render_text(result: Result, out=None, err=None) -> None:
    """The human report. Both streams, exactly as a reader expects to find them."""
    out = sys.stdout if out is None else out
    err = sys.stderr if err is None else err

    if result.status == "error":
        # IT READS TO STDERR, and the heading says whose fault it is: this is
        # exit 2, `the checker could not run`, rather than exit 1, which would
        # blame the engine.
        print(
            "check_thread_safety.py: the checker could not scan the whole tree.",
            file=err,
        )
        print(
            "  A partial AST is indistinguishable from a clean one, so this is "
            "a failure and not a warning - and it is exit 2, `the checker "
            "could not run`, rather than exit 1, which would blame the "
            "engine.\n",
            file=err,
        )
        # Capped, because forty copies of one broken include tell a reader
        # nothing the first one did not. The RESULT carries them all; this is
        # the rendering's choice, and `--format json` does not make it.
        for line in sorted({render_entry(entry) for entry in result.entries})[:40]:
            print(f"  {line}", file=err)
        headers_major = resource_dir_major(result.resource_dir)
        if headers_major and result.clang_major and headers_major != result.clang_major:
            print(
                f"\n  LIKELY CAUSE: libclang is {result.clang_major} and the "
                f"builtin headers in {result.resource_dir} belong to clang "
                f"{headers_major}. The library comes from the pinned wheel and "
                "the headers from the host's clang, so install a matching one, "
                "set CLANG=<path> to it, or point NSE_CLANG_RESOURCE_DIR at its "
                "resource directory.",
                file=err,
            )
        print(
            "\n  AND NOTE WHAT THIS PARSES WITH: `-x c++ -std=" + CXX_STANDARD + " "
            "-I engine/include -I engine/src` and nothing else - none of the "
            "build's definitions, generated headers or third-party include "
            "paths. A tree that builds under CMake can still fail here, and "
            "when it does the fault is in this checker's environment.",
            file=err,
        )
        return

    if result.status == "findings":
        print(
            "the engine grew shared mutable state (plan.txt D16 / "
            "plan_finished.txt G2-D1) - "
            f"{len(result.entries)} finding(s):\n",
            file=out,
        )
        for entry in result.entries:
            print(f"  {render_entry(entry)}", file=out)
        print(f"\nScanned {reach_line(result)} with {result.clang_version}.", file=out)
        return

    print(
        f"thread-safety check: {reach_line(result)}, no mutable members and no "
        f"un-allowlisted shared state. [{result.clang_version}]",
        file=out,
    )


def as_dict(result: Result) -> dict:
    """The same object, in the shape `--format json` prints.

    Every entry carries its rendered `message` as well as its code, because a
    consumer wants something to show a human - but the message is prose and the
    code is the interface, which is why the tests read one and not the other.
    """
    return {
        "format": 1,
        "status": result.status,
        "exit": result.exit_code,
        "scan": {
            "sources": result.sources,
            "units": result.units,
            "standalone": result.standalone,
            "clang_version": result.clang_version,
            "clang_major": result.clang_major,
            "resource_dir": result.resource_dir,
        },
        "entries": [
            {
                "code": entry.code,
                "path": entry.path,
                "line": entry.line,
                "column": entry.column,
                "last": entry.last,
                "name": entry.name,
                "lines": list(entry.lines),
                "detail": entry.detail,
                "message": render_entry(entry),
            }
            for entry in result.entries
        ],
    }


def render_json(result: Result, out=None) -> None:
    """To STDOUT even for a refusal - the one consumer that cannot read prose."""
    print(
        json.dumps(as_dict(result), indent=2, sort_keys=False),
        file=sys.stdout if out is None else out,
    )


def render(result: Result, form: str) -> int:
    if form == "json":
        render_json(result)
    else:
        render_text(result)
    return result.exit_code
