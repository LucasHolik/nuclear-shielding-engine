#!/usr/bin/env python3
"""check_thread_safety_units.py - the classifier, one declaration per question.

WHAT THIS IS FOR. The checker's cheapest question is "what does this say about
`using Row = const double[3]; Row kR{1,2};`?" - and until this file existed, the
only way to ask it was to write a synthetic engine tree to a temporary
directory, fill it past the 40-source floor, and run the whole program over it
in a subprocess. A question that should cost a millisecond cost a process and a
tree, so it did not get asked often, which is why it kept being answered
wrongly: G2b-C0a found three outright classification defects and C0b three more
in reach, and NONE of the six was caught by the tests - all six were found by
hand-driving new probe trees during review.

A classifier you can call on one declaration is a classifier whose answers you
can ENUMERATE, and an enumerated table does not need to be rediscovered by the
next review pass. DECLARATIONS below is that table: one row per construct, the
declaration and the code it must be given. Adding a row costs a line.

THE SNIPPETS CARRY NO `#include`, AND THAT IS A CONSTRAINT, NOT AN ACCIDENT. A
standard-library header in front of each snippet is most of any AST, and the
whole cost saving lives in not paying for it - which is why the fixtures here
declare their own two-field structs instead of reaching for <utility>. The
measurement is in plan_finished.txt G2b-C0d; the driver prints its own cost on
every run so the day that stops being true is visible.

WHAT IT DOES NOT TEST. Reach - which files the checker's verdict is even ABOUT -
and exit codes. Those need a tree and a process boundary, and they are
check_thread_safety_selftest.py's, where all three of C0b's holes lived. A
classifier that is right about a snippet and never reached over a real
translation unit is still a checker that reports clean.

Usage:
    scripts/lint/check_thread_safety_units.py

Exit status is 0 when every row behaved, 1 otherwise.
"""

from __future__ import annotations

import argparse
import sys
import tempfile
import time
from dataclasses import dataclass
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

from check_thread_safety_selftest import CODE_HOMES, codes_owned_by  # noqa: E402
from thread_safety import environment, scan  # noqa: E402
from thread_safety import rules as rules_module  # noqa: E402
from thread_safety.classify import is_injecting_record, verdict  # noqa: E402
from thread_safety.environment import ci  # noqa: E402
from thread_safety.result import CODES, Refusal  # noqa: E402


@dataclass(frozen=True)
class Case:
    """One declaration, the code it must be given, and why the row exists.

    `code` is None for a construct that must NOT be reported - half this table
    is that half, and it is the harder half to get right: nearly every accepted
    row below is a FALSE POSITIVE some revision of this checker produced.

    `language` is what the snippet is parsed AS, and it exists for one row: the
    only known spelling that reaches `unclassifiable-scope` is Objective-C++,
    and a table whose parser hard-codes `-x c++` cannot ask about it. It
    defaults to c++ rather than being spelled on every row, which is the whole
    argument for a default - one row uses it.
    """

    name: str
    code: str | None
    source: str
    note: str
    language: str = "c++"


