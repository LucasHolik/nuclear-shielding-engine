# nse_app: the GUI application. Window/context plumbing (platform/), UI
# panels (ui/), and 3D scene rendering (render/) are separate modules with
# one reason to change each.
#
# THE MODEL IS NO LONGER HERE (Phase 9 G5-D1): app/core/ holds the app's
# GUI-free logic as `nse_app_core`, a target the ROOT CMakeLists adds OUTSIDE
# the `if(NSE_BUILD_APP)` branch — which is not the same as unconditionally, and
# this line used to say the wrong one of those. It is added wherever something
# LINKS it: `if(NSE_BUILD_APP OR NSE_BUILD_TESTS)`, the spelling G5a's own
# fifth commit landed (a build with neither the GUI nor the tests was compiling
# translation units no binary in it would ever take). This file is the GUI half
# alone, and it LINKS that core rather than compiling it — which is what makes
# "a panel may format, lay out and call; it may not derive" a build-level fact
# and not a habit.
enable_language(C) # for the vendored glad loader

add_library(nse_glad STATIC third_party/glad/src/gl.c)
target_include_directories(nse_glad SYSTEM PUBLIC third_party/glad/include)

add_executable(nse_app
  src/main.cpp
  src/platform/file_dialog.cpp
  src/platform/window.cpp
  src/ui/ui.cpp
  src/ui/attenuation_panel.cpp
  src/ui/edit_widgets.cpp
  src/ui/geometry_panel.cpp
  src/ui/heatmap_panel.cpp
  src/ui/physics_panel.cpp
  src/ui/run_panel.cpp
  src/ui/results_panel.cpp
  src/ui/settings_modal.cpp
  src/ui/source_panel.cpp
  src/ui/spectrum_plot.cpp
  src/ui/tallies_panel.cpp
  src/ui/theme.cpp
  src/ui/tracks_panel.cpp
  src/ui/viewport_panel.cpp
  src/render/shader.cpp
  src/render/scene_view.cpp
  src/render/camera_smoke.cpp
)
target_include_directories(nse_app PRIVATE src)
target_link_libraries(nse_app PRIVATE
  nse::engine
  nse_app_core
  nse_glad
  nse::implot # pulls in nse::imgui and glfw
  nse::nfd
  nse_warnings
)

# Default nuclear-data directory and default scenario, both resolved at startup
# unless --data-dir / --scenario or NSE_DATA_DIR / NSE_SCENARIO override them.
# Mirrors how the tests get NSE_TEST_DATA_DIR; both point into the repo so a dev
# build "just runs". The scenario default is examples/cask.nse — the ONE cask
# (Phase 9 G1-D11), shared with the tests and the CLI.
target_compile_definitions(nse_app PRIVATE
  NSE_DATA_DIR="${CMAKE_SOURCE_DIR}/data"
  NSE_SCENARIO_FILE="${CMAKE_SOURCE_DIR}/examples/cask.nse"
  NSE_ASSETS_DIR="${CMAKE_SOURCE_DIR}/app/assets"
)

add_custom_command(TARGET nse_app POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E make_directory
    "$<TARGET_FILE_DIR:nse_app>/assets"
  COMMAND ${CMAKE_COMMAND} -E copy_directory
    "${CMAKE_SOURCE_DIR}/app/assets/fonts"
    "$<TARGET_FILE_DIR:nse_app>/assets/fonts"
  COMMENT "Copying bundled fonts beside nse_app"
)

if(APPLE)
  # OpenGL is deprecated-but-working on macOS; accepted for now (the
  # renderer is isolated behind scene_view if a Metal/ANGLE move is ever
  # needed).
  target_compile_definitions(nse_app PRIVATE GL_SILENCE_DEPRECATION)
endif()
