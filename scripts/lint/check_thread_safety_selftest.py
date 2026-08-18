#!/usr/bin/env python3
"""check_thread_safety_selftest.py - the checker still refuses what it claims to.

A checker that has quietly stopped checking reports exactly what a clean tree
reports, which is the failure this whole family of cases exists to prevent - so
the checker gets one of its own. Its predecessor's self-test was written after
the scan silently stopped reading a file half way down and called the rest
clean; the same lesson applies to an AST query, which can stop seeing things for
its own reasons (a pruned subtree, a parse that failed and was not noticed, a
`#if` branch that was never compiled).

WHAT THIS FILE TESTS, NOW THAT THERE ARE TWO DRIVERS. This one is about REACH
and EXIT CODES: which files the checker's verdict is even about, what happens
when it cannot see one, and what a shell learns from running it. The
CLASSIFIER - what one declaration means - is check_thread_safety_units.py,
which asks the same questions in-process at a thousandth of the cost. Every
scenario here needs the tree, the process boundary, or both; anything that does
not belongs in the units.

HOW THE EXPECTATIONS ARE WRITTEN, AND WHY THEY NAME CODES. Every construct
below lives in a synthetic engine tree built in a temporary directory, and a
line that MUST be reported carries a trailing `// EXPECT[code]` marker naming
the verdict code it deserves. The test requires the checker's findings to be
EXACTLY the marked lines - set equality, not containment - and each one to
carry its marked code. The same comparison therefore catches three different
failures: a construct that went unseen, a line reported that should not have
been, and a construct reported under the wrong answer.

THE CODES ARE READ OUT OF `--format json`, and nothing here matches on English.
That is not tidiness. This project rewords prose until it is right, so a test
pinned to the wording cannot tell a better sentence from a broken check - and
substring matching had already produced a false pass: `function-local static`
is a PREFIX of `function-local static const object`, so a checker that called
every function-local static a const one satisfied the verdict comparison. Codes
have no prefixes and no synonyms. The English is asserted in exactly one way,
in scenario_renderings: that there is some of it, one line per entry.

The synthetic tree is deliberately not a copy of the engine: it is ~50 tiny
files that parse in about a second, where a copy of the real tree costs twenty.
What the real tree proves is that the checker works on real code, and the lint
job proves that immediately before this runs, by scanning it. What THIS proves
is that a green result means something. One real-tree scenario is kept anyway
(skip it with `--no-real-tree`): a single static injected into a real engine
source, which is the only way to show the whole thing wired together end to end
rather than over a toy.

Usage:
    scripts/lint/check_thread_safety_selftest.py [--no-real-tree]

Exit status is 0 when every scenario behaved, 1 otherwise.
"""

from __future__ import annotations

import argparse
import contextlib
import io
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
CHECKER = HERE / "check_thread_safety.py"
REAL_REPO = HERE.parent.parent
REAL_RULES = HERE / "thread_safety_rules.txt"

sys.path.insert(0, str(HERE))

import check_thread_safety as command  # noqa: E402
from thread_safety import environment, scan  # noqa: E402
from thread_safety import report as report_module  # noqa: E402
from thread_safety import rules as rules_module  # noqa: E402
from thread_safety.result import CODES, Refusal  # noqa: E402

# ---------------------------------------------------------------------------
# WHERE EVERY CODE IS DRIVEN, DECLARED RATHER THAN COUNTED.
#
# check_thread_safety.CODES is the checker's interface, and an interface with
# an untested member is a claim nobody has checked. So each code names the
# driver that provokes it - this file's scenarios, or the unit driver - and
# anything driven by NEITHER has to say why in writing, in the same shape the
# rules file's [unscanned] declarations do. Both drivers assert their own half
# against this table, and the table against CODES, so a new code added to the
# checker fails both until somebody decides where it is tested.
#
# THERE ARE NO EXEMPTIONS LEFT, and the two that stood here are worth a
# sentence each, because a roster that excuses a code on a false premise is
# worse than one with a gap - it says the gap was examined.
#   libclang-missing      was "raised at import, before argparse, so the only
#                         way to provoke it is to uninstall the bindings this
#                         file needs to run". True of THIS process and not of a
#                         child: scenario_libclang_missing shadows clang.cindex
#                         on a subprocess's PYTHONPATH. What the scenario can
#                         assert is narrower than a code - nothing emits the
#                         string, because the refusal happens before there is a
#                         Result to carry one - so it pins the exit code and
#                         the stream split, and records the code by hand.
#   unclassifiable-scope  was "no C++20 spelling reaches it", which is STILL
#                         TRUE and stays true; what was wrong is the conclusion
#                         drawn from it. A `static` inside an Objective-C
#                         method body is a VarDecl whose semantic parent is
#                         none of namespace, class or function, and the unit
#                         driver parses one as objective-c++ in 11 ms. The
#                         construct cannot occur in the engine, which is the
#                         point of the branch rather than an argument against
#                         testing it.
# ---------------------------------------------------------------------------
CODE_HOMES: dict[str, str] = {
    # The classifier: one declaration in, one code out. Driven both ways - the
    # units enumerate them, the scenarios prove they survive a real tree.
    "shared-mutable": "both",
    "thread-local": "both",
    "function-local-static": "both",
    "function-local-static-const": "both",
    "mutable-member": "both",
    "unclassifiable-decl": "both",
    "anonymous-union-member": "both",
    "unclassifiable-scope": "unit",
    # The rules file, against what was found.
    "mutable-not-allowlistable": "scenario",
    "allowlist-unused": "scenario",
    "allowlist-ambiguous": "scenario",
    "undeclared-skip": "scenario",
    "stale-skip": "scenario",
    # The checker could not see the tree.
    "parse-error": "scenario",
    "foreign-include": "scenario",
    "unnamable-source": "scenario",
    "uncovered-source": "scenario",
    "checker-crash": "scenario",
    # The checker could not start.
    "libclang-missing": "scenario",
    "libclang-incomplete": "scenario",
    "libclang-unreadable-version": "scenario",
    "libclang-too-old": "scenario",
    "clang-not-found": "scenario",
    "resource-dir-failed": "scenario",
    "resource-dir-empty": "scenario",
    "resource-dir-missing": "scenario",
    "missing-scan-root": "scenario",
    "directory-symlink": "scenario",
    "source-floor": "scenario",
    "rules-missing": "scenario",
    "rules-unreadable": "unit",
    "rules-unknown-section": "both",
    "rules-orphan-entry": "unit",
    "rules-field-count": "both",
    "rules-empty-field": "unit",
    "rules-line-range": "unit",
    "rules-duplicate": "unit",
    "rules-empty": "scenario",
}


def codes_owned_by(driver: str) -> set[str]:
    """Every code this driver is answerable for ("scenario" or "unit")."""
    return {code for code, home in CODE_HOMES.items() if home in (driver, "both")}


# ---------------------------------------------------------------------------
# The constructs. Every `// EXPECT` line must be reported, and nothing else may
# be. The comment after each says which spelling of C++ it stands for - most of
# them are gaps that were found in the TEXT scan this checker replaced, one per
# review pass, and they are kept here because a rewrite that reopened one would
# otherwise look exactly like a rewrite that closed them all.
#
# THE UNIT TABLE ASKS THE SAME QUESTIONS WITHOUT A TREE, and these stay anyway:
# a classifier that is right about a snippet and never reached over a real
# translation unit is a checker that reports clean. The two drivers are not
# duplicates of each other - one asks what a declaration means, the other
# whether the walk ever arrives at it.
# ---------------------------------------------------------------------------
HAZARDS_HPP = """\
#pragma once

#include <functional>
#include <vector>

namespace probe
{

// --- namespace scope: shared by every worker, no keyword to search for ------
std::vector<double> g_bare;                        // EXPECT[shared-mutable]
const double *g_ptr_to_const = nullptr;            // EXPECT[shared-mutable] const binds to the pointee
const double *const *g_outer_ptr = nullptr;        // EXPECT[shared-mutable] const reaches the INNER pointer
std::function<void(int)> g_hook;                   // EXPECT[shared-mutable] a parameter list inside the TYPE
double (*g_fn)(double a) = nullptr;                // EXPECT[shared-mutable] name inside the parentheses
struct Counter { int n; };
struct Counter g_elaborated;                       // EXPECT[shared-mutable] elaborated-type-specifier
::std::vector<double> g_qualified;                 // EXPECT[shared-mutable] leading ::
[[maybe_unused]] std::vector<double> g_attr;       // EXPECT[shared-mutable] leading attribute
alignas(64) double g_aligned[8];                   // EXPECT[shared-mutable] leading alignas
inline std::vector<double> g_inline;               // EXPECT[shared-mutable] C++17 inline variable
thread_local int g_tls = 0;                        // EXPECT[thread-local] safe, but NAMED
std::vector<double> &g_ref_mut = g_bare;           // EXPECT[shared-mutable] a reference to a NON-const

// AN ANONYMOUS UNION INJECTS ITS MEMBERS INTO THE SCOPE AROUND IT, so both of
// these are namespace-scope variables with static storage duration - the
// language requires the `static`, which is what settles their storage without
// a keyword the AST carries. libclang models them as FIELDS, and a checker that
// asked only `is this field mutable?` walked past shared mutable state at
// namespace scope. The twin inside a named class is in accepted.hpp, where it
// really is a member.
static union
{
  int g_slot;                                      // EXPECT[shared-mutable] injected by an anonymous union
  double g_slot_alt;                               // EXPECT[shared-mutable] the union's other arm
};

// The same shape inside a FUNCTION, where it cannot be decided: the `static`
// sits on the union and libclang reports no storage class for the field, so a
// per-call one and a shared one are the same cursor. Refused, not guessed.
inline int anon_local()
{
  static union { int cached; };                    // EXPECT[anonymous-union-member] storage unreadable
  return ++cached;
}

// DECLARATIONS LIBCLANG DOES NOT MODEL. Both come back as a bare "unexposed"
// declaration with a name and no type, so the const test cannot be put to
// them - and the checker walked straight past both until it was taught to
// refuse what it cannot classify. Each is shared mutable state at namespace
// scope, and a tree holding one reported clean.
template <typename T> std::vector<T> g_var_template;  // EXPECT[unclassifiable-decl]
struct Split { int a; int b; };
inline Split split_them() { return Split{1, 2}; }
auto [g_bound_a, g_bound_b] = split_them();        // EXPECT[unclassifiable-decl]

// `extern "C"` is a scope of its own, and reading it as one is what tells the
// two apart: the first is shared state, the second is a const object
// initialised before main, which is accepted. Both were once refused together
// as "a scope this checker could not classify".
extern "C"
{
  int g_c_linkage;                                 // EXPECT[shared-mutable] inside extern "C"
  const int kCLinkage = 3;
}

struct Bar
{
};

// THE VEXING PARSE, WHICH THE TEXT SCAN COULD ONLY REFUSE. Both lines are
// `Type name(OneWord);`. The first declares a function because `Bar` names a
// type; the second declares an object because `g_seed` names a variable. C++
// tells them apart by name lookup, and so, now, does this check.
int g_seed = 0;                                    // EXPECT[shared-mutable] a plain POD global
std::vector<double> from_bar(Bar);
std::vector<double> from_seed(g_seed);             // EXPECT[shared-mutable]

// --- class scope ------------------------------------------------------------
class Holder
{
public:
  static const char *name();                       // a static member FUNCTION
  double cached() const { return cache_; }
  static constexpr int kCapacity = 8;

private:
  mutable double cache_ = 0.0;                     // EXPECT[mutable-member] the hazard
  static int s_instances;                          // EXPECT[shared-mutable] non-const static member
  static const int kShared;                        // a class static const: before main
  double per_object_ = 0.0;
};

// A static inside an inline function in a HEADER - two translation units
// include this, and it must be reported ONCE.
inline int header_counter()
{
  static int calls = 0;                            // EXPECT[function-local-static]
  return ++calls;
}

} // namespace probe
"""

