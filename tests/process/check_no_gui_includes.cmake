# check_no_gui_includes.cmake - the configure-time scan that keeps the app's
# core GUI-free (Phase 9 G5-D1) fires on a planted include, and does not fire
# on the tree as it stands.
#
# In this project a thing that is ACCEPTED AND REFUSED gets a case, and a
# check's rules are part of the check. cmake/no_gui_includes.cmake is what
# makes "app/core includes no GUI header" a fact in the configuration where the
# headers ARE present - the developer's build, with NSE_BUILD_APP=ON - rather
# than a property of the OFF build alone. Its whole value is a refusal on a
# branch no healthy tree ever reaches, which is exactly the kind of guard that
# can be broken, or deleted, for a year while every run stays green.
#
# TWO-SIDED, on the LFS-pointer guard's own argument: a scan that fired on
# healthy sources would block every build rather than catch anything, so the
# positive half drives the REAL app/core and requires silence - and requires
# that it read files while doing it, since an absence is satisfied by a scan
# that read nothing at all.
#
# ONE PLANT PER PATTERN, from the module's own sample list. The module carries
# the patterns and one sample include for each, side by side and asserted here
# to be the same length: a pattern added without its sample would be a rule
# nothing exercises, which is the shape of guard this project has twice had to
# go back and fix.
#
# COSTS A HANDFUL OF `cmake -P` RUNS over a scratch directory - no configure of
# the project, nothing fetched and nothing built. The scan is a FATAL_ERROR, so
# each half runs in its own subprocess; a FATAL_ERROR raised in this script's
# own scope would end the case rather than be observed by it.
#
# Invoked from tests/CMakeLists.txt as
#     cmake -DREPO=<source dir> -DWORKDIR=<dir> -P check_no_gui_includes.cmake

cmake_minimum_required(VERSION 3.24)

if(NOT DEFINED REPO OR NOT DEFINED WORKDIR)
  message(FATAL_ERROR
    "check_no_gui_includes.cmake: REPO and WORKDIR are required")
endif()

set(module "${REPO}/cmake/no_gui_includes.cmake")
if(NOT EXISTS "${module}")
  message(FATAL_ERROR
    "no-GUI scan: ${module} is gone. The app's core is GUI-free by check as "
    "well as by construction (G5-D1); deleting the check leaves only the "
    "construction, which holds in one configuration out of two.")
endif()

# The patterns and their samples, read from the module itself rather than
# restated here.
include("${module}")
list(LENGTH NSE_GUI_INCLUDE_PATTERNS pattern_count)
list(LENGTH NSE_GUI_INCLUDE_SAMPLES sample_count)

set(failures "")

# The distinctive half of the refusal, so rewording the advice does not break
# the case while deleting the check does.
set(expected "GUI include under")

# Runs the scan over `dir` in a subprocess and hands back its combined output
# and its exit code.
function(_run_scan tag dir out_var code_var)
  set(driver "${WORKDIR}/${tag}-driver.cmake")
  file(WRITE "${driver}"
       "include(\"${module}\")\nnse_check_no_gui_includes(\"${dir}\")\n")
  execute_process(
    COMMAND "${CMAKE_COMMAND}" -P "${driver}"
    OUTPUT_VARIABLE out ERROR_VARIABLE err RESULT_VARIABLE code)
  set(${out_var} "${out}${err}" PARENT_SCOPE)
  set(${code_var} "${code}" PARENT_SCOPE)
endfunction()

if(NOT pattern_count EQUAL sample_count)
  list(APPEND failures
    "the module declares ${pattern_count} include patterns and \
${sample_count} samples. They are parallel lists: a pattern with no sample is \
a rule this case does not drive")
else()
  # 1. EVERY pattern refuses its own sample, by name.
  math(EXPR last "${pattern_count} - 1")
  foreach(i RANGE ${last})
    list(GET NSE_GUI_INCLUDE_SAMPLES ${i} sample)
    set(planted "${WORKDIR}/planted-${i}")
    file(REMOVE_RECURSE "${planted}")
    file(MAKE_DIRECTORY "${planted}")
    # A healthy file beside the planted one, so a scan that refused any
    # directory containing any file would not satisfy this half.
    file(WRITE "${planted}/innocent.cpp"
         "#include \"nse/sim/run_setup.hpp\"\n\n#include <vector>\n")
    file(WRITE "${planted}/offender.cpp" "${sample}\n\nint nse_probe();\n")
    _run_scan("planted-${i}" "${planted}" planted_out planted_code)
    if(NOT planted_out MATCHES "${expected}")
      list(APPEND failures
        "a source containing `${sample}` was NOT refused - the app's core \
could take a GUI dependency and every configuration with the app ON would \
still build")
    endif()
    if(NOT planted_out MATCHES "offender\\.cpp")
      list(APPEND failures
        "`${sample}` was refused, but the message does not NAME offender.cpp, \
so it cannot tell anyone which file to go and fix")
    endif()
    if(planted_code EQUAL 0)
      list(APPEND failures
        "`${sample}` produced the refusal text but the scan still exited 0, \
so a real configure would have carried on past it")
    endif()
  endforeach()
endif()

# 2. THE TREE AS IT STANDS PASSES. A guard that blocked a healthy checkout
#    would be worse than none at all.
_run_scan(healthy "${REPO}/app/core" healthy_out healthy_code)
if(healthy_out MATCHES "${expected}")
  list(APPEND failures
    "app/core as it stands was REFUSED - this scan blocks every build rather \
than catching anything:\n${healthy_out}")
endif()
if(NOT healthy_code EQUAL 0)
  list(APPEND failures
    "the scan over app/core exited ${healthy_code} rather than 0")
endif()
# AND THAT IT READ SOMETHING. The check above is an ABSENCE, and an absence is
# satisfied by a scan that globbed nothing - a renamed directory, a glob that
# stopped matching .cpp, a function that returned early. The file count is the
# anchor: it is reported by the scan itself and it is what proves the silence
# above was earned rather than vacuous.
if(NOT healthy_out MATCHES "no-GUI scan: ([1-9][0-9]*) files")
  list(APPEND failures
    "the scan over app/core reported no file count, or a count of zero - it \
read nothing, so its silence proved nothing (output: ${healthy_out})")
endif()

if(failures)
  string(REPLACE ";" "\n  - " failures_str "${failures}")
  message(FATAL_ERROR "no-GUI include scan:\n  - ${failures_str}")
endif()

message(STATUS
  "no-GUI include scan: refuses ${pattern_count} planted GUI includes, passes "
  "app/core")
