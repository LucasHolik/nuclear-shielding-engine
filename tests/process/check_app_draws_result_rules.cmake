# check_app_draws_result_rules.cmake - the app-draws-a-result arm's own rules,
# each made to fail on purpose (Phase 9 G6g, S14(a)).
#
# WHY THIS EXISTS. scripts/check_app_draws_result.cmake derives its fixture -
# examples/cask.nse with `[tracks] enabled` flipped - and states four things it
# must not get wrong, every one of which would leave a green check over
# nothing:
#
#   1. THE EDIT MUST LAND, AND EXACTLY ONCE. `enabled` is a key in six sections
#      of this format and the first one a blind scan meets is
#      `[tally.flux.electron]`. An edit that missed would run the whole arm
#      with tracks OFF - no tracks recorded, none drawn - and the failure would
#      arrive as a message about the frame budget, which is the wrong place for
#      the next reader to start looking.
#   2. THE FIXTURE MUST BE THE CASK WITH ONE LINE CHANGED. Identical means the
#      edit did not take; two differences mean it reached a section it was not
#      meant to; a different line count means the copy is not that scenario at
#      all. Each is a separate message because each sends you somewhere else.
#   3. THE CHANGED LINE MUST BE `[tracks] enabled = true`. One difference in
#      the right shape and the wrong section is precisely what the blind
#      replace above would produce.
#   4. THE BUDGET ARITHMETIC. A frame budget below the panel-coverage floor
#      would redden the arm for a reason unrelated to what it checks, and a
#      history count above the recorder's own gate would leave the run's single
#      callback landing on a chunk the recorder had already frozen.
#
# The precedent is one file over. tests/process/check_cross_thread_csv_rules
# exists because that check shipped three rules nobody had watched go red and
# one of them was inoperative for two of the three files it compared - a rule
# nobody has watched go red is a rule nobody knows is connected.
#
# WHAT IT COSTS: no run, no window and no build. Every case below is one
# `cmake -P` over a handful of small text files, through the script's
# RULES_ONLY seam, which is why this sits in the ordinary suite rather than
# beside the ~8-second windowed arm it guards.
#
# AND THE FIXTURES ARE THE SCRIPT'S OWN OUTPUT, not hand-written copies of what
# it is expected to produce. Each case below derives from a doctored SOURCE
# with the real code and then compares against a BASE chosen to break one rule,
# so a rule can only pass here by being connected to the edit that actually
# ships.
#
# Invoked from tests/CMakeLists.txt as
#     cmake -DSCRIPT=<check_app_draws_result.cmake> -DCASK=<examples/cask.nse>
#           -DWORKDIR=<dir> -P check_app_draws_result_rules.cmake

cmake_minimum_required(VERSION 3.24)

if(NOT DEFINED SCRIPT OR NOT DEFINED CASK OR NOT DEFINED WORKDIR)
  message(FATAL_ERROR
    "check_app_draws_result_rules.cmake: SCRIPT, CASK and WORKDIR are required")
endif()

file(REMOVE_RECURSE "${WORKDIR}")
file(MAKE_DIRECTORY "${WORKDIR}")
file(READ "${CASK}" cask_text)

set(failures "")

# One case: derive from `source`, compare against `base` (the source itself
# unless one is given), and report what the script did.
function(drive name source base out_code out_text)
  set(extra "")
  if(NOT base STREQUAL "")
    set(extra "-DBASE=${base}")
  endif()
  execute_process(
    COMMAND "${CMAKE_COMMAND}" -DRULES_ONLY=ON "-DSOURCE=${source}"
            "-DOUT=${WORKDIR}/${name}.derived.nse" ${extra} ${ARGN}
            -P "${SCRIPT}"
    OUTPUT_VARIABLE out ERROR_VARIABLE err RESULT_VARIABLE code)
  set(${out_code} "${code}" PARENT_SCOPE)
  set(${out_text} "${out}${err}" PARENT_SCOPE)
