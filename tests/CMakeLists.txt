# Engine unit tests: offline and headless. Nothing in tests/ may create a
# window or GL context.
add_executable(nse_tests
  engine/test_version.cpp
  engine/data/test_sha256.cpp
  engine/data/test_mapped_file.cpp
  engine/data/test_data_library.cpp
  engine/data/test_cross_section_table.cpp
  engine/data/test_atomic_weight.cpp
  engine/data/test_material.cpp
  engine/data/test_presets.cpp
  engine/data/test_data_set.cpp
  engine/data/test_relaxation_data.cpp
  engine/data/test_xcom_regression.cpp
  engine/data/test_electron_data.cpp
  engine/data/test_electron_restricted.cpp
  engine/data/test_spectrum_sampler.cpp
  engine/data/test_multiple_scattering_sampler.cpp
  engine/data/test_material_scattering.cpp
  engine/data/test_electron_e5_data.cpp
  engine/data/test_estar_regression.cpp
  engine/data/test_linear_xs_table.cpp
  engine/data/test_neutron_data.cpp
  engine/data/test_neutron_samplers.cpp
  engine/data/test_neutron_regression.cpp
  engine/physics/test_attenuation.cpp
  engine/core/test_vec3.cpp
  engine/random/test_rng.cpp
  engine/transport/test_particle_source.cpp
  engine/geometry/test_slab_geometry.cpp
  engine/geometry/test_surface.cpp
  engine/geometry/test_csg_build.cpp
  engine/geometry/test_csg_navigator.cpp
  engine/physics/test_kinematics.cpp
  engine/physics/test_neutron_kinematics.cpp
  engine/physics/test_processes.cpp
  engine/physics/test_relaxation_cascade.cpp
  engine/tally/test_tallies.cpp
  engine/tally/test_dose.cpp
  engine/transport/test_transport.cpp
  engine/transport/test_variance_reduction.cpp
  engine/transport/test_determinism.cpp
  engine/transport/test_buildup.cpp
  engine/transport/test_transport_3d.cpp
  engine/transport/test_importance_splitting.cpp
  engine/transport/test_cascade.cpp
  engine/transport/test_electron_transport.cpp
  engine/transport/test_electron_multiple_scattering.cpp
  engine/transport/test_electron_mixed_elastic.cpp
  engine/transport/test_electron_backscatter.cpp
  engine/transport/test_electron_coupling.cpp
  engine/transport/test_electron_e5.cpp
  engine/transport/test_neutron_transport.cpp
  engine/transport/test_neutron_n3.cpp
  engine/transport/test_neutron_n4.cpp
  engine/transport/test_neutron_n5.cpp
  engine/transport/test_neutron_benchmark.cpp
  engine/sim/test_scenario.cpp
  engine/sim/test_run_setup.cpp
  engine/sim/test_scenario_io.cpp
  engine/sim/test_report.cpp
)
target_link_libraries(nse_tests PRIVATE nse::engine nse_warnings Catch2::Catch2WithMain)

# The synthetic NSDB builder (nsdb_builder.hpp) lives beside the data tests.
target_include_directories(nse_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/engine/data)

# The configured project version, compiled into the test only, so the test
# can cross-check it against the value compiled into the engine.
target_compile_definitions(nse_tests PRIVATE
  NSE_CMAKE_PROJECT_VERSION="${PROJECT_VERSION}"
  NSE_CMAKE_PROJECT_VERSION_MAJOR=${PROJECT_VERSION_MAJOR}
  NSE_CMAKE_PROJECT_VERSION_MINOR=${PROJECT_VERSION_MINOR}
  NSE_CMAKE_PROJECT_VERSION_PATCH=${PROJECT_VERSION_PATCH}
  # Committed-data tests read the repo's data/ directory (the binaries are
  # committed); absence is a broken checkout, so those tests FAIL not skip.
  NSE_TEST_DATA_DIR="${CMAKE_SOURCE_DIR}/data"
  # The committed reference scenario (Phase 9 G1-D11): tests read
  # examples/cask.nse rather than hand-writing a cask, which keeps them
  # offline and headless AND exercises the parser on every run.
  NSE_EXAMPLES_DIR="${CMAKE_SOURCE_DIR}/examples"
)

include(Catch)
catch_discover_tests(nse_tests)

# Standalone storage-cask convergence driver (Phase 8 N5). Built with the tests
# so it never bit-rots, but deliberately NOT registered with ctest: it is the
# compute-provisioned R < 10% acceptance run the plan defers out of CI (a single
# full-cask Watt history is heavy-tailed and ~50 ms, so convergence is minutes).
# Run it by hand: build/tests/nse_cask_convergence [kerma_n] [coupled_n] [seed].
# It reuses the exact V-N5c cask harness (cask_harness.hpp) - one definition.
add_executable(nse_cask_convergence
  standalone/cask_convergence.cpp
)
target_link_libraries(nse_cask_convergence PRIVATE nse::engine nse_warnings)
target_include_directories(nse_cask_convergence PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/engine/transport)
target_compile_definitions(nse_cask_convergence PRIVATE
  NSE_TEST_DATA_DIR="${CMAKE_SOURCE_DIR}/data"
  NSE_EXAMPLES_DIR="${CMAKE_SOURCE_DIR}/examples")

# Standalone slab-transmission convergence driver (Phase 8 N5, V-N5d support):
# the water+iron 2 MeV slab at high N, to measure the engine's total
# transmission with a tight error for the OpenMC code-to-code comparison. Also
# out of ctest (the V-N5d regression stays bounded).
add_executable(nse_slab_benchmark
  standalone/slab_benchmark.cpp
)
target_link_libraries(nse_slab_benchmark PRIVATE nse::engine nse_warnings)
target_compile_definitions(nse_slab_benchmark PRIVATE
  NSE_TEST_DATA_DIR="${CMAKE_SOURCE_DIR}/data")
