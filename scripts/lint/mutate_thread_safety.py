#!/usr/bin/env python3
"""mutate_thread_safety.py - disable one guard at a time and see who notices.

WHY THIS EXISTS, AND WHY IT IS NOT A CI JOB. Every review pass over the
thread-safety checker (G2b-C0a, C0b, C0d, C0e) has leaned on the same
discipline: turn one guard off, run the drivers, confirm exactly the right one
goes red. It is the only instrument that answers "which lines RUN without being
CHECKED", which is a more useful question than coverage's - and it had been a
scratch script rewritten from memory three times, with its ledger living in
commit messages. Committing it makes the count reproducible and the ledger
reviewable.

IT DOES NOT RUN IN CI, AND THAT IS A DECISION ABOUT CADENCE, not about worth.
A full sweep is the self-test times the number of guards - tens of minutes, at
the sanitiser leg's order of magnitude against a lint job of about half a
minute - and CLAUDE.md's argument for keeping the fast gate fast applies
exactly: a job of tens of minutes dropped into the gate people run before
pushing does not get run, it gets skipped by hand until "the runners reproduce
CI" quietly stops being true. Run this when the checker CHANGES, which is when
its answer can move; the two drivers run every time anybody lints.

WHAT A ROW IS. One guard, spelled as a text substitution that must match
exactly once in its file, plus the driver that MUST notice - "units",
"selftest", "both", or a declared "neither: <reason>" in the shape the rules
file's [unscanned] entries take. The harness applies it, runs the drivers,
restores the file, and compares what happened against what the row claims. A
disagreement in either direction is a failure: a guard nobody notices is a line
running unchecked, and a guard noticed by a driver the row does not name means
the ledger has gone stale.

IT REFUSES RATHER THAN GUESSES, on the same precedent as the checker itself: a
pattern that matches zero times or more than once is an error, because a
mutation that quietly changed nothing would be reported as an uncaught guard
and send somebody hunting for a missing test that already exists. A driver that
did not FINISH is the same kind of non-answer and gets the same treatment - see
TIMEOUT_SECONDS.

AND IT CLEARS __pycache__ BETWEEN MUTATIONS. This is not hygiene, it is
correctness: CPython validates a .pyc by the source's SIZE and its mtime in
whole seconds, and a mutation like `16` -> `24` changes neither. Restoring the
file inside the same second therefore leaves the MUTATED bytecode in place, and
the next mutation is measured against the wrong module. That cost a confusing
half hour during C0e before it was understood.

Usage:
    scripts/lint/mutate_thread_safety.py [--only SUBSTRING] [--fast] [--list]

  --only    run just the rows whose name contains SUBSTRING.
  --fast    stop at the first driver that catches a row (cheaper, and it cannot
            tell "units" from "both" - so that half of the ledger is not
            asserted. A row declared uncaught still is, in both directions,
            because a stale exemption is what the ledger loses first).
  --list    print the ledger and run nothing.

Exit status is 0 when every row behaved as the ledger says, 1 otherwise.
"""

from __future__ import annotations

import argparse
import shutil
import subprocess
import sys
import time
from dataclasses import dataclass
from pathlib import Path

HERE = Path(__file__).resolve().parent
UNITS = HERE / "check_thread_safety_units.py"
SELFTEST = HERE / "check_thread_safety_selftest.py"

# The self-test's real-tree scenario copies the whole engine and costs about as
# much as everything else in the file put together. It proves the checker works
# on real code, which is a claim about the ENGINE rather than about any guard
# here, so the sweep leaves it out and says so.
SELFTEST_ARGS = ["--no-real-tree"]
# A mutated checker can be slower than an honest one (the walk with its pruning
# disabled reads all of <vector>), so a run is bounded. A timeout is its own
# outcome and NEVER A CATCH: a driver killed at the bound never reached a
# verdict, so the row is reported as unanswered and the sweep FAILS on it. The
# alternative - counting it as the driver noticing - reports a green ledger over
# runs that never finished, which is the same sin as a test that passes by not
# running.
TIMEOUT_SECONDS = 900


