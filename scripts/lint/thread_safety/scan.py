"""How the engine's code is REACHED: enumeration, the walk, coverage, the pool.

ONE REASON TO CHANGE: the shape of the tree, or a new way for a file to hide in
it. All three of G2b-C0b's holes lived here, and every one had the same shape -
a file that was compiled into the engine, or sat under a scan root, and was
never looked at, with nothing said about it. So this module's job is not to
decide what a declaration means (that is `classify`) but to guarantee that
every file the engine compiles is either scanned or REFUSED BY NAME.

WHAT IT LOOKS AT. Every variable in engine/include and engine/src with STATIC or
THREAD storage duration (namespace scope, class static, function-local static,
thread_local), and every `mutable` non-static data member. Per-call locals are
nobody's but the caller's, so they are not looked at.
"""

from __future__ import annotations

import functools
import multiprocessing
import os
import textwrap
import traceback
from dataclasses import dataclass, field
from pathlib import Path

from . import environment
from .classify import verdict
from .environment import ci
from .result import Entry, Finding, SkippedRegion, die

# The engine's own layout. Both roots are checked to exist below: a root that
# moved without this file moving with it would scan NOTHING and report clean.
SCAN_ROOTS = ("engine/include", "engine/src")
# EVERY conventional C++ suffix, not just the two the engine uses today
# (.hpp/.cpp). The glob is what decides which files EXIST as far as coverage is
# concerned, so a suffix missing here is a file class that can sit under the
# roots, included by nothing, and never be seen - a `scratch.inl` with a static
# in it would have been exactly that. A fragment that is included IS scanned
# regardless of suffix (the walk tests roots, not suffixes); this list is what
# catches the orphan.
SOURCE_SUFFIXES = (
    ".hpp",
    ".cpp",
    ".h",
    ".cc",
    ".hh",
    ".hxx",
    ".cxx",
    ".inl",
    ".ipp",
    ".tpp",
    ".tcc",
)
# The suffixes that are translation units in their own right; everything else
# is covered by being included, or parsed standalone when nothing includes it.
UNIT_SUFFIXES = (".cpp", ".cc", ".cxx")

# Far below the ~113 files the engine has today; it only has to be above "the
# glob broke". A PARAMETER at the call below rather than a constant read at its
# use site, so a test can build a five-file tree and still exercise the floor
# honestly.
SOURCE_FLOOR = 40

# The language the engine is written in (root CMakeLists.txt: CMAKE_CXX_STANDARD
# 20). Kept in step with it by hand - a mismatch here shows up as a parse error,
# which is a hard failure rather than a silent difference.
CXX_STANDARD = "c++20"


@dataclass
class TuResult:
    """What one translation unit yielded. Crosses a process boundary."""

    findings: list[Finding] = field(default_factory=list)
    covered: set[str] = field(default_factory=set)
    skipped: set[SkippedRegion] = field(default_factory=set)
    errors: list[Entry] = field(default_factory=list)


@dataclass
class Scan:
    """The whole tree, before anything has been judged against the rules."""

    findings: list[Finding] = field(default_factory=list)
    skipped: set[SkippedRegion] = field(default_factory=set)
    errors: list[Entry] = field(default_factory=list)
    sources: int = 0
    units: int = 0
    standalone: int = 0
    resource_dir: str = ""


@functools.cache
def relative(repo: Path, path: str) -> str | None:
    """`path` as a repo-relative POSIX path, or None if it is outside the roots.

    THE ONE DEFINITION OF A FILE'S NAME, and it has to be: the paths clang
    reports and the paths the glob found are compared against each other to
    decide which engine files were covered, so if the two were spelled by two
    different bits of code they would disagree the first time the repository sat
    behind a SYMLINK - every file would look uncovered, get re-parsed on its own,
    and still not match. `realpath` on both sides is what makes them the same
    string. (The check is Linux-only today, where /tmp is usually real; a macOS
    /tmp is a symlink to /private/tmp, which is exactly the shape of that fault.)

    The root test is a PATH-BOUNDARY test rather than a string prefix, so a
    future `engine/includes/` or `engine/src_generated/` is outside the scan
    roots instead of silently inside them.

    MEMOISED because it is asked once per CURSOR VISITED - a realpath is several
    stat calls, and over a whole run the answer takes a few thousand distinct
    values at most. The cache is per process, so each pool worker builds its
    own; the function is pure, so that costs nothing but the first lookup.
    """
    try:
        rel = Path(os.path.realpath(path)).relative_to(repo)
    except ValueError:
        return None
    text = rel.as_posix()
    if any(text == root or text.startswith(root + "/") for root in SCAN_ROOTS):
        return text
    return None


