# check_thread_safety.cmake - the engine declares no new shared mutable state.
#
# THE RULE (plan.txt D16 / G2-D1(b)): from stage G2 the engine is run by
# several worker threads over ONE Navigator, ONE ProcessManager, ONE Source and
# ONE set of bound Materials. Every worker's private state is handed to it by
# the caller - its Rng, its ParticleStack, its ChunkPartial's tallies - so the
# shared graph must hold nothing writable. THREE constructs would quietly break
# that, and none of them announces itself in a review:
#
#   * a `mutable` member, which lets a const method (and every transport call
#     is one) write to a shared object;
#   * a function-local `static` that is neither `const` nor `thread_local`,
#     which is one object shared by every thread that calls the function;
#   * a NAMESPACE-SCOPE object that is not `const`, which is the same hazard
#     with no keyword on it at all. `std::vector<double> cdf;` written above a
#     sampler instead of inside it is shared by every worker exactly as a
#     `static` would be, and the first version of this scan could not see it -
#     it searched for `static`, and this spelling has none. The audit swept
#     for these by hand and found none (plan.txt, D16 item 3); a sweep the
#     guard cannot repeat is a sweep that stops being true.
#
# The D16 audit (recorded in plan.txt, "STAGE G2 - AS LANDED") found the engine
# already clean: no `mutable` anywhere, no mutable namespace-scope globals, and
# every function-local `static` either `constexpr`, `const` or `thread_local`.
# THIS FILE IS THE GUARD THAT KEEPS IT so - the drift it is aimed at is a single
# scratch buffer added to a sampler two phases from now, in a file nobody
# re-reads. A sweep proves a moment; a check proves every commit after it.
#
# WHAT IT ACCEPTS, and it refuses everything else:
#
#   constexpr ...          a compile-time constant. Not state.
#   <fn>(...)              a member/internal-linkage/free FUNCTION - it has a
#                          parameter list, so it holds nothing. The parameter
#                          list is read off the DECLARATOR (everything before
#                          any `=`), because the parentheses in
#                          `static std::vector<double> b = build();` are a CALL
#                          and not a parameter list. It is the ONLY thing that
#                          separates a function from an object, so it is asked
#                          of a `static const` declaration too: the `const` in
#                          `static const char *name();` belongs to the RETURN
#                          TYPE and settles nothing.
#   a namespace-scope
#   `const` object         read-only, and initialised before main, so before
#                          any worker exists - PROVIDED the const reaches the
#                          object rather than a pointee: `const T *p` is a
#                          writable pointer and is refused, `T *const p` and
#                          `const T v` are not, and `const T *const *p` is
#                          refused too, because that const reaches the INNER
#                          pointer and the outer one is the object. A
#                          function-local `static const` is NOT accepted
#                          silently either: it is initialised on first call,
#                          i.e. by whichever worker gets there first, and rests
#                          on the magic-static guarantee - a thing worth naming
#                          per object.
#   an ALLOWLISTED object  named below, file and identifier, with the reason
#                          it is safe written beside it.
#
# EVERY QUESTION ABOUT PARENTHESES IS ASKED WITH THE TEMPLATE ARGUMENTS GONE,
# because a template argument list belongs to the TYPE and not to the
# declarator. `std::function<void(int)> g_hook;` carries a parameter list
# inside its own type: read as the declaration's, it made a shared callback
# slot look like a function and the scan passed it in silence - the same
# failure the initialiser cut (`= build()`) closed, one bracket further in.
# And the mirror of it: a POINTER TO A FUNCTION is an object whose parameter
# list is real (`double (*g_fn)(double a)`), so it is told from a function by
# SHAPE - `(*name)(` is a declarator followed by the pointee's parameters, and
# no function declaration has that. Its NAME lives inside those parentheses,
# which is the one shape where cutting at the first `(` names a type keyword
# instead of the object.
#
# THE SPECIFIERS ARE READ WHEREVER THE AUTHOR PUT THEM, because C++ places no
# order on them. `static` is REMOVED from the declaration rather than cut from
# it: keeping only what FOLLOWED the keyword threw away a `constexpr static`
# constant's `constexpr` and reported the constant as shared mutable state,
# under advice for a declaration it already was.
#
# HOW IT KNOWS IT IS AT NAMESPACE SCOPE, since it does not parse C++: COLUMN 0.
# The tree is clang-formatted, namespaces are not indented and everything
# nested is, and `format.sh --check` in the lint job is what keeps that true.
# The two scopes column 0 excludes are exactly the two that need no watching -
# a class member is per-object, a function local is per-call, and the shared
# case of each is spelled `static`.
#
# WHAT COLUMN 0 SKIPS, and the two spellings it used to skip WRONGLY. A line
# opening `namespace`, `template`, `typedef`, `using`, `friend`, an access
# specifier or `static_assert` declares a scope, an alias or an assertion, and
# no object. `struct`/`class`/`union`/`enum` were on that list too, which was a
# guess rather than a rule: `struct Counter g_elaborated;` declares an object
# shared by every worker exactly as `Counter g_elaborated;` does, and the tag
# was buying it a free pass. The tag is now peeled and the question asked
# again - a definition, a forward declaration and a base clause have nothing
# left after the type's own name, an object declaration has its declarator -
# so no name lookup is needed to tell them apart. That name may be QUALIFIED:
# peeling only an unqualified identifier left `struct selftest::Counter g;`
# holding `::Counter g`, and a tail starting with a colon is not a declarator,
# so the object went unseen. A leading `::` counts as
# column 0 for the same reason: `::std::vector<double> cdf;` is the same shared
# object as `std::vector<double> cdf;`, and it was invisible because the
# trigger asked for a letter. A LEADING ATTRIBUTE is peeled off in `line_at`
# for the third version of that reason - `[[maybe_unused]] std::vector<double>
# cdf;` starts with neither a letter nor a colon, an attribute declares
# nothing, and what follows it is the declaration to classify.
#
# It REFUSES RATHER THAN GUESSES (the check_ci_parity precedent): a `static`
# whose declaration it cannot classify is an error, not a pass. A checker that
# shrugged at a construct it did not understand would report "clean" for
# exactly the novel spelling a future defect arrives in.
#
# It matches on COMMENT-STRIPPED, STRING-STRIPPED text, deliberately. The tree
# already carries the sentence "the engine has no mutable state" in a comment
# (engine/src/sim/scenario_compile.cpp), and prose about neutrons scattering
# off "static targets" in a dozen more. A scan that fired on writing ABOUT the
# rule would be switched off inside a week. WHICH COMMENT IS WHICH IS SETTLED
# BY A WALK rather than by an order of regexes: a `/*` inside a `//` opens
# nothing, and deciding otherwise did not mis-report a line - it stopped the
# reader dead and reported the rest of the file clean. See read_stripped_lines.
#
# TWO MORE THINGS DECLARE NOTHING and are peeled wherever they lead: `alignas
# (...)`, the other spelling of `[[...]]`, and `inline` in front of the skip
# list, which is what `inline namespace` is. Both were read as declarations of
# their own - one as an object literally named `alignas`.
#
# AND `mutable` HAS TWO READINGS. On a member it is the hazard; on a LAMBDA
# (`[acc](double x) mutable`) it is per-call state no two threads share. They
# are told apart by position, at the `mutable` check itself.
#
# Invoked from tests/CMakeLists.txt as
#     cmake -DREPO=<source dir> -P check_thread_safety.cmake