# ---------------------------------------------------------------------------
# THE CLASSIFICATION TABLE. Five review passes have each rebuilt part of this
# by hand; it is written down now so the sixth does not have to.
#
# `name` is the identifier to ask about. For a structured binding it is the
# decomposition as libclang spells it, `[x, y]`, because that is the one cursor
# that stands for the whole declaration.
# ---------------------------------------------------------------------------
DECLARATIONS: list[Case] = [
    # --- namespace scope, refused ------------------------------------------
    Case(
        "g_seed",
        "shared-mutable",
        "int g_seed = 0;",
        "a plain POD global - the hazard in its simplest form",
    ),
    Case(
        "g_bare",
        "shared-mutable",
        "struct Table { int n; };\nTable g_bare;",
        "a class-type global",
    ),
    Case(
        "g_ptr_to_const",
        "shared-mutable",
        "const double *g_ptr_to_const = nullptr;",
        "THE POINTER TRAP: the const binds to the pointee, and the pointer is "
        "the shared thing a worker can move",
    ),
    Case(
        "g_outer_ptr",
        "shared-mutable",
        "const double *const *g_outer_ptr = nullptr;",
        "the same, one level out - the const reaches the INNER pointer",
    ),
    Case(
        "g_ref_mut",
        "shared-mutable",
        "int g_x = 0;\nint &g_ref_mut = g_x;",
        "a reference to a NON-const: the unwrap must not accept this one",
    ),
    Case(
        "g_aligned",
        "shared-mutable",
        "alignas(64) double g_aligned[8];",
        "a leading alignas, and an array - two shapes the text scan mis-parsed",
    ),
    Case(
        "g_fn",
        "shared-mutable",
        "double (*g_fn)(double a) = nullptr;",
        "a function pointer: the name lives inside its own parentheses",
    ),
    Case(
        "g_inline",
        "shared-mutable",
        "inline int g_inline = 0;",
        "a C++17 inline variable",
    ),
    Case(
        "g_attr",
        "shared-mutable",
        "[[maybe_unused]] int g_attr = 0;",
        "a leading attribute",
    ),
    Case(
        "g_elaborated",
        "shared-mutable",
        "struct Counter { int n; };\nstruct Counter g_elaborated;",
        "an elaborated-type-specifier",
    ),
    Case(
        "g_c_linkage",
        "shared-mutable",
        'extern "C" { int g_c_linkage; }',
        'inside `extern "C"`, which is a scope of its own - it was once '
        "refused as a scope the checker could not classify",
    ),
    Case(
        "g_extern",
        "shared-mutable",
        "extern int g_extern;",
        "a declaration with no definition here: still shared state, and the "
        "definition is somebody's",
    ),
    Case(
        "g_file_static",
        "shared-mutable",
        "static int g_file_static = 0;",
        "internal linkage changes nothing - one translation unit, many workers",
    ),
    Case(
        "g_volatile",
        "shared-mutable",
        "volatile int g_volatile = 0;",
        "volatile is not const and is not a synchronisation primitive",
    ),
    Case(
        "g_constinit",
        "shared-mutable",
        "constinit int g_constinit = 0;",
        "constinit fixes WHEN it is initialised, not whether it can be written",
    ),
    Case(
        "g_slot",
        "shared-mutable",
        "static union { int g_slot; };",
        "AN ANONYMOUS UNION INJECTS ITS MEMBERS into the scope around it, so "
        "this is a namespace-scope variable that libclang models as a FIELD - "
        "the C0a false negative the whole checker exists to refuse",
    ),
    Case(
        "g_tls",
        "thread-local",
        "thread_local int g_tls = 0;",
        "safe by construction, but every one is NAMED so the count is known",
    ),
    Case(
        "g_var_template",
        "unclassifiable-decl",
        "struct Table { int n; };\ntemplate <typename T> Table g_var_template;",
        "libclang models no type for a variable template, so the const "
        "question cannot be put to it - and the checker walked past it. TYPE "
        "INVALID: the first of the four shapes on this one cursor kind",
    ),
    Case(
        "<deduction guide for S>",
        None,
        "template <class T> struct S { S(T); };\nS(int) -> S<int>;",
        "A DEDUCTION GUIDE IS NOT AN OBJECT, and it is exposed as the same "
        "bare unmodelled declaration with a name as the variable template "
        "above - so it was reported as shared mutable state, advising the "
        "author to make an object const that is not an object. TYPE "
        "FUNCTIONPROTO, which is what separates it from the other three",
    ),
    # --- namespace scope, accepted -----------------------------------------
    Case("kConst", None, "constexpr double kConst = 1.0;", "a compile-time constant"),
    Case(
        "kSpecifiersReordered",
        None,
        "constexpr static int kSpecifiersReordered = 2;",
        "the specifiers in the other order",
    ),
    Case(
        "kNamespaceConst",
        None,
        "const double kNamespaceConst = 3.0;",
        "a const object, initialised before main",
    ),
    Case(
        "g_const_ptr",
        None,
        "double *const g_const_ptr = nullptr;",
        "the pointer trap the OTHER way round: the object itself is const",
    ),
    Case(
        "kNames",
        None,
        'const char *const kNames[] = {"a", "b"};',
        "a const array of const pointers",
    ),
    Case(
        "kAlignedConst",
        None,
        "alignas(64) constexpr double kAlignedConst[2] = {1.0, 2.0};",
        "alignas in front of a constant",
    ),
    Case(
        "kInlineConst",
        None,
        "inline constexpr int kInlineConst = 4;",
        "inline constexpr",
    ),
    Case(
        "kTable",
        None,
        "struct Table { int n; };\nconst Table kTable = {1};",
        "a const object of class type",
    ),
    Case(
        "kAliasRow",
        None,
        "using ConstRow = const double[3];\nConstRow kAliasRow = {1.0, 2.0, 3.0};",
        "CONST THROUGH AN ALIAS, and an array with it. libclang's const test "
        "does not look through sugar, and canonicalising HOISTS the element's "
        "const onto the array - so this row fails under either half-fix",
    ),
    Case(
        "kAliasScalar",
        None,
        "typedef const int ConstInt;\nConstInt kAliasScalar = 7;",
        "the same trap without the array",
    ),
    Case(
        "kTableRef",
        None,
        "const int kBase = 1;\nconst int &kTableRef = kBase;",
        "a reference to a const object: it cannot be rebound, so it is the "
        "read-only thing it names",
    ),
    Case(
        "kHandler",
        None,
        "void (*const kHandler)(int) = nullptr;",
        "a const POINTER TO FUNCTION - the const is inside the declarator, "
        "which is why the text scan reported it and could not help it",
    ),
    Case(
        "kScale",
        None,
        "template <typename T> constexpr T kScale = T(2);",
        "a constexpr variable template: no type to ask, but the tokens are the "
        "declaration's own and they say constexpr",
    ),
    Case(
        "kAcceptedLinkage",
        None,
        'extern "C" { const int kAcceptedLinkage = 5; }',
        'an `extern "C"` const object: the twin of the refused one above',
    ),
    Case(
        "kAnonConst",
        None,
        "const struct { int depth; } kAnonConst = {1};",
        "AN UNNAMED STRUCT DECLARING AN OBJECT is not an anonymous record: "
        "clang_Cursor_isAnonymous is true of both shapes and cannot tell them "
        "apart, which is why the checker asks isAnonymousRecordDecl instead",
    ),
    Case(
        "depth",
        None,
        "const struct { int depth; } kAnonConst = {1};",
        "...and its field is an ordinary member of that object, not a name in "
        "the namespace",
    ),
    Case(
        "kMacroConst",
        None,
        "#define NSE_KONST(name) constexpr double name = 1.0\nNSE_KONST(kMacroConst);",
        "a constant out of a MACRO. The tokens are the macro's and are not "
        "trusted, so `constexpr` is not believed - but constexpr implies a "
        "const object type, and THAT question the AST answers",
    ),
    # --- class scope --------------------------------------------------------
    Case(
        "s_instances",
        "shared-mutable",
        "struct Holder { static int s_instances; };",
        "a non-const static data member",
    ),
    Case(
        "s_pool",
        "shared-mutable",
        "template <class T> struct Holder { static T s_pool; };",
        "the same inside a class template, where the type is dependent",
    ),
    Case(
        "kShared",
        None,
        "struct Holder { static const int kShared; };",
        "a class static const: read-only, initialised before main",
    ),
    Case(
        "kCapacity",
        None,
        "struct Holder { static constexpr int kCapacity = 8; };",
        "a class static constexpr",
    ),
    Case(
        "cache_",
        "mutable-member",
        "struct Holder { mutable double cache_ = 0.0; };",
        "THE ONE MEMBER A CONST METHOD CAN WRITE, and every transport call is "
        "a const method on a shared object. Not allowlistable",
    ),
    Case(
        "cache_",
        "mutable-member",
        "template <class T> struct Holder { mutable T cache_; };",
        "the same in a class template",
    ),
    Case(
        "per_object_",
        None,
        "struct Holder { double per_object_ = 0.0; };",
        "an ordinary member: shared, but a const method cannot write it",
    ),
    Case(
        "tag_",
        None,
        "struct Holder { union { int tag_; double weight_; }; };",
        "an anonymous union inside a NAMED class injects into the class, so "
        "its members are ordinary members",
    ),
    # --- function scope -----------------------------------------------------
    Case(
        "local",
        None,
        "double f(double x) { double local = x; return local; }",
        "a per-call local: nobody's but the caller's",
    ),
    Case(
        "calls",
        "function-local-static",
        "int f() { static int calls = 0; return ++calls; }",
        "the magic static: initialised by whichever worker gets there first",
    ),
    Case(
        "kTable",
        "function-local-static-const",
        "int f() { static const int kTable[] = {1, 2, 3}; return kTable[0]; }",
        "a CONST function-local static, which is a different answer from the "
        "one above - `function-local static` is a prefix of this verdict's "
        "wording, and substring matching once passed a checker that confused "
        "the two",
    ),
    Case(
        "mine",
        "thread-local",
        "int f() { static thread_local int mine = 0; return ++mine; }",
        "one per thread, and still named in the rules file",
    ),
    Case(
        "kLocalConst",
        None,
        "double f() { static constexpr double kLocalConst = 0.5; return kLocalConst; }",
        "a constant inside a function is not state",
    ),
    Case(
        "last",
        "function-local-static",
        "auto step = [](double v) { static double last = 0.0; last = v; return last; };",
        "a static inside a LAMBDA body",
    ),
    Case(
        "instances",
        "function-local-static",
        "template <typename T> T never_called() { static T instances{}; "
        "return instances; }",
        "a static inside a template that is never instantiated",
    ),
    Case(
        "deep",
        "function-local-static",
        "int f(int q) { if (int r = q; r) { static int deep = 0; return ++deep; } "
        "return 0; }",
        "a static inside an if-init's nested block",
    ),
    Case(
        "hidden_cache",
        "function-local-static",
        "#define NSE_CACHE(name) static double name = 0.0\n"
        "double f() { NSE_CACHE(hidden_cache); return hidden_cache; }",
        "A STATIC HIDDEN IN A MACRO. No text scan can see this one - the token "
        "`static` is not on the line and the name is not in the source at all",
    ),
    Case(
        "[x, y]",
        "unclassifiable-decl",
        "struct P { int a; int b; };\n"
        "int f() { static auto [x, y] = P{1, 2}; return x + y; }",
        "A STATIC STRUCTURED BINDING, as libclang spells the decomposition. No "
        "type to ask (TYPE AUTO, the third shape), at a scope every worker "
        "shares",
    ),
    Case(
        "[x, y]",
        None,
        "struct P { int a; int b; };\nint f() { auto [x, y] = P{1, 2}; return x + y; }",
        "the PER-CALL twin, which is the shape the real engine uses in six "
        "places: identical declaration, different storage duration",
    ),
    Case(
        "x",
        None,
        "struct P { int a; int b; };\n"
        "int f() { static auto [x, y] = P{1, 2}; return x + y; }",
        "one NAME inside a static binding. libclang hands the names over as "
        "well as the decomposition and reports no storage class for them; the "
        "scan reports the decomposition once and drops these, so a verdict "
        "here would be the same construct counted twice. THE FOURTH SHAPE, and "
        "the one that shows the type test is not a proxy for the others: its "
        "type is the CONCRETE element type (INT), not the AUTO of the "
        "decomposition it belongs to",
    ),
    # --- the two caps, pinned AT THE MEASURED BOUNDARY -----------------------
    # A row past the edge would pin that a cap exists and not where it is, which
    # is the half of the answer that cannot drift. Both caps are named constants
    # in classify.py, both change an ANSWER when they bite, and both change it
    # in the safe direction - see docs/edge_cases.txt.
    Case(
        "kNine",
        None,
        "template <"
        + ", ".join(f"typename T{i}" for i in range(9))
        + "> constexpr int kNine = 1;",
        "NINE TEMPLATE PARAMETERS FIT under the 32-token cap on a "
        "declaration's leading tokens, so `constexpr` is read and the constant "
        "is accepted",
    ),
    Case(
        "kTen",
        "unclassifiable-decl",
        "template <"
        + ", ".join(f"typename T{i}" for i in range(10))
        + "> constexpr int kTen = 1;",
        "TEN DO NOT. The scan gives up before it reaches the name, so the "
        "tokens are not trusted to describe this declaration, `constexpr` is "
        "not believed, and a compile-time constant is refused. A false "
        "positive in the safe direction, and the boundary is here",
    ),
    Case(
        "slot",
        "shared-mutable",
        "static " + "union { " * 15 + "int slot; double alt;" + " };" * 15,
        "FIFTEEN NESTED ANONYMOUS UNIONS still reach the namespace around "
        "them, so the ordinary const question is asked and this one is refused "
        "for being writable - the right answer, for the right reason",
    ),
    Case(
        "slot",
        "anonymous-union-member",
        "static " + "union { " * 16 + "int slot; double alt;" + " };" * 16,
        "SIXTEEN DO NOT. The climb gives up, the scope comes back unknown, and "
        "the same object is refused under the cap's answer instead. Same "
        "direction as the token cap: a refusal either way here, and an "
        "acceptance turning into a refusal at class scope below",
    ),
    Case(
        "slot",
        None,
        "struct Holder { "
        + "union { " * 15
        + "int slot; double alt;"
        + " };" * 15
        + " };",
        "THE SAME BOUNDARY WHERE IT COSTS SOMETHING: inside a named class the "
        "climb lands on the class, so these are ordinary members and accepted",
    ),
    Case(
        "slot",
        "anonymous-union-member",
        "struct Holder { "
        + "union { " * 16
        + "int slot; double alt;"
        + " };" * 16
        + " };",
        "...and at sixteen the same ordinary member is REFUSED. This is the "
        "pair that shows what the cap costs - an acceptance becoming a "
        "refusal, never the reverse. (The const-member spelling next.txt "
        "quotes cannot be used here: a union with a const member has a deleted "
        "default constructor, so at namespace scope it does not compile)",
    ),
    # --- a declaration context this checker does not model -------------------
    Case(
        "counter",
        "unclassifiable-scope",
        "@interface Probe\n- (int) tick;\n@end\n"
        "@implementation Probe\n"
        "- (int) tick { static int counter = 0; return ++counter; }\n"
        "@end\n",
        "A `static` INSIDE AN OBJECTIVE-C METHOD BODY. libclang models the "
        "method as OBJC_INSTANCE_METHOD_DECL, which is none of namespace, "
        "class or function, so the checker refuses rather than guessing - and "
        "that is the whole point of the branch: it exists for a declaration "
        "context libclang models and this checker does not. THE CONSTRUCT "
        "CANNOT REACH THE ENGINE (nothing here is Objective-C, and the scan "
        "parses `-x c++`), and the row is still worth having: what it pins is "
        "that an unknown context is REFUSED, which is the direction that "
        "cannot report clean over code it did not understand. The roster "
        "called this code undrivable until it was driven; its stated reason "
        "was that no C++20 spelling reaches it, which is still true - what "
        "was wrong was concluding the code could not be driven at all",
        language="objective-c++",
    ),
    Case(
        "cached",
        "anonymous-union-member",
        "int f() { static union { int cached; }; return ++cached; }",
        "an anonymous union INSIDE A FUNCTION: the `static` sits on the union "
        "and libclang reports no storage class for the field, so a per-call "
        "one cannot be told from a shared one. Refused, not guessed",
    ),
]