@functools.cache
def foreign_include(repo: Path, name: str) -> str | None:
    """Which blind spot this out-of-root include is, or None for a system header.

    Returns the DETAIL the `foreign-include` entry carries - "outside-roots" or
    "resolves-outside" - rather than a sentence, because the sentence is the
    report's business and these two are not the same fault:

      * A REPOSITORY FILE OUTSIDE THE ROOTS, compiled into an engine unit all
        the same (`#include "../../app/state.hpp"`, or a generated header).
        Its state is the engine's state - the workers share whatever it
        declares - and it was pruned with the system headers. Anything under
        the repo but outside the roots is refused: the engine has no business
        compiling such a file, and the day it legitimately does, SCAN_ROOTS is
        the thing to extend.
      * A DIRECTORY SYMLINK UNDER A ROOT pointing out of the repository. The
        included file's SPELLED path sits under a scan root, so it looks like
        engine code, but its real path is outside the repo, so `relative`
        cannot name it and the glob (which does not follow directory symlinks)
        never met it. The file-symlink twin of this is already refused at
        enumeration; this is the same refusal for the shape enumeration
        cannot see. The lexical test uses normpath, not realpath - the whole
        point is to compare the path as spelled against where it resolved.

    The walk prunes every cursor outside the scan roots, which is what makes a
    scan affordable - a translation unit's AST is mostly <vector> - and also
    what made both of these invisible. Memoised for the same reason `relative`
    is: the same <cstddef> is included by every unit, and one realpath answer
    per distinct name is plenty.
    """
    resolved = Path(os.path.realpath(name))
    if resolved.is_relative_to(repo):
        return "outside-roots"
    lexical = Path(os.path.normpath(name))
    try:
        rel_lex = lexical.relative_to(repo).as_posix()
    except ValueError:
        return None
    if any(rel_lex == root or rel_lex.startswith(root + "/") for root in SCAN_ROOTS):
        return "resolves-outside"
    return None


def scan_translation_unit(args: tuple[str, str, str]) -> TuResult:
    """One unit, and it NEVER RAISES.

    Anything this function lets escape comes out of pool.imap_unordered in the
    parent, ends the process on a traceback, and exits 1 - the findings code -
    so a bug in the checker would report itself as a fault in the engine. The
    catch is deliberately total for that reason: every failure becomes an
    error on the result, and every error is exit 2.
    """
    result = TuResult()
    try:
        _scan_translation_unit(args, result)
    except Exception:  # noqa: BLE001 - see the docstring: nothing may escape
        result.errors.append(
            Entry(
                code="checker-crash",
                path=str(args[1]),
                detail=textwrap.indent(traceback.format_exc().rstrip(), "      "),
            )
        )
    return result


