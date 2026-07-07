# ImPlot (MIT licence).
# Pinned by commit hash: v1.0 == 524f9fcd48d76c13fdf94c5ffbba8787a1ff7e39.
# MUST be pinned as a pair with the ImGui tag in cmake/imgui.cmake
# (ImPlot lags ImGui API changes); this pair was verified compiling and
# rendering together before freezing.
# Offline/mirror escape hatch: -DFETCHCONTENT_SOURCE_DIR_IMPLOT=...
include(FetchContent)

FetchContent_Declare(implot
  GIT_REPOSITORY https://github.com/epezent/implot.git
  GIT_TAG 524f9fcd48d76c13fdf94c5ffbba8787a1ff7e39 # tag: v1.0
)
FetchContent_MakeAvailable(implot)

# Same wrapper-target treatment as ImGui (ImPlot ships no CMakeLists).
add_library(nse_implot STATIC
  ${implot_SOURCE_DIR}/implot.cpp
  ${implot_SOURCE_DIR}/implot_items.cpp
  ${implot_SOURCE_DIR}/implot_demo.cpp
)
target_include_directories(nse_implot SYSTEM PUBLIC ${implot_SOURCE_DIR})
target_link_libraries(nse_implot PUBLIC nse::imgui)
add_library(nse::implot ALIAS nse_implot)
