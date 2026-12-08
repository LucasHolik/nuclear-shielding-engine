# nse_app_core: the app's logic, with the GUI taken off (Phase 9 G5-D1).
#
# It links `nse::engine` and the standard library and NOTHING ELSE - no ImGui,
# no ImPlot, no GLFW, no glad - and the ROOT CMakeLists adds it OUTSIDE the
# `if(NSE_BUILD_APP)` branch, whenever something links it: the GUI, or the
# tests. (Not `nse_cli`, which links the engine and nse_cli_io and nothing
# else - so a CLI-only build compiles none of this.) Being outside that branch
# buys three things a core behind the GUI switch could not:
#   * the sanitiser leg reaches it. Both halves of that leg configure
#     NSE_BUILD_APP=OFF for a good reason - the GUI's driver stack is not ours
#     to sanitise - and the publisher this stage adds is the only new threaded
#     object in it, so TSan is the only instrument that can see a race there;
#   * the test floors stay unconditional. `tests/app/` joins `nse_tests`
#     wherever there are tests at all, so the Catch and [threads] floors guard
#     the suite that actually runs rather than a smaller conditional one;
#   * the dependency direction becomes structural. The GUI dependencies are
#     declared only inside that branch, so in the app-OFF configuration - which
#     both sanitiser jobs and the headless CI job use - the headers are not on
#     disk at all.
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
# change rather than a refactor - plus the two pieces G5a adds: the run
# snapshot (`run_snapshot`), the plain data one frame of the GUI is allowed to
# see of a live run together with the pure functions that fill it, and the
# `snapshot_publisher` that fills it from inside the engine's merge critical
# section, which is the stage's only threaded object.
#
# G5b ADDS THE `run_controller`: the Run button with the button taken off - the
# state machine, the compiled run's ownership, the AsyncRun's lifetime and the
# exception fence that keeps an engine failure out of the frame loop. It is the
# first thing in here that CALLS the engine rather than reading it, and it is
# in the core for the same reason the rest is: every one of those failures has
# a case in tests/app/, and none of them needs a window.
# G5c ADDS THE `results_view`: the numbers a Results panel draws, as plain data
# over (invariants, snapshot, state, result) - and the identity that makes them
# worth trusting, which is that every one of them equals what
# `nse::sim::report`'s own writers produce for the same run. It computes
# nothing the engine already computes: the figure of merit is the
# accumulator's own function called by the snapshot, and the folded dose is
# `tally::fold_flux_to_dose` called there too.
# ... and the `results_export`: the same CSV files `nse_cli run --csv` writes,
# the same SET and the same BYTES, because since G5c-D5 the set and the
# dispatch are one definition in `nse::sim::report` that both readers share.
# It is here rather than in a button so a case can call it with no window, and
# it is an IDLE-SIDE operation: the engine's writers read the master tallies
# with no lock, so the controller's refusal while a run is in flight is the one
# thing between a button press and a torn read.
# G5d ADDS THE `edit_model`: THE scenario the app is editing (G5d-D1), the live
# validation over it split into the two lists G5d-D4 names, and the numeric
# reader every box in the app goes through (G5d-D3). It is in the core for the
# reason the controller is - a box that refuses a typed "-1" rather than wrapping
# it to 18446744073709551615 is a rule with a case, and the case needs no window.
# ... and the `budget`: the GUI's memory police (G5d-D6), which refuses to START
# a run whose whole-run footprint is over a fixed ceiling. G3-O4 handed the
# ENFORCEMENT of the pool multiplication to this stage; the arithmetic it
# enforces on is `sim::run_footprint`, so this file is a policy over an engine
# function rather than a fourth transcription of it.
# G5e ADDS THE `file_model`: new, open, save, save-as and the recent list, over
# the canonical writer G1 committed to. It is the app's ONE loader - the
# startup load goes through the same `open()` a user's does, so there is one
# error surface - and its save is VERIFIED: the canonical bytes are written to a
# string, read back and compared with `Scenario::operator==` before the target
# file is opened, so the round-trip property the engine states for every
# scenario validate() accepts is CHECKED for the ones it does not (a box can
# type a name with an edge space, and the reader trims). It is in the core for
# the reason everything else here is: every refusal has a case, and none of them
# needs a window.
# G5f ADDS THE `frame_stats`: the frame time as three figures (mean, max, and
# the mean over the last hundred frames) the scripted pass prints on its exit
# report (G5f-D2). It is in the core and not in main() for G5-D2's reason - a
# number a reviewer cannot trace to a case is a finding wherever it is printed -
# and it is the smallest thing in here: an accumulator with four cases. AND
# CUTS `preset_materials` TO WHAT IS READ (G5f-D4): the shared DataSet handle,
# the photon-bound list the Attenuation panel plots and that list's non-fatal
# error. The six forwarding accessors kept at G1 "for the G5 panels" and the
# neutron bind that served only them are gone - the question they were kept to
# answer is answered per frame by `validate()` through the edit model.
# G6e ADDS THE `mesh_plane` and the `heatmap_view`: where a voxel IS, and what
# colour it is. The first is the plane-to-grid mapping PROMOTED out of
# run_snapshot.cpp - it was spelled three times in this tree and G6e/G6f add
# three more callers - together with the plane's world rectangle, the cell grid
# a sampled picture is drawn as, and the ray that turns a click into an ORIGINAL
# voxel. The second is the colour table the legend and the shader share, the
# linear/log scale rule that turns a value into a position in [0, 1], and the
# derived state a Heatmap panel formats. Both are here for the reason the rest
# is: a transposed plane, a misplaced sampled cell and a legend that disagrees
# with its picture are all defects with a case, and none of the cases needs a
# window.
# ... and the `run_state`: the enum two view models needed `run_controller.hpp`
# for, in a header of its own so the renderer stops seeing the controller
# transitively through `track_view.hpp`.
# G6f ADDS THE `layout` and the heatmap's two VERTEX STREAMS (in `heatmap_view`,
# beside the colours they carry). The first is a three-line rule with one
# question - should the default dock layout be rebuilt? - and it is in the core
# because the answer decides whether a panel is reachable at all, which has now
# gone wrong twice (O7). The second is the cell grid turned into flat GL
# triangles and the samples into their own attribute stream: no window, no GL,
# and a corner that cannot be represented refuses the WHOLE picture, which is
# exactly the kind of rule a headless case can drive and a screenshot cannot.
add_library(nse_app_core STATIC
  budget.cpp
  camera.cpp
  data_loader.cpp
  edit_model.cpp
  file_model.cpp
  frame_stats.cpp
  heatmap_view.cpp
  layout.cpp
  mesh_plane.cpp
  preset_materials.cpp
  results_export.cpp
  results_view.cpp
  run_controller.cpp
  run_scene.cpp
  run_snapshot.cpp
  run_state.cpp
  settings.cpp
  snapshot_publisher.cpp
  storage_cask.cpp
  track_view.cpp
  viewport_guides.cpp
  viewport_input.cpp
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