@dataclass(frozen=True)
class Guard:
    """One guard, the edit that disables it, and who must notice.

    `caught_by` is "units", "selftest", "both", or "neither: <reason>" - the
    last spelled the way the rules file spells a declared blind spot, because it
    is the same kind of claim: this line runs, nothing checks it, and here is
    why that is the right answer.

    `edits` is usually one substitution and occasionally two, for a REDUNDANT
    PAIR: two tests that guard one property, where disabling either alone
    changes nothing a test can see and disabling both changes the answer. A
    harness that could only turn one thing off at a time would report both
    halves as uncaught and have no way to say that the property itself is
    covered.
    """

    name: str
    path: str
    edits: tuple[tuple[str, str], ...]
    caught_by: str


def guard(name: str, path: str, old: str, new: str, caught_by: str) -> Guard:
    return Guard(name, path, ((old, new),), caught_by)


def guards_together(
    name: str, path: str, edits: list[tuple[str, str]], caught_by: str
) -> Guard:
    """A redundant pair, disabled at once. See Guard."""
    return Guard(name, path, tuple(edits), caught_by)


# ---------------------------------------------------------------------------
# THE LEDGER. Grouped by the module each guard lives in, which is also the order
# a reader of the checker meets them.
# ---------------------------------------------------------------------------
ENVIRONMENT = "thread_safety/environment.py"
RULES = "thread_safety/rules.py"
CLASSIFY = "thread_safety/classify.py"
SCAN = "thread_safety/scan.py"
REPORT = "thread_safety/report.py"
RESULT = "thread_safety/result.py"
COMMAND = "check_thread_safety.py"