# ---------------------------------------------------------------------------
# THE OTHER HALF, AND IT IS A TEST IN ITS OWN RIGHT: constructs that must NEVER
# be reported. Nearly every one is a FALSE POSITIVE the text scan produced at
# some point - a constant it called shared mutable state, a static member
# function it could not tell from an object, a mutable lambda it advised the
# author to hoist to bind time. They live in their own files so the clean
# scenario can build a tree out of them alone, rather than by cutting lines out
# of the hazards and hoping what is left still compiles.
# ---------------------------------------------------------------------------
ACCEPTED_HPP = """\
#pragma once

#include <functional>
#include <utility>
#include <vector>

namespace probe
{

// AN EMPTY DECLARATION. libclang exposes `;` as an unnamed unmodelled
// declaration, which is the one shape of that cursor kind the walk treats as a
// SCOPE and descends into rather than classifying - a named one is a variable
// template or a structured binding, an unnamed one holds nothing. One line, and
// the branch that reads it had never been reached by a test.
;

constexpr double kConst = 1.0;
constexpr static int kSpecifiersReordered = 2;
const double kNamespaceConst = 3.0;
double *const g_const_ptr = nullptr;
const char *const kNames[] = {"a", "b"};
alignas(64) constexpr double kAlignedConst[2] = {1.0, 2.0};
inline constexpr int kInlineConst = 4;
const std::vector<double> kSharedTable = {1.0, 2.0};

// CONST THAT ARRIVES THROUGH A TYPE ALIAS. libclang's const test is
// QualType::isLocalConstQualified - it does not look through sugar - so all
// three of these reported themselves unqualified and were refused as shared
// mutable state until the question was put to the CANONICAL type. The array is
// the awkward one twice over: canonicalising HOISTS the element's const onto
// the array, which is the opposite of how it is written.
using ConstRow = const double[3];
ConstRow kAliasRow = {1.0, 2.0, 3.0};
typedef const int ConstInt;
ConstInt kAliasScalar = 7;
const std::pair<const char *, int> kConstPairTable[] = {{"a", 1}, {"b", 2}};

// A REFERENCE TO A CONST OBJECT. Same trap as `const double *p` - the const is
// on the pointee, not the object - and the OPPOSITE conclusion, because a
// reference cannot be rebound. The writable twin is in hazards.hpp.
const std::vector<double> &kTableRef = kSharedTable;

// AN UNNAMED STRUCT THAT DECLARES AN OBJECT is not an anonymous record: `depth`
// is a member of kAnonConst, not a name in this namespace. clang_Cursor_is-
// Anonymous is true of both shapes and cannot tell them apart, which is why the
// checker asks clang_Cursor_isAnonymousRecordDecl instead.
const struct
{
  int depth;
} kAnonConst = {1};
// A CONST POINTER TO A FUNCTION. The text scan reported this one and could not
// help it - its `const` is inside the declarator, and the scan classified on
// the leading specifier (docs/edge_cases.txt carried it as an accepted false
// positive). Asking the type settles it: the object is const.
void (*const kHandler)(int) = nullptr;

// A CONSTEXPR VARIABLE TEMPLATE. libclang models no type for it, so the const
// test cannot be asked - but the tokens are the declaration's own and they
// carry `constexpr`, which is the same question the checker already answers
// that way. A compile-time constant is not state, template or not.
template <typename T> constexpr T kScale = T(2);

// An `extern "C"` const object: read-only, initialised before main.
extern "C"
{
  const int kAcceptedLinkage = 5;
}

// Declarations whose parentheses are a parameter list, in the shapes that used
// to be read as objects.
double integrate(const std::vector<double> &xs);
double clamp_to(double);
void configure(const std::function<void(int)> &sink);
const char *label();

struct Options
{
  int depth = 0;
};

double with_defaults(const Options &options = {}, double scale = 1.0);

class Accepted
{
public:
  static const char *name();
  static constexpr int kCapacity = 8;
  double per_object() const { return per_object_; }

private:
  static const int kShared;   // a class static const: initialised before main
  double per_object_ = 0.0;
  // An anonymous union inside a NAMED class. Its members are injected into the
  // class, not into any shared scope, so they are ordinary members and only
  // `mutable` would matter. The namespace-scope twin is in hazards.hpp.
  union
  {
    int tag_;
    double weight_;
  };
};

} // namespace probe
"""

ACCEPTED_CPP = """\
#include "probe/accepted.hpp"

#include <utility>
#include <vector>

namespace probe
{

const int Accepted::kShared = 7;

const char *Accepted::name()
{
  return "accepted";
}

double with_defaults(const Options &options, double scale)
{
  return options.depth * scale;
}

// A mutable LAMBDA is per-call state that no two threads share. Reported as a
// `mutable` member, it was advice that meant nothing for a closure.
double accumulate_them(const std::vector<double> &xs)
{
  double total = 0.0;
  auto add = [total](double x) mutable {
    total += x;
    return total;
  };
  for (double x : xs)
    total = add(x);
  return total;
}

double integrate(const std::vector<double> &xs)
{
  static constexpr double kWeight = 0.5;   // a constant, not state
  double sum = 0.0;                        // a per-call local
  for (double x : xs)
    sum += x * kWeight;
  return sum + kSharedTable[0] + kAlignedConst[0] + kInlineConst;
}

// A PER-CALL STRUCTURED BINDING - the shape the real engine already uses in six
// places. libclang models no type for it either, but it does report storage
// duration, and a per-call local is not shared by anything. Refusing every
// unmodelled declaration outright would have turned all six red.
double first_of(const std::vector<double> &xs)
{
  auto [lo, hi] = std::pair<double, double>{xs.empty() ? 0.0 : xs[0], 1.0};
  return lo * hi * kScale<double>;
}

} // namespace probe
"""

HAZARDS_CPP = """\
#include "probe/hazards.hpp"

#include <utility>
#include <vector>

namespace probe
{
namespace
{
#define NSE_TEST_CACHE(name) static double name = 0.0
} // namespace

// --- function-local statics -------------------------------------------------
double scratch_user(double x)
{
  static std::vector<double> scratch;              // EXPECT[function-local-static]
  static int calls = 0;                            // EXPECT[function-local-static]
  static const int kTable[] = {1, 2, 3};           // EXPECT[function-local-static-const] magic static
  static thread_local std::vector<double> mine;    // EXPECT[thread-local] safe, but NAMED
  static constexpr double kLocalConst = 0.5;
  const double local = x * kLocalConst;
  ++calls;
  scratch.push_back(local);
  mine.push_back(local);
  return local + kTable[0] + scratch.size() + mine.size();
}

// A static hidden in a MACRO. No text scan can see this one: the token `static`
// is not on the line, and the name is not in the source at all.
double macro_user()
{
  NSE_TEST_CACHE(hidden_cache);                    // EXPECT[function-local-static]
  return hidden_cache;
}

// A STATIC STRUCTURED BINDING. The per-call twin in accepted.cpp is silent, so
// what separates them is the storage duration clang reports for the
// decomposition - not the shape of the declaration, which is identical.
// Reported ONCE, as the whole `[...]`: the names inside it are that same
// declaration seen a second time, and libclang hands them over twice over.
double static_binding_user()
{
  static auto [lo, hi] = std::pair<double, double>{1.0, 2.0};  // EXPECT[unclassifiable-decl]
  return lo + hi;
}

// A static inside a LAMBDA body.
double lambda_user(double x)
{
  auto step = [](double v) {
    static double last = 0.0;                      // EXPECT[function-local-static]
    last = v;
    return last;
  };
  return step(x);
}

// A static inside a template that is never instantiated.
template <typename T>
T never_called()
{
  static T instances{};                            // EXPECT[function-local-static]
  return instances;
}

// A static in an out-of-line member function.
const char *Holder::name()
{
  static const char *kName = "holder";             // EXPECT[function-local-static]
  return kName;
}

// The out-of-line DEFINITION of a static member declared in the header. It is
// the same object as that declaration, so it must be reported once, THERE -
// two entries for one object would have the reader fix it twice.
int Holder::s_instances = 0;
const int Holder::kShared = 7;

double use_them(double x)
{
  return scratch_user(x) + macro_user() + lambda_user(x) + header_counter()
         + static_binding_user() + g_var_template<double>.size() + g_bound_a
         + g_c_linkage + kCLinkage;
}

} // namespace probe
"""

