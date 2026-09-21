# check_app_draws_result.cmake - the app, driven over a real run, must DRAW
# that run's tracks and dose slice (Phase 9 G6g-D1 .. G6g-D5, S14).
#
# WHAT IT PROVES, AND WHY THE THREE EXISTING SMOKE ARMS DO NOT PROVE IT. Every
# app-smoke arm today runs `--frames 200`, and the two data arms add
# `--autorun 200`. On the committed cask that is ~5 s of transport against a
# frame budget a headless llvmpipe loop spends in about one second, and at the
# default chunk of 1024 a 200-history run is ONE chunk - so the publisher is
# called exactly once, at the END, and that single callback lands after the
# window has closed. `controller.frame()` is therefore never populated in any
# of them: `visible_tracks` and `heatmap_visible` answer "nothing to draw" in
# every frame, both overlay buffers are built EMPTY or not at all, and every
# result-fed panel body runs its no-data path. Those arms assert the wiring,
# the no-data path and the layout, which is what they were written to assert.
# The third arm, `--camera-smoke`, is the only one that checks drawn CONTENT,
# and it runs against a SYNTHETIC payload with no data directory at all,
# because a pixel assertion needs known geometry.
#
# So nothing in the suite has ever drawn a REAL result. This arm is that check
# and only that check: recorder -> publisher -> payload -> core buffer builder
# -> GL buffer, with real numbers in it, asserted at the one place a refusal
# cannot be mistaken for success - the VERTEX COUNTS the renderer draws from.
# Not the upload counters beside them, which count a cleared buffer as an
# upload (that is what they are for), and not pixels, which are the camera
# smoke's subject and need geometry a real run has not got.
#
# THE ASSERTION IS THE BINARY'S, NOT THIS FILE'S. `--require-drawn` makes
# app/src/main.cpp exit 1 with one line on stderr when either overlay never
# drew; the counts are on its exit report whether or not the flag is passed.
# A grep here would be a fifth spelling of the same rule in a second dialect,
# which is the argument that put the panel-coverage assertion in main.cpp
# (G5f-D1) and this whole file behind one `cmake -P` (G6g-D1).
#
# THE FIXTURE IS DERIVED, NEVER COMMITTED (G6g-D2). examples/cask.nse declares
# `[tracks] enabled = false` and is THE one cask - the app, nse_cli and the
# unit tests all open it (G1-D11) - so a second committed `.nse` would be a
# change to what all three see. The copy with tracks on is produced here, into
# a work directory, and the edit is SECTION-AWARE: a blind text replace of
# `enabled = false` meets `[tally.flux.electron]` first and would produce a
# fixture that enables the wrong thing and records no tracks at all. That the
# edit landed, and landed in exactly one place, is asserted below rather than
# assumed - a fixture silently identical to the cask is a tracks arm with no
# tracks, a green check over nothing.
#
# ONE DEFINITION, FOUR CALLERS: ci.yml, ci-linux.sh, ci-linux-docker.sh and
# ci-mac.sh. The platform difference is a PARAMETER (`LAUNCHER`), not a second
# copy: the Linux callers put `xvfb-run -a` in front of the binary and export
# LIBGL_ALWAYS_SOFTWARE=1, macOS needs neither. `ci parity` compares job NAMES
# and platforms, never a job's body, so four hand-written copies of this could
# have drifted apart in green.
#
# Invoked FROM THE REPOSITORY ROOT as
#     cmake -DNSE_APP=<exe> -DNSE_CLI=<exe> -DNSE_CASK=<scenario>
#           -DWORKDIR=<dir> [-DLAUNCHER=prog;arg] [-DFRAMES=n] [-DHISTORIES=n]
#           -P scripts/check_app_draws_result.cmake
# The paths may be relative to that root; they are resolved below. THE APP RUNS
# IN THE CALLER'S WORKING DIRECTORY and not in WORKDIR, deliberately: it is
# appended after the three existing arms, which share a directory with an
# `imgui.ini` in it, so this one meets the layout they left and adds a fourth
# existing-layout pass for free (G6g-D6).
#
# -DRULES_ONLY=ON runs the RULES half alone - the section-aware edit, the two
# fixture assertions and the budget arithmetic - over a SOURCE handed to it,
# with no app, no CLI and no run:
#     cmake -DRULES_ONLY=ON -DSOURCE=<scenario> -DOUT=<file> [-DBASE=<file>]
#           [-DFRAMES=n] [-DHISTORIES=n] -P scripts/check_app_draws_result.cmake
# It is not an option any CI caller has a use for. It exists so each of those
# rules can be DRIVEN to failure over output the REAL derivation produced,
# which is what tests/process/check_app_draws_result_rules.cmake does on every
# ordinary run. BASE - the file the derived one is compared against, the cask
# itself in every real invocation - is separable here for the same reason:
# a rule about "differs in exactly one line" can only be watched go red if
# something can hand it a pair that does not. The precedent is one file over:
# the cross-thread CSV check shipped three rules nobody had watched go red,
# and one of them was inoperative for two of the three files it compared.