GUARDS: list[Guard] = [
    # --- environment: the clang toolchain ----------------------------------
    guard(
        "libclang-extras-not-bound",
        ENVIRONMENT,
        "    except AttributeError as missing:",
        "    except KeyError as missing:",
        "selftest",
    ),
    guard(
        "version-unreadable-waved-through",
        ENVIRONMENT,
        "    if major == 0:",
        "    if False:",
        "selftest",
    ),
    guard(
        "version-floor-removed",
        ENVIRONMENT,
        "    if major < MINIMUM_CLANG_MAJOR:",
        "    if False:",
        "selftest",
    ),
    guard(
        "missing-clang-not-refused",
        ENVIRONMENT,
        "    if found is None:",
        "    if False:",
        "selftest",
    ),
    guard(
        "resource-dir-command-failure-ignored",
        ENVIRONMENT,
        "            check=True,",
        "            check=False,",
        "selftest",
    ),
    guard(
        "empty-resource-dir-accepted",
        ENVIRONMENT,
        "    if not directory:",
        "    if False:",
        "selftest",
    ),
    guard(
        "missing-resource-dir-accepted",
        ENVIRONMENT,
        "    if not Path(directory).is_dir():",
        "    if False:",
        "selftest",
    ),
    guard(
        "resource-dir-major-unread",
        ENVIRONMENT,
        "        if head.isdigit():\n            return int(head)",
        "        if False:\n            return int(head)",
        "both",
    ),
    # --- rules: the rules file's format -------------------------------------
    guard(
        "unreadable-rules-file-crashes",
        RULES,
        "    except (UnicodeDecodeError, OSError) as unreadable:",
        "    except KeyError as unreadable:",
        "units",
    ),
    guard(
        "unknown-section-accepted",
        RULES,
        '            if section not in ("allowlist", "unscanned"):',
        "            if False:",
        "both",
    ),
    guard(
        "orphan-entry-accepted",
        RULES,
        "        if section is None:",
        "        if False:",
        "units",
    ),
    guard(
        "field-count-unchecked",
        RULES,
        "        if len(fields) != 3:",
        "        if False:",
        "both",
    ),
    guard(
        "empty-field-accepted",
        RULES,
        "        if not first or not second or not reason:",
        "        if False:",
        "units",
    ),
    guard(
        "line-range-dash-unchecked",
        RULES,
        '            if "-" not in second:',
        "            if False:",
        "neither: its twin refuses every input that reaches it - "
        "docs/edge_cases.txt carries this one",
    ),
    guard(
        "line-range-numbers-unchecked",
        RULES,
        "            except ValueError:",
        "            except KeyError:",
        "units",
    ),
    guard(
        "duplicate-allowlist-entry-accepted",
        RULES,
        "            if key in allowlist:",
        "            if False:",
        "units",
    ),
    guard(
        "duplicate-unscanned-entry-accepted",
        RULES,
        "            if span in unscanned:",
        "            if False:",
        "units",
    ),
    guard(
        "empty-rules-file-accepted",
        RULES,
        "    if not allowlist and not unscanned:",
        "    if False:",
        "both",
    ),
    # --- classify: what a declaration means ---------------------------------
    guard(
        "injecting-record-none-arm",
        CLASSIFY,
        "    if cursor is None:\n        return False",
        "    if False:\n        return False",
        "units",
    ),
    guard(
        "const-test-not-canonicalised",
        CLASSIFY,
        "    t = cursor.type.get_canonical()",
        "    t = cursor.type",
        "both",
    ),
    guard(
        "const-question-never-asked",
        CLASSIFY,
        "        if t.is_const_qualified():\n            return True\n"
        "        if t.kind in REFERENCE_KINDS:",
        "        if t.kind in REFERENCE_KINDS:",
        "both",
    ),
    guard(
        "references-not-unwrapped",
        CLASSIFY,
        "        if t.kind in REFERENCE_KINDS:\n"
        "            t = t.get_pointee().get_canonical()",
        "        if False:\n            t = t.get_pointee().get_canonical()",
        "both",
    ),
    guard(
        "pointers-unwrapped-like-references",
        CLASSIFY,
        "        if t.kind in REFERENCE_KINDS:",
        "        if t.kind in REFERENCE_KINDS or t.kind == ci.TypeKind.POINTER:",
        "both",
    ),
    # CAUGHT BY THE OTHER END OF THE SAME QUESTION, which is worth a note: no
    # fixture spells `constexpr` inside a macro INVOCATION, so no macro row
    # reaches this guard. The row that does is E5's ten-template-parameter
    # constant, where the token scan gives up BEFORE the name for a reason that
    # has nothing to do with macros - and trusting the tokens anyway accepts a
    # declaration the checker refuses. The sweep found that; the ledger had
    # this row declared uncaught.
    guard(
        "macro-tokens-trusted",
        CLASSIFY,
        '    if "constexpr" in keywords and tokens_trustworthy:',
        '    if "constexpr" in keywords:',
        "units",
    ),
    guard(
        "leading-token-cap-widened",
        CLASSIFY,
        "MAX_LEADING_TOKENS = 32",
        "MAX_LEADING_TOKENS = 40",
        "units",
    ),
    guard(
        "record-nesting-cap-widened",
        CLASSIFY,
        "MAX_RECORD_NESTING = 16",
        "MAX_RECORD_NESTING = 24",
        "units",
    ),
    guard(
        "unknown-scope-not-refused",
        CLASSIFY,
        '    if scope == "unknown":\n        return "unclassifiable-scope"',
        '    if False:\n        return "unclassifiable-scope"',
        "units",
    ),
    guard(
        "thread-local-not-reported",
        CLASSIFY,
        '    if is_thread_local:\n        return "thread-local"',
        '    if False:\n        return "thread-local"',
        "both",
    ),
    guard(
        "unmodelled-declaration-walked-past",
        CLASSIFY,
        "    if cursor.kind == ci.CursorKind.UNEXPOSED_DECL:\n"
        "        if cursor.type.kind in FUNCTION_TYPE_KINDS:",
        "    if False:\n        if cursor.type.kind in FUNCTION_TYPE_KINDS:",
        "both",
    ),
    guard(
        "deduction-guide-called-an-object",
        CLASSIFY,
        "        if cursor.type.kind in FUNCTION_TYPE_KINDS:",
        "        if False:",
        "units",
    ),
    guard(
        "mutable-member-not-reported",
        CLASSIFY,
        '    if cursor.is_mutable_field():\n        return "mutable-member"',
        '    if False:\n        return "mutable-member"',
        "both",
    ),
    guard(
        "anonymous-record-test-loosened",
        CLASSIFY,
        "    return bool(ci.conf.lib.clang_Cursor_isAnonymousRecordDecl(cursor))",
        "    return bool(cursor.is_anonymous())",
        "both",
    ),
    guard(
        "function-local-static-accepted",
        CLASSIFY,
        '    return (\n        "function-local-static-const"',
        '    return (\n        None\n        if True\n        else "function-local-static-const"',
        "both",
    ),
    # --- scan: how the code is reached --------------------------------------
    guard(
        "root-test-is-a-string-prefix",
        SCAN,
        '    if any(text == root or text.startswith(root + "/") for root in SCAN_ROOTS):',
        "    if any(text.startswith(root) for root in SCAN_ROOTS):",
        "units",
    ),
    guard(
        "paths-not-resolved",
        SCAN,
        "        rel = Path(os.path.realpath(path)).relative_to(repo)",
        "        rel = Path(path).relative_to(repo)",
        "both",
    ),
    guard(
        "out-of-root-include-pruned",
        SCAN,
        '    if resolved.is_relative_to(repo):\n        return "outside-roots"',
        '    if False:\n        return "outside-roots"',
        "both",
    ),
    guard(
        "include-resolving-outside-pruned",
        SCAN,
        '    if any(rel_lex == root or rel_lex.startswith(root + "/") for root in SCAN_ROOTS):',
        "    if False:",
        "both",
    ),
    guard(
        "include-test-resolves-instead-of-spelling",
        SCAN,
        "    lexical = Path(os.path.normpath(name))",
        "    lexical = Path(os.path.realpath(name))",
        "both",
    ),
    guard(
        "worker-crash-escapes",
        SCAN,
        "    except Exception:  # noqa: BLE001 - see the docstring: nothing may escape",
        "    except KeyError:  # noqa: BLE001 - see the docstring: nothing may escape",
        "selftest",
    ),
    guard(
        "unopenable-source-crashes",
        SCAN,
        "    except ci.TranslationUnitLoadError as exc:",
        "    except KeyError as exc:",
        "units",
    ),
    guard(
        "compiler-errors-ignored",
        SCAN,
        "        if diagnostic.severity >= ci.Diagnostic.Error:",
        "        if False:",
        "selftest",
    ),
    guard(
        "own-file-not-counted-as-covered",
        SCAN,
        "    if own is not None:\n        result.covered.add(own)",
        "    if False:\n        result.covered.add(own)",
        "selftest",
    ),
    guard(
        "included-file-not-counted-as-covered",
        SCAN,
        "        if rel is not None:\n            result.covered.add(rel)\n            continue",
        "        if rel is not None:\n            continue",
        "selftest",
    ),
    guard(
        "skipped-regions-not-collected",
        SCAN,
        "            if rel is not None:\n"
        "                result.skipped.add(SkippedRegion(rel, start.line, end.line))",
        "            if False:\n"
        "                result.skipped.add(SkippedRegion(rel, start.line, end.line))",
        "selftest",
    ),
    # TWO TESTS THAT LOOK LIKE ONE GUARD, AND ONLY ONE OF THEM IS ABOUT THE
    # ANSWER. The sweep is what told them apart: the ledger claimed the prune
    # was caught by the self-test and it is caught by nothing, because what
    # decides whether a declaration is CLASSIFIED is the second test below.
    guard(
        "walk-descends-into-system-headers",
        SCAN,
        "                in_engine = relative(repo, location.file.name)\n"
        "                if in_engine is None:\n"
        "                    continue",
        "                in_engine = relative(repo, location.file.name)",
        "neither: a COST guard, not a correctness one - it stops the walk "
        "descending into <vector>, and the classification is gated separately "
        "below. Measured on one synthetic unit: 0.4 s pruned, 1.5 s not, with "
        "the same 34 findings either way",
    ),
    guard(
        "system-header-declarations-classified",
        SCAN,
        "            if in_engine is not None and child.kind in (",
        "            if child.kind in (",
        "neither: the twin above prunes the cursor before this test is reached, "
        "so either one alone is enough and neither alone can be missed",
    ),
    guards_together(
        "both-system-header-guards-removed",
        SCAN,
        [
            (
                "                in_engine = relative(repo, location.file.name)\n"
                "                if in_engine is None:\n"
                "                    continue",
                "                in_engine = relative(repo, location.file.name)",
            ),
            (
                "            if in_engine is not None and child.kind in (",
                "            if child.kind in (",
            ),
        ],
        "selftest",
    ),
    guard(
        "structured-binding-parts-reported",
        SCAN,
        "                if (location.line, location.column, child.spelling) in subordinate:",
        "                if False:",
        "selftest",
    ),
    guard(
        "unnamed-scope-not-walked-into",
        SCAN,
        "                if not child.spelling:\n                    walk(child)\n                    continue",
        "                if False:\n                    walk(child)\n                    continue",
        "selftest",
    ),
    guard(
        "findings-not-moved-to-the-canonical-site",
        SCAN,
        "                    site = child.canonical.location",
        "                    site = location",
        "selftest",
    ),
    guard(
        "canonical-site-fallback-dropped",
        SCAN,
        "                        if canonical is not None:\n"
        "                            where = canonical\n"
        "                        else:\n"
        "                            site = location",
        "                        if canonical is not None:\n"
        "                            where = canonical",
        "selftest",
    ),
    guard(
        "whole-binding-reported-and-its-parts-too",
        SCAN,
        "                    if unmodelled:\n"
        "                        # Reported as a whole, so its parts are not reported",
        "                    if False:\n"
        "                        # Reported as a whole, so its parts are not reported",
        "selftest",
    ),
    guard(
        "missing-scan-root-accepted",
        SCAN,
        "        if not directory.is_dir():",
        "        if False:",
        "selftest",
    ),
    guard(
        "directory-symlink-accepted",
        SCAN,
        "                if (Path(dirpath) / child).is_symlink():",
        "                if False:",
        "selftest",
    ),
    guard(
        "suffix-list-shrunk-to-four",
        SCAN,
        '    ".hh",\n    ".hxx",\n    ".cxx",\n    ".inl",\n    ".ipp",\n'
        '    ".tpp",\n    ".tcc",\n',
        "",
        "selftest",
    ),
    guard(
        "source-floor-removed",
        SCAN,
        "    if len(sources) < floor:",
        "    if False:",
        "selftest",
    ),
    guard(
        "unnamable-source-dropped",
        SCAN,
        '            scan.errors.append(Entry(code="unnamable-source", path=source))',
        "            pass",
        "selftest",
    ),
    guard(
        "uncovered-source-not-reported",
        SCAN,
        '            scan.errors.append(Entry(code="uncovered-source", path=rel))',
        "            pass",
        "selftest",
    ),
    guard(
        "errors-left-in-arrival-order",
        SCAN,
        "    scan.errors.sort()",
        "    pass",
        "selftest",
    ),
    # --- report: the rules verdict, and every sentence ----------------------
    guard(
        "one-header-many-units-reported-twice",
        REPORT,
        "        if key in seen:\n            continue  # one header, many translation units",
        "        if False:\n            continue  # one header, many translation units",
        "selftest",
    ),
    guard(
        "allowlisted-mutable-member-marked-unused",
        REPORT,
        "            if entry in rules.allowlist:\n                used.add(entry)",
        "            if entry in rules.allowlist:\n                pass",
        "selftest",
    ),
    guard(
        "allowlist-excuses-everything",
        REPORT,
        "        elif entry in rules.allowlist:",
        "        elif False:",
        "selftest",
    ),
    guard(
        "stale-allowlist-entry-not-reported",
        REPORT,
        "    for path, name in sorted(set(rules.allowlist) - used):\n"
        '        entries.append(Entry(code="allowlist-unused", path=path, name=name))',
        "    for path, name in sorted(set(rules.allowlist) - used):\n        del path, name",
        "selftest",
    ),
    guard(
        "ambiguous-allowlist-entry-accepted",
        REPORT,
        "        if len(lines) > 1:",
        "        if False:",
        "selftest",
    ),
    guard(
        "undeclared-skip-accepted",
        REPORT,
        "    for path, first, last in sorted(actual - declared):",
        "    for path, first, last in sorted(set()):",
        "selftest",
    ),
    guard(
        "stale-skip-accepted",
        REPORT,
        "    for path, first, last in sorted(declared - actual):",
        "    for path, first, last in sorted(set()):",
        "selftest",
    ),
    guard(
        "failure-report-on-stdout",
        REPORT,
        '            print(f"  {line}", file=err)',
        '            print(f"  {line}", file=out)',
        "selftest",
    ),
    guard(
        "failure-report-cap-removed",
        REPORT,
        "        for line in sorted({render_entry(entry) for entry in result.entries})[:40]:",
        "        for line in sorted({render_entry(entry) for entry in result.entries}):",
        "selftest",
    ),
    guard(
        "likely-cause-not-diagnosed",
        REPORT,
        "        if headers_major and result.clang_major and headers_major != result.clang_major:",
        "        if False:",
        "selftest",
    ),
    guard(
        "flags-trailer-says-nothing",
        REPORT,
        '            "\\n  AND NOTE WHAT THIS PARSES WITH: `-x c++ -std=" + CXX_STANDARD + " "',
        '            "\\n  AND NOTE WHAT THIS PARSES WITH: `-x c++ -std=" + "" + " "',
        "selftest",
    ),
    guard(
        "crash-report-drops-the-traceback",
        REPORT,
        '            "check_thread_safety.py and not a finding about the engine:\\n"\n'
        "            + entry.detail",
        '            "check_thread_safety.py and not a finding about the engine."',
        "selftest",
    ),
    guard(
        "json-written-to-stderr",
        REPORT,
        "        file=sys.stdout if out is None else out,",
        "        file=sys.stderr if out is None else out,",
        "selftest",
    ),
    guard(
        "findings-exit-code-is-zero",
        RESULT,
        '        return {"clean": 0, "findings": 1, "error": 2}[self.status]',
        '        return {"clean": 0, "findings": 0, "error": 2}[self.status]',
        "selftest",
    ),
    # --- the command: arguments, wiring, exit code --------------------------
    guard(
        "scan-errors-reported-as-findings",
        COMMAND,
        '        status="error" if found.errors else "clean",',
        '        status="clean",',
        "selftest",
    ),
    guard(
        "missing-rules-file-not-refused",
        COMMAND,
        "        if not rules_path.is_file():",
        "        if False:",
        "selftest",
    ),
    guard(
        "json-refusal-printed-as-text",
        COMMAND,
        '        if options.format == "json":',
        "        if False:",
        "selftest",
    ),
]

