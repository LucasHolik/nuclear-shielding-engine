# nativefiledialog-extended (zlib licence).
# Pinned by commit hash (tags can move; hashes cannot): v1.4.1 ==
# 65b2f070a0fcfee0d453a64e770a217ab0b6ff4f.
# Offline/mirror escape hatch: configure with
#   -DFETCHCONTENT_SOURCE_DIR_NFD=/path/to/local/nfd
include(FetchContent)

set(NFD_BUILD_TESTS OFF CACHE BOOL "" FORCE)
if(UNIX AND NOT APPLE)
  set(NFD_PORTAL ON CACHE BOOL "" FORCE)
endif()

FetchContent_Declare(nfd
  GIT_REPOSITORY https://github.com/btzy/nativefiledialog-extended.git
  GIT_TAG 65b2f070a0fcfee0d453a64e770a217ab0b6ff4f # tag: v1.4.1
)
FetchContent_MakeAvailable(nfd)

# Wrap `nfd` so its include headers are exposed as SYSTEM PUBLIC and
# `NSE_WERROR=ON` never warns on NFD headers (`nse_warnings` is never
# attached to `nfd` itself).
add_library(nse_nfd INTERFACE)
target_include_directories(nse_nfd SYSTEM INTERFACE
  ${nfd_SOURCE_DIR}/src/include
)
target_link_libraries(nse_nfd INTERFACE nfd)
add_library(nse::nfd ALIAS nse_nfd)