# ---------------------------------------------------------------------------
# THE RULES-FILE TABLE. Same idea, different module: one malformed spelling per
# row, and the code it must be refused under. Every one of these was a
# subprocess before this file existed.
#
# A ROW'S PAYLOAD MAY BE BYTES, and one row needs it to be: a file that is not
# valid UTF-8 cannot be spelled as a `str` at all, so writing every row through
# `encoding="utf-8"` made the read's own failure unreachable from this table -
# which is where it stayed until it produced a traceback and the findings exit
# code in front of somebody. One field, and the table stays the place these
# live.
# ---------------------------------------------------------------------------
RULES_CASES: list[tuple[str, str | bytes, str | None]] = [
    (
        "a well-formed file",
        "[allowlist]\nengine/src/a.cpp|thing|because\n"
        "[unscanned]\nengine/src/b.cpp|3-9|the Windows branch\n",
        None,
    ),
    (
        "comments and blank lines",
        "# a comment\n\n[allowlist]\n\n# another\nengine/src/a.cpp|thing|because\n",
        None,
    ),
    ("an unknown section", "[nonsense]\n", "rules-unknown-section"),
    (
        "an entry before any section header",
        "engine/src/a.cpp|thing|because\n",
        "rules-orphan-entry",
    ),
    (
        "two fields where three are wanted",
        "[allowlist]\na.cpp|thing\n",
        "rules-field-count",
    ),
    ("four fields", "[allowlist]\na.cpp|thing|why|extra\n", "rules-field-count"),
    ("an empty field", "[allowlist]\na.cpp||why\n", "rules-empty-field"),
    ("a reason nobody wrote", "[allowlist]\na.cpp|thing|\n", "rules-empty-field"),
    (
        "a line range that is not one",
        "[unscanned]\na.cpp|3to9|why\n",
        "rules-line-range",
    ),
    (
        "line numbers that are not numbers",
        "[unscanned]\na.cpp|a-b|why\n",
        "rules-line-range",
    ),
    (
        "the same object allowlisted twice",
        "[allowlist]\na.cpp|thing|one\na.cpp|thing|two\n",
        "rules-duplicate",
    ),
    (
        "the same region declared twice",
        "[unscanned]\na.cpp|3-9|one\na.cpp|3-9|two\n",
        "rules-duplicate",
    ),
    ("a file with no entries at all", "[allowlist]\n[unscanned]\n", "rules-empty"),
    ("an empty file", "", "rules-empty"),
    (
        "a reason that is not valid UTF-8",
        b"[allowlist]\na.cpp|thing|caf\xe9 - one byte of latin-1\n",
        "rules-unreadable",
    ),
]


