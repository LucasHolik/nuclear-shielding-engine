# nse_engine: the simulation engine. Pure C++, no GUI dependencies —
# enforced structurally by the NSE_BUILD_APP=OFF CI job.
add_library(nse_engine STATIC
  src/version.cpp
)
add_library(nse::engine ALIAS nse_engine)

# Public API lives under include/nse/...; engine internals in src/ are not
# on consumers' include paths.
target_include_directories(nse_engine PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_link_libraries(nse_engine PRIVATE nse_warnings)