# A second unit including the same header, so the header's static is seen twice
# and must still be reported once.
SECOND_CPP = """\
#include "probe/hazards.hpp"

namespace probe
{
int second_user()
{
  return header_counter();
}
} // namespace probe
"""

# A clean unit: nothing here may ever be reported.
CLEAN_CPP = """\
#include <vector>

namespace probe
{
double mean_of(const std::vector<double> &xs)
{
  double total = 0.0;
  for (double x : xs)
    total += x;
  return xs.empty() ? 0.0 : total / static_cast<double>(xs.size());
}
} // namespace probe
"""

# A preprocessor-skipped region: the checker must refuse it until it is declared.
SKIPPED_CPP = """\
namespace probe
{
#if defined(_WIN32)
int platform_id()
{
  static int windows_only = 1;
  return windows_only;
}
#else
int platform_id()
{
  return 0;
}
#endif
} // namespace probe
"""

FILLER_COUNT = 46  # enough that the synthetic tree clears the checker's floor


def build_tree(
    root: Path, *, with_skipped: bool = False, with_hazards: bool = True
) -> None:
    """A synthetic engine: the two scan roots, a floor's worth of files.

    The ACCEPTED half is always there - it is what proves a finding is a finding
    rather than the checker firing at everything - and the HAZARDS half is what
    the clean scenario leaves out.
    """
    include = root / "engine/include/probe"
    src = root / "engine/src/probe"
    include.mkdir(parents=True)
    src.mkdir(parents=True)
    (include / "accepted.hpp").write_text(ACCEPTED_HPP, encoding="utf-8")
    (src / "accepted.cpp").write_text(ACCEPTED_CPP, encoding="utf-8")
    (src / "clean.cpp").write_text(CLEAN_CPP, encoding="utf-8")
    if with_hazards:
        (include / "hazards.hpp").write_text(HAZARDS_HPP, encoding="utf-8")
        (src / "hazards.cpp").write_text(HAZARDS_CPP, encoding="utf-8")
        (src / "second.cpp").write_text(SECOND_CPP, encoding="utf-8")
    if with_skipped:
        (src / "skipped.cpp").write_text(SKIPPED_CPP, encoding="utf-8")
    # Filler, so the source floor is met the honest way rather than by turning
    # it off for the test. Half of them are included by a unit and half are not,
    # which exercises the standalone-parse path for uncovered headers.
    for i in range(FILLER_COUNT):
        (include / f"filler_{i:02d}.hpp").write_text(
            f"#pragma once\nnamespace probe {{ constexpr int kFiller{i:02d} = {i}; }}\n",
            encoding="utf-8",
        )
    body = "".join(
        f'#include "probe/filler_{i:02d}.hpp"\n' for i in range(0, FILLER_COUNT, 2)
    )
    (src / "filler.cpp").write_text(
        body + "namespace probe { int filler_sum() { return kFiller00; } }\n",
        encoding="utf-8",
    )


def write_rules(path: Path, *, allowlist: list[str], unscanned: list[str]) -> None:
    lines = ["[allowlist]", *allowlist, "[unscanned]", *unscanned]
    # A rules file needs at least one entry somewhere; the scenarios that want
    # an empty allowlist still declare something under [unscanned].
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")


MARKER = re.compile(r"//\s*EXPECT\[([^\]]+)\]")


def expected_markers(root: Path) -> dict[tuple[str, int], str]:
    """Every `// EXPECT[code]` line: (path, line number) -> the code owed there.

    THE CODE IS PART OF THE EXPECTATION, not decoration. A checker that
    reported every construct under one verdict would land on exactly the right
    lines and be useless, and this test passed such a checker until the
    mutation run said so: with the thread_local branch disabled, a
    `static thread_local` buffer was still reported - as an ordinary
    function-local static. Same line, wrong answer.
    """
    marked: dict[tuple[str, int], str] = {}
    for path in sorted(root.rglob("*")):
        if path.suffix not in (".hpp", ".cpp", ".inl"):
            continue
        rel = path.relative_to(root).as_posix()
        for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
            found = MARKER.search(line)
            if found:
                marked[(rel, number)] = found.group(1)
    return marked


# ---------------------------------------------------------------------------
# Driving the checker. Every scenario reads the STRUCTURED result: the codes,
# the paths and the lines. Nothing here looks at a sentence.
# ---------------------------------------------------------------------------
def run_raw(
    repo: Path,
    rules: Path,
    extra: list[str] | None = None,
    env: dict[str, str] | None = None,
) -> tuple[int, str, str]:
    """Exit code, stdout and stderr - kept APART, because the split is asserted."""
    command = [
        sys.executable,
        str(CHECKER),
        "--repo",
        str(repo),
        "--rules",
        str(rules),
        "--jobs",
        str(min(8, os.cpu_count() or 1)),
        *(extra or []),
    ]
    done = subprocess.run(
        command,
        capture_output=True,
        text=True,
        check=False,
        env={**os.environ, **(env or {})},
    )
    return done.returncode, done.stdout, done.stderr


def run_checker(
    repo: Path,
    rules: Path,
    extra: list[str] | None = None,
    env: dict[str, str] | None = None,
) -> tuple[int, dict]:
    """The checker's own result object, as `--format json` renders it.

    A payload that will not parse comes back as a result of the same SHAPE
    carrying one entry whose code is `NOT-JSON`. Same shape, deliberately: a
    scenario that then indexes into it fails on its own assertion, naming the
    check that broke, instead of dying of a KeyError three frames down. The
    difference showed up under mutation - writing the JSON to stderr made this
    driver crash rather than report, which is the wrong end of a test.
    """
    code, out, err = run_raw(repo, rules, [*(extra or []), "--format", "json"], env)
    try:
        payload = json.loads(out)
    except ValueError:
        payload = {
            "format": 0,
            "status": "NOT-JSON",
            "exit": code,
            "scan": {
                "sources": 0,
                "units": 0,
                "standalone": 0,
                "clang_version": "",
                "clang_major": 0,
                "resource_dir": "",
            },
            "entries": [
                {
                    "code": "NOT-JSON",
                    "path": "",
                    "line": 0,
                    "column": 0,
                    "last": 0,
                    "name": "",
                    "lines": [],
                    "detail": (out + err)[:600],
                    "message": "the checker printed no JSON on stdout",
                }
            ],
        }
    return code, payload


def codes_of(payload: dict) -> list[str]:
    return [entry["code"] for entry in payload["entries"]]


def entries_of(payload: dict, code: str) -> list[dict]:
    return [entry for entry in payload["entries"] if entry["code"] == code]


def reported_lines(payload: dict) -> dict[tuple[str, int], list[str]]:
    """(path, line) -> EVERY code reported there, so the COUNT can be asserted.

    A LIST AND NOT A STRING, and the difference is a whole assertion. Keyed to a
    single value, a second finding at the same line silently overwrote the
    first - so "ONE CONSTRUCT, ONE FINDING", which is why the structured-binding
    de-duplication exists at all, was not actually pinned by the test that
    looked like it was pinning it. A mutation that reported `[lo, hi]` and then
    `lo` and `hi` as well would have passed. Counting is what catches it.
    """
    found: dict[tuple[str, int], list[str]] = {}
    for entry in payload["entries"]:
        if entry["line"]:
            found.setdefault((entry["path"], entry["line"]), []).append(entry["code"])
    return found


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

    def saw(self, payload: dict) -> dict:
        """Record which codes a run produced, for the roster check at the end."""
        self.codes_seen.update(codes_of(payload))
        return payload