cmake_minimum_required(VERSION 3.24)

if(NOT DEFINED REPO)
  message(FATAL_ERROR "check_thread_safety.cmake: REPO is required")
endif()
# Absolute, for check_ci_parity.cmake's reason: file(GLOB_RECURSE) returns
# absolute paths, and the reports below print paths relative to REPO.
get_filename_component(REPO "${REPO}" ABSOLUTE)

# ---------------------------------------------------------------------------
# THE ALLOWLIST - every shared object in the engine, and why it is safe.
#
# Format: <path relative to REPO>|<identifier>|<why it is safe>
#
# This is the whole of the engine's non-const static surface as the D16 audit
# found it (plan.txt, "STAGE G2 - AS LANDED"). Adding an entry is a deliberate
# act with a reason attached; an entry that matches nothing is an ERROR below,
# so the list cannot rot into a list of things that used to be true.
#
# No semicolons in a reason: this is a CMake list, and one would split the
# entry in two.
# ---------------------------------------------------------------------------
set(allowlist
  "engine/src/physics/process.cpp|photons|thread_local scratch buffer for the \
relaxation cascade's fluorescence photons - one per thread, cleared before \
every use, never read across a call"
  "engine/src/physics/electron_process.cpp|photons|thread_local scratch buffer, \
the electron-side twin of the above - one per thread, cleared before every use"
  "engine/src/data/multiple_scattering_sampler.cpp|cdf|thread_local scratch \
buffer for the elastic-scattering inverse-CDF draw - one per thread, assign()ed \
to its full size before every use"
  "engine/src/data/presets.cpp|entries|function-local static CONST catalogue, \
initialised once under the C++11 magic-static guarantee and read-only \
thereafter - handed out as a const reference"
  "engine/src/tally/dose_tables.cpp|table|function-local static CONST \
flux-to-dose table (photon and neutron, one each), initialised once under the \
magic-static guarantee and read-only thereafter"
)

# ---------------------------------------------------------------------------
# Helpers.
# ---------------------------------------------------------------------------

# Read a file as a list of lines with comments and string literals removed,
# keeping ONE list entry per source line so a finding can name its line number.
#
# THREE CHARACTERS ARE SUBSTITUTED OUT and stay that way until a finding is
# printed: `;` `[` `]`, as `@SEMI@` `@LBRK@` `@RBRK@`. A CMake list is
# semicolon-separated, so a source line carrying a `;` would split into two
# entries and shift every line number after it - and escaping it instead only
# moves the problem into the chunk text. The brackets are the same failure
# wearing a disguise: CMake's list splitting stops honouring `;` after an
# unmatched `]` (`x];y;z` is ONE element), so a line ending in a comment like
# `// (0, 1]` silently swallows the fifty lines after it. Substituting all
# three out is the version with no residue - nothing downstream needs the
# literal character, only the knowledge that a declaration ended or an array
# bound began.
#
# EVERY LINE ALSO CARRIES A LEADING `@`, for the second half of the same
# problem: a CMake list drops empty elements, and a source file's blank lines
# and comment-only lines are empty. Dropped, they shift every line number after
# them - which is a checker that reports the wrong place, the one failure mode
# worse than reporting nothing. The sentinel makes every line non-empty; it is
# stripped on the way out.
#
# BLOCK COMMENTS ARE STRIPPED LINE BY LINE, IN STATE, and that is the third
# instance of the same failure rather than a stylistic preference. Replacing a
# `/* ... */` across the whole file in one regex deletes the NEWLINES inside it
# too, so a five-line comment silently renumbers everything below it and the
# checker reports a finding four lines above where it lives. Walking the lines
# and carrying an "inside a block comment" flag removes the same text and keeps
# the line count exact.
#
# The order is strings, then block comments, then `//`. Strings go first so
# that neither a `//` in a URL nor a `/*` inside a string literal is read as
# the comment it is only quoting.
function(read_stripped_lines path out_var)
  file(READ "${path}" content)
  string(REPLACE ";" " @SEMI@ " content "${content}")
  string(REPLACE "[" "@LBRK@" content "${content}")
  string(REPLACE "]" "@RBRK@" content "${content}")
  string(REPLACE "\r" "" content "${content}")
  string(REPLACE "\n" ";@" content "${content}")
  set(content "@${content}")
  set(out "")
  set(in_block FALSE)
  foreach(line IN LISTS content)
    if(in_block)
      # Inside a /* ... */. Everything up to and including a `*/` is comment;
      # if there is none, the whole line is.
      if(line MATCHES "\\*/(.*)$")
        set(line "@${CMAKE_MATCH_1}")
        set(in_block FALSE)
      else()
        set(line "@")
      endif()
    endif()
    if(NOT in_block)
      string(REGEX REPLACE "\"[^\"]*\"" "\"\"" line "${line}")
      # Closed block comments on this line, however many.
      string(REGEX REPLACE "/\\*([^*]|\\*+[^*/])*\\*+/" " " line "${line}")
      # WHAT IS LEFT IS DECIDED BY WHICHEVER OPENER COMES FIRST, and that is a
      # WALK rather than two ordered regexes. Testing for an unclosed `/*` and
      # only then stripping `//` gets the precedence backwards: in
      #     // a comment that opens a /* and never closes it
      # the `/*` is INSIDE a line comment and opens nothing, but the block test
      # ran first, saw it, and put the reader into "inside a block comment" for
      # the whole REST OF THE FILE. Everything below went unread and the scan
      # reported CLEAN - measured, over a shared static buffer, a static
      # counter and a `mutable` member, none of which was reported. That is the
      # third time a CMake text operation has made this file stop reading and
      # call it clean (the `x];y;z` split and the block comment's newlines were
      # the other two), and the one with the widest blast radius: one such
      # comment silences every line below it, to the end of the file.
      #
      # Walking left to right settles it with no precedence to get wrong -
      # whichever of `//` and `/*` is reached first is the one that applies,
      # and a lone `/` (a division, a `/=`) is neither and is stepped over.
      set(kept "")
      set(rest "${line}")
      set(guard 0)
      while(rest MATCHES "^([^/]*)/(.*)$")
        set(before "${CMAKE_MATCH_1}")
        set(after "${CMAKE_MATCH_2}")
        math(EXPR guard "${guard} + 1")
        if(guard GREATER 400)
          break() # keep what is left rather than drop it
        endif()
        if(after MATCHES "^/")
          string(APPEND kept "${before}") # `//`: nothing after it is code
          set(rest "")
          break()
        endif()
        if(after MATCHES "^\\*")
          string(APPEND kept "${before}") # `/*` with no closer on this line
          set(rest "")
          set(in_block TRUE)
          break()
        endif()
        string(APPEND kept "${before}/") # a lone `/`, not a comment
        set(rest "${after}")
      endwhile()
      # The sentinel is inside `kept` (it leads the line and cannot be a `/`),
      # so this never produces an empty element - which the list would drop,
      # taking every line number below it with it.
      set(line "${kept}${rest}")
    endif()
    list(APPEND out "${line}")
  endforeach()
  set(${out_var} "${out}" PARENT_SCOPE)