def _scan_translation_unit(args: tuple[str, str, str], result: TuResult) -> None:
    repo_text, source, resource = args
    repo = Path(repo_text)
    index = ci.Index.create()
    environment.bind_libclang_extras()
    flags = [
        "-x",
        "c++",
        f"-std={CXX_STANDARD}",
        f"-I{repo / 'engine/include'}",
        f"-I{repo / 'engine/src'}",
        "-resource-dir",
        resource,
        # Warnings are the compiler's business, not this checker's; -w keeps a
        # tree that is -Werror clean under two other compilers from producing
        # noise here that nobody will read.
        "-w",
    ]
    try:
        tu = index.parse(
            source,
            args=flags,
            options=ci.TranslationUnit.PARSE_DETAILED_PROCESSING_RECORD,
        )
    except ci.TranslationUnitLoadError as exc:
        result.errors.append(
            Entry(
                code="parse-error",
                path=source,
                detail=f"{source}: clang could not parse this at all: {exc}",
            )
        )
        return

    for diagnostic in tu.diagnostics:
        if diagnostic.severity >= ci.Diagnostic.Error:
            result.errors.append(
                Entry(
                    code="parse-error",
                    path=source,
                    detail=f"{diagnostic.location}: {diagnostic.spelling}",
                )
            )
    if result.errors:
        # A partial AST is indistinguishable from a clean one, so nothing else
        # this unit says is worth reading.
        return

    own = relative(repo, source)
    if own is not None:
        result.covered.add(own)
    for inclusion in tu.get_includes():
        if inclusion.include is None:
            continue
        name = inclusion.include.name
        rel = relative(repo, name)
        if rel is not None:
            result.covered.add(rel)
            continue
        # AN INCLUDE THE ROOTS DO NOT NAME, and the walk will prune everything
        # in it exactly as it prunes <vector> - which is right for a system
        # header and a silent blind spot for anything else. Two shapes are
        # refused rather than pruned; see foreign_include.
        problem = foreign_include(repo, name)
        if problem is not None:
            result.errors.append(
                Entry(code="foreign-include", path=source, name=name, detail=problem)
            )

    ranges = ci.conf.lib.clang_getAllSkippedRanges(tu)
    try:
        for i in range(ranges.contents.count):
            extent = ranges.contents.ranges[i]
            start, end = extent.start, extent.end
            if start.file is None:
                continue
            rel = relative(repo, start.file.name)
            if rel is not None:
                result.skipped.add(SkippedRegion(rel, start.line, end.line))
    finally:
        ci.conf.lib.clang_disposeSourceRangeList(ranges)

    # THE WALK PRUNES WHOLE SUBTREES, and it has to. A translation unit's AST is
    # mostly <vector> and <cmath>: descending into all of it costs minutes per
    # unit in Python and can find nothing, because a declaration's children live
    # inside its own extent and so inside its own file. So a cursor sitting in a
    # file outside the scan roots is stepped over WITH its subtree - and a
    # cursor with no file at all (the unit itself, a builtin) is still walked,
    # because that is where the engine's own declarations hang from.
    def walk(cursor: ci.Cursor) -> None:
        children = list(cursor.get_children())

        # ONE CONSTRUCT, ONE FINDING, and a structured binding is the shape that
        # needs saying so. `auto [a, b] = f();` is exposed three times at the
        # same level: the decomposition `[a, b]`, and `a` and `b` again as
        # SIBLINGS of it as well as its children. They carry the same name at
        # the same line and column either way, so the sibling copies are exactly
        # identifiable - and dropping them leaves the decomposition, which is
        # the whole declaration and the thing a reader would fix.
        subordinate: set[tuple[int, int, str]] = set()
        for child in children:
            if child.kind != ci.CursorKind.UNEXPOSED_DECL:
                continue
            for sub in child.get_children():
                if sub.kind == ci.CursorKind.UNEXPOSED_DECL:
                    where = sub.location
                    subordinate.add((where.line, where.column, sub.spelling))

        for child in children:
            location = child.location
            in_engine = None
            if location.file is not None:
                in_engine = relative(repo, location.file.name)
                if in_engine is None:
                    continue
            unmodelled = child.kind == ci.CursorKind.UNEXPOSED_DECL
            if unmodelled:
                # An unnamed one is a scope, not a declaration: walk into it.
                if not child.spelling:
                    walk(child)
                    continue
                if (location.line, location.column, child.spelling) in subordinate:
                    continue
            if in_engine is not None and child.kind in (
                ci.CursorKind.VAR_DECL,
                ci.CursorKind.FIELD_DECL,
                ci.CursorKind.UNEXPOSED_DECL,
            ):
                code = verdict(child)
                if code is not None:
                    # REPORTED AT THE CANONICAL DECLARATION, not at whichever
                    # one this unit happened to reach. A static data member is
                    # declared in a header and defined in a .cpp - two cursors,
                    # ONE object - and reporting both would have the reader fix
                    # a thing twice and the allowlist grow two entries for it.
                    # The canonical declaration is the one to read first, and it
                    # is the same cursor from every translation unit, which is
                    # what makes the de-duplication below exact.
                    site = child.canonical.location
                    where = in_engine
                    if site.file is not None:
                        canonical = relative(repo, site.file.name)
                        if canonical is not None:
                            where = canonical
                        else:
                            site = location
                    else:
                        site = location
                    result.findings.append(
                        Finding(
                            path=where,
                            line=site.line,
                            column=site.column,
                            name=child.spelling,
                            code=code,
                        )
                    )
                    if unmodelled:
                        # Reported as a whole, so its parts are not reported
                        # again: the names inside `[a, b]` are that same
                        # declaration, one level down.
                        continue
            walk(child)

    walk(tu.cursor)