endfunction()

# CMake WRAPS the text of a `message(FATAL_ERROR)` when it prints it, at a
# width nothing here controls, and indents the continuation lines - so a phrase
# this file looks for can arrive with a newline and three spaces in the middle
# of it. Every expectation below is therefore matched with RUNS OF WHITESPACE
# where it was written with single spaces. Without this a case passes or fails
# on where the wrapper happened to break the line, which is the same
# "green on some builds, red on others" shape CLAUDE.md's semicolon rule is
# about.
function(mentions text phrase out)
  string(REPLACE " " "[ \t\r\n]+" pattern "${phrase}")
  set(${out} FALSE PARENT_SCOPE)
  if(text MATCHES "${pattern}")
    set(${out} TRUE PARENT_SCOPE)
  endif()
endfunction()

# ONE EXPECTATION, in the shape every case below wants: the script must have
# REFUSED, and it must have refused ON THE RULE the case is about. Two
# assertions and not one, for the reason the cross-thread rules file gives - a
# case that only asked "did it fail" would go green over a script that refuses
# everything, or over one that refused this input for an unrelated reason.
function(refuses name code text phrase why)
  if(code EQUAL 0)
    list(APPEND failures "${name} was ACCEPTED - ${why}")
  else()
    mentions("${text}" "${phrase}" ok)
    if(NOT ok)
      list(APPEND failures
        "${name} was refused, but not on '${phrase}':\n${text}")
    endif()
  endif()
  set(failures "${failures}" PARENT_SCOPE)
endfunction()

# A scenario written from the committed cask with one substitution applied.
function(write_variant name from to)
  string(REPLACE "${from}" "${to}" text "${cask_text}")
  if(text STREQUAL cask_text)
    message(FATAL_ERROR
      "check_app_draws_result_rules.cmake: the '${name}' variant changed "
      "nothing - examples/cask.nse no longer contains:\n${from}\n"
      "These fixtures are cut from the committed scenario on purpose, so this "
      "is a stale test rather than a failing rule.")
  endif()
  file(WRITE "${WORKDIR}/${name}.nse" "${text}")
endfunction()

# The two sections this file plays the edit off against, spelled exactly as the
# committed cask spells them. `[tally.flux.electron]` is the one a blind
# replace would hit FIRST, which is the whole reason the edit is section-aware.
set(tracks_section "[tracks]\nenabled = false")
set(electron_section "[tally.flux.electron]\nenabled = false")

# 1. THE POSITIVE CONTROL. Without it every red below could be a script that
#    refuses everything, which passes this file and checks nothing.
drive(good "${CASK}" "" code text)
if(NOT code EQUAL 0)
  list(APPEND failures
    "the committed cask should derive a valid fixture, and did not:\n${text}")
else()
  file(STRINGS "${WORKDIR}/good.derived.nse" derived_lines)
  # The edit landed where it was meant to and nowhere else - asserted here as
  # well as inside the script, because "exactly one line differs" would also be
  # satisfied by an edit that changed the RIGHT line to the wrong value.
  set(section "")
  set(tracks_value "")
  set(electron_value "")
  foreach(line IN LISTS derived_lines)
    if(line MATCHES "^\\[([^]]+)\\][ \t]*$")
      set(section "${CMAKE_MATCH_1}")
    elseif(line MATCHES "^enabled[ \t]*=[ \t]*(.*)$")
      if(section STREQUAL "tracks")
        set(tracks_value "${CMAKE_MATCH_1}")
      elseif(section STREQUAL "tally.flux.electron")
        set(electron_value "${CMAKE_MATCH_1}")
      endif()
    endif()
  endforeach()
  if(NOT tracks_value STREQUAL "true")
    list(APPEND failures
      "the derived fixture's [tracks] enabled reads '${tracks_value}' rather \
than 'true' - the arm would run with no tracks to draw")
  endif()
  if(NOT electron_value STREQUAL "false")
    list(APPEND failures
      "the derived fixture's [tally.flux.electron] enabled reads \
'${electron_value}' rather than 'false' - the edit reached the section a blind \
replace would have hit first, which is the defect the section walk exists for")
  endif()