cmake_minimum_required(VERSION 3.24)

# THE BUDGET AND THE HISTORY COUNT, and both are arithmetic rather than taste
# (G6g-D5).
#
# HISTORIES is the knob that makes a result ARRIVE. At one chunk per run "a
# result arrived" is "the transport ended", so the only lever is how much
# transport there is: 8 histories is ~0.2 s at the cask's ~26 ms/history, and
# it is also exactly the committed `[tracks] max_histories`, which puts the
# recorder's freeze chunk at `(min(8, 8) - 1) / 1024 == 0` - the run's only
# callback is also the one that takes the vertices (G4-D15). The two
# alternatives are closed: lowering the app's default chunk would make the app
# disagree with `nse_cli` at exactly the settings G5c's byte-identity case
# compares, and the app has no `--chunk` flag to lower it for one arm.
#
# FRAMES has to clear two things, and neither is "long enough for the run".
# The panel-coverage assertion needs at least 56 frames to reach the twelfth
# panel from a fresh layout (README), and the Viewport has to be the selected
# tab AFTER the callback lands - `cycle_focus()` dwells 5 frames on each of 12
# panels, so a 400-frame pass leaves six Viewport dwells after a run that ended
# inside the first cycle. If the margin ever turns out thin, the fix is FEWER
# HISTORIES, never more frames: more frames buys more waiting, fewer histories
# buys an earlier callback.
if(NOT DEFINED FRAMES)
  set(FRAMES 400)
endif()
if(NOT DEFINED HISTORIES)
  set(HISTORIES 8)
endif()

# The smallest budget that reaches the twelfth panel from a FRESH layout, which
# README states and docs/edge_cases.txt derived and drove at ten panels (the
# last panel is first named on frame `kFocusDwellFrames` x (`kPanelCount` - 1),
# and frame 0 is not counted). It is repeated here as this refusal's threshold
# rather than as a second definition of the cycle - `Ui`'s two constants are
# private and main's assertion is the thing that owns them.
set(MIN_FRAMES 56)

if(RULES_ONLY)
  if(NOT DEFINED SOURCE OR NOT DEFINED OUT)
    message(FATAL_ERROR
      "check_app_draws_result.cmake: RULES_ONLY needs SOURCE and OUT")
  endif()
elseif(NOT DEFINED WORKDIR OR NOT DEFINED NSE_APP OR NOT DEFINED NSE_CLI OR
       NOT DEFINED NSE_CASK)
  message(FATAL_ERROR
    "check_app_draws_result.cmake: NSE_APP, NSE_CLI, NSE_CASK and WORKDIR are "
    "required")
endif()

# Resolved HERE, against the working directory - which for every caller is the
# repository root - for the reason the cross-thread check resolves its own: on
# the Windows runner a caller's `$PWD` is an MSYS path CMake does not read as
# absolute, and the app is launched with a working directory of its own.
if(NOT RULES_ONLY)
  get_filename_component(WORKDIR "${WORKDIR}" ABSOLUTE)
  get_filename_component(NSE_APP "${NSE_APP}" ABSOLUTE)
  get_filename_component(NSE_CLI "${NSE_CLI}" ABSOLUTE)
  get_filename_component(NSE_CASK "${NSE_CASK}" ABSOLUTE)
  foreach(required NSE_APP NSE_CLI NSE_CASK)
    if(NOT EXISTS "${${required}}")
      message(FATAL_ERROR
        "check_app_draws_result.cmake: no ${required} at ${${required}}. Paths "
        "are resolved against the working directory, which is meant to be the "
        "repository root.")
    endif()
  endforeach()
