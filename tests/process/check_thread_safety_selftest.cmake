# check_thread_safety_selftest.cmake - the guard's own guard.
#
# WHY THIS EXISTS. check_thread_safety.cmake is a checker, and a checker that
# has quietly stopped checking reports exactly what a clean tree reports. Its
# whole family in this repo exists because of that failure mode - a test that
# passes without running - and it has already happened to this very file twice:
# once when CMake's list splitting stopped honouring `;` after an unmatched `]`
# and the scan came back clean over a file it had abandoned at line 358, and
# once when a whole-file regex deleted the newlines inside a block comment and
# every finding below one was reported four lines above where it lived. Both
# were found by DRIVING it. This file is that driving, made repeatable: the
# change log for stage G2a records five constructs injected by hand, and a
# record of an injection that happened once is not a check.
#
# HOW, and the choice matters. The fixture is a COPY OF THE REAL ENGINE TREE
# with constructs written into it, not a synthetic directory. That buys three
# things a hand-built fixture would not:
#   * the source-count floor and the allowlist are satisfied naturally, so the
#     scan runs in its real configuration with no test-only dials to weaken it
#     (a checker with a "just for the self-test" switch is one switch away from
#     being off in production);
#   * the BASELINE case proves the copy is clean, so any finding in the cases
#     after it belongs to the construct injected and not to the fixture;
#   * an injection that suppressed an unrelated real finding would show up as
#     a miscount.
#
# Invoked from tests/CMakeLists.txt as
#     cmake -DREPO=<source dir> -DWORK=<scratch dir> -P <this file>

cmake_minimum_required(VERSION 3.24)

if(NOT DEFINED REPO OR NOT DEFINED WORK)
  message(FATAL_ERROR
    "check_thread_safety_selftest.cmake: REPO and WORK are both required")
endif()
get_filename_component(REPO "${REPO}" ABSOLUTE)
get_filename_component(WORK "${WORK}" ABSOLUTE)

set(scan "${CMAKE_CURRENT_LIST_DIR}/check_thread_safety.cmake")
if(NOT EXISTS "${scan}")
  message(FATAL_ERROR
    "check_thread_safety_selftest.cmake: the scan it drives is missing: "
    "${scan}")
endif()

set(fixture "${WORK}/tree")
set(injected "${fixture}/engine/src/selftest")

# ---------------------------------------------------------------------------
# Run the scan over the fixture. Returns the combined report and whether it
# refused.
# ---------------------------------------------------------------------------
function(run_scan out_failed out_report)
  execute_process(
    COMMAND "${CMAKE_COMMAND}" "-DREPO=${fixture}" -P "${scan}"
    RESULT_VARIABLE rc
    OUTPUT_VARIABLE out
    ERROR_VARIABLE err)
  if(rc EQUAL 0)
    set(${out_failed} FALSE PARENT_SCOPE)
  else()
    set(${out_failed} TRUE PARENT_SCOPE)
  endif()
  set(${out_report} "${out}${err}" PARENT_SCOPE)
endfunction()

# A finding count, read back off the report the scan prints.
#
# THE WHITESPACE IS A CHARACTER CLASS AND NOT A SPACE, which is not fussiness:
# `message(FATAL_ERROR)` REWRAPS its text, so the count and the word it belongs
# to land on the same line only while the sentence before them is short enough.
# It stopped matching the moment the count reached two digits, and a reader
# that fails to match returns 0 - a count assertion that had quietly become
# "the scan reported nothing", which is the exact shape of failure this file
# exists to catch one level down.
function(finding_count report out_var)
  if(report MATCHES "([0-9]+)[ \t\r\n]+finding\\(s\\)")
    set(${out_var} "${CMAKE_MATCH_1}" PARENT_SCOPE)
  else()
    set(${out_var} 0 PARENT_SCOPE)
  endif()
endfunction()

# ---------------------------------------------------------------------------
# The fixture: the real engine tree, copied.
# ---------------------------------------------------------------------------
file(REMOVE_RECURSE "${fixture}")
file(MAKE_DIRECTORY "${fixture}")
file(COPY "${REPO}/engine" DESTINATION "${fixture}")

# --- CASE 1: the baseline. -------------------------------------------------
# The copy must be clean, or nothing after this proves anything.
run_scan(failed report)
if(failed)
  message(FATAL_ERROR
    "self-test baseline: the scan refuses an UNMODIFIED copy of the engine "
    "tree, so every case below would be measuring the fixture rather than "
    "the construct it injects.\n${report}")