class Report:
    def __init__(self) -> None:
        self.failures: list[str] = []
        self.passes = 0
        self.codes_seen: set[str] = set()

    def check(self, condition: bool, what: str, detail: str = "") -> None:
        if condition:
            self.passes += 1
        else:
            self.failures.append(f"{what}\n      {detail}" if detail else what)


def parse_snippet(source: str, language: str = "c++") -> ci.TranslationUnit:
    """One snippet, in memory, with no headers and nothing on disk.

    `unsaved_files` is what keeps this honest: the file never exists, so a row
    cannot accidentally pick up something a previous row left behind.

    The LANGUAGE is a parameter for the one row that needs it (see Case), and
    the file name follows it: clang decides nothing from the name here - `-x`
    does - but a `.mm` for Objective-C++ keeps a failure legible.
    """
    name = "probe.mm" if language == "objective-c++" else "probe.cpp"
    index = ci.Index.create()
    return index.parse(
        name,
        args=["-x", language, "-std=c++20", "-w"],
        unsaved_files=[(name, source)],
    )


DECLARATION_KINDS = (
    ci.CursorKind.VAR_DECL,
    ci.CursorKind.FIELD_DECL,
    ci.CursorKind.UNEXPOSED_DECL,
)


def find_declaration(tu: ci.TranslationUnit, name: str) -> ci.Cursor | None:
    """The first declaration cursor spelled `name`, anywhere in the snippet."""
    found: list[ci.Cursor] = []

    def walk(cursor: ci.Cursor) -> None:
        for child in cursor.get_children():
            if child.kind in DECLARATION_KINDS and child.spelling == name and not found:
                found.append(child)
            walk(child)

    walk(tu.cursor)
    return found[0] if found else None