endif()

# --- the fixture -------------------------------------------------------------

# The cask with `[tracks] enabled` set true, and NOTHING else touched.
#
# SECTION-AWARE, because `enabled` is a key in six sections of this format and
# the first one a blind scan meets is `[tally.flux.electron]`. The section is
# tracked while walking, the key is matched only inside `[tracks]`, and the
# number of edits is counted so the assertions below can be about a fact rather
# than a hope.
#
# Keep physical lines in indexed variables, never a CMake list. List parsing
# groups separators inside unmatched square brackets, even when file(STRINGS)
# escaped the semicolons. Names and labels may contain those characters.
function(read_scenario_lines path prefix)
  file(READ "${path}" remaining)
  set(count 0)
  while(NOT remaining STREQUAL "")
    string(FIND "${remaining}" "\n" end)
    if(end EQUAL -1)
      set(line "${remaining}")
      set(remaining "")
    else()
      string(SUBSTRING "${remaining}" 0 ${end} line)
      math(EXPR next "${end} + 1")
      string(SUBSTRING "${remaining}" ${next} -1 remaining)
    endif()
    string(REGEX REPLACE "\r$" "" line "${line}")
    set("${prefix}_${count}" "${line}" PARENT_SCOPE)
    math(EXPR count "${count} + 1")
  endwhile()
  set("${prefix}_count" "${count}" PARENT_SCOPE)
endfunction()

function(derive_fixture source destination)
  read_scenario_lines("${source}" lines)
  set(section "")
  set(edits 0)
  set(text "")
  set(index 0)
  while(index LESS lines_count)
    set(line "${lines_${index}}")
    math(EXPR index "${index} + 1")
    if(line MATCHES "^\\[([^]]+)\\][ \t]*$")
      set(section "${CMAKE_MATCH_1}")
    elseif(section STREQUAL "tracks" AND line MATCHES "^enabled[ \t]*=")
      set(line "enabled = true")
      math(EXPR edits "${edits} + 1")
    endif()
    string(APPEND text "${line}\n")
  endwhile()
  if(NOT edits EQUAL 1)
    message(FATAL_ERROR
      "check_app_draws_result.cmake: the tracks edit landed ${edits} times in "
      "${source}, and it must land exactly once. Zero means the file has no "
      "`[tracks] enabled` key and this arm would run with tracks off - an arm "
      "about tracks that records none. More than one means the section walk is "
      "matching keys outside `[tracks]`.")
  endif()
  file(WRITE "${destination}" "${text}")
endfunction()