# result.py contributes one row and no more, deliberately: it holds the codes
# and the shapes rather than behaviour, and the only decision in it is which
# exit code a status earns. Its CODES set is asserted directly by both drivers,
# in both directions, which is the same question asked more cheaply than by
# mutation.


def sole_occurrence(text: str, needle: str) -> bool:
    return text.count(needle) == 1


def clear_bytecode() -> None:
    """See the module docstring: a stale .pyc outlives a same-size restore."""
    for cache in HERE.rglob("__pycache__"):
        shutil.rmtree(cache, ignore_errors=True)


def run_driver(command: list[str]) -> str:
    """ "caught", "missed", or "timeout" - and never the driver's own words."""
    try:
        done = subprocess.run(
            command,
            capture_output=True,
            text=True,
            check=False,
            timeout=TIMEOUT_SECONDS,
        )
    except subprocess.TimeoutExpired:
        return "timeout"
    return "caught" if done.returncode != 0 else "missed"


def drivers_that_caught(fast: bool) -> tuple[list[str], str]:
    """Which drivers went red, and the first one that never finished.

    A TIMEOUT IS NOT A CATCH, and folding it into one was this harness's own
    version of the failure it exists to find. A driver that was killed at the
    bound did not notice anything - nobody read its verdict, because it never
    reached one - so counting it as a catch let a row whose runs both timed out
    agree with a ledger entry of "both" and report the sweep as green over two
    runs that never finished. The row is UNANSWERED instead, and the caller
    fails on it: the same refuse-rather-than-guess the checker itself takes,
    and the reason a bounded run cannot quietly become a passing one.
    """
    caught: list[str] = []
    for label, command in (
        ("units", [sys.executable, str(UNITS)]),
        ("selftest", [sys.executable, str(SELFTEST), *SELFTEST_ARGS]),
    ):
        outcome = run_driver(command)
        if outcome == "timeout":
            # Nothing below can rescue the row - the ledger names WHICH driver
            # notices, and this one's answer is missing - so stop paying for it.
            return caught, label
        if outcome == "caught":
            caught.append(label)
            if fast:
                break
    return caught, ""