def run_declarations(report: Report) -> float:
    """Every row of the classification table. Returns the seconds it took."""
    started = time.perf_counter()
    for case in DECLARATIONS:
        tu = parse_snippet(case.source, case.language)
        # A SNIPPET THAT DOES NOT COMPILE IS A ROW THAT TESTS NOTHING: a
        # partial AST is exactly what an empty one looks like, which is the
        # same argument the checker itself makes about a broken translation
        # unit. So it is asserted per row rather than assumed.
        broken = [
            f"{d.location.line}: {d.spelling}"
            for d in tu.diagnostics
            if d.severity >= ci.Diagnostic.Error
        ]
        report.check(
            not broken,
            f"the snippet for `{case.name}` does not compile",
            "; ".join(broken) + f"\n      {case.source}",
        )
        if broken:
            continue
        cursor = find_declaration(tu, case.name)
        report.check(
            cursor is not None,
            f"no declaration called `{case.name}` in its own snippet",
            case.source,
        )
        if cursor is None:
            continue
        answer = verdict(cursor)
        report.check(
            answer == case.code,
            f"`{case.name}` was classified {answer!r}, wanted {case.code!r}",
            f"{case.note}\n      {case.source}",
        )
        if answer is not None:
            report.codes_seen.add(answer)
    return time.perf_counter() - started


