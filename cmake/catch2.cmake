# Catch2 v3 (BSL-1.0 licence).
# Pinned by commit hash: v3.9.1 == 644821ce28cb25d7992a4d0375b1d83214392592.
# Offline/mirror escape hatch: -DFETCHCONTENT_SOURCE_DIR_CATCH2=...
include(FetchContent)

FetchContent_Declare(Catch2
  GIT_REPOSITORY https://github.com/catchorg/Catch2.git
  GIT_TAG 644821ce28cb25d7992a4d0375b1d83214392592 # tag: v3.9.1
)
FetchContent_MakeAvailable(Catch2)

# Provides catch_discover_tests() for CTest registration.
list(APPEND CMAKE_MODULE_PATH ${Catch2_SOURCE_DIR}/extras)
