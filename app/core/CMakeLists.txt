# nse_app_core: the app's logic, with the GUI taken off (Phase 9 G5-D1).
#
# It links `nse::engine` and the standard library and NOTHING ELSE - no ImGui,
# no ImPlot, no GLFW, no glad - and it is added from the ROOT CMakeLists
# unconditionally, beside `cli/` rather than inside the `if(NSE_BUILD_APP)`
# branch. That is nse_cli's own argument one seam over ("built in EVERY
# configuration, where it is the headless exercise of the exact run path the
# GUI drives"), and it buys three things a core behind the GUI switch could
# not:
#   * the sanitiser leg reaches it. Both halves of that leg configure
#     NSE_BUILD_APP=OFF for a good reason - the GUI's driver stack is not ours
#     to sanitise - and the publisher this stage adds is the only new threaded
#     object in it, so TSan is the only instrument that can see a race there;
#   * the test floors stay unconditional. `tests/app/` joins `nse_tests` in
#     every configuration, so the Catch and [threads] floors guard the suite
#     that actually runs rather than a smaller conditional one;
#   * the dependency direction becomes structural. The GUI dependencies are
#     declared only inside that branch, so in the OFF configuration the headers
#     are not on disk at all.
#
# The last of those is CHECKED and not merely stated, because it is a property
# of one configuration and the developer's build is the other one: see
# cmake/no_gui_includes.cmake, included below, and its negative case in
# tests/process/check_no_gui_includes.cmake.
#
# WHAT IS HERE TODAY. The two model files that were already GUI-free, MOVED out
# of app/src/model/ rather than rewritten - the nuclear-data adapter
# (`preset_materials`) and the cask the app opens with (`storage_cask`), whose
# consumers forward-declare both, which is what kept the move an include-line
# change rather than a refactor - plus the run snapshot (`run_snapshot`): the
# plain data one frame of the GUI is allowed to see of a live run, and the pure
# functions that fill it.
add_library(nse_app_core STATIC
  preset_materials.cpp
  run_snapshot.cpp
  snapshot_publisher.cpp
  storage_cask.cpp
)

# PUBLIC, so nse_app and nse_tests both spell these headers the same way -
# `#include "storage_cask.hpp"` - which is nse_cli_io's arrangement one target
# over, and the reason linking a front end's library into the test binary needs
# no new plumbing here.
target_include_directories(nse_app_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(nse_app_core
  PUBLIC nse::engine
  PRIVATE nse_warnings)

# The GUI-free guarantee, checked over this directory at every configure.
include(${CMAKE_SOURCE_DIR}/cmake/no_gui_includes.cmake)
nse_check_no_gui_includes("${CMAKE_CURRENT_SOURCE_DIR}")