# THE TWO RULES THE FIXTURE HAS TO SATISFY, and they are one rule read from two
# directions: the derived file is the cask with the tracks switch flipped, and
# with nothing else different.
#
# A fixture identical to the cask is the failure this exists for - it would run
# this whole arm with `[tracks] enabled = false`, record nothing, draw nothing,
# and fail with a message about the frame budget that would send the next
# reader looking in the wrong place entirely. A fixture differing in two lines
# is the other half: it means the edit reached something it was not meant to,
# and whatever this arm then measured was not the committed scenario.
function(verify_fixture base derived)
  if(NOT EXISTS "${base}")
    message(FATAL_ERROR "check_app_draws_result.cmake: no scenario at ${base}")
  endif()
  if(NOT EXISTS "${derived}")
    message(FATAL_ERROR
      "check_app_draws_result.cmake: no derived fixture at ${derived}")
  endif()
  read_scenario_lines("${base}" base_lines)
  read_scenario_lines("${derived}" derived_lines)
  set(base_count "${base_lines_count}")
  set(derived_count "${derived_lines_count}")
  if(NOT base_count EQUAL derived_count)
    message(FATAL_ERROR
      "the derived fixture has ${derived_count} lines against the cask's "
      "${base_count}. It is meant to be the same file with one value changed, "
      "so a line added or lost means the copy is not the scenario this arm "
      "claims to be running.")
  endif()

  # Track the section in the base, and count differences separately from
  # their text: diagnostics may contain brackets and semicolons too.
  set(section "")
  set(differing "")
  set(difference_count 0)
  set(tracks_enabled_changed FALSE)
  set(index 0)
  while(index LESS base_count)
    set(a "${base_lines_${index}}")
    set(b "${derived_lines_${index}}")
    math(EXPR index "${index} + 1")
    if(a MATCHES "^\\[([^]]+)\\][ \t]*$")
      set(section "${CMAKE_MATCH_1}")
    endif()
    if(NOT a STREQUAL b)
      math(EXPR difference_count "${difference_count} + 1")
      string(APPEND differing
             "\n  - line ${index}, [${section}]: '${a}' -> '${b}'")
      if(section STREQUAL "tracks" AND a MATCHES "^enabled[ \t]*=" AND
         b MATCHES "^enabled[ \t]*=[ \t]*true[ \t]*$")
        set(tracks_enabled_changed TRUE)
      endif()
    endif()
  endwhile()
  if(difference_count EQUAL 0)
    message(FATAL_ERROR
      "the derived fixture is byte-identical to the cask: the tracks edit did "
      "not take. This arm would then run with `[tracks] enabled = false`, "
      "record no tracks, draw none, and report a frame-budget failure for a "
      "reason that has nothing to do with the frame budget.")
  endif()
  if(difference_count GREATER 1)
    message(FATAL_ERROR
      "the derived fixture differs from the cask in ${difference_count} "
      "lines, and it must differ in exactly one:${differing}\n"
      "The edit is meant to be section-aware - `enabled` is a key in six "
      "sections of this format - so more than one difference means it reached "
      "a section it was not meant to.")
  endif()
  if(NOT tracks_enabled_changed)
    message(FATAL_ERROR
      "the derived fixture differs from the cask in exactly one line, and it "
      "is not `[tracks] enabled = true`:${differing}")
  endif()
endfunction()

# THE ARITHMETIC, in the same place as the fixture rules and for the same
# reason: both are things this arm has to get right before it runs anything,
# and both are worth watching go red. `[tracks] max_histories` is read from the
# fixture rather than restated here - it is the recorder's own gate, and a
# history count above it would leave the run's single callback landing on a
# chunk the recorder had already frozen.
function(verify_budget derived)
  if(FRAMES LESS MIN_FRAMES)
    message(FATAL_ERROR
      "a budget of ${FRAMES} frames is below the ${MIN_FRAMES} the "
      "panel-coverage assertion needs to reach the twelfth panel from a fresh "
      "layout. This arm would then fail on coverage rather than on whether a "
      "result was drawn.")
  endif()
  set(max_histories "")
  set(section "")
  read_scenario_lines("${derived}" lines)
  set(index 0)
  while(index LESS lines_count)
    set(line "${lines_${index}}")
    math(EXPR index "${index} + 1")
    if(line MATCHES "^\\[([^]]+)\\][ \t]*$")
      set(section "${CMAKE_MATCH_1}")
    elseif(section STREQUAL "tracks" AND
           line MATCHES "^max_histories[ \t]*=[ \t]*([0-9]+)[ \t]*$")
      set(max_histories "${CMAKE_MATCH_1}")
    endif()
  endwhile()
  if(max_histories STREQUAL "")
    message(FATAL_ERROR
      "the fixture declares no `[tracks] max_histories`, so there is nothing "
      "to size ${HISTORIES} histories against")
  endif()
  if(HISTORIES GREATER max_histories)
    message(FATAL_ERROR
      "${HISTORIES} histories against a recorder gated at ${max_histories}: "
      "the run's only callback at the default chunk is the one that takes the "
      "vertices, and above the gate the recorder has already frozen by then.")
  endif()
endfunction()