def run_rules(report: Report, tmp: Path) -> None:
    """Every row of the rules-file table, through the real parser."""
    path = tmp / "rules.txt"
    for label, text, want in RULES_CASES:
        if isinstance(text, bytes):
            path.write_bytes(text)
        else:
            path.write_text(text, encoding="utf-8")
        got: str | None = None
        try:
            rules_module.read_rules(path)
        except Refusal as refused:
            got = refused.code
        report.check(
            got == want,
            f"{label}: refused as {got!r}, wanted {want!r}",
            str(text).replace("\\n", " / ").replace("\n", " / "),
        )
        if got is not None:
            report.codes_seen.add(got)


def run_paths(report: Report, tmp: Path) -> None:
    """WHICH FILES THE VERDICT IS ABOUT, asked of the two functions that decide.

    `relative` names an engine file and `foreign_include` says why an include
    the roots cannot name is a blind spot; between them they are the whole of
    "is this the engine's code?", and all three of G2b-C0b's holes were wrong
    answers from that question. They need a path and sometimes a symlink -
    never a parse and never a subprocess - so the shapes are enumerated here,
    beside the classifier, and the scenarios keep proving the checker actually
    ASKS at the right moments.
    """
    repo = tmp / "repo"
    for part in (
        "engine/include/nse",
        "engine/src/data",
        "engine/includes",
        "engine/src_generated",
        "app",
    ):
        (repo / part).mkdir(parents=True, exist_ok=True)
    outside = tmp / "outside"
    outside.mkdir(exist_ok=True)
    (repo / "engine/include/linked").symlink_to(outside, target_is_directory=True)
    # The same shape OUTSIDE the roots, for the arm that answers "not my
    # business": spelled inside the repository, outside the scan roots, and
    # resolving outside the repository too.
    (repo / "app/linked").symlink_to(outside, target_is_directory=True)
    view = tmp / "view"
    if not view.exists():
        view.symlink_to(repo, target_is_directory=True)

    named = {
        "engine/include/nse/geometry.hpp": "engine/include/nse/geometry.hpp",
        "engine/src/data/mapped_file.cpp": "engine/src/data/mapped_file.cpp",
        # INSIDE THE REPOSITORY, OUTSIDE THE ROOTS: not the checker's subject,
        # and the reason `foreign_include` exists to refuse it at an include.
        "app/main.cpp": None,
        # A PATH BOUNDARY, NOT A STRING PREFIX. `engine/includes/` starts with
        # `engine/include`, and a prefix test would have swallowed it.
        "engine/includes/stray.hpp": None,
        "engine/src_generated/gen.cpp": None,
    }
    misnamed = [
        f"{path} -> {scan.relative(repo, str(repo / path))!r}, wanted {want!r}"
        for path, want in named.items()
        if scan.relative(repo, str(repo / path)) != want
    ]
    report.check(
        not misnamed,
        f"{len(misnamed)} engine path(s) named wrongly",
        "\n      ".join(misnamed),
    )
    report.check(
        scan.relative(repo, "/usr/include/c++/13/vector") is None,
        "a system header is not an engine file",
        str(scan.relative(repo, "/usr/include/c++/13/vector")),
    )
    # THE WHOLE REPOSITORY REACHED THROUGH A SYMLINK. Both sides of the
    # coverage comparison resolve, so a file reached this way is the same
    # string as the one the glob found - which is what stops every file
    # looking uncovered.
    report.check(
        scan.relative(repo, str(view / "engine/src/data/mapped_file.cpp"))
        == "engine/src/data/mapped_file.cpp",
        "a file reached through a symlinked repository must still be named",
        str(scan.relative(repo, str(view / "engine/src/data/mapped_file.cpp"))),
    )

    includes = {
        # A system header: pruned, and rightly.
        "/usr/include/c++/13/vector": None,
        # A REPOSITORY FILE OUTSIDE THE ROOTS, compiled into an engine unit.
        # Its declarations are shared by every worker and nothing scanned it.
        str(repo / "app/leak.hpp"): "outside-roots",
        # SPELLED UNDER A ROOT, RESOLVING OUT OF THE REPOSITORY - the shape
        # enumeration cannot see, because the glob does not follow directory
        # symlinks. The test is lexical against the spelling on purpose.
        str(repo / "engine/include/linked/elsewhere.hpp"): "resolves-outside",
        # SPELLED INSIDE THE REPOSITORY, OUTSIDE THE ROOTS, AND RESOLVING
        # OUTSIDE IT TOO. Neither refusal applies: the file the unit actually
        # compiled is not the repository's, so it is a foreign header like any
        # other, and the checker has nothing to say about it.
        str(repo / "app/linked/elsewhere.hpp"): None,
    }
    misjudged = [
        f"{name} -> {scan.foreign_include(repo, name)!r}, wanted {want!r}"
        for name, want in includes.items()
        if scan.foreign_include(repo, name) != want
    ]
    report.check(
        not misjudged,
        f"{len(misjudged)} out-of-root include(s) judged wrongly",
        "\n      ".join(misjudged),
    )