endfunction()

# One line, sentinel removed - and a LEADING ATTRIBUTE with it.
#
# EXACTLY ONE `@` COMES OFF, WITH A MATCH AND NOT A REPLACE, and that is the
# FIFTH instance of this file's recurring hazard rather than a preference:
# `string(REGEX REPLACE)` is global and CMake re-anchors `^` at each restart, so
# `^@` strips EVERY leading `@`, not the one sentinel. A source line that opens
# with `[` reaches here as `@LBRK@...`, so the sentinel strip was eating the
# bracket token's own `@` too and handing the classifier `LBRK@...` - a line
# whose first token is a word this file invented. It is the same defect the
# type-name peel below carries a note about, one function earlier and on every
# line in the tree.
#
# AND THE ATTRIBUTE IS PEELED, because taking the `@` off alone would trade a
# garbled report for a blind spot: `[[maybe_unused]] std::vector<double> g;`
# would then start with `@` rather than a letter, and the column-0 trigger would
# never fire on it at all. An attribute declares nothing - what follows it does
# - so peel it and ask the same question. Three `[[noreturn]]` helpers in the
# engine are this shape today (data_set.cpp, data_library.cpp, mapped_file.cpp)
# and all three are FUNCTIONS, which is why no number was ever wrong; an
# attribute in front of an OBJECT is one keyword away, and `[[maybe_unused]]`
# in front of a `constexpr` would have been reported as shared mutable state.
macro(line_at lines index out_var)
  list(GET ${lines} ${index} ${out_var})
  if(${out_var} MATCHES "^@(.*)$")
    set(${out_var} "${CMAKE_MATCH_1}")
  endif()
  while(${out_var} MATCHES "^@LBRK@@LBRK@[^@]*@RBRK@@RBRK@ *(.*)$")
    set(${out_var} "${CMAKE_MATCH_1}")
  endwhile()
endmacro()

# Put the substituted characters back, for a finding a human has to read.
macro(as_source var)
  string(REPLACE " @SEMI@ " ";" ${var} "${${var}}")
  string(REPLACE "@SEMI@" ";" ${var} "${${var}}")
  string(REPLACE "@LBRK@" "[" ${var} "${${var}}")
  string(REPLACE "@RBRK@" "]" ${var} "${${var}}")
endmacro()

# Cut `text` at its first terminator AT PAREN DEPTH ZERO, and say whether one
# was found.
#
# `;` always ends a declaration. `{` ends it only OUTSIDE parentheses, and that
# distinction is load-bearing rather than pedantic: inside them a `{` is a
# default argument (`f(const Options &o = {})`) or a braced initialiser, and
# cutting there truncates the parameter list - which is the one thing that
# tells a function from an object, so the function is then reported as shared
# mutable state. Two real declarations in the engine are exactly that shape.
function(cut_at_terminator text out_text out_complete)
  # `;` is safe to reconstitute here: this is a plain string, never a list,
  # for the same reason `findings` is one.
  string(REPLACE " @SEMI@ " ";" scan "${text}")
  string(REPLACE "@SEMI@" ";" scan "${scan}")
  set(head "")
  set(depth 0)
  set(complete FALSE)
  set(guard 0)
  while(scan MATCHES "^([^(){};]*)([(){};])(.*)$")
    set(before "${CMAKE_MATCH_1}")
    set(ch "${CMAKE_MATCH_2}")
    set(scan "${CMAKE_MATCH_3}")
    math(EXPR guard "${guard} + 1")
    if(guard GREATER 400)
      break()
    endif()
    if(ch STREQUAL "(")
      math(EXPR depth "${depth} + 1")
    elseif(ch STREQUAL ")")
      math(EXPR depth "${depth} - 1")
    elseif(depth EQUAL 0)
      string(APPEND head "${before}")
      set(complete TRUE)
      break()
    endif()
    string(APPEND head "${before}${ch}")
  endwhile()
  if(NOT complete)
    string(APPEND head "${scan}")
  endif()
  set(${out_text} "${head}" PARENT_SCOPE)
  set(${out_complete} "${complete}" PARENT_SCOPE)
endfunction()