if(RULES_ONLY)
  get_filename_component(SOURCE "${SOURCE}" ABSOLUTE)
  get_filename_component(OUT "${OUT}" ABSOLUTE)
  if(NOT DEFINED BASE)
    set(BASE "${SOURCE}")
  endif()
  get_filename_component(BASE "${BASE}" ABSOLUTE)
  derive_fixture("${SOURCE}" "${OUT}")
  verify_fixture("${BASE}" "${OUT}")
  verify_budget("${OUT}")
  message(STATUS "check_app_draws_result: the edit, the fixture rules and the "
                 "budget arithmetic all passed")
  return()
endif()

# A private, emptied directory per run, so nothing below can be satisfied by a
# file an earlier invocation left behind.
file(REMOVE_RECURSE "${WORKDIR}")
file(MAKE_DIRECTORY "${WORKDIR}")

set(edited "${WORKDIR}/cask-tracks-edited.nse")
set(fixture "${WORKDIR}/cask-tracks.nse")
derive_fixture("${NSE_CASK}" "${edited}")

# CANONICAL BY CONSTRUCTION, AND THE EDIT PROVED TO ROUND-TRIP. `nse_cli print`
# is a FIXED POINT on canonical input - the CI jobs compare its output with
# examples/cask.nse byte for byte - so putting the edited copy through the
# format's own writer both produces the canonical spelling and proves the file
# reads back as what was written. A difference here is a real finding: it means
# the edit produced something the reader and the writer do not agree about.
execute_process(
  COMMAND "${NSE_CLI}" print "${edited}"
  OUTPUT_FILE "${fixture}"
  RESULT_VARIABLE code
  ERROR_VARIABLE err)
if(NOT code EQUAL 0)
  message(FATAL_ERROR
    "nse_cli print on the derived fixture exited ${code}:\n${err}")
endif()
execute_process(
  COMMAND "${CMAKE_COMMAND}" -E compare_files "${edited}" "${fixture}"
  RESULT_VARIABLE same OUTPUT_QUIET ERROR_QUIET)
if(NOT same EQUAL 0)
  message(FATAL_ERROR
    "the derived fixture is not a fixed point of `nse_cli print`:\n"
    "  written : ${edited}\n"
    "  printed : ${fixture}\n"
    "The edit changed a value the writer spells differently from the way it "
    "was written, so the file this arm runs would not be the file it edited.")
endif()

verify_fixture("${NSE_CASK}" "${fixture}")
verify_budget("${fixture}")

# The same binary the smoke build already produces, asked the same question the
# app will ask when it opens the file - before a window is involved, so a
# semantically broken fixture is a message here rather than a non-fatal load
# message inside a pass that then fails on something else.
execute_process(
  COMMAND "${NSE_CLI}" validate "${fixture}"
  RESULT_VARIABLE code
  ERROR_VARIABLE err)
if(NOT code EQUAL 0)
  message(FATAL_ERROR
    "nse_cli validate on the derived fixture exited ${code}:\n${err}")
endif()

# --- the arm -----------------------------------------------------------------

message(STATUS
  "==> nse_app --frames ${FRAMES} --autorun ${HISTORIES} --require-drawn "
  "(tracks-enabled fixture)")
# No WORKING_DIRECTORY and no OUTPUT_VARIABLE: the app runs where the caller
# runs, beside the `imgui.ini` the three arms before it left, and its exit
# report goes straight to the job log where a red run is read.
execute_process(
  COMMAND ${LAUNCHER} "${NSE_APP}"
          --frames "${FRAMES}" --autorun "${HISTORIES}"
          --scenario "${fixture}" --require-drawn
  RESULT_VARIABLE code)
if(NOT code EQUAL 0)
  message(FATAL_ERROR
    "the app-draws-a-result arm exited ${code}.\n"
    "  fixture: ${fixture}\n"
    "  arm    : --frames ${FRAMES} --autorun ${HISTORIES} --require-drawn\n"
    "The exit report above gives the drawn counts and run state. If the run "
    "did not finish inside the budget, lower HISTORIES rather than raising "
    "FRAMES. Otherwise check viewport selection and hidden or refused draws.")
endif()

message(STATUS
  "app-draws-a-result ok: a ${HISTORIES}-history run's tracks and dose slice "
  "both reached the renderer inside ${FRAMES} frames")