def run_absent(report: Report, tmp: Path) -> None:
    """THE TWO QUESTIONS ABOUT SOMETHING THAT IS NOT THERE.

    Both are arms that exist so a failure has a name rather than a traceback,
    and neither had been asked: a source clang cannot open at all (the parse
    raises before there is a translation unit to read diagnostics off, which is
    a different path from the ordinary "this file has errors in it"), and the
    None arm of the classifier's one public predicate, which is what a cursor
    with no semantic parent comes back as.
    """
    result = scan.scan_translation_unit(
        (str(tmp), str(tmp / "engine/src/does_not_exist.cpp"), "")
    )
    report.check(
        [entry.code for entry in result.errors] == ["parse-error"]
        and not result.findings,
        "a source that cannot be opened at all must be a reported parse error",
        f"errors={result.errors} findings={result.findings}",
    )
    for entry in result.errors:
        report.codes_seen.add(entry.code)
    report.check(
        is_injecting_record(None) is False,
        "no cursor at all does not inject anything into any scope",
        str(is_injecting_record(None)),
    )


def run_environment(report: Report) -> None:
    """The refusals that are functions of a string or a path, asked directly.

    These belong here rather than in the scenarios for the same reason the
    classifier does: none of them needs a tree, a parse or a process, and the
    two that reach the CLI are driven there as well - what a shell learns from
    the exit code is a different question from what the function decides.
    """
    reads = {
        "clang version 18.1.1": 18,
        "Ubuntu clang version 14.0.0-1ubuntu1.1": 14,
        "Homebrew clang version 21.1.0 (git.example)": 21,
        "clang version 9.0.1-16": 9,
        "clang version trunk": 0,
        "": 0,
    }
    misread = [
        f"{text!r} -> {environment.major_from_version_text(text)}, wanted {want}"
        for text, want in reads.items()
        if environment.major_from_version_text(text) != want
    ]
    report.check(
        not misread,
        f"{len(misread)} version string(s) read wrongly",
        "\n      ".join(misread),
    )

    # THE RESOURCE DIRECTORY'S MAJOR IS A PATH QUESTION, and it is only ever a
    # DIAGNOSIS - it never gates anything - so what matters is that it reads
    # the shapes clang actually produces and says 0 rather than guessing.
    majors = {
        "/usr/lib/llvm-18/lib/clang/18": 18,
        "/usr/lib/clang/16.0.6": 16,
        "/opt/homebrew/Cellar/llvm/21.1.0/lib/clang/21": 21,
        "/nowhere/at/all": 0,
    }
    misjudged = [
        f"{path} -> {environment.resource_dir_major(path)}, wanted {want}"
        for path, want in majors.items()
        if environment.resource_dir_major(path) != want
    ]
    report.check(
        not misjudged,
        f"{len(misjudged)} resource directory path(s) read wrongly",
        "\n      ".join(misjudged),
    )