# Cut `text` at its INITIALISER - the first `=` at paren depth ZERO - and hand
# back the DECLARATOR half alone.
#
# AN INITIALISER SETTLES WHAT THE PARENTHESES ARE, and that is the whole reason
# this exists. The classifier below tells a function from an object by its
# PARAMETER LIST, and read `static std::vector<double> buf = build_table();` as
# a function because it contains a `()` - a CALL in the initialiser, not a
# parameter list. Every spelling of that shape was waved through: a
# function-local `static` initialised from a no-argument call, a namespace-scope
# `std::vector<double> g = make();`, a `static auto x = std::vector<double>();`.
# All three are exactly the shared scratch buffer this scan exists to refuse.
#
# Depth matters for the mirror image of `cut_at_terminator`'s reason: INSIDE
# parentheses an `=` is a default argument (`f(const Options &o = {})`), which
# any function may have. `==`, `>=`, `+=` and `operator=` are not initialisers
# either, and are stepped over.
function(strip_initialiser text out_head)
  set(head "")
  set(scan "${text}")
  set(depth 0)
  set(found FALSE)
  set(guard 0)
  while(scan MATCHES "^([^()=]*)([()=])(.*)$")
    set(before "${CMAKE_MATCH_1}")
    set(ch "${CMAKE_MATCH_2}")
    set(rest "${CMAKE_MATCH_3}")
    set(scan "${rest}")
    math(EXPR guard "${guard} + 1")
    if(guard GREATER 400)
      break()
    endif()
    if(ch STREQUAL "(")
      math(EXPR depth "${depth} + 1")
    elseif(ch STREQUAL ")")
      math(EXPR depth "${depth} - 1")
    elseif(depth EQUAL 0)
      set(is_init TRUE)
      set(prev "${head}${before}")
      if(prev MATCHES "[=!<>+*/%^&|-]$" OR prev MATCHES "operator *$")
        set(is_init FALSE) # `==`, `>=`, `+=`, `operator=`
      endif()
      if(rest MATCHES "^=")
        set(is_init FALSE) # the first half of `==`
      endif()
      if(is_init)
        string(APPEND head "${before}")
        set(found TRUE)
        break()
      endif()
    endif()
    string(APPEND head "${before}${ch}")
  endwhile()
  if(NOT found)
    string(APPEND head "${scan}")
  endif()
  string(REGEX REPLACE "^ +| +$" "" head "${head}")
  set(${out_head} "${head}" PARENT_SCOPE)
endfunction()

# Peel the TEMPLATE ARGUMENTS off a declarator, innermost first.
#
# A TEMPLATE ARGUMENT LIST BELONGS TO THE TYPE, NOT TO THE DECLARATOR, and
# every question below that looks for parentheses has to be asked with it gone.
# `std::function<void(int)> g_hook;` carries a parameter list INSIDE ITS TYPE:
# the classifier read that `(int)` as the declaration's own, called a shared
# callback slot a function, and passed it in silence - the same failure the
# initialiser cut (`= build()`) was written for, one bracket further in. The
# const branch below already peeled for the mirror reason (the `*` in
# `const std::pair<const char *, Kind> kTable[]` belongs to the ELEMENT type),
# so this is that peel given ONE definition rather than a second copy to drift
# from the first.
#
# Innermost-first, because a nest (`std::vector<std::function<double(double)>>`)
# is only removable from the inside: `<[^<>]*>` is the one shape that cannot
# straddle a bracket it does not own.
function(strip_template_arguments text out_var)
  set(bare "${text}")
  set(guard 0)
  while(bare MATCHES "<[^<>]*>")
    string(REGEX REPLACE "<[^<>]*>" " " bare "${bare}")
    math(EXPR guard "${guard} + 1")
    if(guard GREATER 40)
      break() # leave it as it stands rather than loop
    endif()
  endwhile()
  set(${out_var} "${bare}" PARENT_SCOPE)
endfunction()

# The identifier a POINTER DECLARATOR carries INSIDE its parentheses, or "".
#
# `double (*g_fn)(double)` declares an OBJECT - a pointer to a function - and
# its name is not where every other declaration keeps it. The name reader cuts
# at the first `(`, so this one was reported as an object called `double`: a
# type keyword, an identifier that cannot be allowlisted because it is not the
# object's name. That is the wrong-name failure `alignas` and `LBRK` produced
# before it, in the one shape where the name is genuinely on the inside.
#
# The group has to hold NOTHING BUT the pointer punctuation, an optional
# `const` and a name, so an ordinary member initialiser (`lib_(&lib)`, two of
# them in the engine today) and a dereference in an expression are not read as
# declarators. Asked of the template-peeled text for strip_template_arguments'
# reason.
function(pointer_declarator_name head out_var)
  strip_template_arguments("${head}" bare)
  if(bare MATCHES "\\( *[*&]+ *(const +)?([A-Za-z_][A-Za-z0-9_]*) *\\)")
    set(${out_var} "${CMAKE_MATCH_2}" PARENT_SCOPE)
  else()
    set(${out_var} "" PARENT_SCOPE)
  endif()
endfunction()

# Is this declarator a FUNCTION's rather than an object's? The parameter list
# is what separates them: a function's arguments are DECLARATIONS
# (`const Vec3 &min`, `double a`, or a bare type keyword carrying no name at
# all), an object's constructor arguments are expressions.
#
# ONE DEFINITION, because the question is asked in two places. A declaration
# carrying no specifier is the obvious one. The other is a `static` whose
# declaration begins with `const`: that used to be classified as an object on
# the strength of the first word alone, so an ordinary static member function
# with a const return type - `static const char *name();` - was reported as
# shared mutable state. The word `const` there belongs to the RETURN TYPE and
# says nothing about which of the two this is; only the parameter list does.
#
# Only the POSITIVE readings answer TRUE. `Foo f(Bar);` is undecidable without
# name lookup and stays FALSE, so the caller that can say so reports it as
# undecidable - reading an object as a function is the mistake that goes quiet.
function(is_function_declarator head out_var)
  set(${out_var} FALSE PARENT_SCOPE)
  strip_template_arguments("${head}" head)
  # A POINTER TO A FUNCTION IS AN OBJECT, and it is the one object that carries
  # a real parameter list of its own: `double (*g_fn)(double a)` has `double a`
  # sitting in it, which is a declaration by every test below, so the shared
  # hook slot was read as a function and waved through. The two are told apart
  # by SHAPE and not by name lookup - `(*name)(` is a declarator followed by the
  # pointee's parameters, and no function declaration has that. The trailing
  # `(` is required so that a member initialiser holding a dereference
  # (`ref_(*p)`) is not caught by it.
  if(head MATCHES "\\( *[*&]+ *(const +)?[A-Za-z_][A-Za-z0-9_]* *\\) *\\(")
    return()
  endif()
  if(NOT head MATCHES "\\((.*)\\)")
    return()
  endif()
  set(params "${CMAKE_MATCH_1}")
  # An empty list, or one whose entries carry a declarator's space.
  if(params STREQUAL "" OR params MATCHES
     "[A-Za-z0-9_>] +[&*]*[A-Za-z_]|[A-Za-z0-9_>][&*] *[A-Za-z_]")
    set(${out_var} TRUE PARENT_SCOPE)
    return()
  endif()
  # UNNAMED PARAMETERS OF FUNDAMENTAL TYPE have no space in them to find a
  # declarator by - `f(double)`, `g(int, std::size_t)`. This is not a
  # heuristic: a type KEYWORD cannot be an expression, so a parameter position
  # holding one is a parameter declaration and C++ has no second reading. A
  # bare IDENTIFIER (`buf(kSize)`) deliberately stays an expression.
  set(word "(const +)?(unsigned +|signed +|long +|short +)*\
(void|bool|char|wchar_t|char8_t|char16_t|char32_t|short|int|long|float|double\
|auto|(std::)?[A-Za-z_][A-Za-z0-9_]*_t)( *[&*]+)?")
  if(params MATCHES "^ *${word}( *, *${word})* *$")
    set(${out_var} TRUE PARENT_SCOPE)
  endif()
