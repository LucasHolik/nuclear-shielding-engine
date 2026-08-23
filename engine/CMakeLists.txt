# nse_engine: the simulation engine. Pure C++, no GUI dependencies —
# enforced structurally by the NSE_BUILD_APP=OFF CI job.
add_library(nse_engine STATIC
  src/version.cpp
  src/data/mapped_file.cpp
  src/data/sha256.cpp
  src/data/data_library.cpp
  src/data/material.cpp
  src/data/presets.cpp
  src/data/data_set.cpp
  src/data/relaxation_data.cpp
  src/data/neutron_data.cpp
  src/data/neutron_angular_table.cpp
  src/data/pair_table.cpp
  src/data/neutron_photon_production.cpp
  src/data/neutron_spectrum_sampler.cpp
  src/data/kalbach_sampler.cpp
  src/data/tabulated_ae_sampler.cpp
  src/data/spectrum_sampler.cpp
  src/data/multiple_scattering_sampler.cpp
  src/physics/attenuation.cpp
  src/physics/kinematics.cpp
  src/physics/process.cpp
  src/physics/process_manager.cpp
  src/physics/electron_process.cpp
  src/physics/electron_process_manager.cpp
  src/physics/neutron_process.cpp
  src/physics/neutron_process_manager.cpp
  src/physics/relaxation.cpp
  src/tally/dose.cpp
  src/tally/mesh_grid.cpp
  src/tally/mesh_response.cpp
  src/tally/mesh_tally.cpp
  src/tally/dose_tables.cpp
  src/transport/source.cpp
  src/transport/transport_loop.cpp
  src/transport/electron_loop.cpp
  src/transport/neutron_loop.cpp
  src/geometry/slab_geometry.cpp
  src/geometry/surface.cpp
  src/geometry/csg.cpp
  src/geometry/csg_navigator.cpp
  src/sim/simulation.cpp
  src/sim/async_run.cpp
  src/sim/chunk_partial.cpp
  src/sim/scenario_validate.cpp
  src/sim/scenario_compile.cpp
  src/sim/tally_set.cpp
  src/sim/scenario_io.cpp
  src/sim/report.cpp
)
add_library(nse::engine ALIAS nse_engine)

# Public API lives under include/nse/...; engine internals in src/ are not
# on consumers' include paths.
target_include_directories(nse_engine PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/include
)
# Implementation-detail headers (e.g. the FlightLoop template, N2-D1) live
# beside the .cpp under src/ and are visible only to the engine's own
# translation units — never installed, never on consumers' or the tests'
# include path.
target_include_directories(nse_engine PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/src
)
# std::thread, since G2b's chunked reduction spreads chunks over workers. The
# engine is still GUI-free and std-only; this is the C++ standard library's own
# threading, not a dependency. PUBLIC because consumers link the static engine.
find_package(Threads REQUIRED)
target_link_libraries(nse_engine PRIVATE nse_warnings)
target_link_libraries(nse_engine PUBLIC Threads::Threads)
