#!/usr/bin/env python3
"""check_thread_safety_selftest.py - the checker still refuses what it claims to.

A checker that has quietly stopped checking reports exactly what a clean tree
reports, which is the failure this whole family of cases exists to prevent - so
the checker gets one of its own. Its predecessor's self-test was written after
the scan silently stopped reading a file half way down and called the rest
clean; the same lesson applies to an AST query, which can stop seeing things for
its own reasons (a pruned subtree, a parse that failed and was not noticed, a
`#if` branch that was never compiled).

HOW THE EXPECTATIONS ARE WRITTEN. Every construct below lives in a synthetic
engine tree built in a temporary directory, and a line that MUST be reported
carries a trailing `// EXPECT[verdict]` marker naming the verdict it deserves.
The test then requires the checker's findings to be EXACTLY the marked lines -
set equality, not containment - and each one to carry its marked verdict. The
same comparison therefore catches three different failures: a construct that
went unseen, a line reported that should not have been, and a construct reported
under the wrong answer. Neither the constructs nor their line numbers can drift
apart as this file is edited, because the expectation lives on the line.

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

# ---------------------------------------------------------------------------
# The constructs. Every `// EXPECT` line must be reported, and nothing else may
# be. The comment after each says which spelling of C++ it stands for - most of
# them are gaps that were found in the TEXT scan this checker replaced, one per
# review pass, and they are kept here because a rewrite that reopened one would
# otherwise look exactly like a rewrite that closed them all.
# ---------------------------------------------------------------------------
HAZARDS_HPP = """\
#pragma once

#include <functional>
#include <vector>

