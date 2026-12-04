# no_gui_includes.cmake - the app's core may not include a GUI header.
#
# WHY THIS EXISTS AT ALL (Phase 9 G5-D1). `nse_app_core` holds the app's LOGIC
# - the snapshot, the publisher, the run controller, the edit model, the
# results view-model, the file model - and is added OUTSIDE the root's
# `if(NSE_BUILD_APP)` branch, whenever something links it (the GUI, or the
# tests), so it is compiled in the NSE_BUILD_APP=OFF configuration too. That is
# what puts the stage's only threaded code inside the sanitiser leg's reach and
# what keeps the test floors unconditional; it also makes the dependency
# direction STRUCTURAL rather than stated, because the GUI dependencies are
# `include()`d only inside the root's `if(NSE_BUILD_APP)` branch and a library
# built outside it cannot include headers that were never downloaded.
#
# "CANNOT" IS A PROPERTY OF ONE CONFIGURATION, AND THE DEVELOPER'S BUILD IS THE
# OTHER ONE. With the app ON, ImGui/ImPlot/GLFW are present and glad is
# VENDORED in the tree in every configuration - what keeps the core off glad is
# the include PATH (`nse_glad` carries the directory, the core does not link
# it), and a system `<GL/gl.h>` is the same case on any host with the dev
# packages. So the guarantee is CHECKED here rather than trusted: a GUI include
# under the scanned directory fails the configure, in every configuration,
# with a message naming the file and the line.
#
# THE SCAN GETS ITS OWN NEGATIVE CASE, because a check whose rules are part of
# the check is this project's own rule, twice learned:
# `tests/process/check_no_gui_includes.cmake` plants one file per pattern below
# and requires each to be refused, and drives the scan over the tree as it
# stands and requires it to PASS - two-sided on the LFS-pointer guard's
# argument, since a scan that fired on healthy sources would block every build
# rather than catch anything.
#
# WHAT IT DOES NOT CATCH, said out loud rather than left to be discovered: it
# reads `#include` lines as TEXT, at configure time. An include reached through
# a macro, or added to a file without the configure being re-run, is invisible
# to it until the next configure - which every CI job and every fresh build
# tree does. It is the cheap half of a guarantee whose expensive half is
# structural (the headers are not there in the OFF configuration, and that
# configuration is a standing CI job).

# The families of header a GUI-free library may not include, as regexes over a
# LOWERCASED `#include` line, and one sample include per family that must be
# refused by it.
#
# THE TWO LISTS ARE PARALLEL AND THE CASE ASSERTS THEY ARE. Adding a pattern
# without adding the sample that drives it would add a rule nothing exercises,
# which is the shape of guard this project has twice had to go back and fix.
set(NSE_GUI_INCLUDE_PATTERNS
    "include[ \t]*[<\"][^\">]*imgui"
    "include[ \t]*[<\"][^\">]*implot"
    "include[ \t]*[<\"][^\">]*glfw"
    "include[ \t]*[<\"]glad/"
    "include[ \t]*[<\"]gl/"
    "include[ \t]*[<\"]opengl/"
    "include[ \t]*[<\"][^\">]*nfd")
set(NSE_GUI_INCLUDE_SAMPLES
    "#include <imgui.h>"
    "#include <implot.h>"
    "#include <GLFW/glfw3.h>"
    "#include <glad/gl.h>"
    "#include <GL/gl.h>"
    "#include <OpenGL/gl3.h>"
    "#include <nfd.hpp>")

# Scan every C++ source under `dir` and refuse a GUI include.
#
# Sets `NSE_NO_GUI_SCANNED` in the caller's scope to the number of files read.
# That is not decoration: an absence is satisfied by a scan that read NOTHING,
# so the case asserts the count as its anchor - the same lesson the LFS guard's
# healthy half learned when it had to prove it reached the guard at all.
function(nse_check_no_gui_includes dir)
  file(GLOB_RECURSE _nse_sources "${dir}/*.hpp" "${dir}/*.cpp" "${dir}/*.h"
       "${dir}/*.cc")
  list(LENGTH _nse_sources _nse_count)
  set(_nse_findings "")
  foreach(_source IN LISTS _nse_sources)
    file(STRINGS "${_source}" _lines REGEX "^[ \t]*#[ \t]*include")
    foreach(_line IN LISTS _lines)
      string(TOLOWER "${_line}" _lower)
      foreach(_pattern IN LISTS NSE_GUI_INCLUDE_PATTERNS)
        if(_lower MATCHES "${_pattern}")
          string(STRIP "${_line}" _stripped)
          list(APPEND _nse_findings "${_source}: ${_stripped}")
        endif()
      endforeach()
    endforeach()
  endforeach()
  if(_nse_findings)
    string(REPLACE ";" "\n    " _nse_findings_str "${_nse_findings}")
    message(FATAL_ERROR
      "GUI include under ${dir}:\n    ${_nse_findings_str}\n"
      "  This directory is the app's GUI-FREE core (Phase 9 G5-D1): it is "
      "compiled in the NSE_BUILD_APP=OFF configuration, where these headers "
      "do not exist, and it is what puts the app's threaded code inside the "
      "sanitiser leg's reach. A panel may format, lay out and call; it may "
      "not derive - so the ImGui half of this belongs under app/src/ui/, and "
      "the number it draws belongs in a function here with a case in "
      "tests/app/.")
  endif()
  set(NSE_NO_GUI_SCANNED "${_nse_count}" PARENT_SCOPE)
  message(STATUS "no-GUI scan: ${_nse_count} files under ${dir}")
endfunction()