def scenario_hazards(report: Report, tmp: Path) -> None:
    """Every marked construct is reported, at its own line, and nothing else is."""
    root = tmp / "hazards"
    build_tree(root)
    rules = tmp / "hazards-rules.txt"
    write_rules(
        rules, allowlist=[], unscanned=["engine/src/probe/none.cpp|1-2|placeholder"]
    )
    code, payload = run_checker(root, rules)
    report.saw(payload)

    expected = expected_markers(root)
    actual = reported_lines(payload)
    # The placeholder [unscanned] entry matches nothing and is reported at a
    # line of a file that does not exist; drop it from the line comparison and
    # assert it separately, by code.
    actual = {k: v for k, v in actual.items() if not k[0].endswith("none.cpp")}

    report.check(code == 1, "an injected tree must be refused", f"exit {code}")
    missing = sorted(set(expected) - set(actual))
    extra = sorted(set(actual) - set(expected))
    report.check(
        not missing,
        f"{len(missing)} construct(s) went unreported",
        "\n      ".join(f"{p}:{n}" for p, n in missing),
    )
    report.check(
        not extra,
        f"{len(extra)} line(s) reported that carry no marker",
        "\n      ".join(f"{p}:{n} {actual[(p, n)]}" for p, n in extra),
    )
    wrong = [
        f"{p}:{n} wanted `{want}`, got {actual[(p, n)]}"
        for (p, n), want in sorted(expected.items())
        if (p, n) in actual and actual[(p, n)] != [want]
    ]
    report.check(
        not wrong,
        f"{len(wrong)} construct(s) reported under the wrong code",
        "\n      ".join(wrong),
    )
    # THE PAIR SUBSTRING MATCHING COULD NOT TELL APART, kept as an assertion of
    # its own even though exact code comparison now settles it: the tree must
    # contain BOTH flavours of function-local static, at different lines, or
    # the comparison above is comparing against a set that lost one of them.
    # C0b's defect was a checker that called every function-local static a
    # const one; the shape that hid it was a test that could not see the
    # difference, and this is the assertion that says the difference exists.
    plain = {k for k, v in actual.items() if v == ["function-local-static"]}
    consts = {k for k, v in actual.items() if v == ["function-local-static-const"]}
    report.check(
        bool(plain) and bool(consts) and not (plain & consts),
        "both flavours of function-local static must be present and distinct",
        f"{len(plain)} plain, {len(consts)} const",
    )
    # ONE CONSTRUCT, ONE FINDING - asserted rather than assumed. Every marked
    # line here carries exactly one construct, so any line reported twice is a
    # de-duplication that stopped working: a structured binding handed over as
    # its decomposition AND its two names, or a static data member reported at
    # its declaration and again at its definition.
    doubled = [
        f"{p}:{n} reported {len(codes)} times: {codes}"
        for (p, n), codes in sorted(actual.items())
        if len(codes) > 1
    ]
    report.check(
        not doubled,
        f"{len(doubled)} line(s) reported more than once for one construct",
        "\n      ".join(doubled),
    )
    report.check(
        len(expected) >= 32,
        "the injected set has been thinned out",
        f"only {len(expected)} markers, and the floor is 32",
    )
    # Every marker names a code the checker actually has. A typo in a marker
    # would otherwise make the expectation unsatisfiable in a way that reads
    # like a checker defect.
    unknown = sorted(set(expected.values()) - CODES)
    report.check(
        not unknown,
        "a marker names a code the checker does not have",
        ", ".join(unknown),
    )
    # The one that cannot be checked by line number alone: a header included by
    # two units must be reported once, not twice.
    header_hits = [
        entry
        for entry in payload["entries"]
        if entry["path"].endswith("hazards.hpp") and entry["name"] == "calls"
    ]
    report.check(
        len(header_hits) == 1,
        "a header's static must be reported once per line, not once per unit",
        f"{len(header_hits)} hits",
    )
    report.check(
        [e["path"] for e in entries_of(payload, "stale-skip")]
        == ["engine/src/probe/none.cpp"],
        "an [unscanned] entry matching nothing must be reported",
        str(codes_of(payload)),
    )


def scenario_renderings(report: Report, tmp: Path) -> None:
    """The text report and the JSON are TWO RENDERINGS OF ONE RESULT.

    This is the only scenario that looks at the human report at all, and it
    does not read a word of it: the point of drawing both from one result
    object is that they cannot disagree about the verdict, so what is asserted
    is the correspondence - same exit code, one report line per entry, every
    entry's file named somewhere in it - and never the wording. A test that
    pinned the prose would fail the next time a sentence got better, which is
    how a suite teaches people to stop editing prose.

    THE STREAM SPLIT IS ASSERTED HERE TOO, and it had never been asserted at
    all: the old driver concatenated stdout and stderr before looking, so a
    findings report that went to stderr - or a refusal that went to stdout,
    where a shell pipeline would swallow it - read exactly like the correct
    thing.
    """
    root = tmp / "hazards"  # already built, and known to have findings
    rules = tmp / "hazards-rules.txt"
    text_code, out, err = run_raw(root, rules)
    json_code, payload = run_checker(root, rules)

    report.check(
        text_code == json_code == 1,
        "both renderings of one tree must reach the same exit code",
        f"text {text_code}, json {json_code}",
    )
    report.check(
        out.strip() and not err.strip(),
        "a FINDINGS report is the tool's answer: stdout, and nothing on stderr",
        f"stdout {len(out)} bytes, stderr {err.strip()[:200]}",
    )
    body = [line for line in out.splitlines() if line.startswith("  ")]
    report.check(
        len(body) == len(payload["entries"]),
        "the text report must carry one line per entry",
        f"{len(body)} lines, {len(payload['entries'])} entries",
    )
    unnamed = sorted(
        {
            entry["path"]
            for entry in payload["entries"]
            if entry["path"] and entry["path"] not in out
        }
    )
    report.check(
        not unnamed,
        "every entry's file must be named in the human report",
        ", ".join(unnamed),
    )
    report.check(
        f"{len(payload['entries'])} finding(s)" in out,
        "and the heading must count what the result carries",
        out.splitlines()[0] if out else "(no output)",
    )

    # A REFUSAL SPLITS THE OTHER WAY: exit 2 with the sentence on stderr, so a
    # caller reading stdout for a verdict gets nothing rather than something
    # that looks like one. In JSON it goes to STDOUT, because the one consumer
    # that cannot read prose is the one that must not have to guess a stream.
    missing_rules = tmp / "no-such-rules-file.txt"
    code, out, err = run_raw(root, missing_rules)
    report.check(
        code == 2 and err.strip() and not out.strip(),
        "a refusal must be exit 2 with its sentence on stderr and nothing on stdout",
        f"exit {code}, stdout {out.strip()[:120]!r}",
    )
    code, payload = run_checker(root, missing_rules)
    report.saw(payload)
    report.check(
        code == 2 and codes_of(payload) == ["rules-missing"],
        "and the same refusal must come back as a code under --format json",
        f"exit {code}: {codes_of(payload)}",
    )


def scenario_error_report(report: Report, tmp: Path) -> None:
    """THE TEXT A HUMAN READS WHEN THIS GOES RED, which nothing rendered.

    Every error scenario in this file asks for `--format json`, because the
    codes are the interface - and the consequence was that the 36-line branch a
    person actually reads when CI fails was never run by anything: the heading,
    the entry lines, the 40-line cap, the LIKELY CAUSE diagnosis, the trailer
    naming the flags. A failure report that crashed, or printed nothing, or put
    itself on stdout would have passed every test here.

    WHAT IS ASSERTED IS THE STRUCTURE, NEVER THE WORDING. The entry lines are
    compared against the `message` each entry carries in the JSON rendering of
    the same run - the same function's output, so a better sentence changes
    both sides at once - and the trailer is checked for the CONSTANTS it must
    name (the standard, the scan roots), which are facts about the parse rather
    than prose.
    """
    root = tmp / "error-report"
    build_tree(root, with_hazards=False)
    rules = tmp / "error-report-rules.txt"
    write_rules(
        rules, allowlist=[], unscanned=["engine/src/probe/none.cpp|1-2|placeholder"]
    )

    def add_broken(first: int, last: int) -> None:
        """Units that will not parse, one distinct diagnostic each."""
        for i in range(first, last):
            (root / f"engine/src/probe/broken_{i:02d}.cpp").write_text(
                f'#include "probe/missing_{i:02d}.hpp"\n'
                f"int broken_{i:02d}() {{ return {i}; }}\n",
                encoding="utf-8",
            )

    add_broken(0, 3)
    text_code, out, err = run_raw(root, rules)
    json_code, payload = run_checker(root, rules)
    report.saw(payload)
    report.check(
        text_code == json_code == 2 and err.strip() and not out.strip(),
        "a failure report is exit 2, on stderr, with nothing on stdout",
        f"text {text_code}, json {json_code}, stdout {out.strip()[:120]!r}",
    )
    lines = err.splitlines()
    distinct = {entry["message"] for entry in payload["entries"]}
    unrendered = sorted(m for m in distinct if f"  {m}" not in lines)
    report.check(
        not unrendered and len(distinct) == sum(f"  {m}" in lines for m in distinct),
        "the failure report must carry one line per distinct entry",
        f"{len(unrendered)} unrendered of {len(distinct)}: {unrendered[:3]}",
    )
    report.check(
        scan.CXX_STANDARD in err
        and all(root_dir in err for root_dir in scan.SCAN_ROOTS),
        "and it must say what it parsed with - the standard and the scan roots",
        err.strip()[-300:],
    )

    # THE 40-LINE CAP IS A SLICE INSIDE THE BRANCH, so rendering the branch does
    # not exercise it: it needs more than forty DISTINCT lines, and the renderer
    # de-duplicates before it slices (twelve entries about one broken include
    # collapse to four). Forty-five units that will not parse, each with its own
    # diagnostic, is the honest way to have forty-five distinct lines.
    add_broken(3, 45)
    _, _, err = run_raw(root, rules)
    _, payload = run_checker(root, rules)
    report.saw(payload)
    lines = err.splitlines()
    distinct = {entry["message"] for entry in payload["entries"]}
    shown = sum(f"  {m}" in lines for m in distinct)
    report.check(
        len(distinct) > 40 and shown == 40,
        "the failure report must cap its entry lines at forty",
        f"{len(distinct)} distinct entries, {shown} rendered",
    )

    # THE LIKELY-CAUSE DIAGNOSIS, which is the one part of this report that
    # answers "why", and it needs a resource directory whose PATH names a
    # different clang major - the major is read off the path, not the headers.
    ninth = tmp / "clang-nine/lib/clang/9"
    ninth.mkdir(parents=True)
    where = {"NSE_CLANG_RESOURCE_DIR": str(ninth)}
    code, out, err = run_raw(root, rules, env=where)
    _, payload = run_checker(root, rules, env=where)
    report.saw(payload)
    major = str(payload["scan"]["clang_major"])
    diagnosis = [
        line for line in err.splitlines() if str(ninth) in line and major in line
    ]
    report.check(
        code == 2 and len(diagnosis) == 1,
        "a resource directory belonging to another clang must be diagnosed, "
        "naming both majors and the directory",
        f"exit {code}: {diagnosis or err.strip()[:200]}",
    )