endif()

# Legal text is not CMake list syntax. Cover both unmatched bracket directions,
# semicolons, and trailing backslashes, in names and labels. Compare whole files
# rather than using the same line walker as the implementation under test.
function(check_literal_text name value)
  string(REPLACE "name = Storage cask" "name = ${value}" source "${cask_text}")
  string(REPLACE "label = Source cavity" "label = ${value}" source "${source}")
  file(WRITE "${WORKDIR}/${name}.nse" "${source}")
  drive("${name}" "${WORKDIR}/${name}.nse" "" code text)
  if(NOT code EQUAL 0)
    message(FATAL_ERROR "legal ${name} text was refused:\n${text}")
  endif()
  string(REPLACE "${tracks_section}" "[tracks]\nenabled = true"
         expected "${source}")
  file(READ "${WORKDIR}/${name}.derived.nse" actual)
  if(NOT actual STREQUAL expected)
    message(FATAL_ERROR "the ${name} fixture changed text besides the tracks switch")
  endif()

  # The budget walker must still find its section past the literal text.
  drive("${name}-budget" "${WORKDIR}/${name}.nse" "" code text -DHISTORIES=9)
  refuses("${name} history gate" "${code}" "${text}"
          "recorder gated at 8" "literal text hid the recorder gate")

  # A changed label containing list metacharacters is still ONE difference,
  # alongside the tracks switch. The diagnostic must not count list fragments.
  string(REPLACE "label = ${value}" "label = Different ${value}" base "${source}")
  file(WRITE "${WORKDIR}/${name}-base.nse" "${base}")
  drive("${name}-diff" "${WORKDIR}/${name}.nse"
        "${WORKDIR}/${name}-base.nse" code text)
  refuses("${name} two-line difference" "${code}" "${text}"
          "differs from the cask in 2 lines" "literal text hid a second edit")
  set(failures "${failures}" PARENT_SCOPE)
endfunction()