endif()

# ---------------------------------------------------------------------------
# CASE 2: every construct that MUST be caught, one per file, in one run.
#
# Each entry is <file>|<line it must be reported at>. The line numbers are
# part of the assertion and not decoration: a checker that finds the right
# construct and names the wrong place is the failure this file was written
# for the second time.
# ---------------------------------------------------------------------------
file(MAKE_DIRECTORY "${injected}")

# A `mutable` member - a const method can write it, and every transport call
# is a const method on a shared object.
file(WRITE "${injected}/mutable_member.cpp"
"namespace nse::selftest
{
class Thing
{
  double value() const { return cache_ = 1.0; }
  mutable double cache_ = 0.0;
};
} // namespace nse::selftest
")

# A function-local static counter: one object, every thread.
file(WRITE "${injected}/static_counter.cpp"
"namespace nse::selftest
{
int count_calls()
{
  static int calls = 0;
  return ++calls;
}
} // namespace nse::selftest
")

# The same hazard wearing a container.
file(WRITE "${injected}/static_buffer.cpp"
"#include <vector>
namespace nse::selftest
{
void fill()
{
  static std::vector<double> shared;
  shared.clear();
}
} // namespace nse::selftest
")

# A static OBJECT whose constructor arguments could be mistaken for a
# parameter list - the case the parameter-list heuristic has to get right.
file(WRITE "${injected}/static_object.cpp"
"namespace nse::selftest
{
struct Seeded
{
  Seeded(double a, double b) : x(a + b) {}
  double x;
};
double seeded_value()
{
  static Seeded seeded(1.0, 2.0);
  return seeded.x;
}
} // namespace nse::selftest
")

# A function-local `static const` table: safe on its own terms, but it is
# initialised on FIRST CALL and rests on the magic-static guarantee, so it
# must be named in the allowlist rather than waved through.
file(WRITE "${injected}/static_const_table.cpp"
"namespace nse::selftest
{
int lookup(int i)
{
  static const int table[3] = {1, 2, 3};
  return table[i];
}
} // namespace nse::selftest
")

# THE SPELLING WITH NO KEYWORD (the gap this self-test was added with): a
# namespace-scope object in an anonymous namespace is shared by every worker
# exactly as a `static` is, and carries no `static` to search for.
file(WRITE "${injected}/namespace_scope_global.cpp"
"#include <vector>
namespace nse::selftest
{
namespace
{
std::vector<double> g_scratch;
} // namespace
void fill() { g_scratch.clear(); }
} // namespace nse::selftest
")

# THE SPELLING WITH A CALL IN THE INITIALISER, in all three of its forms. Each
# of these was WAVED THROUGH: the classifier told a function from an object by
# looking for a parameter list anywhere in the declaration, and the `()` of a
# no-argument call in an initialiser is one. A shared scratch buffer built by a
# helper is the likeliest shape of all - `= build()`, `= make()`, `= T()`.
file(WRITE "${injected}/call_initialiser.cpp"
"#include <vector>
namespace nse::selftest
{
std::vector<double> build();
std::vector<double> g_made = build();
double from_static()
{
  static std::vector<double> table = build();
  return table.front();
}
double from_auto()
{
  static auto cache = std::vector<double>();
  return cache.empty() ? 0.0 : cache.front();
}
} // namespace nse::selftest
")

# A NAMESPACE-SCOPE POINTER whose const binds to the POINTEE. `const double *p`
# is a writable pointer that every worker shares; only `T *const p` and a
# non-pointer `const T v` are read-only. The scan accepted the first as a
# namespace-scope const, because the declaration begins with the word.
file(WRITE "${injected}/const_pointer.cpp"
"namespace nse::selftest
{
const double *g_current = nullptr;
void point(const double *p) { g_current = p; }
} // namespace nse::selftest
")

# THE UNDECIDABLE ONE, which must still be REFUSED and must say what it is.
# `Foo f(Bar);` is a declaration if Bar names a type and an object if it names
# a variable, and only name lookup tells them apart. Both spellings below are
# reported, and the report has to name the one-word fix rather than accuse a
# forward declaration of being shared mutable state.
file(WRITE "${injected}/ambiguous_parameter.cpp"
"#include <vector>
namespace nse::selftest
{
double squared(Scalar);
double sized()
{
  static std::vector<double> buf(kSize);
  return buf.front();
}
} // namespace nse::selftest
")

# THE SPELLING BEHIND A TAG KEYWORD, and the same miss from the other side.
# `struct Counter g_elaborated;` declares an OBJECT, shared by every worker
# exactly as `Counter g_elaborated;` would be - and the column-0 trigger used
# to skip every line opening `struct`/`class`/`union`/`enum` as a type, so the
# tag bought it a free pass. `::std::vector<double> g;` was invisible for the
# mirror reason: the trigger asked for a LETTER at column 0, and a qualified
# name starts with a colon. Both came back CLEAN before the fix.
#
# AND THE TWO OF THEM AT ONCE, which came back clean after it: the tag peel
# read the type's own name as a single unqualified identifier, so
# `struct selftest::Counter g;` lost `selftest` and was left holding
# `::Counter g` - a tail starting with a colon, which is not a declarator, so
# the line was passed over. The same shared object as the other two.
file(WRITE "${injected}/tagged_and_qualified.cpp"
"#include <vector>
namespace nse::selftest
{
struct Counter
{
  int n = 0;
};
struct Counter g_elaborated;
::std::vector<double> g_qualified;
} // namespace nse::selftest
namespace nse
{
struct selftest::Counter g_qualified_tag;
} // namespace nse
")

# THE SPELLING BEHIND AN ATTRIBUTE. `[[maybe_unused]] std::vector<double> g;`
# starts with neither a letter nor a `::`, so the column-0 trigger could not see
# it - and worse, the sentinel strip was a global `string(REGEX REPLACE "^@")`,
# which ate the `@` of the `@LBRK@` token the `[` had become and left the
# classifier reading a line whose first word was `LBRK`. Both halves are fixed
# in `line_at`; this pins the object being found, under its own name.
file(WRITE "${injected}/attributed.cpp"
"#include <vector>
namespace nse::selftest
{
[[maybe_unused]] std::vector<double> g_attributed;
} // namespace nse::selftest
")

# A `/*` INSIDE A LINE COMMENT OPENS NOTHING, and getting that precedence
# backwards did not mis-report anything - it silenced the REST OF THE FILE.
# The reader tested for an unclosed `/*` before it stripped `//`, so the `/*`
# below put it into "inside a block comment" and everything under it went
# unread, with the scan reporting CLEAN. This is the widest-blast-radius
# version of the one failure this whole file guards against: one comment
# anywhere silences every line below it.
file(WRITE "${injected}/line_comment_star.cpp"
"#include <vector>
namespace nse::selftest
{
// a comment that opens a /* and never closes it
void fill()
{
  static std::vector<double> g_after_line_comment;
  g_after_line_comment.clear();
}
} // namespace nse::selftest
")

# AN OBJECT BEHIND `alignas(...)`, which is the spelling `[[...]]` left out.
# R5 taught `line_at` to peel a leading attribute; `alignas` is the other way
# of writing the same idea and was not peeled, so BOTH halves of R5's defect
# came back on it: a compile-time constant behind an `alignas` was reported as
# shared mutable state (see the must-ACCEPT file), and a genuinely shared
# object behind one was reported UNDER THE NAME `alignas` - the name reader
# cuts at the first `(`. The NAME is asserted below for R5's reason: the line
# was right all along, so a line-only assertion passes over this.
file(WRITE "${injected}/aligned.cpp"
"#include <vector>
namespace nse::selftest
{
alignas(64) std::vector<double> g_aligned;
} // namespace nse::selftest
")

# A TYPE WITH PARENTHESES IN IT. `std::function<void(int)>` carries a
# parameter list inside the TYPE, and the classifier read it as the
# declaration's own - so a shared callback slot, at namespace scope and as a
# function-local `static` alike, was called a function and waved through in
# silence. `double (*g_fn)(double a)` is the same miss wearing the other hat:
# a POINTER to a function is an object, and the parameters it names really ARE
# declarations, so every test in the scan answered "function" - the better the
# declaration was written, the more completely it was missed. Its NAME is
# asserted too, for `alignas`'s reason: the name reader cuts at the first `(`,
# and this is the one shape whose name lives inside the parentheses, so the
# unnamed-parameter spelling came back as an object called `double`.
#
# And the const one indirection out: `const double *const *p` carries a
# `* const` and is STILL a writable shared pointer, because that const binds to
# the INNER pointer. R2 closed `const double *p`; this is the same sentence one
# star further out.
file(WRITE "${injected}/parenthesised_type.cpp"
"#include <functional>
namespace nse::selftest
{
std::function<void(int)> g_hook;
double (*g_fn)(double a) = nullptr;
const double *const *g_indirect = nullptr;
double from_static()
{
  static std::function<double(double)> s_hook;
  return s_hook(1.0);
}
} // namespace nse::selftest
")

# LINE ACCOUNTING ACROSS A MULTI-LINE BLOCK COMMENT. The construct is on line
# 10 and the scan has to say 10 - stripping the comment must not take its
# newlines with it.
file(WRITE "${injected}/block_comment_lines.cpp"
"namespace nse::selftest
{
/* an ordinary block comment
   that runs to several lines
   the way a header note does
   before the code it describes
*/
int count_calls()
{
  static int calls = 0;
  return ++calls;
}
} // namespace nse::selftest
")

set(expected
  "engine/src/selftest/mutable_member.cpp:6"
  "engine/src/selftest/static_counter.cpp:5"
  "engine/src/selftest/static_buffer.cpp:6"
  "engine/src/selftest/static_object.cpp:10"
  "engine/src/selftest/static_const_table.cpp:5"
  "engine/src/selftest/namespace_scope_global.cpp:6"
  "engine/src/selftest/call_initialiser.cpp:5"
  "engine/src/selftest/call_initialiser.cpp:8"
  "engine/src/selftest/call_initialiser.cpp:13"
  "engine/src/selftest/const_pointer.cpp:3"
  "engine/src/selftest/ambiguous_parameter.cpp:4"
  "engine/src/selftest/ambiguous_parameter.cpp:7"
  "engine/src/selftest/tagged_and_qualified.cpp:8"
  "engine/src/selftest/tagged_and_qualified.cpp:9"
  "engine/src/selftest/tagged_and_qualified.cpp:13"
  "engine/src/selftest/attributed.cpp:4"
  "engine/src/selftest/line_comment_star.cpp:7"
  "engine/src/selftest/aligned.cpp:4"
  "engine/src/selftest/parenthesised_type.cpp:4"
  "engine/src/selftest/parenthesised_type.cpp:5"
  "engine/src/selftest/parenthesised_type.cpp:6"
  "engine/src/selftest/parenthesised_type.cpp:9"
  "engine/src/selftest/block_comment_lines.cpp:10"
)

run_scan(failed report)
if(NOT failed)
  message(FATAL_ERROR
    "self-test: the scan passed a tree holding every construct it exists to "
    "refuse. It is not checking anything.\n${report}")
endif()

set(missing "")
foreach(want IN LISTS expected)
  if(NOT report MATCHES "${want}:")
    string(APPEND missing "\n  ${want}")
  endif()
endforeach()
if(NOT missing STREQUAL "")
  message(FATAL_ERROR
    "self-test: the scan did not report these at the file and line they live "
    "at:${missing}\n\nWhat it did report:\n${report}")
endif()

# The undecidable pair must be refused AS UNDECIDABLE. Reporting them at the
# right line is not enough: the whole point of that verdict is the advice it
# carries, and a checker that tells the author of a forward declaration to
# make it `thread_local` sends them somewhere there is nothing to fix.
if(NOT report MATCHES "ambiguous_parameter.cpp:4: this checker cannot tell")
  message(FATAL_ERROR
    "self-test: the ambiguous declaration was refused, but not as ambiguous - "
    "so the report is giving advice for the wrong one of its two "
    "readings.\n${report}")
endif()
if(NOT report MATCHES "NAME THE PARAMETER")
  message(FATAL_ERROR
    "self-test: the ambiguous verdict no longer names the one-word fix.\n"
    "${report}")
endif()

# AND THE ATTRIBUTED OBJECT MUST BE NAMED, not merely located. The line alone
# would not have caught the defect this case exists for: it was reported at the
# right line all along, as an object called `LBRK` - the token a `[` becomes in
# this scan - because the sentinel strip was a global replace and took the
# bracket token's `@` with it. So the identifier is asserted too.
if(NOT report MATCHES "`g_attributed`")
  message(FATAL_ERROR
    "self-test: the object behind an attribute was reported, but not under its "
    "own name - the leading `[` is being read as part of the declaration "
    "again.\n${report}")
endif()

# AND THE SAME ASSERTION FOR `alignas`, for exactly the same reason: the
# object behind one was reported at the RIGHT LINE all along, as an object
# called `alignas`, because the name reader cuts at the first `(`. A line-only
# assertion passes over that, which is what makes this one worth spelling out.
if(NOT report MATCHES "`g_aligned`")
  message(FATAL_ERROR
    "self-test: the object behind an `alignas(...)` was reported, but not "
    "under its own name - the alignment specifier is being read as part of "
    "the declaration again.\n${report}")
endif()

# AND THE TWO WHOSE TYPE HOLDS PARENTHESES, for the same reason a third time.
# `std::function<void(int)> g_hook` cut at the first `(` is an object called
# `void`, and `double (*g_fn)(double)` cut there is one called `double` - both
# type keywords, neither an identifier the allowlist the verdict points at
# could ever match. The line was never the thing that was wrong here.
foreach(want_name "g_hook" "g_fn")
  if(NOT report MATCHES "`${want_name}`")
    message(FATAL_ERROR
      "self-test: the object whose TYPE carries parentheses was reported, but "
      "not under its own name (`${want_name}`) - the type's own parameter "
      "list is being read as the declaration's again.\n${report}")
  endif()
endforeach()

# And NOTHING ELSE. A miscount means either an injection produced two findings
# or the fixture grew one of its own - both of which make the assertions above
# weaker than they read.
list(LENGTH expected want_count)
finding_count("${report}" got_count)
if(NOT got_count EQUAL want_count)
  message(FATAL_ERROR
    "self-test: expected exactly ${want_count} findings, got ${got_count}. "
    "Every injected construct must produce exactly one, or the count is "
    "hiding an extra.\n${report}")
endif()

# ---------------------------------------------------------------------------
# CASE 3: every construct that MUST be accepted.
#
# The other half, and the half that decides whether the scan survives: a
# checker that cries wolf over ordinary code gets switched off, and then the
# constructs above go unwatched too.
# ---------------------------------------------------------------------------
file(REMOVE_RECURSE "${injected}")
file(MAKE_DIRECTORY "${injected}")

file(WRITE "${injected}/accepted.cpp"
"#include <cstddef>
#include <functional>
#include <vector>
namespace nse::selftest
{
struct Options
{
  int n = 0;
};

// Compile-time constants are not state, with or without `inline`.
constexpr double kConstant = 2.5;
inline constexpr int kInlineConstant = 3;

// A namespace-scope const object: read-only, and initialised before main -
// so before any worker exists. Including one built by a CALL, whose `()` is
// not a parameter list, and one whose const reaches the pointers.
const std::vector<double> kTable = {1.0, 2.0};
const std::vector<double> kBuilt = std::vector<double>(2, 1.0);
const char *const kNames[] = {\"first\", \"second\"};

// Declarations whose parameters have no NAMES. A type keyword cannot be an
// expression, so these are parameter lists and not constructor arguments -
// the reading that had an ordinary forward declaration reported as shared
// mutable state.
double squared(double);
void reset(int, std::size_t);
const char *label(unsigned);

// A static FUNCTION holds nothing: its arguments are declarations.
static double helper(double a, double b)
{
  return a + b;
}

// A DEFAULT ARGUMENT spelled with braces. The declaration does not end at
// that `{` - it is inside the parentheses - and a checker that cut there
// would lose the parameter list and call this shared mutable state.
double wrapped(const Options &options = {})
{
  return helper(kConstant, kTable.front()) +
         static_cast<double>(options.n) * kInlineConstant;
}

// The same, with clang-format's wrapped return type putting the declarator
// on its own line at column 0.
double
also_wrapped(const Options &options = {})
{
  return wrapped(options);
}

// An `==` at the top level of a declaration is NOT an initialiser, and the
// splitter that finds the initialiser has to step over it - cutting here would
// leave `bool operator` as the declarator and call it an object.
bool operator==(const Options &a, const Options &b)
{
  return a.n == b.n;
}

// TAG KEYWORDS THAT REALLY DO DECLARE A TYPE AND NO OBJECT - a definition, a
// base clause, a `final` one, a forward declaration, an `enum class` with an
// underlying type. Each has NOTHING left once the tag and the type's own name
// are peeled, which is exactly what separates them from an elaborated object
// declaration. This is the half that decides whether the fix for that miss was
// a rule or a guess.
struct Plain
{
  int n = 0;
};
class Sealed final
{
  int n = 0;
};
class Derived final : public Sealed
{
};
enum class Kind : int
{
  kOne
};
struct Forward;
union Value
{
  int i;
  double d;
};

// ATTRIBUTES IN FRONT OF THINGS THAT ARE NOT STATE. Peeling a leading
// attribute widens what the scan looks at, so the half that must keep passing
// is here: a declaration whose attribute used to hide it from the trigger
// entirely, and a constant that the broken sentinel strip would have reported
// as an un-allowlisted object because `LBRK@...` is not the word `constexpr`.
[[nodiscard]] double attributed(double);
[[maybe_unused]] constexpr int kAttributedConstant = 7;
[[maybe_unused]] const std::vector<double> kAttributedTable = {1.0};

// DECLARATION SPECIFIERS IN THE OTHER ORDER. C++ lets them be written either
// way, and the classifier used to keep only what FOLLOWED `static` - so this
// constant reached it as `int kReordered`, with neither `constexpr` nor
// `const` left to see, and was reported as un-allowlisted shared mutable
// state under advice (\"make it `static const`\") for a declaration that
// already was one.
inline double reordered()
{
  constexpr static int kReordered = 7;
  return kReordered;
}

// A static member FUNCTION whose RETURN TYPE begins with `const`. That word
// belongs to the return type and says nothing about whether the declaration
// is an object - only the parameter list does, and this branch used to decide
// on the first word alone and never reach it.
struct Statics
{
  static const std::vector<double> &instance();
  static const char *name();
  static const double *coefficients(int n);
  static std::function<void(int)> hook();
};

// ORDINARY CODE WHOSE TYPES CARRY PARENTHESES. Peeling a template argument
// list before asking about a parameter list widens what the scan calls an
// object, so the half that must keep passing is here: functions that take and
// return a `std::function`, a namespace-scope const one, and a compile-time
// constant function POINTER - the shape whose declarator lives inside the
// parentheses, which must still be read as the constant it is.
void register_hook(std::function<void(int)> h);
std::function<void(int)> make_hook();
const std::function<void(int)> kHook = nullptr;
constexpr double (*kSampler)(double) = nullptr;

// `alignas(...)` DECLARES NOTHING, exactly as `[[...]]` does. An alignment
// says nothing about who may write the object, so it must not decide the
// verdict - a `constexpr` behind one was reported as shared mutable state.
// The nested spelling is here because the argument can itself hold
// parentheses, which a non-walking peel would stop inside.
alignas(64) constexpr double kAlignedConstant[2] = {1.0, 2.0};
alignas(alignof(double)) constexpr int kNestedAlignment = 3;
alignas(64) inline constexpr int kAlignedInline = 4;

// `inline namespace` OPENS A SCOPE AND DECLARES NO OBJECT. The skip list is a
// list of words a line STARTS with, and one specifier in front of `namespace`
// was enough to hide it - the namespace was reported as a shared object named
// after itself.
inline namespace v2
{
constexpr int kVersion = 2;
} // namespace v2

// A LAMBDA-DECLARATOR's `mutable` is the OPPOSITE of the hazard: it says the
// closure's own copy may be written, and a closure is per-call state no two
// threads share. It was reported as a shared mutable member, under advice
// that means nothing for a lambda.
inline double running_total(const std::vector<double> &in)
{
  double acc = 0.0;
  auto add = [acc](double x) mutable { return acc += x; };
  for(double x : in)
    acc = add(x);
  return acc;
}
} // namespace nse::selftest
")

run_scan(failed report)
if(failed)
  message(FATAL_ERROR
    "self-test: the scan refused ordinary code it has to accept - constants, "
    "a namespace-scope const (including one built by a call and one whose "
    "const reaches the pointers), a static function (including one whose "
    "RETURN type is const), a constant whose specifiers are written in the "
    "other order, a constant behind an `alignas`, an `inline namespace`, a "
    "mutable LAMBDA, unnamed parameters, an operator==, a braced default "
    "argument or a wrapped return type. A checker that cries wolf gets "
    "switched off, and then nothing is watched.\n${report}")
endif()

file(REMOVE_RECURSE "${fixture}")
message(STATUS
  "thread-safety self-test: baseline clean, ${want_count} constructs refused "
  "at the right file and line, and ordinary code accepted.")