namespace probe
{

// --- namespace scope: shared by every worker, no keyword to search for ------
std::vector<double> g_bare;                        // EXPECT[shared object]
const double *g_ptr_to_const = nullptr;            // EXPECT[shared object] const binds to the pointee
const double *const *g_outer_ptr = nullptr;        // EXPECT[shared object] const reaches the INNER pointer
std::function<void(int)> g_hook;                   // EXPECT[shared object] a parameter list inside the TYPE
double (*g_fn)(double a) = nullptr;                // EXPECT[shared object] name inside the parentheses
struct Counter { int n; };
struct Counter g_elaborated;                       // EXPECT[shared object] elaborated-type-specifier
::std::vector<double> g_qualified;                 // EXPECT[shared object] leading ::
[[maybe_unused]] std::vector<double> g_attr;       // EXPECT[shared object] leading attribute
alignas(64) double g_aligned[8];                   // EXPECT[shared object] leading alignas
inline std::vector<double> g_inline;               // EXPECT[shared object] C++17 inline variable
thread_local int g_tls = 0;                        // EXPECT[thread_local object] safe, but NAMED
std::vector<double> &g_ref_mut = g_bare;           // EXPECT[shared object] a reference to a NON-const

// AN ANONYMOUS UNION INJECTS ITS MEMBERS INTO THE SCOPE AROUND IT, so both of
// these are namespace-scope variables with static storage duration - the
// language requires the `static`, which is what settles their storage without
// a keyword the AST carries. libclang models them as FIELDS, and a checker that
// asked only `is this field mutable?` walked past shared mutable state at
// namespace scope. The twin inside a named class is in accepted.hpp, where it
// really is a member.
static union
{
  int g_slot;                                      // EXPECT[shared object] injected by an anonymous union
  double g_slot_alt;                               // EXPECT[shared object] the union's other arm
};

// The same shape inside a FUNCTION, where it cannot be decided: the `static`
// sits on the union and libclang reports no storage class for the field, so a
// per-call one and a shared one are the same cursor. Refused, not guessed.
inline int anon_local()
{
  static union { int cached; };                    // EXPECT[anonymous union] storage unreadable
  return ++cached;
}

// DECLARATIONS LIBCLANG DOES NOT MODEL. Both come back as a bare "unexposed"
// declaration with a name and no type, so the const test cannot be put to
// them - and the checker walked straight past both until it was taught to
// refuse what it cannot classify. Each is shared mutable state at namespace
// scope, and a tree holding one reported clean.
template <typename T> std::vector<T> g_var_template;  // EXPECT[cannot classify]
struct Split { int a; int b; };
inline Split split_them() { return Split{1, 2}; }
auto [g_bound_a, g_bound_b] = split_them();        // EXPECT[cannot classify]

// `extern "C"` is a scope of its own, and reading it as one is what tells the
// two apart: the first is shared state, the second is a const object
// initialised before main, which is accepted. Both were once refused together
// as "a scope this checker could not classify".
extern "C"
{
  int g_c_linkage;                                 // EXPECT[shared object] inside extern "C"
  const int kCLinkage = 3;
}

struct Bar
{
};

// THE VEXING PARSE, WHICH THE TEXT SCAN COULD ONLY REFUSE. Both lines are
// `Type name(OneWord);`. The first declares a function because `Bar` names a
// type; the second declares an object because `g_seed` names a variable. C++
// tells them apart by name lookup, and so, now, does this check.
int g_seed = 0;                                    // EXPECT[shared object] a plain POD global
std::vector<double> from_bar(Bar);
std::vector<double> from_seed(g_seed);             // EXPECT[shared object]

// --- class scope ------------------------------------------------------------
class Holder
{
public:
  static const char *name();                       // a static member FUNCTION
  double cached() const { return cache_; }
  static constexpr int kCapacity = 8;

private:
  mutable double cache_ = 0.0;                     // EXPECT[`mutable` member] the hazard
  static int s_instances;                          // EXPECT[shared object] non-const static member
  static const int kShared;                        // a class static const: before main
  double per_object_ = 0.0;
};

// A static inside an inline function in a HEADER - two translation units
// include this, and it must be reported ONCE.
inline int header_counter()
{
  static int calls = 0;                            // EXPECT[function-local static]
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
  static std::vector<double> scratch;              // EXPECT[function-local static]
  static int calls = 0;                            // EXPECT[function-local static]
  static const int kTable[] = {1, 2, 3};           // EXPECT[function-local static const object] magic static
  static thread_local std::vector<double> mine;    // EXPECT[thread_local object] safe, but NAMED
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
  NSE_TEST_CACHE(hidden_cache);                    // EXPECT[function-local static]
  return hidden_cache;
}

// A STATIC STRUCTURED BINDING. The per-call twin in accepted.cpp is silent, so
// what separates them is the storage duration clang reports for the
// decomposition - not the shape of the declaration, which is identical.
// Reported ONCE, as the whole `[...]`: the names inside it are that same
// declaration seen a second time, and libclang hands them over twice over.
double static_binding_user()
{
  static auto [lo, hi] = std::pair<double, double>{1.0, 2.0};  // EXPECT[cannot classify]
  return lo + hi;
}

// A static inside a LAMBDA body.
double lambda_user(double x)
{
  auto step = [](double v) {
    static double last = 0.0;                      // EXPECT[function-local static]
    last = v;
    return last;
  };
  return step(x);
}

// A static inside a template that is never instantiated.
template <typename T>
T never_called()
{
  static T instances{};                            // EXPECT[function-local static]
  return instances;
}

// A static in an out-of-line member function.
const char *Holder::name()
{
  static const char *kName = "holder";             // EXPECT[function-local static]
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
    """Every `// EXPECT[verdict]` line: (path, line number) -> expected verdict.

    THE VERDICT IS PART OF THE EXPECTATION, not decoration. A checker that
    reported every construct under one generic message would land on exactly the
    right lines and be useless, and this test passed such a checker until the
    mutation run said so: with the thread_local branch disabled, a
    `static thread_local` buffer was still reported - as an ordinary
    function-local static, under advice that did not fit it. Same line, wrong
    answer. So the message at each line has to carry the verdict the construct
    deserves.
    """
    marked: dict[tuple[str, int], str] = {}
    for path in sorted(root.rglob("*")):
        if path.suffix not in (".hpp", ".cpp"):
            continue
        rel = path.relative_to(root).as_posix()
        for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
            found = MARKER.search(line)
            if found:
                marked[(rel, number)] = found.group(1)
    return marked


def run_checker(
    repo: Path,
    rules: Path,
    extra: list[str] | None = None,
    env: dict[str, str] | None = None,
) -> tuple[int, str]:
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
    return done.returncode, done.stdout + done.stderr


REPORT_LINE = re.compile(r"^\s{2,}(\S+?):(\d+)(?::|-)")


def reported_lines(output: str) -> dict[tuple[str, int], list[str]]:
    """(path, line) -> EVERY message reported there, so the count can be asserted.

    A LIST AND NOT A STRING, and the difference is a whole assertion. Keyed to a
    single message, a second finding at the same line silently overwrote the
    first - so "ONE CONSTRUCT, ONE FINDING", which is why the structured-binding
    de-duplication exists at all, was not actually pinned by the test that
    looked like it was pinning it. A mutation that reported `[lo, hi]` and then
    `lo` and `hi` as well would have passed. Counting is what catches it.
    """
    found: dict[tuple[str, int], list[str]] = {}
    for line in output.splitlines():
        match = REPORT_LINE.match(line)
        if match:
            key = (match.group(1), int(match.group(2)))
            found.setdefault(key, []).append(line.strip())
    return found


class Report:
    def __init__(self) -> None:
        self.failures: list[str] = []
        self.passes = 0

    def check(self, condition: bool, what: str, detail: str = "") -> None:
        if condition:
            self.passes += 1
        else:
            self.failures.append(f"{what}\n      {detail}" if detail else what)


def scenario_hazards(report: Report, tmp: Path) -> None:
    """Every marked construct is reported, at its own line, and nothing else is."""
    root = tmp / "hazards"
    build_tree(root)
    rules = tmp / "hazards-rules.txt"
    write_rules(
        rules, allowlist=[], unscanned=["engine/src/probe/none.cpp|1-2|placeholder"]
    )
    code, output = run_checker(root, rules)

    expected = expected_markers(root)
    actual = reported_lines(output)
    # The placeholder [unscanned] entry matches nothing and is reported without
    # a line of its own; drop it from the comparison and assert it separately.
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
        "\n      ".join(f"{p}:{n}" for p, n in extra),
    )
    wrong = [
        f"{p}:{n} wanted `{verdict}`, got: {actual[(p, n)][0][:110]}"
        for (p, n), verdict in sorted(expected.items())
        if (p, n) in actual and verdict not in " ".join(actual[(p, n)])
    ]
    report.check(
        not wrong,
        f"{len(wrong)} construct(s) reported under the wrong verdict",
        "\n      ".join(wrong),
    )
    # THE ONE PAIR SUBSTRING MATCHING CANNOT TELL APART: `function-local
    # static` is a prefix of `function-local static const object`, so the
    # check above would pass a checker that called every function-local
    # static a const one. The distinction is advisory (both need an allowlist
    # entry), but a verdict that misdescribes the object is still a wrong
    # answer, so the plain flavour is pinned from the other side.
    mislabelled = [
        f"{p}:{n}"
        for (p, n), verdict in sorted(expected.items())
        if verdict == "function-local static"
        and (p, n) in actual
        and "const object" in " ".join(actual[(p, n)])
    ]
    report.check(
        not mislabelled,
        "a non-const function-local static must not be reported as a const one",
        "\n      ".join(mislabelled),
    )
    # ONE CONSTRUCT, ONE FINDING - asserted rather than assumed. Every marked
    # line here carries exactly one construct, so any line reported twice is a
    # de-duplication that stopped working: a structured binding handed over as
    # its decomposition AND its two names, or a static data member reported at
    # its declaration and again at its definition.
    doubled = [
        f"{p}:{n} reported {len(messages)} times"
        for (p, n), messages in sorted(actual.items())
        if len(messages) > 1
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
    # The one that cannot be checked by line number alone: a header included by
    # two units must be reported once, not twice.
    header_hits = [
        line
        for line in output.splitlines()
        if "hazards.hpp" in line and "calls" in line
    ]
    report.check(
        len(header_hits) == 1,
        "a header's static must be reported once per line, not once per unit",
        f"{len(header_hits)} hits",
    )
    report.check(
        "matches no skipped region" in output,
        "an [unscanned] entry matching nothing must be reported",
        output.strip()[-300:],
    )


def scenario_clean(report: Report, tmp: Path) -> None:
    """A tree of nothing but accepted constructs passes, and stays honest."""
    root = tmp / "clean"
    build_tree(root, with_hazards=False)
    rules = tmp / "clean-rules.txt"
    rules.write_text("[allowlist]\n[unscanned]\n", encoding="utf-8")
    code, output = run_checker(root, rules)
    report.check(
        code == 2 and "no entries at all" in output,
        "a rules file with no entries at all must be refused",
        output.strip().splitlines()[-1] if output.strip() else "(no output)",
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
    code, output = run_checker(root, rules)
    report.check(
        code == 0,
        "a tree with no hazards and a matching allowlist must pass",
        output.strip(),
    )
    report.check(
        "no mutable members" in output,
        "a passing run must say what it scanned",
        output.strip(),
    )

    # An allowlist entry stops excusing the moment the construct is renamed.
    write_rules(
        rules,
        allowlist=["engine/src/probe/allowed.cpp|renamed_pool|stale"],
        unscanned=[],
    )
    code, output = run_checker(root, rules)
    report.check(
        code == 1 and "matches nothing in the tree" in output,
        "a stale allowlist entry must be an error",
        output.strip(),
    )
    report.check(
        "shared_pool" in output,
        "and the object it stopped excusing must be reported",
        output.strip(),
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
    code, output = run_checker(root, rules)
    report.check(
        code == 1 and "matches 2 different objects" in output,
        "one allowlist entry must not excuse two objects in silence",
        output.strip(),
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
    code, output = run_checker(root, rules)
    report.check(
        code == 1 and "cannot be allowlisted" in output,
        "an allowlist entry for a `mutable` member must be refused as such",
        output.strip()[:400],
    )
    report.check(
        "matches nothing in the tree" not in output,
        "and must not also be reported as matching nothing - it matches",
        output.strip()[:400],
    )


def scenario_skipped_region(report: Report, tmp: Path) -> None:
    """An `#if` branch the compiler did not compile is refused until declared."""
    root = tmp / "skipped"
    build_tree(root, with_skipped=True, with_hazards=False)
    rules = tmp / "skipped-rules.txt"
    write_rules(
        rules, allowlist=[], unscanned=["engine/src/probe/none.cpp|1-2|placeholder"]
    )
    code, output = run_checker(root, rules)
    report.check(
        code == 1 and "skipped by the preprocessor" in output,
        "an undeclared #if region must be refused",
        output.strip(),
    )
    # The Windows branch of that file holds a static; declaring the region is
    # what makes the blind spot a decision rather than an accident.
    write_rules(
        rules,
        allowlist=[],
        unscanned=["engine/src/probe/skipped.cpp|3-9|the Windows branch, read by hand"],
    )
    code, output = run_checker(root, rules)
    report.check(
        code == 0,
        "a declared #if region must be accepted",
        output.strip(),
    )
    # ...and a declaration that no longer matches is an error of its own.
    write_rules(
        rules,
        allowlist=[],
        unscanned=["engine/src/probe/skipped.cpp|4-9|off by one"],
    )
    code, output = run_checker(root, rules)
    report.check(
        code == 1 and "matches no skipped region" in output,
        "an [unscanned] entry that no longer matches must be refused",
        output.strip(),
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
    code, output = run_checker(root, rules)
    report.check(
        code == 2 and "could not scan the whole tree" in output,
        "a tree that does not compile must be refused as a CHECKER failure",
        output.strip(),
    )

    # A missing scan root is the other way to scan nothing.
    shutil.rmtree(root / "engine/src")
    code, output = run_checker(root, rules)
    report.check(
        code == 2 and "no such directory" in output,
        "a missing scan root must be refused",
        output.strip(),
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
    code, output = run_checker(root, rules)
    report.check(
        code == 1 and "matches no skipped region" in output,
        "the control tree must be readable, or this scenario proves nothing",
        output.strip()[:300],
    )

    missing = tmp / "no-such-resource-dir"
    code, output = run_checker(
        root, rules, env={"NSE_CLANG_RESOURCE_DIR": str(missing)}
    )
    report.check(
        code == 2,
        "a resource directory that does not exist must be exit 2, not a finding",
        f"exit {code}: {output.strip()[:300]}",
    )
    report.check(
        "does not exist" in output and "stddef.h" not in output,
        "and it must be refused where it is CHOSEN, before any parse runs",
        output.strip()[:300],
    )

    empty = tmp / "empty-resource-dir"
    empty.mkdir()
    code, output = run_checker(root, rules, env={"NSE_CLANG_RESOURCE_DIR": str(empty)})
    report.check(
        code == 2 and "could not scan the whole tree" in output,
        "a resource directory that exists but is not one must still be exit 2",
        f"exit {code}: {output.strip()[:300]}",
    )

    code, output = run_checker(root, rules, env={"CLANG": "definitely-not-a-clang"})
    report.check(
        code == 2 and "not on PATH" in output,
        "a missing clang installation must be exit 2",
        f"exit {code}: {output.strip()[:300]}",
    )


def scenario_internal_failures(report: Report, tmp: Path) -> None:
    """The two refusals the CLI has no way to provoke, driven in process.

    Both are cases where the checker is the thing that is wrong, and both used
    to be indistinguishable from a verdict about the engine.
    """
    sys.path.insert(0, str(HERE))
    import check_thread_safety as checker

    # A CRASH IN A WORKER. Anything scan_translation_unit lets escape comes out
    # of imap_unordered in the parent and ends the process on a traceback -
    # which exits 1, the findings code, for a bug in the checker. This payload
    # makes the worker raise before it reaches clang at all.
    # Caught here rather than left to propagate: an escaping exception is the
    # very defect under test, and this test reporting it is worth more than
    # this test dying of it.
    try:
        result = checker.scan_translation_unit((None, "engine/src/nothing.cpp", None))
    except Exception as escaped:  # noqa: BLE001 - the failure being asserted
        report.check(False, "a crash inside a worker must not escape", repr(escaped))
    else:
        report.check(
            bool(result.errors),
            "a crash inside a worker must come back as a reported error",
            f"errors={result.errors} findings={result.findings}",
        )
        report.check(
            not result.findings and "the CHECKER failed" in "".join(result.errors),
            "and it must name the checker as the culprit, not the engine",
            f"errors={result.errors} findings={result.findings}",
        )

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
        f"{text!r} -> {checker.major_from_version_text(text)}, wanted {want}"
        for text, want in reads.items()
        if checker.major_from_version_text(text) != want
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
    for label, fake in (("unreadable", ("clang version trunk", 0)), ("old", ("v9", 9))):
        original = checker.clang_version
        checker.clang_version = lambda fake=fake: fake
        said = io.StringIO()
        try:
            with contextlib.redirect_stderr(said):
                code = checker.run(root, checker.read_rules(rules), 1)
        except SystemExit as refused:
            code = refused.code
        finally:
            checker.clang_version = original
        report.check(
            code == 2 and "libclang" in said.getvalue(),
            f"a libclang whose version is {label} must be exit 2, and say so",
            f"exit {code}: {said.getvalue().strip()[:200]}",
        )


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
    code, output = run_checker(link, rules)
    report.check(
        code == 0,
        "a repository reached through a symlink must scan normally",
        output.strip()[:400],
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
    code, output = run_checker(linked_root, rules)
    report.check(
        code == 2 and "resolves outside the scan roots" in output,
        "a source symlinked in from outside must be refused, not skipped",
        output.strip()[:400],
    )
    report.check(
        "elsewhere.hpp" in output,
        "and the refusal must name the file",
        output.strip()[:400],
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
    code, output = run_checker(linked_root, rules)
    report.check(
        code == 2 and "directory symlink under a scan root" in output,
        "a directory symlink under a scan root must be refused, not skipped",
        output.strip()[:400],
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
    code, output = run_checker(root, rules)
    report.check(
        code == 2 and "OUTSIDE the scan roots" in output,
        "compiling a repository file outside the scan roots must be refused",
        f"exit {code}: {output.strip()[:400]}",
    )
    report.check(
        "leak.hpp" in output and "leak_user.cpp" in output,
        "and the refusal must name the file and its includer",
        output.strip()[:400],
    )

    (root / "engine/src/probe/leak_user.cpp").unlink()
    (root / "engine/src/probe/orphan.inl").write_text(
        "namespace probe { inline int g_orphan = 0; }\n", encoding="utf-8"
    )
    code, output = run_checker(root, rules)
    report.check(
        code == 1 and "g_orphan" in output,
        "a shared object in an orphan .inl must be found, not skipped by suffix",
        f"exit {code}: {output.strip()[:400]}",
    )


def scenario_malformed_rules(report: Report, tmp: Path) -> None:
    root = tmp / "hazards"  # already built
    rules = tmp / "malformed-rules.txt"
    rules.write_text(
        "[allowlist]\nengine/src/x.cpp|only_two_fields\n", encoding="utf-8"
    )
    code, output = run_checker(root, rules)
    report.check(
        code == 2 and "three |-separated fields" in output,
        "a malformed rules entry must be refused",
        output.strip(),
    )
    rules.write_text("[nonsense]\n", encoding="utf-8")
    code, output = run_checker(root, rules)
    report.check(
        code == 2 and "unknown section" in output,
        "an unknown rules section must be refused",
        output.strip(),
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

    code, output = run_checker(root, REAL_RULES)
    hit = f"engine/src/geometry/csg_navigator.cpp:{insert_at + 2}"
    report.check(
        code == 1 and hit in output,
        "an injected static in a real engine source must be reported at its line",
        output.strip()[:400],
    )
    report.check(
        "g_injected_counter" in output,
        "and it must be reported by name",
        output.strip()[:400],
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
        scenario_clean(report, tmp)
        scenario_mutable_is_not_allowlistable(report, tmp)
        scenario_skipped_region(report, tmp)
        scenario_broken_tree(report, tmp)
        scenario_environment(report, tmp)
        scenario_internal_failures(report, tmp)
        scenario_symlinks(report, tmp)
        scenario_reach(report, tmp)
        scenario_malformed_rules(report, tmp)
        if not options.no_real_tree:
            scenario_real_tree(report, tmp)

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
