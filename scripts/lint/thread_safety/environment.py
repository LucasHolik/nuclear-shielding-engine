"""The clang toolchain: a libclang to ask, and the headers to ask it with.

ONE REASON TO CHANGE: clang. Which library the bindings loaded, whether it is
new enough, whether the two entry points the bindings do not register are
present, and where the builtin headers live. Nothing in this file knows what a
C++ declaration is or that there is an engine.

IT IMPORTS libclang FOR THE WHOLE PACKAGE, deliberately: `from
thread_safety.environment import ci` is the one place the bindings are found,
so the failure of not having them is reported once, in one sentence, with the
pip line that fixes it.
"""

from __future__ import annotations

import ctypes
import os
import shutil
import subprocess
import sys
from pathlib import Path

from .result import die

try:
    import clang.cindex as ci
except ImportError:  # pragma: no cover - exercised by hand, not by the suite
    # The one refusal that cannot be rendered as JSON: it happens at import,
    # before argparse has been anywhere near the command line, so there is no
    # asked-for format to honour yet.
    print(
        "check_thread_safety.py: the `libclang` Python package is not "
        "installed.\n"
        "  This check reads clang's AST rather than the source text, so it "
        "needs the bindings and a libclang to go with them:\n"
        "      pip install libclang==18.1.1\n"
        "  The version is the one CI installs (see .github/workflows/ci.yml "
        "and docker/Dockerfile); any libclang >= 16 will do locally.",
        file=sys.stderr,
    )
    raise SystemExit(2) from None

# The feature floor rather than a pin, and the difference is deliberate. A
# FORMATTER's version is part of the style, so format.sh refuses any other one.
# A COMPILER's version is not the answer to anything here (the project pins no
# compiler anywhere else either - see CLAUDE.md on the sanitiser leg's clang):
# what this checker asks of clang is which variables have static storage
# duration and which fields are mutable, and no two clangs disagree about that.
# So: refuse a libclang too old to answer at all, print the version it used so a
# verdict is attributable, and let CI pin an exact wheel for reproducibility.
MINIMUM_CLANG_MAJOR = 16


# ---------------------------------------------------------------------------
# TWO ENTRY POINTS THE PYTHON BINDINGS DO NOT REGISTER, bound by hand.
#
# clang_getAllSkippedRanges reports the preprocessor-skipped regions; without it
# the [unscanned] half of the rules file could not exist. CXSourceRangeList is
# {unsigned count; CXSourceRange *ranges;}, and cindex's own SourceRange has the
# layout of CXSourceRange - so the element type is cindex's, and every range
# that comes back is an ordinary SourceRange with working .start/.end accessors
# rather than something this package has to decode.
#
# clang_Cursor_isAnonymousRecordDecl answers the one question that separates a
# record which INJECTS its members into the enclosing scope from one that merely
# has no name: `static union { int slot; };` declares `slot` in the namespace,
# where `struct { int x; } g_var;` declares a member of g_var. cindex exposes
# only clang_Cursor_isAnonymous, which is true of BOTH and so cannot be used for
# this - the difference matters because in the first case the field is a shared
# variable and in the second it is not.
# ---------------------------------------------------------------------------
class SourceRangeList(ctypes.Structure):
    _fields_ = [
        ("count", ctypes.c_uint),
        ("ranges", ctypes.POINTER(ci.SourceRange)),
    ]


def bind_libclang_extras() -> None:
    """Bind both, or refuse. Idempotent, and called once per process.

    A missing symbol is an ENVIRONMENT failure and gets exit 2: a checker that
    fell back to a weaker question here would answer the anonymous-record case
    wrongly in silence, which is the one direction this package never takes.
    """
    lib = ci.conf.lib
    try:
        lib.clang_getAllSkippedRanges.restype = ctypes.POINTER(SourceRangeList)
        lib.clang_getAllSkippedRanges.argtypes = [ctypes.c_void_p]
        lib.clang_disposeSourceRangeList.argtypes = [ctypes.POINTER(SourceRangeList)]
        lib.clang_disposeSourceRangeList.restype = None
        lib.clang_Cursor_isAnonymousRecordDecl.argtypes = [ci.Cursor]
        lib.clang_Cursor_isAnonymousRecordDecl.restype = ctypes.c_uint
    except AttributeError as missing:
        die(
            "libclang-incomplete",
            f"check_thread_safety.py: this libclang is missing {missing}.\n"
            "  The check needs it and will not answer a weaker question in its "
            "place. Install the version CI uses:\n"
            "      pip install libclang==18.1.1",
        )


def clang_version() -> tuple[str, int]:
    """The libclang in use ("clang version 18.1.8"), and its major version.

    Bound here because the bindings do not register this one: called as it
    comes, it returns the CXString STRUCT and printing that gives a pointer's
    integer value - a version line that is a large number is worse than no
    version line, since it looks like an answer.
    """
    lib = ci.conf.lib
    lib.clang_getClangVersion.restype = ci._CXString
    lib.clang_getClangVersion.errcheck = ci._CXString.from_result
    text = str(lib.clang_getClangVersion()).strip()
    return text, major_from_version_text(text)