def run_roster(report: Report) -> None:
    """Every code this driver owns was provoked, and none of it owns nothing.

    The table lives in check_thread_safety_selftest.py, which is where the
    whole surface is declared; this asserts THIS driver's half of it. Between
    the two, a code the checker can emit and nothing provokes is a failure
    rather than a quiet gap.
    """
    owed = codes_owned_by("unit")
    report.check(
        set(CODE_HOMES) == CODES,
        "the code ownership table must name exactly the checker's codes",
        f"table-only: {sorted(set(CODE_HOMES) - CODES)}, "
        f"checker-only: {sorted(CODES - set(CODE_HOMES))}",
    )
    report.check(
        not owed - report.codes_seen,
        "a code this driver owns was never provoked",
        ", ".join(sorted(owed - report.codes_seen)),
    )
    report.check(
        not report.codes_seen - CODES,
        "a row produced a code the checker does not declare",
        ", ".join(sorted(report.codes_seen - CODES)),
    )


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.parse_args(argv)

    environment.bind_libclang_extras()
    report = Report()
    seconds = run_declarations(report)
    with tempfile.TemporaryDirectory(prefix="nse-thread-safety-units-") as text:
        run_rules(report, Path(text))
        run_paths(report, Path(text))
        run_absent(report, Path(text))
    run_environment(report)
    run_roster(report)

    if report.failures:
        print(
            "check_thread_safety_units.py: the classifier no longer answers "
            f"what it must - {len(report.failures)} failure(s):\n"
        )
        for failure in report.failures:
            print(f"  * {failure}")
        return 1
    print(
        f"thread-safety classifier units: {report.passes} assertions over "
        f"{len(DECLARATIONS)} declarations and {len(RULES_CASES)} rules files, "
        f"all green. [{seconds:.2f} s of parsing, no tree and no subprocess]"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