def scenario_clean(report: Report, tmp: Path) -> None:
    """A tree of nothing but accepted constructs passes, and stays honest."""
    root = tmp / "clean"
    build_tree(root, with_hazards=False)
    rules = tmp / "clean-rules.txt"
    rules.write_text("[allowlist]\n[unscanned]\n", encoding="utf-8")
    code, payload = run_checker(root, rules)
    report.saw(payload)
    report.check(
        code == 2 and codes_of(payload) == ["rules-empty"],
        "a rules file with no entries at all must be refused",
        f"exit {code}: {codes_of(payload)}",
    )

    # One allowlisted object, so the rules file has something in it and the
    # matching path is exercised at the same time.
    (root / "engine/src/probe/allowed.cpp").write_text(
        "#include <vector>\n"
        "namespace probe {\n"
        "std::vector<double> &pool() {\n"
        "  static std::vector<double> shared_pool;\n"
        "  return shared_pool;\n"
        "}\n"
        "} // namespace probe\n",
        encoding="utf-8",
    )
    write_rules(
        rules,
        allowlist=[
            "engine/src/probe/allowed.cpp|shared_pool|the test's one allowed object"
        ],
        unscanned=[],
    )
    code, payload = run_checker(root, rules)
    report.saw(payload)
    report.check(
        code == 0 and payload["status"] == "clean" and not payload["entries"],
        "a tree with no hazards and a matching allowlist must pass",
        f"exit {code}: {codes_of(payload)}",
    )
    report.check(
        payload["scan"]["sources"] >= 50 and payload["scan"]["units"] >= 3,
        "a passing run must say what it scanned",
        str(payload["scan"]),
    )

    # An allowlist entry stops excusing the moment the construct is renamed.
    write_rules(
        rules,
        allowlist=["engine/src/probe/allowed.cpp|renamed_pool|stale"],
        unscanned=[],
    )
    code, payload = run_checker(root, rules)
    report.saw(payload)
    report.check(
        code == 1
        and sorted(codes_of(payload)) == ["allowlist-unused", "function-local-static"],
        "a stale allowlist entry must be an error, and stop excusing its object",
        f"exit {code}: {codes_of(payload)}",
    )
    report.check(
        [e["name"] for e in entries_of(payload, "function-local-static")]
        == ["shared_pool"],
        "and the object it stopped excusing must be reported by name",
        str(payload["entries"]),
    )

    # AN ENTRY NAMES A FILE AND AN IDENTIFIER, WHICH NEED NOT BE ONE OBJECT. A
    # second function with a static of the same name used to be excused in
    # silence by the reason written for the first, which is how an allowlist
    # stops describing the code it excuses. The real tree had exactly this
    # shape - two `table`s in dose_tables.cpp under one entry.
    (root / "engine/src/probe/allowed.cpp").write_text(
        "#include <vector>\n"
        "namespace probe {\n"
        "std::vector<double> &pool() {\n"
        "  static std::vector<double> shared_pool;\n"
        "  return shared_pool;\n"
        "}\n"
        "std::vector<double> &other_pool() {\n"
        "  static std::vector<double> shared_pool;\n"
        "  return shared_pool;\n"
        "}\n"
        "} // namespace probe\n",
        encoding="utf-8",
    )
    write_rules(
        rules,
        allowlist=[
            "engine/src/probe/allowed.cpp|shared_pool|one reason, and now two objects"
        ],
        unscanned=[],
    )
    code, payload = run_checker(root, rules)
    report.saw(payload)
    ambiguous = entries_of(payload, "allowlist-ambiguous")
    report.check(
        code == 1 and len(ambiguous) == 1 and len(ambiguous[0]["lines"]) == 2,
        "one allowlist entry must not excuse two objects in silence",
        f"exit {code}: {payload['entries']}",
    )


def scenario_mutable_is_not_allowlistable(report: Report, tmp: Path) -> None:
    """Trying to allowlist a `mutable` member is refused, and SAID so.

    It was already refused - the member is reported either way - but the entry
    was then reported as matching nothing in the tree, which is false and tells
    the reader to delete the construct along with it. The one instruction that
    does not work on the one member that cannot be allowlisted.
    """
    root = tmp / "mutable"
    build_tree(root, with_hazards=False)
    (root / "engine/include/probe/holder.hpp").write_text(
        "#pragma once\n"
        "namespace probe {\n"
        "class Holder {\n"
        "public:\n"
        "  double get() const { return cache_; }\n"
        "private:\n"
        "  mutable double cache_ = 0.0;\n"
        "};\n"
        "} // namespace probe\n",
        encoding="utf-8",
    )
    (root / "engine/src/probe/holder.cpp").write_text(
        '#include "probe/holder.hpp"\n'
        "namespace probe { double get_it(const Holder &h) { return h.get(); } }\n",
        encoding="utf-8",
    )
    rules = tmp / "mutable-rules.txt"
    write_rules(
        rules,
        allowlist=["engine/include/probe/holder.hpp|cache_|somebody tried"],
        unscanned=[],
    )
    code, payload = run_checker(root, rules)
    report.saw(payload)
    report.check(
        code == 1
        and sorted(codes_of(payload))
        == ["mutable-member", "mutable-not-allowlistable"],
        "an allowlist entry for a `mutable` member must be refused as such",
        f"exit {code}: {codes_of(payload)}",
    )
    report.check(
        "allowlist-unused" not in codes_of(payload),
        "and must not also be reported as matching nothing - it matches",
        str(codes_of(payload)),
    )


def scenario_skipped_region(report: Report, tmp: Path) -> None:
    """An `#if` branch the compiler did not compile is refused until declared."""
    root = tmp / "skipped"
    build_tree(root, with_skipped=True, with_hazards=False)
    rules = tmp / "skipped-rules.txt"
    write_rules(
        rules, allowlist=[], unscanned=["engine/src/probe/none.cpp|1-2|placeholder"]
    )
    code, payload = run_checker(root, rules)
    report.saw(payload)
    undeclared = entries_of(payload, "undeclared-skip")
    report.check(
        code == 1
        and [(e["path"], e["line"], e["last"]) for e in undeclared]
        == [("engine/src/probe/skipped.cpp", 3, 9)],
        "an undeclared #if region must be refused, at its own line range",
        f"exit {code}: {payload['entries']}",
    )
    # The Windows branch of that file holds a static; declaring the region is
    # what makes the blind spot a decision rather than an accident.
    write_rules(
        rules,
        allowlist=[],
        unscanned=["engine/src/probe/skipped.cpp|3-9|the Windows branch, read by hand"],
    )
    code, payload = run_checker(root, rules)
    report.saw(payload)
    report.check(
        code == 0 and not payload["entries"],
        "a declared #if region must be accepted",
        f"exit {code}: {codes_of(payload)}",
    )
    # ...and a declaration that no longer matches is an error of its own.
    write_rules(
        rules,
        allowlist=[],
        unscanned=["engine/src/probe/skipped.cpp|4-9|off by one"],
    )
    code, payload = run_checker(root, rules)
    report.saw(payload)
    report.check(
        code == 1 and sorted(codes_of(payload)) == ["stale-skip", "undeclared-skip"],
        "an [unscanned] entry that no longer matches must be refused",
        f"exit {code}: {codes_of(payload)}",
    )


def scenario_broken_tree(report: Report, tmp: Path) -> None:
    """A tree that does not compile is a failure, never a clean scan.

    AND IT IS EXIT 2, NOT EXIT 1. "The checker could not read the tree" is not
    the same claim as "the tree has findings", and the exit code is the only
    part of the verdict a CI job reads. This one used to be exit 1.
    """
    root = tmp / "broken"
    build_tree(root, with_hazards=False)
    (root / "engine/src/probe/broken.cpp").write_text(
        '#include "probe/does_not_exist.hpp"\nint broken() { return 1; }\n',
        encoding="utf-8",
    )
    rules = tmp / "broken-rules.txt"
    write_rules(
        rules, allowlist=[], unscanned=["engine/src/probe/none.cpp|1-2|placeholder"]
    )
    code, payload = run_checker(root, rules)
    report.saw(payload)
    report.check(
        code == 2 and set(codes_of(payload)) == {"parse-error"},
        "a tree that does not compile must be refused as a CHECKER failure",
        f"exit {code}: {codes_of(payload)}",
    )

    # A missing scan root is the other way to scan nothing.
    shutil.rmtree(root / "engine/src")
    code, payload = run_checker(root, rules)
    report.saw(payload)
    report.check(
        code == 2 and codes_of(payload) == ["missing-scan-root"],
        "a missing scan root must be refused",
        f"exit {code}: {codes_of(payload)}",
    )

    # AND A TREE TOO SMALL TO BE THE ENGINE. The floor exists because a glob
    # that matched three files would otherwise report a clean scan of them.
    small = tmp / "small"
    (small / "engine/include").mkdir(parents=True)
    (small / "engine/src").mkdir(parents=True)
    (small / "engine/src/one.cpp").write_text("int one() { return 1; }\n", "utf-8")
    code, payload = run_checker(small, rules)
    report.saw(payload)
    report.check(
        code == 2 and codes_of(payload) == ["source-floor"],
        "a tree below the source floor must be refused, not scanned",
        f"exit {code}: {codes_of(payload)}",
    )