def owner_of(caught: list[str]) -> str:
    if len(caught) == 2:
        return "both"
    if caught:
        return caught[0]
    return "neither"


def declared_owner(guard_row: Guard) -> str:
    return guard_row.caught_by.split(":", 1)[0].strip()


def sweep(rows: list[Guard], fast: bool) -> list[str]:
    """Every row, one at a time. Returns the failures, in words."""
    failures: list[str] = []
    for index, row in enumerate(rows, 1):
        path = HERE / row.path
        original = path.read_text(encoding="utf-8")
        unmatched = [
            f"{original.count(old)} times: {old.splitlines()[0]!r}"
            for old, _ in row.edits
            if not sole_occurrence(original, old)
        ]
        if unmatched:
            failures.append(
                f"{row.name}: a pattern matches {'; '.join(unmatched)} in "
                f"{row.path}, and a mutation that changed nothing would be "
                "reported as an uncaught guard"
            )
            continue
        mutated = original
        for old, new in row.edits:
            mutated = mutated.replace(old, new, 1)
        started = time.perf_counter()
        try:
            path.write_text(mutated, encoding="utf-8")
            clear_bytecode()
            caught, unfinished = drivers_that_caught(fast)
        finally:
            path.write_text(original, encoding="utf-8")
            clear_bytecode()
        found = "unanswered" if unfinished else owner_of(caught)
        seconds = time.perf_counter() - started
        print(
            f"  [{index:2d}/{len(rows)}] {row.name}: {found} [{seconds:.1f} s]",
            flush=True,
        )
        if unfinished:
            failures.append(
                f"{row.name}: the {unfinished} driver did not finish inside "
                f"{TIMEOUT_SECONDS} s, so nothing read its verdict and this row "
                "says nothing about the ledger either way"
            )
            continue
        # --fast stops at the first driver that goes red, so it cannot tell
        # "units" from "both" and does not assert that half. It DOES assert
        # both directions of a declared blind spot, which is the half that
        # rots: a guard the ledger excuses and a driver actually catches is a
        # stale exemption whichever driver caught it.
        if fast and "neither" not in (found, declared_owner(row)):
            continue
        if found != declared_owner(row):
            failures.append(
                f"{row.name}: the ledger says {row.caught_by!r}, the sweep says "
                f"{found!r}"
            )
    return failures


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--only", default="", help="rows whose name contains this")
    parser.add_argument(
        "--fast",
        action="store_true",
        help="stop at the first driver that catches a row (does not assert the "
        "ledger's units/both distinction)",
    )
    parser.add_argument(
        "--list", action="store_true", help="print the ledger and run nothing"
    )
    options = parser.parse_args(argv)

    rows = [row for row in GUARDS if options.only in row.name]
    if options.list:
        for row in rows:
            print(f"{row.caught_by:>12} :: {row.name} ({row.path})")
        print(f"{len(rows)} guard(s).")
        return 0
    if not rows:
        print(f"mutate_thread_safety.py: no guard matches {options.only!r}")
        return 1

    started = time.perf_counter()
    print(f"disabling {len(rows)} guard(s), one at a time:")
    failures = sweep(rows, options.fast)
    minutes = (time.perf_counter() - started) / 60
    if failures:
        print(
            f"\nmutate_thread_safety.py: the ledger no longer describes the "
            f"tests - {len(failures)} disagreement(s):\n"
        )
        for failure in failures:
            print(f"  * {failure}")
        return 1
    declared = sum(1 for row in rows if declared_owner(row) == "neither")
    print(
        f"\nthread-safety mutation sweep: {len(rows)} guards, "
        f"{len(rows) - declared} caught by the driver the ledger names, "
        f"{declared} declared uncaught with a reason. [{minutes:.1f} min]"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