def major_from_version_text(text: str) -> int:
    """The leading number of the first dotted token, or 0 if there is none.

    Separated from the call so it can be driven with the strings a version line
    actually takes ("Ubuntu clang version 14.0.0-1ubuntu1.1") without a libclang
    of that version to hand. 0 means UNREADABLE, and the caller refuses on it -
    it is not a low version number.
    """
    for token in text.replace("(", " ").replace(")", " ").split():
        head, dot, _ = token.partition(".")
        if dot and head.isdigit():
            return int(head)
    return 0


def usable_libclang() -> tuple[str, int]:
    """The version line and major, or refuse. THE GATE, and it has two halves.

    An unreadable version is refused rather than waved through, in the same
    shape format.sh refuses a formatter whose version it cannot read. The gate
    was once written `if major and major < ...`, so an unreadable version
    silently turned the only version check in the package off - the one
    direction a check must never fail in.
    """
    bind_libclang_extras()
    version, major = clang_version()
    if major == 0:
        die(
            "libclang-unreadable-version",
            "check_thread_safety.py: could not read a major version out of "
            f"libclang's own version string: {version!r}\n"
            f"  This check needs libclang >= {MINIMUM_CLANG_MAJOR} and will not "
            "assume it has one. Install the version CI uses:\n"
            "      pip install libclang==18.1.1",
        )
    if major < MINIMUM_CLANG_MAJOR:
        die(
            "libclang-too-old",
            f"check_thread_safety.py: libclang {major} is too old (need "
            f">= {MINIMUM_CLANG_MAJOR}, for thread-storage and skipped-region "
            f"reporting): {version}",
        )
    return version, major


def resource_dir() -> str:
    """clang's own builtin-header directory (stddef.h and friends).

    The `libclang` wheel ships the library but NOT the builtin headers, so a
    parse without this fails on `stddef.h file not found` inside the first
    standard header it reads - and a failed parse is a hard error here, by
    design. The directory belongs to a clang INSTALLATION, so it is asked of the
    clang binary: $CLANG if set, `clang` otherwise. The sanitiser leg already
    requires clang on every host that runs it (CLAUDE.md), so this asks for
    nothing new.
    """
    override = os.environ.get("NSE_CLANG_RESOURCE_DIR")
    if override:
        return usable_resource_dir(override, "NSE_CLANG_RESOURCE_DIR")
    binary = os.environ.get("CLANG", "clang")
    found = shutil.which(binary)
    if found is None:
        die(
            "clang-not-found",
            f"check_thread_safety.py: `{binary}` is not on PATH.\n"
            "  The libclang wheel ships no builtin headers, so this check needs "
            "a clang installation to borrow them from:\n"
            "      sudo apt-get install -y clang        (Debian/Ubuntu)\n"
            "  Set CLANG=<path> to point at one, or NSE_CLANG_RESOURCE_DIR=<dir> "
            "to name the directory directly.",
        )
    try:
        out = subprocess.run(
            [found, "-print-resource-dir"],
            check=True,
            capture_output=True,
            text=True,
        )
    except subprocess.CalledProcessError as exc:
        die(
            "resource-dir-failed",
            f"check_thread_safety.py: `{found} -print-resource-dir` failed: {exc}",
        )
    return usable_resource_dir(out.stdout.strip(), f"`{found} -print-resource-dir`")


def usable_resource_dir(directory: str, source: str) -> str:
    """The directory, or exit 2 - CHECKED AT THE POINT IT IS CHOSEN.

    Handed on unchecked, a wrong or empty `-resource-dir` reaches every parse
    and comes back as `'stddef.h' file not found` from inside <cstddef>, over
    dozens of translation units, under a heading about the tree. That is an
    environment failure wearing a finding's clothes, and one is_dir() here is
    the difference between it and a message that names what to fix.
    """
    if not directory:
        die(
            "resource-dir-empty",
            f"check_thread_safety.py: {source} gave an empty resource "
            "directory.\n"
            "  The libclang wheel ships no builtin headers, so this check "
            "cannot parse anything without one. Set NSE_CLANG_RESOURCE_DIR to "
            "a clang resource directory, or CLANG to a clang that reports one.",
        )
    if not Path(directory).is_dir():
        die(
            "resource-dir-missing",
            f"check_thread_safety.py: {source} named a resource directory that "
            f"does not exist: {directory}\n"
            "  Every parse would fail inside the first standard header, which "
            "reads exactly like an engine full of broken code. Point "
            "NSE_CLANG_RESOURCE_DIR at a real one, or CLANG at the clang it "
            "belongs to.",
        )
    return directory


def resource_dir_major(directory: str) -> int:
    """The clang major version the builtin headers belong to, or 0.

    Not a gate, a DIAGNOSIS. The library comes from a pinned wheel and the
    headers come from whatever clang the host installed, so the two majors can
    differ - and when they differ enough to matter, what the user sees is a wall
    of errors from inside <cstddef> that say nothing about why. Refusing the
    mismatch outright would be worse: most of the time it is harmless, and a
    check that will not run is not safer than one that runs. So it is recorded
    and mentioned in the failure report if the parses do fail.

    The path is `.../lib/clang/<major>` on every clang that has this flag.
    """
    for part in reversed(Path(directory).parts):
        head, _, _ = part.partition(".")
        if head.isdigit():
            return int(head)
    return 0
