# Dear ImGui, docking branch release (MIT licence).
# Pinned by commit hash: v1.92.8-docking ==
# b61e56346a92cfcaf1f43a545ca37b0b32239654.
# ImGui and ImPlot are a matched pair — bump both pins together and
# re-verify the demo windows before freezing (see cmake/implot.cmake).
# Offline/mirror escape hatch: -DFETCHCONTENT_SOURCE_DIR_IMGUI=...
include(FetchContent)

FetchContent_Declare(imgui
  GIT_REPOSITORY https://github.com/ocornut/imgui.git
  GIT_TAG b61e56346a92cfcaf1f43a545ca37b0b32239654 # tag: v1.92.8-docking
)
FetchContent_MakeAvailable(imgui)

# ImGui ships no CMakeLists: define a small static wrapper target from the
# core sources plus the two backends we use (GLFW + OpenGL3).
add_library(nse_imgui STATIC
  ${imgui_SOURCE_DIR}/imgui.cpp
  ${imgui_SOURCE_DIR}/imgui_demo.cpp
  ${imgui_SOURCE_DIR}/imgui_draw.cpp
  ${imgui_SOURCE_DIR}/imgui_tables.cpp
  ${imgui_SOURCE_DIR}/imgui_widgets.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp
)
target_include_directories(nse_imgui SYSTEM PUBLIC
  ${imgui_SOURCE_DIR}
  ${imgui_SOURCE_DIR}/backends
)
target_link_libraries(nse_imgui PUBLIC glfw)
add_library(nse::imgui ALIAS nse_imgui)