check_literal_text(open-bracket [=[Storage [cask]=])
check_literal_text(close-bracket [=[Storage ]cask]=])
check_literal_text(semicolon-backslash [=[Storage [cask; path\]=])

# 2. RULE 1, ZERO EDITS. A scenario with no `[tracks] enabled` key at all: the
#    edit has nothing to land on, and an arm about tracks would run with the
#    recorder off.
write_variant(no-key "${tracks_section}" "[tracks]")
drive(no-key "${WORKDIR}/no-key.nse" "" code text)
refuses("a scenario with no [tracks] enabled key" "${code}" "${text}"
        "edit landed 0 times"
        "the arm would run with tracks off and report a frame-budget failure")

# 3. RULE 1, TWO EDITS. Two `enabled` keys inside `[tracks]` - which is what a
#    section walk that lost track of where it was looks like from the other
#    side. Exactly one edit, or the file is not the one this arm claims.
write_variant(two-keys "${tracks_section}" "${tracks_section}\nenabled = false")
drive(two-keys "${WORKDIR}/two-keys.nse" "" code text)
refuses("a scenario with two [tracks] enabled keys" "${code}" "${text}"
        "edit landed 2 times"
        "the edit is meant to land in exactly one place")

# 4. RULE 2, IDENTICAL. Derive from a cask whose tracks are ALREADY on: the
#    output is then byte-identical to what it is compared against, which is
#    exactly what a silently-missed edit produces - a tracks arm with no
#    tracks, green.
write_variant(already-on "${tracks_section}" "[tracks]\nenabled = true")
drive(already-on "${WORKDIR}/already-on.nse" "" code text)
refuses("a fixture identical to its base" "${code}" "${text}"
        "did not take"
        "an arm running with tracks off would pass on an empty picture")

# 5. RULE 2, TWO DIFFERENCES. Derive from the committed cask and compare
#    against a base whose electron flux tally is on: the derived file then
#    differs from it in the tracks line AND in that one - the signature of the
#    blind replace the section walk exists to prevent.
write_variant(electron-on "${electron_section}"
              "[tally.flux.electron]\nenabled = true")
drive(two-diff "${CASK}" "${WORKDIR}/electron-on.nse" code text)
refuses("a fixture differing from the cask in two lines" "${code}" "${text}"
        "differs from the cask in 2 lines"
        "this arm would be running a scenario nobody described")

# 6. RULE 3, THE WRONG LINE. Exactly ONE difference, in the right shape and the
#    wrong section - the case a rule that only counted differences would pass.
#    Both switches on in the base, tracks alone on in the derived file, so the
#    one line that differs is `[tally.flux.electron] enabled`.
string(REPLACE "${tracks_section}" "[tracks]\nenabled = true"
       both "${cask_text}")
string(REPLACE "${electron_section}" "[tally.flux.electron]\nenabled = true"
       both "${both}")
if(both STREQUAL cask_text)
  message(FATAL_ERROR
    "check_app_draws_result_rules.cmake: the 'both-on' variant changed nothing "
    "- examples/cask.nse no longer spells these two sections the way this file "
    "does. Stale test, not a failing rule.")
endif()
file(WRITE "${WORKDIR}/both-on.nse" "${both}")
drive(wrong-line "${WORKDIR}/already-on.nse" "${WORKDIR}/both-on.nse" code text)
refuses("a fixture whose one difference is in [tally.flux.electron]"
        "${code}" "${text}"
        "it is not .\\[tracks\\] enabled = true"
        "a count of differences alone does not say the right line moved")

# 7. RULE 2, THE LINE COUNT. A base with lines the derived file has not: the
#    walk that compares them is index-by-index, so a length difference has to
#    be refused BEFORE it rather than read as a tail of differing lines.
file(WRITE "${WORKDIR}/longer.nse" "${cask_text}\n[tally]\ndeposition = true\n")
drive(line-count "${CASK}" "${WORKDIR}/longer.nse" code text)
refuses("a base with extra lines" "${code}" "${text}"
        "lines against the cask's"
        "the two files would be compared index by index past the point they "
        "still describe the same file")

# 8. RULE 4, THE FRAME BUDGET. Below the panel-coverage floor the arm goes red
#    on coverage rather than on whether a result was drawn, and a red check
#    pointing at the wrong thing is barely better than a green one. Driven one
#    frame under the floor, which is the side an off-by-one lands on.
drive(frames "${CASK}" "" code text -DFRAMES=55)
refuses("a 55-frame budget" "${code}" "${text}"
        "below the 56 the"
        "the arm would fail on panel coverage instead")

# 9. RULE 4, THE HISTORY COUNT. The committed cask gates its recorder at 8
#    histories; above that the run's single callback at the default chunk is no
#    longer the one that takes the vertices, so the arm could end with a
#    finished run and an empty picture. Driven at the first value over.
drive(histories "${CASK}" "" code text -DHISTORIES=9)
refuses("9 histories against a recorder gated at 8" "${code}" "${text}"
        "recorder gated at 8"
        "the vertices would be taken on a chunk the run never reports")

if(NOT failures STREQUAL "")
  string(REPLACE ";" "\n  - " report "${failures}")
  message(FATAL_ERROR
    "the app-draws-a-result arm's own rules failed:\n  - ${report}")
endif()

message(STATUS
  "app-draws-a-result rules: the section-aware edit (missed, doubled), the "
  "fixture comparison (identical, two lines, the wrong line, the line count) "
  "and the budget arithmetic (frames, histories) each made to fail; "
  "literal brackets, semicolons and backslashes preserved")
