# GLFW 3.4 (zlib licence).
# Pinned by commit hash (tags can move; hashes cannot): 3.4 ==
# 7b6aead9fb88b3623e3b3725ebb42670cbe4c579.
# Offline/mirror escape hatch: configure with
#   -DFETCHCONTENT_SOURCE_DIR_GLFW=/path/to/local/glfw
include(FetchContent)

set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)

FetchContent_Declare(glfw
  GIT_REPOSITORY https://github.com/glfw/glfw.git
  GIT_TAG 7b6aead9fb88b3623e3b3725ebb42670cbe4c579 # tag: 3.4
)
FetchContent_MakeAvailable(glfw)
