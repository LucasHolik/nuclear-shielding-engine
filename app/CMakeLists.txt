# nse_app: the GUI application. Window/context plumbing (platform/), UI
# panels (ui/), and 3D scene rendering (render/) are separate modules with
# one reason to change each.
enable_language(C) # for the vendored glad loader

add_library(nse_glad STATIC third_party/glad/src/gl.c)
target_include_directories(nse_glad SYSTEM PUBLIC third_party/glad/include)

add_executable(nse_app
  src/main.cpp
  src/platform/window.cpp
  src/ui/ui.cpp
  src/render/shader.cpp
  src/render/scene_view.cpp
)
target_include_directories(nse_app PRIVATE src)
target_link_libraries(nse_app PRIVATE
  nse::engine
  nse_glad
  nse::implot # pulls in nse::imgui and glfw
  nse_warnings
)

if(APPLE)
  # OpenGL is deprecated-but-working on macOS; accepted for now (the
  # renderer is isolated behind scene_view if a Metal/ANGLE move is ever
  # needed).
  target_compile_definitions(nse_app PRIVATE GL_SILENCE_DEPRECATION)
endif()