endfunction()

# Peel any leading `alignas(...)`, however its argument is spelled.
#
# `alignas` DECLARES NOTHING - it is the other spelling of the idea `[[...]]`
# already stands for, and it was the one left out when `line_at` learned to
# peel attributes. Both halves of that omission are the ones R5 wrote up for
# the attribute:
#   * `alignas(64) constexpr double kTable[2]` was reported as un-allowlisted
#     shared mutable state, because the declaration the classifier saw began
#     `alignas` and not `constexpr` - a false positive on a compile-time
#     constant;
#   * `alignas(64) double g_scratch[8]` IS shared state, but the name reader
#     cuts at the first `(` and so reported it as an object called `alignas` -
#     an identifier that does not exist, and one the allowlist the verdict
#     points at could never match, because the allowlist matches on identifier.
#
# THE ARGUMENT IS WALKED, NOT MATCHED. `alignas(alignof(double))` nests, and a
# regex for `\\([^()]*\\)` would stop at the inner `)` and leave a stray one
# behind. Unbalanced text is left ALONE rather than half-peeled - this file
# refuses what it cannot read rather than guessing at it.
function(peel_alignas text out_var)
  set(scan "${text}")
  set(guard 0)
  while(scan MATCHES "^alignas *\\((.*)$")
    set(rest "${CMAKE_MATCH_1}")
    set(depth 1)
    while(depth GREATER 0 AND rest MATCHES "^[^()]*([()])(.*)$")
      if("${CMAKE_MATCH_1}" STREQUAL "(")
        math(EXPR depth "${depth} + 1")
      else()
        math(EXPR depth "${depth} - 1")
      endif()
      set(rest "${CMAKE_MATCH_2}")
      math(EXPR guard "${guard} + 1")
      if(guard GREATER 400)
        break()
      endif()
    endwhile()
    if(NOT depth EQUAL 0 OR guard GREATER 400)
      break() # unbalanced: leave it as it stands
    endif()
    string(REGEX REPLACE "^ +" "" rest "${rest}")
    set(scan "${rest}")
  endwhile()
  set(${out_var} "${scan}" PARENT_SCOPE)
endfunction()

# Does `text` contain `word` as a whole identifier? CMake's regex has no \b.
function(has_word text word out_var)
  if(text MATCHES "(^|[^A-Za-z0-9_])${word}([^A-Za-z0-9_]|$)")
    set(${out_var} TRUE PARENT_SCOPE)
  else()
    set(${out_var} FALSE PARENT_SCOPE)
  endif()
endfunction()

# ---------------------------------------------------------------------------
# The scan.
# ---------------------------------------------------------------------------

set(scan_roots "engine/include" "engine/src")
set(sources "")
foreach(root IN LISTS scan_roots)
  if(NOT IS_DIRECTORY "${REPO}/${root}")
    message(FATAL_ERROR
      "check_thread_safety.cmake: no such directory: ${root}\n"
      "  The scan roots are declared in this file. A root that moved without "
      "this file moving with it would scan NOTHING and report clean.")
  endif()
  file(GLOB_RECURSE found "${REPO}/${root}/*.hpp" "${REPO}/${root}/*.cpp"
                          "${REPO}/${root}/*.h" "${REPO}/${root}/*.cc")
  list(APPEND sources ${found})
endforeach()
list(SORT sources)
list(LENGTH sources source_count)
# A glob that matched nothing, or almost nothing, is the silent failure this
# whole family of checks exists to prevent. The floor is far below the ~120
# files the engine has today; it only has to be above "the glob broke".
if(source_count LESS 40)
  message(FATAL_ERROR
    "check_thread_safety.cmake: only ${source_count} engine sources found - "
    "the glob is not seeing the tree, so a clean result would mean nothing.")
endif()

# Findings accumulate as ONE STRING, not a list, for the same reason source
# semicolons became `@SEMI@`: a finding's own prose wants semicolons, and a
# list would break each one into fragments at exactly those points.
set(findings "")
set(finding_count 0)
set(used_entries "")

macro(add_finding text)
  string(APPEND findings "  ${text}\n")
  math(EXPR finding_count "${finding_count} + 1")
endmacro()

