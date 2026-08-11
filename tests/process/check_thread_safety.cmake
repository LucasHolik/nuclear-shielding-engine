# check_thread_safety.cmake - the engine declares no new shared mutable state.
#
# THE RULE (plan.txt D16 / G2-D1(b)): from stage G2 the engine is run by
# several worker threads over ONE Navigator, ONE ProcessManager, ONE Source and
# ONE set of bound Materials. Every worker's private state is handed to it by
# the caller - its Rng, its ParticleStack, its ChunkPartial's tallies - so the
# shared graph must hold nothing writable. Two constructs would quietly break
# that, and neither announces itself in a review:
#
#   * a `mutable` member, which lets a const method (and every transport call
#     is one) write to a shared object;
#   * a function-local `static` that is neither `const` nor `thread_local`,
#     which is one object shared by every thread that calls the function.
#
# The D16 audit (recorded in plan.txt, "STAGE G2 - AS LANDED") found the engine
# already clean: no `mutable` anywhere, and every function-local `static` either
# `constexpr`, `const` or `thread_local`. THIS FILE IS THE GUARD THAT KEEPS IT
# so - the drift it is aimed at is a single scratch `static` added to a sampler
# two phases from now, in a file nobody re-reads. A sweep proves a moment; a
# check proves every commit after it.
#
# WHAT IT ACCEPTS, and it refuses everything else:
#
#   static constexpr ...   a compile-time constant. Not state.
#   static <fn>(...)       a static member/internal-linkage FUNCTION - it has
#                          a parameter list, so it holds nothing.
#   an ALLOWLISTED object  named below, file and identifier, with the reason
#                          it is safe written beside it.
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
# rule would be switched off inside a week.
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
function(read_stripped_lines path out_var)
  file(READ "${path}" content)
  # Block comments first: a /* */ can span lines, and stripping line comments
  # first would leave its opener behind.
  string(REGEX REPLACE "/\\*([^*]|\\*+[^*/])*\\*+/" " " content "${content}")
  string(REPLACE ";" " @SEMI@ " content "${content}")
  string(REPLACE "[" "@LBRK@" content "${content}")
  string(REPLACE "]" "@RBRK@" content "${content}")
  string(REPLACE "\r" "" content "${content}")
  string(REPLACE "\n" ";@" content "${content}")
  set(content "@${content}")
  set(out "")
  foreach(line IN LISTS content)
    # String literals, then // to end of line. Strings go first so a `//`
    # inside one (a URL in a message) does not truncate the line early.
    string(REGEX REPLACE "\"[^\"]*\"" "\"\"" line "${line}")
    string(REGEX REPLACE "//.*$" "" line "${line}")
    list(APPEND out "${line}")
  endforeach()
  set(${out_var} "${out}" PARENT_SCOPE)
endfunction()

# One line, sentinel removed.
macro(line_at lines index out_var)
  list(GET ${lines} ${index} ${out_var})
  string(REGEX REPLACE "^@" "" ${out_var} "${${out_var}}")
endmacro()

# Put the substituted characters back, for a finding a human has to read.
macro(as_source var)
  string(REPLACE " @SEMI@ " ";" ${var} "${${var}}")
  string(REPLACE "@SEMI@" ";" ${var} "${${var}}")
  string(REPLACE "@LBRK@" "[" ${var} "${${var}}")
  string(REPLACE "@RBRK@" "]" ${var} "${${var}}")
endmacro()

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
    has_word("${line}" "mutable" is_mutable)
    if(is_mutable)
      add_finding("${rel}:${lineno}: `mutable` member. A const method can write \
it, and every transport call is a const method on a SHARED object. Make it \
thread_local, hoist it to bind time, or give the worker its own copy (G2-D4's \
ChunkPartial is the pattern).")
    endif()

    # --- `static`: classified, and an unclassifiable one is an error. ---
    has_word("${line}" "static" is_static)
    if(NOT is_static)
      continue()
    endif()

    # Accumulate the whole declaration: from this line to the first `;` or
    # `{`, so a parameter list broken over four lines is still one chunk.
    set(chunk "")
    set(complete FALSE)
    set(j ${i})
    set(scanned 0)
    while(j LESS line_count AND scanned LESS 24)
      line_at(lines ${j} more)
      string(APPEND chunk " ${more}")
      math(EXPR j "${j} + 1")
      math(EXPR scanned "${scanned} + 1")
      if(chunk MATCHES "(@SEMI@|{)")
        set(complete TRUE)
        break()
      endif()
    endwhile()
    # Trim at the terminator, then tidy: everything after it belongs to the
    # next declaration.
    string(REGEX REPLACE "(@SEMI@|{).*$" "" chunk "${chunk}")
    string(REGEX REPLACE "[ \t]+" " " chunk "${chunk}")
    string(REGEX REPLACE "^ | $" "" chunk "${chunk}")
    set(shown "${chunk}")
    as_source(shown)

    if(NOT complete)
      add_finding("${rel}:${lineno}: a `static` whose declaration does not end \
within 24 lines: ${shown} ... This checker refuses what it cannot read rather \
than passing it (see the header).")
      continue()
    endif()

    # Everything from `static` onward; the specifiers that follow it decide
    # what this is.
    string(REGEX REPLACE "^.*(^|[^A-Za-z0-9_])static([^A-Za-z0-9_])" "\\2"
           decl "${chunk}")
    string(REGEX REPLACE "^ +" "" decl "${decl}")

    # constexpr => a compile-time constant, not state. Accepted silently.
    if(decl MATCHES "^constexpr([^A-Za-z0-9_]|$)")
      continue()
    endif()

    set(kind "")
    if(decl MATCHES "^const([^A-Za-z0-9_]|$)")
      set(kind "static const object")
    elseif(decl MATCHES "^thread_local([^A-Za-z0-9_]|$)")
      set(kind "static thread_local object")
    elseif(decl MATCHES "^inline([^A-Za-z0-9_]|$)")
      # `static inline` on a data member is a definition; on a function it is
      # a linkage hint. Not used in this tree, so it is not classified here.
      set(kind "static inline declaration")
    else()
      # No specifier. Either a static FUNCTION - which holds nothing - or a
      # bare mutable static object, which is the hazard. The parameter list
      # is what separates them: a function's arguments are DECLARATIONS
      # (`const Vec3 &min`, `double a`), an object's constructor arguments
      # are expressions.
      set(params "")
      if(decl MATCHES "\\((.*)\\)")
        set(params "${CMAKE_MATCH_1}")
        if(params STREQUAL "" OR params MATCHES
           "[A-Za-z0-9_>] +[&*]*[A-Za-z_]|[A-Za-z0-9_>][&*] *[A-Za-z_]")
          continue() # a parameter list: this is a function
        endif()
      endif()
      set(kind "static object with no const/constexpr/thread_local")
    endif()

    # An object. Name it, then ask the allowlist. The declarator is whatever
    # precedes the initialiser, the constructor arguments or an array bound.
    string(REGEX REPLACE "[(=].*$" "" name_part "${decl}")
    string(REGEX REPLACE "@LBRK@.*$" "" name_part "${name_part}")
    set(name "")
    if(name_part MATCHES "([A-Za-z_][A-Za-z0-9_]*)[^A-Za-z0-9_]*$")
      set(name "${CMAKE_MATCH_1}")
    endif()
    if(name STREQUAL "")
      add_finding("${rel}:${lineno}: a `static` object whose name this checker \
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