def scenario_environment(report: Report, tmp: Path) -> None:
    """A CHECKER that cannot run says so with exit 2 - never with a finding.

    The distinction the checker's own opening comment calls the important one,
    and the place it did not hold. A `-resource-dir` pointing somewhere wrong
    produced `'stddef.h' file not found` from inside <cstddef> for every
    translation unit, printed "the tree did not compile" over the top of it, and
    exited 1 - which is the code that says the ENGINE is at fault. Reproduced
    here against a tree that is known good, so a wrong answer cannot be blamed
    on the tree.
    """
    root = tmp / "environment"
    build_tree(root, with_hazards=False)
    rules = tmp / "environment-rules.txt"
    write_rules(
        rules, allowlist=[], unscanned=["engine/src/probe/none.cpp|1-2|placeholder"]
    )
    # The same tree, first with the environment the host actually has: whatever
    # this scenario reports afterwards is the environment and not the tree.
    code, payload = run_checker(root, rules)
    report.saw(payload)
    report.check(
        code == 1 and codes_of(payload) == ["stale-skip"],
        "the control tree must be readable, or this scenario proves nothing",
        f"exit {code}: {codes_of(payload)}",
    )

    missing = tmp / "no-such-resource-dir"
    code, payload = run_checker(
        root, rules, env={"NSE_CLANG_RESOURCE_DIR": str(missing)}
    )
    report.saw(payload)
    report.check(
        code == 2 and codes_of(payload) == ["resource-dir-missing"],
        "a resource directory that does not exist must be exit 2, not a finding",
        f"exit {code}: {codes_of(payload)}",
    )
    report.check(
        "parse-error" not in codes_of(payload),
        "and it must be refused where it is CHOSEN, before any parse runs",
        f"exit {code}: {codes_of(payload)}",
    )

    empty = tmp / "empty-resource-dir"
    empty.mkdir()
    code, payload = run_checker(root, rules, env={"NSE_CLANG_RESOURCE_DIR": str(empty)})
    report.saw(payload)
    report.check(
        code == 2 and set(codes_of(payload)) == {"parse-error"},
        "a resource directory that exists but is not one must still be exit 2",
        f"exit {code}: {codes_of(payload)}",
    )

    code, payload = run_checker(root, rules, env={"CLANG": "definitely-not-a-clang"})
    report.saw(payload)
    report.check(
        code == 2 and codes_of(payload) == ["clang-not-found"],
        "a missing clang installation must be exit 2",
        f"exit {code}: {codes_of(payload)}",
    )

    # THE TWO WAYS `clang -print-resource-dir` CAN LET THE CHECKER DOWN WITHOUT
    # BEING ABSENT, driven with two programs every POSIX host has: one that
    # succeeds and says nothing, one that fails. Both used to reach the parses
    # and come back as an engine full of broken code.
    for label, binary, want in (
        ("says nothing", "true", "resource-dir-empty"),
        ("fails", "false", "resource-dir-failed"),
    ):
        found = shutil.which(binary)
        if found is None:  # pragma: no cover - every POSIX host has both
            continue
        code, payload = run_checker(root, rules, env={"CLANG": found})
        report.saw(payload)
        report.check(
            code == 2 and codes_of(payload) == [want],
            f"a clang that {label} when asked for its resource directory "
            "must be exit 2",
            f"exit {code}: {codes_of(payload)}",
        )