foreach(source IN LISTS sources)
  file(RELATIVE_PATH rel "${REPO}" "${source}")
  read_stripped_lines("${source}" lines)
  list(LENGTH lines line_count)

  math(EXPR last "${line_count} - 1")
  foreach(i RANGE ${last})
    line_at(lines ${i} line)
    math(EXPR lineno "${i} + 1")

    # --- `mutable`: refused outright, no allowlist. ---------------------
    #
    # WITH ONE READING EXCLUDED, AND IT IS A RULE RATHER THAN AN EXEMPTION.
    # `mutable` is two different things in C++: a decl-specifier on a MEMBER,
    # which is the hazard (a const method can write it, and every transport
    # call is a const method on a shared object), and a LAMBDA-DECLARATOR,
    # which is the opposite - `[acc](double x) mutable { ... }` says the
    # closure's own copy may be written, and a closure is per-call state that
    # no two threads share. The second was being reported as the first, under
    # advice ("hoist it to bind time, give the worker its own copy") that means
    # nothing for a lambda - and a mutable lambda is a more ordinary thing to
    # write than anything else this scan has had to learn to see through.
    #
    # The two are told apart by POSITION, which needs no name lookup: a
    # lambda's `mutable` follows the parameter list's `)`, and a member's
    # leads its declaration. BOTH signals are required - an introducer `[`
    # earlier on the line AND a `)` immediately before the keyword - so a
    # member cannot be laundered by a stray paren. Two declarations on one line
    # do not do it either: the `;` between them survives as `@SEMI@` and breaks
    # the adjacency.
    has_word("${line}" "mutable" is_mutable)
    if(is_mutable AND line MATCHES "@LBRK@.*\\) *mutable([^A-Za-z0-9_]|$)")
      set(is_mutable FALSE)
    endif()
    if(is_mutable)
      add_finding("${rel}:${lineno}: `mutable` member. A const method can write \
it, and every transport call is a const method on a SHARED object. Make it \
thread_local, hoist it to bind time, or give the worker its own copy (G2-D4's \
ChunkPartial is the pattern).")
    endif()

    # --- what declares itself here? TWO TRIGGERS, ONE CLASSIFIER. -------
    #
    # `static` is the function-local hazard: one object shared by every
    # thread that calls the function.
    #
    # COLUMN 0 is the namespace-scope one, and it is the spelling the first
    # version of this scan could not see at all. `std::vector<double> cdf;`
    # written beside a sampler rather than inside it is shared by every
    # worker exactly as a `static` would be, and carries no keyword to
    # search for. Column 0 is what stands in for "not inside a class and not
    # inside a function body": the tree is clang-formatted, namespaces are
    # not indented and everything nested is, and `format.sh --check` in the
    # lint job is what keeps that true. The two scopes it excludes need no
    # watching - a class member is per-object and a function local is
    # per-call, and the shared cases of both are spelled `static`.
    has_word("${line}" "static" is_static)
    set(at_namespace_scope FALSE)
    # Column 0, and not one of the openers that declares a SCOPE, an alias or
    # an assertion rather than an object. `static_assert` is here because it
    # is the one construct whose arguments look like an object's. A LEADING
    # `::` counts as column 0: `::std::vector<double> cdf;` is the same object
    # as `std::vector<double> cdf;` and nothing else in a clang-formatted tree
    # begins a line with one.
    #
    # `inline` IS PEELED BEFORE THE QUESTION IS ASKED, which the specifier peel
    # further down already says of it ("decides nothing by itself") and this
    # test did not. `inline namespace v2` opens a SCOPE and declares no object,
    # but the skip list is a list of things a line STARTS with, and this line
    # starts with `inline` - so the namespace was classified as a shared
    # mutable object called `v2`. It is the only skip-list opener a specifier
    # can precede, and one word in front of it was enough to hide it.
    set(opener "${line}")
    while(opener MATCHES "^inline +(.*)$")
      set(opener "${CMAKE_MATCH_1}")
    endwhile()
    if(opener MATCHES "^(::)?[A-Za-z_]" AND NOT opener MATCHES
       "^(namespace|template|typedef|using|friend|public|private|protected|static_assert)([^A-Za-z0-9_]|$)")
      set(at_namespace_scope TRUE)
    endif()

    # A TAG KEYWORD AT COLUMN 0 IS USUALLY A TYPE - but not always, and
    # skipping every line that opens with one is what let
    # `struct Counter g_elaborated;` through. An elaborated-type-specifier
    # declares an OBJECT, shared by every worker exactly as
    # `Counter g_elaborated;` would be, while carrying a keyword that used to
    # buy it a free pass. So the tag is PEELED and the question asked again,
    # which needs no name lookup to answer: a definition, a forward
    # declaration and a base clause all have NOTHING left after the type's own
    # name, and an object declaration has its declarator sitting there.
    #
    # PEELED WITH A MATCH AND NOT A REPLACE, which is a fourth instance of this
    # file's recurring hazard rather than a preference: `string(REGEX REPLACE)`
    # is GLOBAL, and CMake re-anchors `^` at each restart offset, so replacing
    # `^<identifier> *` peels the type name AND the declarator behind it and
    # leaves nothing to find. It reported clean over the very construct it had
    # just been taught to see.
    if(line MATCHES "^(struct|class|union|enum)([^A-Za-z0-9_]|$)")
      set(at_namespace_scope FALSE)
      set(tail "${line}")
      if(tail MATCHES "^(struct|class|union|enum) +(.*)$")
        set(tail "${CMAKE_MATCH_2}")
      endif()
      if(tail MATCHES "^(class|struct) +(.*)$") # `enum class Kind`
        set(tail "${CMAKE_MATCH_2}")
      endif()
      # The type's own name, WHICH MAY BE QUALIFIED. `struct probe::Counter g;`
      # is the same shared object as `struct Counter g;` and slipped through
      # the unqualified peel: `probe` came off, `::Counter g` was left, and a
      # tail starting with a colon is not a declarator. The `::` is spelled out
      # rather than folded into the identifier's character class, because
      # `enum class Kind: std::uint8_t` written without the customary space
      # would then peel `Kind:` and read the underlying TYPE as a declarator.
      set(qualified "^[A-Za-z_][A-Za-z0-9_]*(::[A-Za-z_][A-Za-z0-9_]*)*")
      if(tail MATCHES "${qualified} *(.*)$")
        set(tail "${CMAKE_MATCH_2}")
      endif()
      if(tail MATCHES "^final( +|$)(.*)$")
        set(tail "${CMAKE_MATCH_2}")
      endif()
      if(tail MATCHES "^[A-Za-z_*&]")
        set(at_namespace_scope TRUE)
      endif()
    endif()
    if(NOT is_static AND NOT at_namespace_scope)
      continue()
    endif()

    # Accumulate the whole declaration: from this line to its first top-level
    # terminator, so a parameter list broken over four lines is still one
    # chunk. Everything after the terminator belongs to the next declaration.
    set(chunk "")
    set(complete FALSE)
    set(j ${i})
    set(scanned 0)
    while(j LESS line_count AND scanned LESS 24)
      line_at(lines ${j} more)
      string(APPEND chunk " ${more}")
      math(EXPR j "${j} + 1")
      math(EXPR scanned "${scanned} + 1")
      if(chunk MATCHES "(@SEMI@|{|})")
        cut_at_terminator("${chunk}" cut complete)
        if(complete)
          set(chunk "${cut}")
          break()
        endif()
      endif()
    endwhile()
    string(REGEX REPLACE "[ \t]+" " " chunk "${chunk}")
    string(REGEX REPLACE "^ | $" "" chunk "${chunk}")
    set(shown "${chunk}")
    as_source(shown)

    if(NOT complete)
      add_finding("${rel}:${lineno}: a declaration that does not end within 24 \
lines: ${shown} ... This checker refuses what it cannot read rather than \
passing it (see the header).")
      continue()
    endif()

    # The declaration with the `static` KEYWORD REMOVED, not the declaration
    # from `static` onward - the specifiers that lead it are what decide what
    # this is, and C++ lets them be written in any order.
    #
    # Cutting at `static` threw away everything in front of it, so a constant
    # spelled `constexpr static int kN = 1;` arrived at the classifier as
    # `int kN` and was reported as un-allowlisted shared mutable state, with
    # advice ("make it `static const`") for a declaration that already was one.
    # `const static` and `thread_local static` read the same way and came out
    # under a verdict that named neither. Only the keyword comes out now, so
    # the remaining specifiers keep their meaning wherever they were written.
    if(is_static)
      set(what "static")
      string(REGEX REPLACE "(^|[^A-Za-z0-9_])static([^A-Za-z0-9_]|$)" "\\1\\2"
             decl "${chunk}")
      string(REGEX REPLACE " +" " " decl "${decl}")
    else()
      set(what "namespace-scope")
      set(decl "${chunk}")
    endif()
    string(REGEX REPLACE "^ +" "" decl "${decl}")

    # `inline` and `alignas(...)` decide nothing by themselves and must not be
    # read as if they did: `inline constexpr` is a constant, `inline
    # std::vector<double> g` is a C++17 variable every translation unit shares,
    # and an alignment says nothing at all about who may write the object.
    # Peel them - in either order and however many - and ask again. The loop
    # ends when a pass changes nothing, so an `alignas` this file declines to
    # peel (an unbalanced one) cannot spin here.
    set(peeling TRUE)
    while(peeling)
      set(before_peel "${decl}")
      while(decl MATCHES "^inline([^A-Za-z0-9_]|$)")
        string(REGEX REPLACE "^inline" "" decl "${decl}")
        string(REGEX REPLACE "^ +" "" decl "${decl}")
      endwhile()
      if(decl MATCHES "^alignas *\\(")
        peel_alignas("${decl}" decl)
      endif()
      if(decl STREQUAL "${before_peel}")
        set(peeling FALSE)
      endif()
    endwhile()

    # constexpr => a compile-time constant, not state. Accepted silently.
    if(decl MATCHES "^constexpr([^A-Za-z0-9_]|$)")
      continue()
    endif()

    # THE DECLARATOR IS EVERYTHING BEFORE THE INITIALISER, and every question
    # below is asked of that half alone. An initialiser is arbitrary
    # EXPRESSION text - it holds calls, arithmetic and braces that look like
    # nothing in particular - and reading a parameter list out of it is how a
    # `static std::vector<double> buf = build_table();` came to be classified
    # as a function.
    strip_initialiser("${decl}" head)

    set(kind "")
    if(head MATCHES "^const([^A-Za-z0-9_]|$)")
      # A NAMESPACE-SCOPE const is accepted silently, a function-local
      # `static const` is not, and the difference is real rather than
      # tidiness: the function-local one is initialised ON FIRST CALL, which
      # under threads means by whichever worker arrives first, and its safety
      # rests on the C++11 magic-static guarantee - something worth naming
      # per object. A namespace-scope const is initialised before main, and
      # so before any worker exists. Neither is writable afterwards.
      if(NOT is_static)
        # ...but CONST ON WHAT? `const double *p` is a WRITABLE pointer to a
        # const double, and the pointer is the shared thing a worker can move.
        # The const has to reach the object itself - no pointer declarator at
        # all, or a `* const` one. The `*` has to be in the DECLARATOR and not
        # in a template argument: `const std::pair<const char *, Kind>
        # kTable[]` is a const array, and the only pointer in it belongs to the
        # element TYPE.
        strip_template_arguments("${head}" declarator)
        # A FUNCTION returning `const T *` holds nothing, whatever its return
        # type, so a declarator with parentheses is not this branch's business.
        # ASKED OF THE PEELED TEXT: the `(int)` in
        # `const std::function<void(int)> *g_hook = nullptr;` belongs to the
        # TYPE, and asking the raw declaration let a writable shared pointer
        # off as a function.
        if(declarator MATCHES "\\(" OR NOT declarator MATCHES "\\*")
          continue()
        endif()
        # AND IT HAS TO REACH THE OUTERMOST POINTER. `const double *const *p`
        # carries a `* const` and is STILL a writable shared pointer - the
        # const binds to the inner pointer, and the outer one, which is the
        # object itself, is the thing a worker can move. So the question is
        # what follows the LAST `*`, not whether a `* const` appears anywhere.
        # A MATCH and not a replace, for this file's usual reason - and in TWO
        # `if`s and not one, because `${CMAKE_MATCH_1}` in the same condition
        # would be expanded before the command runs and would carry the
        # PREVIOUS match's text.
        set(after_last_star "")
        if(declarator MATCHES "\\*([^*]*)$")
          set(after_last_star "${CMAKE_MATCH_1}")
        endif()
        if(after_last_star MATCHES "^ *const([^A-Za-z0-9_]|$)")
          continue()
        endif()
        set(kind "namespace-scope POINTER that is itself writable (the const \
binds to the pointee, not to the pointer)")
      else()
        # ...but a `static` beginning with `const` is not necessarily an
        # object at all: a static member FUNCTION with a const return type
        # begins with the same word and holds nothing. `static const char
        # *name();` was reported as shared mutable state, because this branch
        # decided on the first word and never reached the parameter list -
        # while the namespace-scope half above has excluded functions (its
        # `head MATCHES "\\("`) since R2. Ask the parameter list, the one
        # definition of that question.
        is_function_declarator("${head}" is_function)
        if(is_function)
          continue()
        endif()
        set(kind "static const object")
      endif()
    elseif(head MATCHES "^thread_local([^A-Za-z0-9_]|$)")
      set(kind "${what} thread_local object")
    else()
      # No specifier. Either a FUNCTION - which holds nothing - or a bare
      # mutable object, which is the hazard. The parameter list is what
      # separates them, and is_function_declarator is where that question is
      # answered for this branch and for the `static const` one alike.
      is_function_declarator("${head}" is_function)
      if(is_function)
        continue()
      endif()
      # Asked of the TEMPLATE-PEELED declarator, like every other question
      # about parentheses here: `std::function<void(int)> g_hook;` is not
      # ambiguous in the least, and reading its type's `(int)` as a parameter
      # list refused it under a verdict telling the author to name a parameter
      # that is not theirs to name. Refusing for the wrong reason is not as bad
      # as passing, but it is the same species of wrong as R6's.
      strip_template_arguments("${head}" bare)
      if(bare MATCHES "\\((.*)\\)")
        set(params "${CMAKE_MATCH_1}")
        # AND WHAT IS LEFT IS GENUINELY UNDECIDABLE HERE. `Foo f(Bar);` is a
        # function declaration if Bar names a type and an object if it names a
        # variable, and C++ itself only tells them apart by NAME LOOKUP, which
        # this scan does not do. It is still refused - the two mistakes are not
        # symmetric, and reading an object as a function is the one that goes
        # quiet over exactly what the scan is for - but it is refused as what
        # it is, with the one-word fix named, rather than accused of being
        # shared mutable state on the strength of a guess.
        set(ident "(const +)?[A-Za-z_][A-Za-z0-9_:]*( *< *[A-Za-z0-9_:, ]* *>)?\
( *[&*]+)?")
        if(params MATCHES "^ *${ident}( *, *${ident})* *$")
          set(shown_params "${params}")
          as_source(shown_params)
          add_finding("${rel}:${lineno}: this checker cannot tell a \
declaration from a constructor call: ${shown} -- `${shown_params}` is a bare name, \
which is a PARAMETER if it names a type and an ARGUMENT if it names a \
variable, and only name lookup decides. If it is a function, NAME THE \
PARAMETER and this reads as a declaration. If it is an object, it is one \
object shared by every worker thread: make it `static thread_local` or \
`static const`, or add it to the allowlist in \
tests/process/check_thread_safety.cmake WITH the reason it is safe.")
          continue()
        endif()
      endif()
      # A namespace-scope line with no parentheses at all and no type in
      # front of a name is a wrapped declarator, not a declaration - the
      # return type of a function whose name clang-format put on the next
      # line. The chunk that STARTS at the name will be classified on its
      # own, so there is nothing lost by passing this one.
      #
      # UNLESS THE NAME IS INSIDE A POINTER DECLARATOR, which is where this
      # pass went wrong: `double (*g_fn)(double) = nullptr;` has no `type name`
      # pair to find, because its name sits in the parentheses - so a shared
      # function-pointer hook at namespace scope was passed over as a wrapped
      # return type, and no later chunk ever started at it.
      pointer_declarator_name("${head}" ptr_name)
      if(NOT is_static AND ptr_name STREQUAL "" AND
         NOT head MATCHES "[A-Za-z0-9_>&*] +[&*]*[A-Za-z_]")
        continue()
      endif()
      set(kind "${what} object with no const/constexpr/thread_local")
    endif()

    # An object. Name it, then ask the allowlist. The declarator is whatever
    # precedes the constructor arguments or an array bound (the initialiser is
    # already off) - read off the TEMPLATE-PEELED text, or
    # `std::function<void(int)> g_hook` is cut at the type's own `(` and named
    # `void`.
    pointer_declarator_name("${head}" ptr_name)
    strip_template_arguments("${head}" name_part)
    if(NOT ptr_name STREQUAL "")
      set(name_part "${ptr_name}")
    else()
      string(REGEX REPLACE "\\(.*$" "" name_part "${name_part}")
    endif()
    string(REGEX REPLACE "@LBRK@.*$" "" name_part "${name_part}")
    set(name "")
    if(name_part MATCHES "([A-Za-z_][A-Za-z0-9_]*)[^A-Za-z0-9_]*$")
      set(name "${CMAKE_MATCH_1}")
    endif()
    if(name STREQUAL "")
      add_finding("${rel}:${lineno}: a ${what} object whose name this checker \
could not read: ${shown}")
      continue()
    endif()

    set(entry "")
    foreach(candidate IN LISTS allowlist)
      if(candidate MATCHES "^([^|]+)\\|([^|]+)\\|(.*)$")
        if("${CMAKE_MATCH_1}" STREQUAL "${rel}" AND
           "${CMAKE_MATCH_2}" STREQUAL "${name}")
          set(entry "${candidate}")
          break()
        endif()
      else()
        message(FATAL_ERROR
          "check_thread_safety.cmake: malformed allowlist entry (want "
          "<path>|<identifier>|<reason>):\n  ${candidate}")
      endif()
    endforeach()

    if(entry STREQUAL "")
      add_finding("${rel}:${lineno}: ${kind} `${name}` is not on the \
allowlist -- ${shown} -- one object shared by every worker thread. If it is \
per-thread scratch, make it `static thread_local`; if it is a table, make it \
`static const` and let the magic-static guarantee initialise it once; if it is \
neither, it does not belong in a shared engine. Then add it to the allowlist \
in tests/process/check_thread_safety.cmake WITH the reason it is safe.")
    else()
      list(APPEND used_entries "${entry}")
    endif()
  endforeach()
endforeach()

# An allowlist entry matching nothing is an error, not a tidy-up. It means the
# construct it excused is gone (so the excuse should go too) or - the case
# worth catching - that it was renamed or moved, and the entry is now excusing
# a file/identifier pair that no longer exists while the real one goes
# unwatched.
foreach(candidate IN LISTS allowlist)
  if(NOT candidate IN_LIST used_entries)
    string(REGEX REPLACE "^([^|]+)\\|([^|]+)\\|.*$" "\\1 :: \\2" what
           "${candidate}")
    add_finding("allowlist entry matches nothing in the tree: ${what}. It was \
renamed, moved or removed. Delete the entry along with the construct, or \
update it - an allowlist nobody prunes stops describing the code it excuses.")
  endif()
endforeach()

if(finding_count GREATER 0)
  message(FATAL_ERROR
    "the engine grew shared mutable state (plan.txt D16 / G2-D1) - "
    "${finding_count} finding(s):\n${findings}"
    "Scanned ${source_count} files under engine/include and engine/src.")
endif()

message(STATUS
  "thread-safety scan: ${source_count} engine sources, no mutable members and "
  "no un-allowlisted statics.")