def enumerate_sources(repo: Path, floor: int = SOURCE_FLOOR) -> list[str]:
    """Every engine source under the scan roots, or refuse."""
    sources: list[str] = []
    for root in SCAN_ROOTS:
        directory = repo / root
        if not directory.is_dir():
            die(
                "missing-scan-root",
                f"check_thread_safety.py: no such directory: {root}\n"
                "  The scan roots are declared in this file. A root that moved "
                "without this file moving with it would scan NOTHING and report "
                "clean.",
            )
        # os.walk rather than rglob, for one property rglob does not have: it
        # hands over the DIRECTORIES, so a directory that is a symlink can be
        # refused. Neither traversal follows such a link, which means whatever
        # sits behind it would never be globbed, never parsed, and never
        # reported missing - the silent shape of the file-symlink case that IS
        # refused below, and it gets the same answer. (A symlinked FILE is
        # still enumerated here and refused by name at the coverage check.)
        for dirpath, dirnames, filenames in os.walk(directory):
            for child in dirnames:
                if (Path(dirpath) / child).is_symlink():
                    die(
                        "directory-symlink",
                        f"check_thread_safety.py: {Path(dirpath) / child} is a "
                        "directory symlink under a scan root.\n"
                        "  The glob does not follow it, so anything behind it "
                        "would be invisible - not scanned, and not reported as "
                        "unscanned. Make it a real directory, or move the "
                        "files under the roots.",
                    )
            for filename in filenames:
                if filename.endswith(SOURCE_SUFFIXES):
                    sources.append(str(Path(dirpath) / filename))
    sources.sort()
    if len(sources) < floor:
        die(
            "source-floor",
            f"check_thread_safety.py: only {len(sources)} engine sources found "
            f"(floor {floor}) - the glob is not seeing the tree, so a "
            "clean result would mean nothing.",
        )
    return sources


def scan_tree(repo: Path, jobs: int, floor: int = SOURCE_FLOOR) -> Scan:
    """Parse everything the engine compiles, and prove every file was reached.

    THE ORDER OF THE FIRST TWO STEPS IS PART OF THE BEHAVIOUR: the tree is
    enumerated BEFORE the resource directory is looked up, so a tree with a
    missing scan root says so rather than complaining about the host's clang.
    """
    sources = enumerate_sources(repo, floor)
    resource = environment.resource_dir()

    # TRANSLATION UNITS ARE THE .cpp FILES, and headers are covered because
    # something includes them - which is also how their coverage is PROVEN
    # rather than assumed. Any engine file no unit pulled in is parsed on its
    # own afterwards, and a file that cannot be covered either way is an error.
    units = [s for s in sources if s.endswith(UNIT_SUFFIXES)]
    scan = Scan(sources=len(sources), units=len(units), resource_dir=resource)
    covered: set[str] = set()

    def absorb(result: TuResult) -> None:
        scan.findings.extend(result.findings)
        scan.errors.extend(result.errors)
        covered.update(result.covered)
        scan.skipped.update(result.skipped)

    def parse_all(payload: list[tuple[str, str, str]]) -> None:
        if jobs > 1:
            with multiprocessing.Pool(jobs) as pool:
                for result in pool.imap_unordered(scan_translation_unit, payload):
                    absorb(result)
        else:
            for item in payload:
                absorb(scan_translation_unit(item))

    parse_all([(str(repo), source, resource) for source in units])

    # Named through `relative` for the reason written on it: the coverage
    # comparison only means something if both sides spell a file the same way.
    #
    # A source the glob found and `relative` cannot name is a SYMLINK OUT OF THE
    # TREE, and it is an error rather than a file quietly dropped from the set.
    # Dropping it is the tempting reading - it is not "in" the roots once
    # resolved - and it would mean a header symlinked in from elsewhere was
    # never checked and never mentioned, which is the exact failure this whole
    # module is built to refuse.
    all_sources: set[str] = set()
    for source in sources:
        name = relative(repo, source)
        if name is None:
            scan.errors.append(Entry(code="unnamable-source", path=source))
        else:
            all_sources.add(name)
    uncovered = sorted(all_sources - covered)
    scan.standalone = len(uncovered)
    if uncovered and not scan.errors:
        parse_all([(str(repo), str(repo / rel), resource) for rel in uncovered])
        for rel in sorted(set(uncovered) - covered):
            scan.errors.append(Entry(code="uncovered-source", path=rel))
    # SORTED FOR THE SAME REASON `judge` SORTS ITS FINDINGS: the answer must not
    # depend on which worker finished first. These are extended in
    # imap_unordered COMPLETION order, so a tree with six units that will not
    # parse produced the same six entries in three different orders across
    # three runs at --jobs 4, and one fixed order at --jobs 1. render_text
    # sorts and de-duplicates for the human, so only `--format json` showed it -
    # the one consumer that cannot go looking for prose was the one getting the
    # shuffled answer.
    scan.errors.sort()
    return scan