def scenario_internal_failures(report: Report, tmp: Path) -> None:
    """The refusals the CLI has no way to provoke, driven in process.

    Every one is a case where the CHECKER is the thing that is wrong, and each
    used to be indistinguishable from a verdict about the engine.
    """
    # A CRASH IN A WORKER. Anything scan_translation_unit lets escape comes out
    # of imap_unordered in the parent and ends the process on a traceback -
    # which exits 1, the findings code, for a bug in the checker. This payload
    # makes the worker raise before it reaches clang at all.
    # Caught here rather than left to propagate: an escaping exception is the
    # very defect under test, and this test reporting it is worth more than
    # this test dying of it.
    try:
        result = scan.scan_translation_unit((None, "engine/src/nothing.cpp", None))
    except Exception as escaped:  # noqa: BLE001 - the failure being asserted
        report.check(False, "a crash inside a worker must not escape", repr(escaped))
    else:
        report.check(
            [entry.code for entry in result.errors] == ["checker-crash"],
            "a crash inside a worker must come back as a reported error",
            f"errors={result.errors} findings={result.findings}",
        )
        report.check(
            not result.findings and "Traceback" in result.errors[0].detail,
            "and it must carry the traceback, not a finding about the engine",
            f"errors={result.errors} findings={result.findings}",
        )
        report.codes_seen.add("checker-crash")

    # A LIBCLANG MISSING ONE OF THE TWO ENTRY POINTS the bindings do not
    # register. The checker will not answer a weaker question in its place, and
    # the only way to ask is to hand it a library that does not have them.
    class _Stunted:
        """Every attribute exists except the ones the checker needs."""

        def __getattr__(self, name: str):
            raise AttributeError(name)

    original_lib = environment.ci.conf.lib
    try:
        environment.ci.conf.__dict__["lib"] = _Stunted()
        environment.bind_libclang_extras()
    except Refusal as refused:
        report.check(
            refused.code == "libclang-incomplete",
            "a libclang missing an entry point must be refused as such",
            f"{refused.code}: {refused.message[:120]}",
        )
        report.codes_seen.add(refused.code)
    except Exception as other:  # noqa: BLE001 - anything else is the failure
        report.check(
            False, "a libclang missing an entry point must be refused", repr(other)
        )
    else:
        report.check(
            False, "a libclang missing an entry point must be refused", "no refusal"
        )
    finally:
        environment.ci.conf.__dict__["lib"] = original_lib

    # THE VERSION GATE, INCLUDING THE CASE THAT USED TO TURN IT OFF. The parser
    # returns 0 for a string it cannot read, and the gate was written
    # `if major and major < MINIMUM`, so 0 skipped the only version check in the
    # file. Both halves are asserted: what the parser reads, and that an
    # unreadable answer is refused rather than waved through.
    reads = {
        "clang version 18.1.1": 18,
        "Ubuntu clang version 14.0.0-1ubuntu1.1": 14,
        "Homebrew clang version 21.1.0 (git.example)": 21,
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

    root = tmp / "clean"  # already built, and known to scan
    rules = tmp / "version-rules.txt"
    write_rules(
        rules, allowlist=[], unscanned=["engine/src/probe/none.cpp|1-2|placeholder"]
    )
    for label, fake, want in (
        ("unreadable", ("clang version trunk", 0), "libclang-unreadable-version"),
        ("old", ("v9", 9), "libclang-too-old"),
    ):
        original = environment.clang_version
        environment.clang_version = lambda fake=fake: fake
        said = io.StringIO()
        code = None
        try:
            with contextlib.redirect_stderr(said):
                command.run(root, rules_module.read_rules(rules), 1)
        except Refusal as refused:
            code = refused.code
        finally:
            environment.clang_version = original
        report.check(
            code == want,
            f"a libclang whose version is {label} must be refused as `{want}`",
            f"got {code}: {said.getvalue().strip()[:200]}",
        )
        if code is not None:
            report.codes_seen.add(code)


def scenario_libclang_missing(report: Report, tmp: Path) -> None:
    """The refusal that happens before argparse: no libclang bindings at all.

    THE ROSTER CALLED THIS UNDRIVABLE and it is not. The reason given was that
    the only way to provoke it is to uninstall the bindings this file needs in
    order to run - true of THIS process, and not of a child: a PYTHONPATH
    carrying a `clang.cindex` that raises ImportError shadows the real one for
    the subprocess and nothing else.

    WHAT THE ROW CAN ASSERT IS NARROWER THAN THE ROSTER IMPLIED, and saying so
    is the point of writing it down. Nothing anywhere emits the string
    `libclang-missing`: the refusal is prose printed at import time and
    SystemExit(2), raised before argparse has read the command line, so
    `--format json` gets the TEXT message too - there is no asked-for format
    yet to honour. So what is pinned here is the exit code and the stream
    split, in both renderings, which is all there is to pin.
    """
    shadow = tmp / "no-libclang"
    (shadow / "clang").mkdir(parents=True)
    (shadow / "clang/__init__.py").write_text("", encoding="utf-8")
    (shadow / "clang/cindex.py").write_text(
        'raise ImportError("no libclang here - the self-test is shadowing it")\n',
        encoding="utf-8",
    )
    root = tmp / "clean"  # already built, and known to scan
    rules = tmp / "clean-rules.txt"  # already written, and known to parse
    for extra in ([], ["--format", "json"]):
        code, out, err = run_raw(root, rules, extra, env={"PYTHONPATH": str(shadow)})
        report.check(
            code == 2 and err.strip() and not out.strip(),
            "a checker with no libclang must be exit 2, on stderr, in "
            f"{extra[-1] if extra else 'text'}",
            f"exit {code}, stdout {out.strip()[:120]!r}, stderr {err.strip()[:120]!r}",
        )
    # RECORDED BY HAND, and this is the one code in the roster for which that is
    # right: the refusal above IS the code's provocation, but it is raised
    # before any Result exists to carry a code, so no run can report it back.
    report.codes_seen.add("libclang-missing")


def scenario_symlinks(report: Report, tmp: Path) -> None:
    """A symlink must not turn into a silently unscanned file.

    Found by review rather than by failure, which is why it is here. The
    coverage test compares the paths clang reports against the paths the glob
    found, and those were once spelled by two different pieces of code: one
    resolved symlinks and one did not. Two shapes, opposite failures:
      * the whole repository reached THROUGH a symlink - every file looks
        uncovered, and the checker refuses a tree that is perfectly fine;
      * a header symlinked INTO the tree from outside - the tempting reading is
        that it is not really in the roots, and dropping it would leave a file
        nobody checked and nobody mentioned.
    """
    linked_root = tmp / "symlink-target"
    build_tree(linked_root, with_hazards=False)
    (linked_root / "engine/src/probe/allowed.cpp").write_text(
        "#include <vector>\n"
        "namespace probe {\n"
        "std::vector<double> &pool() {\n"
        "  static std::vector<double> shared_pool;\n"
        "  return shared_pool;\n"
        "}\n"
        "} // namespace probe\n",
        encoding="utf-8",
    )
    rules = tmp / "symlink-rules.txt"
    write_rules(
        rules,
        allowlist=[
            "engine/src/probe/allowed.cpp|shared_pool|the test's one allowed object"
        ],
        unscanned=[],
    )
    link = tmp / "symlink-view"
    link.symlink_to(linked_root, target_is_directory=True)
    code, payload = run_checker(link, rules)
    report.saw(payload)
    report.check(
        code == 0 and not payload["entries"],
        "a repository reached through a symlink must scan normally",
        f"exit {code}: {codes_of(payload)}",
    )

    outside = tmp / "outside"
    outside.mkdir()
    (outside / "elsewhere.hpp").write_text(
        "#pragma once\nnamespace probe { constexpr int kElsewhere = 1; }\n",
        encoding="utf-8",
    )
    (linked_root / "engine/include/probe/elsewhere.hpp").symlink_to(
        outside / "elsewhere.hpp"
    )
    code, payload = run_checker(linked_root, rules)
    report.saw(payload)
    unnamable = entries_of(payload, "unnamable-source")
    report.check(
        code == 2 and len(unnamable) == 1,
        "a source symlinked in from outside must be refused, not skipped",
        f"exit {code}: {codes_of(payload)}",
    )
    report.check(
        bool(unnamable) and unnamable[0]["path"].endswith("elsewhere.hpp"),
        "and the refusal must name the file",
        str(payload["entries"])[:400],
    )

    # THE DIRECTORY TWIN of that file symlink, and the silent one: pathlib's
    # `**` does not follow a directory symlink, so nothing behind it was ever
    # globbed - not scanned, and not reported as unscanned - and the walk
    # pruned its cursors with the system headers. Refused at enumeration now,
    # before any parse runs.
    (linked_root / "engine/include/probe/elsewhere.hpp").unlink()
    (linked_root / "engine/include/probe/linked").symlink_to(
        outside, target_is_directory=True
    )
    code, payload = run_checker(linked_root, rules)
    report.saw(payload)
    report.check(
        code == 2 and codes_of(payload) == ["directory-symlink"],
        "a directory symlink under a scan root must be refused, not skipped",
        f"exit {code}: {codes_of(payload)}",
    )


def scenario_reach(report: Report, tmp: Path) -> None:
    """What the engine COMPILES is what gets scanned - not what the glob met.

    Two holes with the same silent-clean shape, both found by driving the
    checker rather than by an engine failure:
      * an engine unit including a REPOSITORY file outside the scan roots (a
        `../../app/` reach-around, or one day a generated header). The walk
        pruned it with the system headers, so a shared `inline int` in it was
        never looked at and the tree reported clean;
      * a C++ source under the roots with a suffix the glob did not enumerate
        (.inl and its relatives), included by nothing - never globbed, never
        parsed, never reported missing. An INCLUDED fragment was always
        scanned, whatever its suffix; the orphan is the hole.
    """
    root = tmp / "reach"
    build_tree(root, with_hazards=False)
    outside = root / "app"
    outside.mkdir()
    (outside / "leak.hpp").write_text(
        "#pragma once\nnamespace probe { inline int g_leaked = 0; }\n",
        encoding="utf-8",
    )
    (root / "engine/src/probe/leak_user.cpp").write_text(
        '#include "../../../app/leak.hpp"\n'
        "namespace probe { int use_leak() { return ++g_leaked; } }\n",
        encoding="utf-8",
    )
    rules = tmp / "reach-rules.txt"
    write_rules(
        rules, allowlist=[], unscanned=["engine/src/probe/none.cpp|1-2|placeholder"]
    )
    code, payload = run_checker(root, rules)
    report.saw(payload)
    foreign = entries_of(payload, "foreign-include")
    report.check(
        code == 2 and len(foreign) == 1 and foreign[0]["detail"] == "outside-roots",
        "compiling a repository file outside the scan roots must be refused",
        f"exit {code}: {payload['entries']}",
    )
    report.check(
        bool(foreign)
        and foreign[0]["name"].endswith("leak.hpp")
        and foreign[0]["path"].endswith("leak_user.cpp"),
        "and the refusal must name the file and its includer",
        str(payload["entries"])[:400],
    )

    (root / "engine/src/probe/leak_user.cpp").unlink()
    orphan = root / "engine/src/probe/orphan.inl"
    orphan.write_text(
        "namespace probe { inline int g_orphan = 0; }  // EXPECT[shared-mutable]\n",
        encoding="utf-8",
    )
    code, payload = run_checker(root, rules)
    report.saw(payload)
    found = [e for e in payload["entries"] if e["name"] == "g_orphan"]
    report.check(
        code == 1 and len(found) == 1 and found[0]["code"] == "shared-mutable",
        "a shared object in an orphan .inl must be found, not skipped by suffix",
        f"exit {code}: {payload['entries']}",
    )

    # AN ORPHAN THAT DOES NOT COMPILE ON ITS OWN. Nothing includes it, so the
    # standalone parse is the only chance anything has to look inside - and
    # when that parse fails, the file has been scanned by NOBODY. Two entries,
    # deliberately: the parse that failed, and the coverage that never
    # happened. Reporting only the first would leave a reader thinking one
    # compiler error is all that is wrong.
    orphan.write_text("namespace probe { inline int g_orphan = ; }\n", encoding="utf-8")
    code, payload = run_checker(root, rules)
    report.saw(payload)
    report.check(
        code == 2 and set(codes_of(payload)) == {"parse-error", "uncovered-source"},
        "an orphan that does not compile is BOTH a parse failure and unscanned",
        f"exit {code}: {codes_of(payload)}",
    )
    report.check(
        [e["path"] for e in entries_of(payload, "uncovered-source")]
        == ["engine/src/probe/orphan.inl"],
        "and the unscanned file must be named, repo-relative",
        str(payload["entries"])[:400],
    )


def scenario_one_object_one_entry(report: Report, tmp: Path) -> None:
    """TWO UNITS THAT DISAGREE ABOUT ONE DECLARATION, reported once.

    `judge` de-duplicates on (path, line, column, name) with the comment "one
    header, many translation units" - and nothing reached it, because the
    ordinary case never gets that far: two units that agree produce two
    IDENTICAL findings, and the set that precedes the loop collapses them. What
    survives to the de-duplication is the case where the two units disagree,
    which a macro the includer defines is enough to arrange. Reported once (the
    codes sort, so the answer does not depend on which unit finished first),
    which is the difference between one allowlist entry and one per unit.

    AND THE CANONICAL-SITE FALLBACK, in the same tree because it is the same
    question - which file a finding is reported against. A declaration whose
    CANONICAL site cannot be named (an `extern` in a header outside the
    repository, the shape a third-party or generated include takes) falls back
    to the location THIS unit reached, so the definition is reported at its own
    line in the engine source that holds it, rather than at a line in a file the
    checker cannot name.
    """
    root = tmp / "one-object"
    build_tree(root, with_hazards=False)
    (root / "engine/include/probe/two_faced.hpp").write_text(
        "#pragma once\nnamespace probe {\nNSE_TWO_FACED(cache);\n}\n",
        encoding="utf-8",
    )
    for unit, spelling in (
        ("first.cpp", "double n = 0.0"),
        ("second.cpp", "thread_local double n = 0.0"),
    ):
        (root / "engine/src/probe" / unit).write_text(
            f'#define NSE_TWO_FACED(n) {spelling}\n#include "probe/two_faced.hpp"\n',
            encoding="utf-8",
        )
    # A HEADER OUTSIDE THE REPOSITORY ALTOGETHER - not the `foreign-include`
    # case, which is a repository file outside the roots: this one is a system
    # or third-party include, which is pruned and rightly so. What matters is
    # its `extern`, whose DEFINITION below is engine code.
    outside = tmp / "third-party"
    outside.mkdir(exist_ok=True)
    (outside / "third_party.hpp").write_text(
        "#pragma once\n// two lines of preamble, so the canonical declaration's\n"
        "// line number is not the definition's by coincidence.\n"
        "namespace probe { extern int g_third_party; }\n",
        encoding="utf-8",
    )
    (root / "engine/src/probe/third_party_user.cpp").write_text(
        f'#include "{outside / "third_party.hpp"}"\n'
        "namespace probe {\nint g_third_party = 0;\n}\n",
        encoding="utf-8",
    )
    rules = tmp / "one-object-rules.txt"
    write_rules(
        rules, allowlist=[], unscanned=["engine/src/probe/none.cpp|1-2|placeholder"]
    )
    code, payload = run_checker(root, rules)
    report.saw(payload)
    cached = [entry for entry in payload["entries"] if entry["name"] == "cache"]
    report.check(
        code == 1 and len(cached) == 1,
        "one declaration two units read differently must be reported once",
        f"exit {code}: {cached or codes_of(payload)}",
    )
    third = [entry for entry in payload["entries"] if entry["name"] == "g_third_party"]
    report.check(
        [(e["path"], e["line"]) for e in third]
        == [("engine/src/probe/third_party_user.cpp", 3)],
        "a definition whose canonical declaration cannot be named must be "
        "reported where THIS unit found it",
        str(third),
    )


def scenario_unrendered_sentences(report: Report, tmp: Path) -> None:
    """The two entries no run had ever asked for the English of.

    Both are reachable and neither was rendered: a `foreign-include` whose
    detail is `resolves-outside` (classified by a unit, never produced by a
    tree) and `checker-crash` (produced in process, never rendered). A code with
    no sentence is a refusal a reader meets for the first time in front of a red
    CI job, so both are drawn here - and both are read as STRUCTURE: the message
    exists, and it names what the reader needs to go and look at.
    """
    # A HEADER SYMLINKED IN FROM OUTSIDE AND INCLUDED BY A UNIT. Its spelled
    # path sits under a scan root, so it looks like engine code; it resolves
    # outside the repository, so the checker cannot name it - and it will not
    # pretend to have scanned it. (The unnamable-source refusal, already driven
    # in scenario_symlinks, is the enumeration half of the same file.)
    root = tmp / "resolves-outside"
    build_tree(root, with_hazards=False)
    outside = tmp / "resolves-outside-target"
    outside.mkdir()
    (outside / "linked.hpp").write_text(
        "#pragma once\nnamespace probe { inline int g_linked = 0; }\n",
        encoding="utf-8",
    )
    (root / "engine/include/probe/linked.hpp").symlink_to(outside / "linked.hpp")
    (root / "engine/src/probe/linked_user.cpp").write_text(
        '#include "probe/linked.hpp"\n'
        "namespace probe { int use_linked() { return ++g_linked; } }\n",
        encoding="utf-8",
    )
    rules = tmp / "resolves-outside-rules.txt"
    write_rules(
        rules, allowlist=[], unscanned=["engine/src/probe/none.cpp|1-2|placeholder"]
    )
    code, _, err = run_raw(root, rules)
    json_code, payload = run_checker(root, rules)
    report.saw(payload)
    resolving = [
        entry
        for entry in payload["entries"]
        if entry["code"] == "foreign-include" and entry["detail"] == "resolves-outside"
    ]
    report.check(
        code == json_code == 2 and len(resolving) == 1,
        "an include that resolves out of the repository must be refused",
        f"exit {code}: {codes_of(payload)}",
    )
    report.check(
        bool(resolving) and f"  {resolving[0]['message']}" in err.splitlines(),
        "and the human report must say so, naming the file",
        err.strip()[:300],
    )

    # THE CRASH'S SENTENCE. The crash itself is driven in
    # scenario_internal_failures, where the assertion is that nothing escapes;
    # what is added here is that the entry it produces has something to say -
    # naming the file, and carrying the traceback rather than a finding.
    crashed = scan.scan_translation_unit((None, "engine/src/nothing.cpp", None))
    rendered = report_module.as_dict(
        command.Result(status="error", entries=crashed.errors)
    )["entries"]
    report.check(
        len(rendered) == 1
        and "engine/src/nothing.cpp" in rendered[0]["message"]
        and "Traceback" in rendered[0]["message"],
        "a checker crash must render a message naming the file and the traceback",
        str(rendered)[:300],
    )


def scenario_malformed_rules(report: Report, tmp: Path) -> None:
    """The rules file is refused at the CLI boundary, in code and in stream.

    The FULL table of malformed spellings lives in the unit driver, where each
    one costs a function call: this asserts that such a refusal reaches the
    shell as exit 2 with the message on stderr, which is the part a process
    boundary is needed for.
    """
    root = tmp / "hazards"  # already built
    rules = tmp / "malformed-rules.txt"
    rules.write_text(
        "[allowlist]\nengine/src/x.cpp|only_two_fields\n", encoding="utf-8"
    )
    code, payload = run_checker(root, rules)
    report.saw(payload)
    report.check(
        code == 2 and codes_of(payload) == ["rules-field-count"],
        "a malformed rules entry must be refused",
        f"exit {code}: {codes_of(payload)}",
    )
    rules.write_text("[nonsense]\n", encoding="utf-8")
    code, out, err = run_raw(root, rules)
    report.check(
        code == 2 and "unknown section" in err and not out,
        "an unknown rules section must be refused, on stderr",
        f"exit {code}: {(out + err).strip()[:200]}",
    )
    code, payload = run_checker(root, rules)
    report.saw(payload)
    report.check(
        code == 2 and codes_of(payload) == ["rules-unknown-section"],
        "and the same refusal must carry its code",
        f"exit {code}: {codes_of(payload)}",
    )


def scenario_real_tree(report: Report, tmp: Path) -> None:
    """One injected static in a copy of the REAL engine, end to end."""
    root = tmp / "real"
    (root / "engine").mkdir(parents=True)
    for name in ("include", "src"):
        shutil.copytree(REAL_REPO / "engine" / name, root / "engine" / name)
    victim = root / "engine/src/geometry/csg_navigator.cpp"
    text = victim.read_text(encoding="utf-8").splitlines(keepends=True)
    # After the last #include, so it is at namespace scope and compiles.
    insert_at = max(i for i, line in enumerate(text) if line.startswith("#include")) + 1
    text.insert(insert_at, "\nstatic int g_injected_counter = 0;\n")
    victim.write_text("".join(text), encoding="utf-8")

    code, payload = run_checker(root, REAL_RULES)
    report.saw(payload)
    want = {
        "code": "shared-mutable",
        "path": "engine/src/geometry/csg_navigator.cpp",
        "line": insert_at + 2,
        "name": "g_injected_counter",
    }
    got = [
        {key: entry[key] for key in want}
        for entry in payload["entries"]
        if entry["name"] == "g_injected_counter"
    ]
    report.check(
        code == 1 and got == [want],
        "an injected static in a real engine source must be reported at its line",
        f"exit {code}: {got or codes_of(payload)}",
    )
    report.check(
        len(payload["entries"]) == 1,
        "and it must be the ONLY finding - the real tree is otherwise clean",
        str(codes_of(payload)),
    )


def scenario_thread_count_invariance(report: Report, tmp: Path) -> None:
    """THE VERDICT MUST NOT DEPEND ON --jobs, and it did.

    The engine has V-P9a for exactly this shape - bit-identical tallies at 1, 2,
    3 and 8 threads - and the checker had nothing: it parses in a process pool
    and merges lists and sets from workers that finish in any order. Over a
    FINDINGS tree the answer was already stable, and not by luck (`judge` sorts
    the findings, the allowlist misses and the skipped regions, so every list it
    returns is ordered by content rather than by arrival). Over an ERROR tree it
    was not: six units that will not parse gave the same six entries in three
    different orders across three runs at --jobs 4, and one fixed order at
    --jobs 1. `render_text` sorts and de-duplicates for the human, so only
    `--format json` could see it.

    So this is fix-then-assert rather than assert: scan.errors is sorted where
    judge's output is already sorted, and both trees are compared here ENTRY FOR
    ENTRY across job counts. Written the other way round - over the hazards tree
    alone - the scenario would have passed and found nothing; written over an
    error tree without the fix it would be a flaky test rather than a failing
    one, which is worse than neither.

    Both trees are ones earlier scenarios built, which is also what makes this
    cheap: no new parse work beyond the runs themselves.
    """
    for label, root, rules in (
        ("findings", tmp / "hazards", tmp / "hazards-rules.txt"),
        ("errors", tmp / "error-report", tmp / "error-report-rules.txt"),
    ):
        answers = {}
        for jobs in (1, 2, 8):
            code, payload = run_checker(root, rules, ["--jobs", str(jobs)])
            answers[jobs] = (code, payload)
        report.saw(answers[1][1])
        first = answers[1]
        differing = [
            f"--jobs {jobs}: exit {answer[0]} with "
            f"{[e['code'] for e in answer[1]['entries']]}"
            for jobs, answer in answers.items()
            if answer != first
        ]
        report.check(
            not differing and len(first[1]["entries"]) > 1,
            f"the {label} verdict must be identical at 1, 2 and 8 jobs",
            f"exit {first[0]}, {len(first[1]['entries'])} entries; "
            + "; ".join(differing),
        )


def scenario_code_roster(report: Report, tmp: Path) -> None:
    """Every code this driver owns was actually provoked by something above.

    THE FLOOR THAT CANNOT BE MET BY DOING LESS. A code the checker can emit and
    no test ever sees is a refusal nobody has read the output of, and the way
    that happens is not neglect - it is a scenario quietly ceasing to reach the
    branch it was written for, which looks exactly like a scenario that passes.
    So the ownership table is declared up front and compared BOTH WAYS: a code
    owned here and not seen is a test that stopped testing, and a code seen
    here but owned by nobody is a table that has gone stale.
    """
    owed = codes_owned_by("scenario")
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
    stray = report.codes_seen - CODES
    report.check(
        not stray,
        "a run produced a code the checker does not declare",
        ", ".join(sorted(stray)),
    )


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument(
        "--no-real-tree",
        action="store_true",
        help="skip the copy-the-engine scenario (the slow one, ~40 s)",
    )
    options = parser.parse_args(argv)

    report = Report()
    with tempfile.TemporaryDirectory(prefix="nse-thread-safety-selftest-") as text:
        tmp = Path(text)
        scenario_hazards(report, tmp)
        scenario_renderings(report, tmp)
        scenario_error_report(report, tmp)
        scenario_clean(report, tmp)
        scenario_mutable_is_not_allowlistable(report, tmp)
        scenario_skipped_region(report, tmp)
        scenario_broken_tree(report, tmp)
        scenario_environment(report, tmp)
        scenario_internal_failures(report, tmp)
        scenario_libclang_missing(report, tmp)
        scenario_symlinks(report, tmp)
        scenario_reach(report, tmp)
        scenario_one_object_one_entry(report, tmp)
        scenario_unrendered_sentences(report, tmp)
        scenario_malformed_rules(report, tmp)
        scenario_thread_count_invariance(report, tmp)
        if not options.no_real_tree:
            scenario_real_tree(report, tmp)
        # LAST, because it audits what everything above provoked. With
        # --no-real-tree nothing is lost: that scenario's codes are provoked by
        # the synthetic trees as well.
        scenario_code_roster(report, tmp)

    if report.failures:
        print(
            "check_thread_safety_selftest.py: the checker no longer refuses what "
            f"it claims to - {len(report.failures)} failure(s):\n"
        )
        for failure in report.failures:
            print(f"  * {failure}")
        return 1
    print(f"thread-safety checker self-test: {report.passes} assertions, all green.")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
