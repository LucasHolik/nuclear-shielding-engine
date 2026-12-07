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
  engine/tally/test_mesh_grid.cpp
  engine/tally/test_sparse_history_accumulator.cpp
  engine/tally/test_mesh_response.cpp
  engine/tally/test_mesh_tally.cpp
  engine/tally/test_dose.cpp
  engine/transport/test_transport.cpp
  engine/transport/test_variance_reduction.cpp
  engine/transport/test_determinism.cpp
  engine/transport/test_history_propagation.cpp
  engine/transport/test_track_recorder.cpp
  engine/transport/test_instrumentation_wiring.cpp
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
  engine/transport/thread_cpu_time.cpp
  engine/transport/test_neutron_benchmark.cpp
  engine/transport/test_mesh_transport.cpp
  engine/transport/test_track_flight.cpp
  engine/transport/test_track_electron.cpp
  engine/sim/test_scenario.cpp
  engine/sim/test_run_setup.cpp
  engine/sim/test_chunk_partial.cpp
  engine/sim/test_reduction.cpp
  engine/sim/test_track_reduction.cpp
  engine/sim/test_async_run.cpp
  engine/sim/test_shared_graph_threads.cpp
  engine/sim/test_scenario_io.cpp
  engine/sim/test_report.cpp
  engine/sim/test_footprint.cpp
  cli/test_cli_io.cpp
  app/test_budget.cpp
  app/test_attenuation_cache.cpp
  app/test_camera.cpp
  app/test_data_loader.cpp
  app/test_viewport_guides.cpp
  app/test_viewport_input.cpp
  app/test_edit_model.cpp
  app/test_file_model.cpp
  app/test_storage_cask.cpp
  app/test_run_scene.cpp
  app/test_mesh_plane.cpp
  app/test_heatmap_view.cpp
  app/test_heatmap_buffer.cpp
  app/test_track_view.cpp
  app/test_run_snapshot.cpp
  app/test_snapshot_publisher.cpp
  app/test_run_controller.cpp
  app/test_results_view.cpp
  app/test_results_export.cpp
  app/test_settings.cpp
  app/test_frame_stats.cpp
  # HIDDEN cases only (`[.][measure]`, Phase 9 G5f-D3): the two measurements the
  # smoke cannot make, run by name (`nse_tests "[measure]"`) and never by the
  # suite. Compiled here so they cannot bit-rot; invisible to `--list-tests`,
  # and therefore to catch_discover_tests, the Catch floor and the inventory
  # case - checked at A15 rather than assumed (see the floor paragraph below).
  app/test_measurements.cpp
)
# Threads::Threads for the TESTS' OWN threads - the engine has had its since
# G2b and hands them over anyway (nse_engine links Threads::Threads PUBLIC), so
# this is a declaration of what these sources use rather than a link that would
# otherwise be missing. Several cases spawn threads of their own: the shared
# const object graph run from several std::threads at once, which is the only
# thing that can put the D16 audit's negative result under load rather than
# under review, and the foreign-thread canceller the reduction's V-P9d case
# needs.
find_package(Threads REQUIRED)
# nse_app_core is here on nse_cli_io's precedent one target over: it is a front
# end's library with no GUI in it (Phase 9 G5-D1), and the root CMakeLists
# builds it whenever the GUI or the tests need it - so linking it into the test
# binary needs no new plumbing and no `if(TARGET ...)` guard, which is what
# keeps the Catch and [threads] floors below counting the suite that actually
# runs rather than a smaller conditional one. NSE_TEST_DATA_DIR and
# NSE_EXAMPLES_DIR are already compiled in below, and are what tests/app/
# reads.
target_link_libraries(nse_tests PRIVATE
  nse::engine nse_cli_io nse_app_core nse_warnings Catch2::Catch2WithMain
  Threads::Threads)

# The synthetic NSDB builder (nsdb_builder.hpp) lives beside the data tests, and
# the recorder helpers (track_state.hpp) beside the transport ones. The second
# is here since G5a: "one synthetic track" and "the same tracks" are single
# claims (that header says so at length), and the app's snapshot decimation is
# the fourth caller of them rather than a fourth spelling.
target_include_directories(nse_tests PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/engine/data
  ${CMAKE_CURRENT_SOURCE_DIR}/engine/transport)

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
  # A DIRECTORY A CASE MAY WRITE INTO (Phase 9 G5c A8). The results export
  # writes files, and until now nothing in tests/app/ needed anywhere to put
  # them: the two directories above are the repository's own and are read-only
  # by intent.
  #
  # NOT `std::filesystem::temp_directory_path()`, and that is a rule this
  # suite already learned the hard way one part back: /tmp is SHARED, so a name
  # under it is one any other process on the box can create underneath a
  # REQUIRE - G5a's first review pass moved a case off it for exactly that
  # reason. Under the BUILD tree instead, which is this build's own, is emptied
  # by a clean and is gitignored.
  #
  # The cases still make a subdirectory of their own per case and clear it,
  # because two cases sharing a directory is the same problem one scope in.
  NSE_TEST_WORK_DIR="${CMAKE_CURRENT_BINARY_DIR}/work"
)
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/work")

include(Catch)
# ADD_TAGS_AS_LABELS turns each case's Catch2 TAGS into ctest LABELS, which is
# what makes `ctest -L threads` a real selection rather than an empty one.
# Without it Catch2 3.9.1 sets no labels at all (its extras/CatchAddTests.cmake,
# the `if(add_tags)` block), and a ctest `-L` selector matching nothing exits 0 -
# so the TSan job that selects on [threads] (scripts/sanitiser/sanitise-linux.sh)
# would have run zero tests and reported success. The floor below is the other
# half of that guarantee.
catch_discover_tests(nse_tests ADD_TAGS_AS_LABELS)

# Standalone storage-cask convergence driver (Phase 8 N5). Built with the tests
# so it never bit-rots, but deliberately NOT registered with ctest: it is the
# compute-provisioned R < 10% acceptance run the plan defers out of CI (a single
# full-cask Watt history is heavy-tailed and ~50 ms, so convergence is minutes).
# Run it by hand: build/tests/nse_cask_convergence [kerma_n] [coupled_n] [seed].
# It reuses the exact V-N5c cask harness (cask_harness.hpp) - one definition.
add_executable(nse_cask_convergence
  standalone/cask_convergence.cpp
  engine/transport/thread_cpu_time.cpp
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

# ---------------------------------------------------------------------------
# EXECUTABLES DRIVEN AS PROCESSES (Phase 9 G1 review, P9 and P10).
#
# nse_cli's contract is its exit-code table, its stdout/stderr split and the
# byte-exactness of `print`; nse_app's is the argument handling that decides
# whether it terminates at all. None of it can be asserted from nse_tests,
# because neither main() is linked into it. Before this, both were pinned by
# nothing: the CI runners only ever ran nse_cli on the ONE input it accepts,
# and nse_app only with a well-formed --frames. Each case below is a separate
# ctest process, driven by process/run_process_case.cmake in its own emptied
# working directory.
#
# nse_cli is built in every configuration (it links nse::engine alone), so its
# cases run on the NSE_BUILD_APP=OFF leg too; the nse_app cases are registered
# only where nse_app exists, and are chosen so they need no display.
# ---------------------------------------------------------------------------
set(NSE_PROCESS_CASE_SCRIPT
    "${CMAKE_CURRENT_SOURCE_DIR}/process/run_process_case.cmake")

# nse_add_process_test(<name> [EXE <target>] ARGS <arg...> CODE <n>
#                      [CHECKS <KEY=value>...])
# EXE defaults to nse_cli. <KEY> is any of the EXPECT_*/STDOUT_TO/
# COMPARE_STDOUT_TO/FORBID_PATH options run_process_case.cmake documents;
# they are forwarded verbatim - and that script refuses a key it does not read,
# so a typo here is a red case rather than a check that quietly stopped being
# made.
function(nse_add_process_test name)
  # Counted so the inventory case below can assert that every one of them
  # reached ctest, and so a guard that quietly drops cases on one platform
  # trips the floor instead of shrinking the suite in silence.
  set_property(GLOBAL APPEND PROPERTY NSE_PROCESS_CASES "${name}")
  cmake_parse_arguments(C "" "CODE;EXE" "ARGS;CHECKS" ${ARGN})
  if(NOT C_EXE)
    set(C_EXE nse_cli)
  endif()
  set(forward "")
  foreach(pair IN LISTS C_CHECKS)
    list(APPEND forward "-D${pair}")
  endforeach()
  add_test(NAME "${name}"
    COMMAND "${CMAKE_COMMAND}"
      "-DNSE_EXE=$<TARGET_FILE:${C_EXE}>"
      "-DNSE_CASK=${CMAKE_SOURCE_DIR}/examples/cask.nse"
      "-DCASE_ARGS=${C_ARGS}"
      "-DEXPECT_CODE=${C_CODE}"
      "-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/process-cases/${name}"
      ${forward}
      -P "${NSE_PROCESS_CASE_SCRIPT}")
endfunction()

# --- the exit-code table, one case per documented status -------------------
nse_add_process_test("cli reports its version and exits ok"
  ARGS --version CODE 0 CHECKS "EXPECT_STDOUT_HAS=nse_cli " "EXPECT_STDERR_EMPTY=1")
nse_add_process_test("cli with no command is a usage error"
  ARGS CODE 2 CHECKS "EXPECT_STDERR_HAS=usage: nse_cli")
nse_add_process_test("cli help is not a usage error"
  ARGS --help CODE 0 CHECKS "EXPECT_STDERR_HAS=usage: nse_cli")
nse_add_process_test("cli refuses an unknown command"
  ARGS bogus CODE 2 CHECKS "EXPECT_STDERR_HAS=unknown command")
nse_add_process_test("cli refuses a command with no scenario file"
  ARGS run CODE 2 CHECKS "EXPECT_STDERR_HAS=needs a scenario file")
nse_add_process_test("cli validates the committed reference scenario"
  ARGS validate <CASK> CODE 0
  CHECKS "EXPECT_STDOUT_HAS=: valid" "EXPECT_STDERR_EMPTY=1")
nse_add_process_test("cli reports a missing scenario file as unreadable, not invalid"
  ARGS validate no-such-file.nse CODE 1
  CHECKS "EXPECT_STDERR_HAS=cannot open scenario file")
nse_add_process_test("cli reports a directory as unreadable, not invalid"
  ARGS validate . CODE 1 CHECKS "EXPECT_STDERR_HAS=is a directory")
nse_add_process_test("cli reports a semantically invalid scenario as invalid"
  ARGS run <CASK> --histories 0 --quiet CODE 3
  CHECKS "EXPECT_STDERR_HAS=histories must be at least 1")

# --- print: canonical form is a byte-exact fixed point ---------------------
# The check the CI runners make with `diff` and `fc /b`, run by ctest so a
# CRLF checkout of examples/cask.nse (Windows, core.autocrlf) fails here too.
nse_add_process_test("cli print re-emits the reference scenario byte for byte"
  ARGS print <CASK> CODE 0
  CHECKS "COMPARE_STDOUT_TO=${CMAKE_SOURCE_DIR}/examples/cask.nse"
         "EXPECT_STDERR_EMPTY=1")

# --- the stdout/stderr split, so `> out.txt` is clean ----------------------
nse_add_process_test("cli run under --quiet writes nothing to stderr"
  ARGS run <CASK> --histories 20 --quiet CODE 0
  CHECKS "EXPECT_STDERR_EMPTY=1" "EXPECT_STDOUT_NONEMPTY=1")

# --- the reduction's two knobs, on the command line (G2c C7) ---------------
# "cli refuses --threads until stage G2" USED TO BE HERE and is deliberately
# gone: G2b gave the engine the threads and C7 gave the flag to the tool, so the
# case asserting the refusal asserts something that is no longer true. Named
# here rather than silently deleted, the way every other removal in this file is
# - and the process-case floor below needs no change, because the cases
# replacing it outnumber it.
#
# --threads and --chunk are RUN-ONLY flags now, so `validate FILE --threads 4`
# is "unknown option" like every other run flag on a non-run command; while it
# was being refused it sat outside that gate and answered with a sentence about
# stage G2 instead.
nse_add_process_test("cli runs threaded with an explicit chunk"
  ARGS run <CASK> --histories 8 --chunk 2 --threads 4 --quiet CODE 0
  CHECKS "EXPECT_STDERR_EMPTY=1" "EXPECT_STDOUT_NONEMPTY=1")
nse_add_process_test("cli reports progress on stderr when not quiet"
  ARGS run <CASK> --histories 8 --chunk 2 --threads 2 CODE 0
  CHECKS "EXPECT_STDERR_HAS=progress : 8 / 8 histories"
         "EXPECT_STDOUT_NONEMPTY=1")
# The FINAL callback is the one that is pinned (G2-O7): a run this short is over
# well inside the CLI's 1 s throttle, so the line above is the only progress
# line either arm prints - and it carries the RunResult's own numbers, which is
# exactly what makes it assertable.
nse_add_process_test("cli refuses --chunk 0 as a usage error, not a failed run"
  ARGS run <CASK> --chunk 0 CODE 2
  CHECKS "EXPECT_STDERR_HAS=--chunk needs a positive integer, got '0'")
nse_add_process_test("cli names the token it refused for a bad chunk"
  ARGS run <CASK> --chunk 1k CODE 2
  CHECKS "EXPECT_STDERR_HAS=--chunk needs a positive integer, got '1k'")
nse_add_process_test("cli refuses a thread count past its stated bound"
  ARGS run <CASK> --threads 100000 CODE 2
  CHECKS "EXPECT_STDERR_HAS=--threads must be at most 1024")
nse_add_process_test("cli refuses a thread count too large for the engine's type"
  ARGS run <CASK> --threads 99999999999999999999 CODE 2
  CHECKS "EXPECT_STDERR_HAS=--threads needs a non-negative integer")
nse_add_process_test("cli refuses --threads on validate, which runs nothing"
  ARGS validate <CASK> --threads 4 CODE 2
  CHECKS "EXPECT_STDERR_HAS=unknown option '--threads'")

# --- flags are accepted-and-refused, never silently ignored (D-D) ----------
nse_add_process_test("cli refuses --data-dir for print, which reads no data"
  ARGS print <CASK> --data-dir . CODE 2
  CHECKS "EXPECT_STDERR_HAS=does not apply to 'print'")
nse_add_process_test("cli refuses a run-only flag on validate"
  ARGS validate <CASK> --quiet CODE 2
  CHECKS "EXPECT_STDERR_HAS=unknown option '--quiet'")
# An EMPTY flag value (`--csv ""`) reaches argv on every platform - see the
# bracket-literal invocation in run_process_case.cmake. These two used to route
# through `/bin/sh -c` and were registered UNIX-only for that reason alone,
# which left Windows unable to prove that `--csv ""` is refused rather than
# silently taken as the current directory.
nse_add_process_test("cli refuses an empty --csv instead of writing no csv"
  ARGS run <CASK> --histories 5 --csv <EMPTY> CODE 2
  CHECKS "EXPECT_STDERR_HAS=--csv needs a directory, got an empty value")
nse_add_process_test("cli refuses an empty --data-dir instead of using the default"
  ARGS run <CASK> --histories 5 --data-dir <EMPTY> CODE 2
  CHECKS "EXPECT_STDERR_HAS=--data-dir needs a path, got an empty value")
nse_add_process_test("cli refuses a flag where a flag value belongs"
  ARGS run <CASK> --histories 5 --csv --quiet CODE 2
  CHECKS "EXPECT_STDERR_HAS=--csv needs a directory, got '--quiet'"
         "FORBID_PATH=--quiet")
nse_add_process_test("cli names the token it refused for a bad integer"
  ARGS run <CASK> --seed 0x10 CODE 2
  CHECKS "EXPECT_STDERR_HAS=--seed needs a non-negative integer, got '0x10'")
nse_add_process_test("cli refuses a negative history count"
  ARGS run <CASK> --histories -5 CODE 2
  CHECKS "EXPECT_STDERR_HAS=--histories needs a non-negative integer")

# --- --mesh-slice: accepted, and refused for every shape that is not AXIS:INDEX
# The flag conventions above, applied to a value with STRUCTURE - which is the
# one thing this tool had not had to parse before, and where a lenient reading
# would silently give a user a different plane from the one they asked for.
# Every refusal is exit 2, including the two that can only be decided after the
# scenario is read: nothing about the scenario is invalid, the flag is.
nse_add_process_test("cli writes the mesh slice the committed scenario asks for"
  ARGS run <CASK> --histories 8 --quiet --csv csv --mesh-slice z:0 CODE 0
  CHECKS "EXPECT_STDERR_EMPTY=1" "EXPECT_STDOUT_NONEMPTY=1")
nse_add_process_test("cli refuses --mesh-slice with no value"
  ARGS run <CASK> --histories 5 --csv csv --mesh-slice CODE 2
  CHECKS "EXPECT_STDERR_HAS=--mesh-slice needs AXIS:INDEX")
nse_add_process_test("cli refuses an empty --mesh-slice value"
  ARGS run <CASK> --histories 5 --csv csv --mesh-slice <EMPTY> CODE 2
  CHECKS "EXPECT_STDERR_HAS=--mesh-slice needs AXIS:INDEX, e.g. z:4, got an empty value")
nse_add_process_test("cli refuses a flag where a --mesh-slice value belongs"
  ARGS run <CASK> --histories 5 --csv csv --mesh-slice --quiet CODE 2
  CHECKS "EXPECT_STDERR_HAS=--mesh-slice needs AXIS:INDEX, e.g. z:4, got '--quiet'")
nse_add_process_test("cli refuses a --mesh-slice with no colon"
  ARGS run <CASK> --histories 5 --csv csv --mesh-slice z4 CODE 2
  CHECKS "EXPECT_STDERR_HAS=an axis of x, y or z followed by ':'")
nse_add_process_test("cli refuses an unknown --mesh-slice axis"
  ARGS run <CASK> --histories 5 --csv csv --mesh-slice w:1 CODE 2
  CHECKS "EXPECT_STDERR_HAS=got 'w:1'")
nse_add_process_test("cli refuses a non-integer --mesh-slice index"
  ARGS run <CASK> --histories 5 --csv csv --mesh-slice z:x CODE 2
  CHECKS "EXPECT_STDERR_HAS=a 0-based voxel index after the ':', got 'z:x'")
# A flag that parsed and then did nothing is the defect the value() helper was
# written for, so --mesh-slice without --csv is refused rather than ignored.
nse_add_process_test("cli refuses --mesh-slice without --csv, which has no file"
  ARGS run <CASK> --histories 5 --mesh-slice z:0 CODE 2
  CHECKS "EXPECT_STDERR_HAS=--mesh-slice selects which plane")
# Refused AFTER the scenario is read, because the bound is the mesh's own - and
# still before the run, so nobody pays for the transport to be told they typed
# a plane that does not exist.
nse_add_process_test("cli refuses a --mesh-slice index past the mesh"
  ARGS run <CASK> --histories 5 --csv csv --mesh-slice z:40 CODE 2
  CHECKS "EXPECT_STDERR_HAS=is past this mesh")

# The last refusal needs a scenario whose mesh is OFF, and the committed one's
# is on. DERIVED from it at configure time rather than committed beside it: a
# second .nse fixture would be a second file to keep canonical, and the drift
# between an in-code copy of this scenario and the file itself is a defect this
# suite already has a case for. The substitution is ASSERTED, because a
# `string(REPLACE)` that matched nothing would leave the case running against a
# MESHED scenario - it would fail rather than pass quietly, but it would fail
# saying the wrong thing.
set(NSE_CASK_NO_MESH "${CMAKE_CURRENT_BINARY_DIR}/fixtures/cask_no_mesh.nse")
file(READ "${CMAKE_SOURCE_DIR}/examples/cask.nse" nse_cask_text)
string(REPLACE "[tally.mesh]\nenabled = true" "[tally.mesh]\nenabled = false"
       nse_cask_no_mesh_text "${nse_cask_text}")
if(nse_cask_no_mesh_text STREQUAL nse_cask_text)
  message(FATAL_ERROR
    "examples/cask.nse no longer contains '[tally.mesh]' followed by "
    "'enabled = true', so the mesh-off fixture is a copy of it and the case "
    "below would assert the wrong refusal. Update the substitution here.")
endif()
file(WRITE "${NSE_CASK_NO_MESH}" "${nse_cask_no_mesh_text}")
nse_add_process_test("cli refuses --mesh-slice when the scenario has no mesh"
  ARGS run ${NSE_CASK_NO_MESH} --histories 5 --csv csv --mesh-slice z:0 CODE 2
  CHECKS "EXPECT_STDERR_HAS=has no mesh tally")
# ... and the same scenario STILL writes mesh_slice.csv, with its header and no
# rows (G3c-D7). A --csv directory whose file list depends on the scenario is a
# shape every consumer downstream has to special-case, so "off" changes the
# file's contents and never its existence.
#
# AND SINCE G4e T12 IT SAYS SO ABOUT THE FILE. This case is where the harness's
# blindness to files showed: its NAME claimed a header and no rows, and what it
# asserted was exit 0, an empty stderr and a non-empty stdout - the run
# FINISHED, which is a different sentence. It is fixed here rather than left as
# the precedent the tracks cases below would copy. EXPECT_PATH earns its place
# in the same breath: this scenario has neither a mesh nor tracks, so it is the
# one run in the suite that proves "always" for both files at once.
nse_add_process_test("cli writes a header-only mesh slice when there is no mesh"
  ARGS run ${NSE_CASK_NO_MESH} --histories 5 --quiet --csv csv CODE 0
  CHECKS "EXPECT_STDERR_EMPTY=1" "EXPECT_STDOUT_NONEMPTY=1"
         "EXPECT_PATH=csv/tracks.csv"
         "EXPECT_FILE=csv/mesh_slice.csv"
         "EXPECT_FILE_HAS=^i,j,axis,slice_index,x_cm,y_cm,z_cm,value,rel_error"
         "EXPECT_FILE_LINES=1")

# --- tracks.csv: written ALWAYS under --csv, in both arms (G4-D13) ----------
# The committed cask carries `[tracks]` DISABLED (it gained the section with the
# writer at G4d T10), so it is the off arm as it stands and the on arm is
# DERIVED from it at configure time - the same asserted `string(REPLACE)` the
# mesh-off fixture above uses, and for the same reason: a second committed .nse
# would be a second file to keep canonical. Both arms are wanted because the
# file exists either way and only its CONTENTS depend on the switch, which is
# the whole of what G4-D13 promises a consumer.
set(NSE_CASK_TRACKS "${CMAKE_CURRENT_BINARY_DIR}/fixtures/cask_tracks.nse")
string(REPLACE "[tracks]\nenabled = false" "[tracks]\nenabled = true"
       nse_cask_tracks_text "${nse_cask_text}")
if(nse_cask_tracks_text STREQUAL nse_cask_text)
  message(FATAL_ERROR
    "examples/cask.nse no longer contains '[tracks]' followed by "
    "'enabled = false', so the tracks-on fixture is a copy of it and the case "
    "below would assert a recording run against a scenario that records "
    "nothing. Update the substitution here.")
endif()
file(WRITE "${NSE_CASK_TRACKS}" "${nse_cask_tracks_text}")

# THE OFF ARM, and it is the gate's own sentence: header, and no rows. The
# header is pinned in full here as well as by the golden-string case in
# test_report.cpp, because this is the only place the bytes are read back out
# of a FILE a process wrote rather than out of a stringstream.
nse_add_process_test("cli writes a header-only tracks csv when recording is off"
  ARGS run <CASK> --histories 8 --quiet --csv csv CODE 0
  CHECKS "EXPECT_STDERR_EMPTY=1" "EXPECT_STDOUT_NONEMPTY=1"
         "EXPECT_FILE=csv/tracks.csv"
         "EXPECT_FILE_HAS=^track,history,species,end_reason,truncated,start_weight,vertex,x_cm,y_cm,z_cm,energy_MeV"
         "EXPECT_FILE_LINES=1")
# THE ON ARM. The row count is NOT pinned - it is a function of the physics and
# of the caps, and a golden number here would be a process case asserting a
# transport result. What is pinned is that rows exist and that they are TRACK
# rows: `neutron` is the cask's source species and appears nowhere in the
# header, so this regex cannot be satisfied by a header-only file.
nse_add_process_test("cli exports the tracks a recording scenario asks for"
  ARGS run ${NSE_CASK_TRACKS} --histories 8 --quiet --csv csv CODE 0
  CHECKS "EXPECT_STDERR_EMPTY=1" "EXPECT_STDOUT_NONEMPTY=1"
         "EXPECT_FILE=csv/tracks.csv" "EXPECT_FILE_HAS=,neutron,")

# --- a failed write to stdout is an I/O failure, not success ---------------
# /dev/full accepts the open and fails every write - the only way to reach that
# path from a test. It is a LINUX device, not a POSIX one, so the guard is the
# device and not `if(UNIX)`: macOS has no /dev/full, and its /dev is a devfs
# that will not let one be created either, so under `if(UNIX)` these two did
# not skip on a Mac - they FAILED. execute_process cannot open the OUTPUT_FILE,
# nse_cli never runs at all, and RESULT_VARIABLE comes back as "No such file or
# directory" where an exit code was expected. Where the device is absent the
# stdout-write-failure path is simply uncovered (docs/edge_cases.txt).
if(EXISTS "/dev/full")
  nse_add_process_test("cli print reports a stdout it could not write"
    ARGS print <CASK> CODE 1
    CHECKS "STDOUT_TO=/dev/full"
           "EXPECT_STDERR_HAS=cannot write to standard output")
  nse_add_process_test("cli run reports a stdout it could not write"
    ARGS run <CASK> --histories 5 --quiet CODE 1
    CHECKS "STDOUT_TO=/dev/full"
           "EXPECT_STDERR_HAS=cannot write to standard output")
endif()

# --- nse_app: the argument handling that decides whether it terminates ------
# Only where nse_app is built, and only cases that refuse BEFORE the window is
# opened, so they need no display and run on any machine. --frames is the
# headless smoke hook, so a value it accepts wrongly is a job that never ends.
#
# --autorun (Phase 9 G5b A6) gets the same treatment for the same reason one
# remove: it is a HISTORY count, and nse_app does not link nse_cli_io, so the
# CLI's parse_u64 is not reachable and the flag needs a reader of its own. A
# reader of its own is a reader with its own refusals, and an unrefused
# `--autorun 99999999999999999999` is 1.8e19 histories the frame budget would
# then have to end - which is the smoke job resting on the ONE bound this
# binary has. The fourth case is not one --frames has: strtoull WRAPS a leading
# minus, so "-1" would arrive as ULLONG_MAX where strtol simply returns a
# negative the --frames guard already rejects.
if(TARGET nse_app)
  # Exercise the real panel adapter without initialising GLFW or OpenGL.
  # Kept separate from nse_tests so the app-OFF suite remains GUI-free.
  add_executable(nse_viewport_checks
    app/viewport_panel_checks.cpp
    ${CMAKE_SOURCE_DIR}/app/src/ui/viewport_panel.cpp)
  target_include_directories(nse_viewport_checks PRIVATE
    ${CMAKE_SOURCE_DIR}/app/src)
  target_link_libraries(nse_viewport_checks PRIVATE
    nse_app_core nse::imgui nse_warnings)
  nse_add_process_test("viewport adapter retains focus loss until focus returns"
    EXE nse_viewport_checks ARGS focus CODE 0
    CHECKS "EXPECT_STDOUT_HAS=focus passed")
  nse_add_process_test("viewport adapter clips deferred errors to the image"
    EXE nse_viewport_checks ARGS clipping CODE 0
    CHECKS "EXPECT_STDOUT_HAS=clipping passed")
  # Phase 9 G6f-D6: a press that ended on the image without motion is a CLICK,
  # and three gestures that look like one are not. Driven through the real
  # panel, because the question is whether ImGui's hover/activity/mouse state
  # reaches `ViewportState` as one - which a hand-built `ViewportInput` cannot
  # ask.
  nse_add_process_test("viewport adapter tells a click from the end of a drag"
    EXE nse_viewport_checks ARGS click CODE 0
    CHECKS "EXPECT_STDOUT_HAS=click passed")

  nse_add_process_test("app refuses a frame count too large for a long"
    EXE nse_app ARGS --frames 99999999999999999999 CODE 2
    CHECKS "EXPECT_STDERR_HAS=usage: ")
  nse_add_process_test("app refuses an empty frame count"
    EXE nse_app ARGS --frames <EMPTY> CODE 2
    CHECKS "EXPECT_STDERR_HAS=usage: ")
  nse_add_process_test("app refuses a frame count that is not a number"
    EXE nse_app ARGS --frames 12abc CODE 2
    CHECKS "EXPECT_STDERR_HAS=usage: ")
  nse_add_process_test("app refuses an autorun history count too large for the type"
    EXE nse_app ARGS --autorun 99999999999999999999999 CODE 2
    CHECKS "EXPECT_STDERR_HAS=usage: ")
  nse_add_process_test("app refuses an empty autorun history count"
    EXE nse_app ARGS --autorun <EMPTY> CODE 2
    CHECKS "EXPECT_STDERR_HAS=usage: ")
  nse_add_process_test("app refuses an autorun history count that is not a number"
    EXE nse_app ARGS --autorun 12abc CODE 2
    CHECKS "EXPECT_STDERR_HAS=usage: ")
  nse_add_process_test("app refuses a negative autorun history count"
    EXE nse_app ARGS --autorun -1 CODE 2
    CHECKS "EXPECT_STDERR_HAS=usage: ")
  # And the fifth, which is not a parse failure at all: `--autorun 0` reads
  # cleanly and would start NO RUN and say nothing, which is the
  # accepted-and-silently-ignored shape this tool refuses everywhere else in its
  # flag handling. validate() rules a run of no histories out in any case.
  nse_add_process_test("app refuses an autorun history count of zero"
    EXE nse_app ARGS --autorun 0 CODE 2
    CHECKS "EXPECT_STDERR_HAS=usage: ")
endif()

# ---------------------------------------------------------------------------
# THE SUITE DID NOT SILENTLY SHRINK (the anti-vanishing-test check).
#
# Both of the macOS failures that prompted this were checks that reported
# success where they had never run - one skipped itself on any host without a
# named locale, the other was registered `if(UNIX)` for a device only Linux
# has. ctest says "100% tests passed" just as loudly over a suite that lost
# five cases, so the count itself has to be asserted.
# ---------------------------------------------------------------------------

# A FLOOR, not an expected value: adding cases must never need a bump here,
# losing them must. The number is the leanest supported configuration -
# NSE_BUILD_APP=OFF (no nse_app cases) on a host with no /dev/full, i.e. a
# Windows or macOS engine-headless build. Lower it only alongside a deliberate
# removal, and say which case went in the commit message.
#
# THOSE TWO SENTENCES PULL APART IF ADDING NEVER RAISES IT, and G2c is where
# they did. "Adding needs no bump" is about the check never falsely firing; the
# number's MEANING is the second sentence, and after C7 removed one case and
# added seven the lean count was 25 against a floor of 19 - six cases of slack,
# in the guard whose entire job is to notice a platform dropping cases. The
# six that could have gone unnoticed were C7's own. So: adding still cannot
# BREAK this, but a change that moves the lean count should carry it, and the
# G2c review moved it. Every one of these is registered unconditionally -
# outside the two guards below, which hold twelve cases between them (two under
# `if(EXISTS "/dev/full")` and ten under `if(TARGET nse_app)`, five of them
# G5b's `--autorun` refusals) - so no platform can be short of the floor.
#
# G3c ADDED ELEVEN, all unconditional: the --mesh-slice flag's one accepted
# form and its nine refusals, plus the header-only slice a scenario with no
# mesh still writes. So the lean count went 25 -> 36 and the floor moves with
# it, which is the rule the paragraph above states: adding never BREAKS this,
# but a change that moves the lean count carries it, or the slack it leaves is
# exactly the room a platform needs to drop cases unnoticed.
#
# G4e ADDED TWO, both unconditional: tracks.csv's off arm and its on arm. There
# was NO SLACK left to absorb them - the lean count was 36 against a floor of 36
# - so the floor moves by exactly what was added, which is the rule above with
# nothing to decide. Lean count 38, floor 38.
#
# COUNTED RATHER THAN SAID, and the count is kept HERE, once, at the bottom of
# the ladder rather than restated in each stage's paragraph: this host - Linux,
# /dev/full present, NSE_BUILD_APP=OFF - registers 40, being the 38
# unconditional cases plus the two under `if(EXISTS "/dev/full")`, and a floor
# of 41 fails the configure naming the shortfall. The demonstration used to sit
# in G3c's paragraph above quoting 38, which is what the number WAS before G4e
# added two: a per-stage restatement of a running total goes stale on the next
# stage that moves it, which is the drift this file's own G4e entry is about
# one seam over.
# G5a ADDS NO PROCESS CASE AT ALL, and saying so is what stops a well-meant
# bump. The part adds Catch cases (tests/app/) and one SCRIPT case (the no-GUI
# scan), and the inventory case counts script cases through NSE_SCRIPT_CASES on
# its own - there is no floor here for them to move. The process-case floor
# moves again when `--autorun`'s refusals land at A6, and even then only if
# they are unconditional, which they will not be: a flag of the GUI binary sits
# under `if(TARGET nse_app)` exactly as `--frames`' three do, and this number is
# stated for the configuration where those do not exist.
# G5b A6 LANDED FIVE, NOT THE FOUR THE PARAGRAPH ABOVE EXPECTED, AND THE FLOOR
# STILL DID NOT MOVE - which is the half that mattered and is why the miscount
# survived the part. `--autorun` refuses `--frames`' three, plus a leading minus
# (strtoull WRAPS one, where strtol returns a negative the --frames guard
# already rejects), plus a zero that is not a parse failure at all. Every one of
# them is a flag of `nse_app`, so all five sit under `if(TARGET nse_app)` where
# the lean configuration never registers them: bumping this to 43 "to cover"
# them would put the floor above what NSE_BUILD_APP=OFF registers and fail the
# configure on the very job the number is written for. The guard under
# `if(TARGET nse_app)` held eight cases rather than three after G5b. G6b's
# review adds two headless ImGui adapter process cases, taking it to ten;
# neither changes this app-OFF floor or the unconditional Catch floor.
# G5f A14 ADDS NO PROCESS CASE EITHER, and the reason is stated so the absence
# is not read as an oversight: the part's one behaviour of `nse_app` is the
# coverage ASSERTION - exit 1 naming every panel that never drew in the docked
# layout - and asserting it needs a window, a GL context and the panels drawn,
# which every case in this block is chosen NOT to need ("cases that refuse
# BEFORE the window is opened"). It is pinned where a window exists: the
# app-smoke job's two arms, whose exit code IS the assertion (G5f-D1), and the
# two probes A14 drove and recorded (a panel skipped in the focus cycle, and
# `--frames 1`). The floor does not move.
# G6f ADDS ONE, AND IT IS A GUARDED ONE: the click adapter (F-D6), driven
# through the real `ViewportPanel` in `nse_viewport_checks` because the question
# is whether ImGui's hover, activity and mouse state reach `ViewportState` as a
# press that ended on the image without motion - which a hand-built
# `ViewportInput` cannot ask. It is a case of an app-ONLY executable, so it
# moves the guarded addition below from 10 to 11 and leaves this app-OFF number
# where it is.
set(NSE_PROCESS_CASE_FLOOR 38)
# App builds must retain their eight argument checks and all THREE panel
# checks - G6f's click adapter is the third (F-D6), and it moves this guarded
# number and not the app-OFF floor above it.
if(TARGET nse_app)
  math(EXPR NSE_PROCESS_CASE_FLOOR "${NSE_PROCESS_CASE_FLOOR} + 11")
endif()
# THE CATCH FLOOR IS RECOMPUTED HERE RATHER THAN NUDGED (Phase 9 G5-O7), and
# what it cost to leave it alone is the reason: 450 was set when it was the lean
# count, and by G5a the binary registered 626 - 176 cases of slack in the guard
# whose entire job is to notice a platform, or a stage, silently dropping them.
# Every Catch case in this project is unconditional (nse_tests is the same
# binary wherever tests are built, and since G5-D1 tests/app/ is inside it
# too),
# so the lean count IS the count: 626 on this host after A1, counted with
# `nse_tests --list-tests` rather than estimated from a diff. A2's snapshot
# cases took it to 634, A3's publisher cases to 639, and G5a's review passes to
# 640 (the track budget's own case) and 641 (the mode-B mesh slice's). G5b's A4
# adds the run controller's ten - the rate/ETA arithmetic and its degenerate
# inputs, the duration format, and G5-D4's injected failures one at a time -
# for 651, and G5b's review pass three more - a parameter box that read a minus
# sign (refused), the seed (deliberately NOT refused) and the shape the Geometry
# panel lists - for 654. G5c's A8 ENGINE half adds one - the `--csv` file set
# and its dispatch, now one definition in `nse::sim::report` that the CLI and
# the app both read (G5c-D5) - for 655, and A7's results view-model ten (the
# identity against the engine's writers field by field, the dose tables a row
# names, and one per degenerate arm: no run yet, a run of no histories, a
# switched-off tally, a cell past the last, an infinite relative error, a
# failed run's fragment, the staircase over the bin edges, and the
# frame/labels pairing) for 665, one more for the value formatter's
# non-finite rule, and A8's APP half seven (the export's byte identity per file,
# the slice it takes, an out-of-range plane, nothing to export, a directory
# that cannot be made, the button's query being the refusal's own function, and
# the refusal while a run is in flight) for 673. G5d's A9 adds thirteen - the
# numeric reader's four refusals and its round trip, the working scenario and
# its dirty flag, live validation and its two message lists, a run taking the
# scenario by value, and the four `[threads]` cases below - for 686. A10 adds
# twelve: five for the footprint (the spec-vs-compiled equality in BOTH mesh
# modes, totality over a spec nothing validated, the two overflow guards, the
# pool multiple and the track half that does not wrap, and a scenario with
# neither mesh nor recorder) and seven for the budget (the refusal and what it
# names, the track caps, an unrepresentable mesh, the byte rendering, the
# controller's fence being the panel's own query, the ceiling as a value, and
# the environment variable's refusals) - for 698. A11 adds four: a shell added
# is one that validates, moving a layer moves what it is MADE OF rather than
# the nesting, D13's preset field by field, and the app's default mesh plane
# being the CLI's middle one - for 702. G5d's SECOND review pass adds one, and
# only one: choosing a slice AXIS is not choosing a plane, which takes a mesh
# that is NOT a cube to see at all (on the committed 8x8x8 every axis has the
# same middle plane) - for 703. The pass's other two fixes are arms on cases
# that already existed. G5d's THIRD review pass adds one, and only one: turning
# a finished mesh a different way up still writes a PLANE, which is the same
# defect one seam further on - the second pass resolved the default at
# `start()` alone, so an axis chosen after a run had ended left an index the new
# axis does not have and the export wrote a header with no rows. It is an
# EXPORT case because the CSV is where a user meets it; the controller's own
# case grew an arm rather than a case. For 704.
#
# G5e ADDS FIFTEEN. Fourteen are the file model's (tests/app/test_file_model.
# cpp) and one is the edit model's. THE VERIFIED SAVE IS SIX OF THEM, which is
# the part's whole reason for existing: the round trip through the real
# filesystem, the open that inverts it, the ONE scenario a G5d box can type that
# would not survive (a name with an edge space, refused with the target file
# untouched), the difference message naming a field where it can, the two
# unwritable scenarios that throw rather than coming back changed, and the
# reader's four failure modes with the LINE NUMBER on the one that has one. NEW
# IS TWO - that it validates, compiles and round-trips, and that it is untitled
# and clean. THE DISCARD IS TWO - that an Open leaves `can_export()` false, and
# the `[threads]` one below. THE RECENT LIST IS FOUR - the cap, the
# de-duplication and the prune; the entry that is not one line; the unreadable
# file that is an empty list rather than an error; and the headless model that
# is handed no path and writes nothing. The edit model's one is the box
# generation (G5e-D3): a refused "12abc" cannot outlive the scenario it was
# typed against, and an ordinary edit does not clear it. For 719.
#
# AND G5e's REVIEW PASS ADDS ONE: that a path is NAMED in a message without an
# exception (`path_text`). `path::string()` converts to the host's narrow
# encoding and throws on Windows for a path a user can genuinely reach a file
# with, and the part shipped it composing the save's SUCCESS message - after the
# file was on disk and inside the fence, so a throw there turned a completed
# save into `ok == false` and left the model dirty - and drawing it, unfenced,
# in the Files panel and the close guard. One function answers all three now,
# and the case pins that it is total and that the save's messages go through it.
# For 720.
#
# AND G5e's SECOND REVIEW PASS ADDS ONE: that the PLANE a user picked goes with
# the scenario it was picked out of. `discard_run()` dropped the result, the
# picture and the compiled setup and left `mesh_index_chosen_` standing, so an
# Open carried a plane index into a mesh the new file does not have - which the
# Results panel draws nothing of and `write_mesh_slice_csv` answers with a
# header and no rows, the same silence G5d's third review pass closed for an
# axis change. The case runs a 32-plane mesh, picks plane 12, opens a 4-plane
# one and requires the next run's slice to be available at the middle plane -
# all four of those checks fail over the implementation as it shipped.
# For 721. It moves again at the stage's close, recomputed the same way.
#
# G5f ADDS FOUR, AND TWO THAT DO NOT COUNT. The four are the frame-time
# accumulator's (tests/app/test_frame_stats.cpp: nothing recorded, one frame,
# fewer frames than the window, more than the window with the window forgetting
# and then wrapping part way) - the arithmetic behind the one line the scripted
# pass prints about its own speed (G5f-D2). The two that do not count are the
# hidden measurement cases in tests/app/test_measurements.cpp, tagged `[.]`:
# CHECKED, not assumed, on the pinned Catch2 3.9.1 - with the file compiled in,
# a bare `--list-tests` names no `measure:` case and counts 725, `ctest -N`
# registers 725 plus the non-Catch cases and names no `measure:` case either,
# and only `nse_tests "[measure]" --list-tests` reports the two - so they are
# out of this floor, out of the inventory case and out of every job, which is
# what "run by name and never by the suite" has to mean. For 725, counted with
# `--list-tests` on this host.
# G6a adds seven scene cases, four exercising controller worker lifetimes.
# G6b adds thirteen headless camera and viewport contract cases.
# G6c ADDS ELEVEN, and they are the two halves of the part. FIVE are the
# snapshot's (tests/app/test_run_snapshot.cpp): the sampler's rule as a pure
# function over the shapes a plane really takes, a capped slice whose every
# shown value is an actual voxel's with the read bound asserted, the selected
# voxel in mode A including one the sampler omitted and two out-of-range
# selections, the mode-B spectrum with its per-bin errors and its
# worst-contributing diagnostic, and the identity against
# `write_mesh_slice_csv`'s own rows on all three axes. FOUR are the
# controller's: the finished-run refresh and what it must not move, the four
# states nothing refreshes from, a cancelled run answering its controls, and
# the `[threads]` one below. ONE is the publisher's `[threads]` case, and ONE
# is the export's - that a display budget never reaches the CSV. For 759,
# counted with `--list-tests` on this host.
# THE G6c REVIEW ADDS ONE MORE, for the half of C-D2 that shipped without a
# case: the committed cask records no tracks, so every controller case ran with
# a null recorder and the finished-run TRACK refresh was never entered. 760,
# recounted with `--list-tests`.
# G6d ADDS ELEVEN, all in tests/app/test_track_view.cpp and none of them
# threaded (see the [threads] floor below, which deliberately does not move).
# TEN ARE THE CORE HALF, driven with no window and no run: the segment's energy
# being its END vertex's with the first-vertex reading asserted as the control;
# no segment spanning two tracks, over all four species, a one-vertex track,
# duplicate positions and budgets of 0, one, a prefix and more than the set; an
# unrepresentable vertex clearing the WHOLE buffer after a representable prefix;
# the species table and the intensity rule as one definition, with the ramp's
# endpoints, both clamps and seven degenerate ranges; the display cost being the
# builder's own arithmetic; which payload a frame may draw; the upload key
# moving only when the picture does; the fade clock with its pause, its reset
# and its wrap; the derived panel state over every picture a run can have,
# including the collected-but-cancelled payload `complete` reads false on; and
# the framing union being a PER-RUN CONSTANT, driven through the real
# `ViewportState` so a payload arriving, growing and being re-taken is shown to
# leave the pose and the fit alone. THE ELEVENTH IS THE REAL RECORDED RUN,
# driven through the controller, whose built picture's positions and order are
# the recorder's own and whose metadata matches `write_tracks_csv`'s rows.
# 771, counted with `--list-tests` on this host.
#
# AND THE TWO MEASUREMENT CASES THE PART ADDS DO NOT COUNT, for the reason
# G5f's did not: `test_measurements.cpp`'s new case carries `[.]`, so a bare
# `--list-tests` names no `measure:` case and reports 771 - checked here, not
# assumed.
# THE G6d REVIEW ADDS ONE MORE, in the same file and also unthreaded: a
# CANCELLED recording run kept its picture labelled cancelled when a control
# moved. `TracksSnapshot::complete` says whether the RECORDER reached its
# freeze, and the finished-run refresh was stamping it true on every re-copy -
# so the budget slider, a plane or a voxel turned "the run ended before the
# recorded set was complete" into "the recorded set is complete". 772,
# recounted with `--list-tests`.
# G6e ADDS EIGHTEEN, nine in each of its two new files and none of them
# threaded (the [threads] floor below deliberately does not move; nothing added
# is threaded). NINE ARE THE PLANE'S (tests/app/test_mesh_plane.cpp): the
# promoted mapping and its extent half as ONE sentence on all three axes; which
# WORLD axis a row and a column run along, asserted by moving an index and
# watching which coordinate moves rather than by restating the table; a voxel
# centre equal BIT FOR BIT to `MeshGrid::voxel_centre` over every plane of a
# TRANSLATED, NON-CUBIC mesh, with the twice-stored counts pinned equal; the
# rectangle against the box, with a plane out of range and a scenario with no
# mesh answered; the cell grid being exactly one cell per voxel unsampled and
# the midpoint blocks sampled, with `nearest_shown`'s ties; a picture refused
# when the slice describes another plane; a ray picking every voxel of every
# axis, with the box corners and all four misses; a click on a voxel the
# SAMPLER SKIPPED still selecting that voxel (the part's own gate); and the
# round trip project -> viewport_ray -> voxel through the real Camera, which
# fails if the FBO's flip is applied a second time (checked by applying one).
# NINE ARE THE HEATMAP'S (tests/app/test_heatmap_view.cpp): the colour table's
# exact endpoints, strictly rising luminance and the falling channel that makes
# G6-D7's definition the right one, plus the measured distance of the two
# off-ramp colours; the scale rule over linear, log, both clamps, a constant
# plane, an all-zero plane on each scale, non-finite entries, an unmeasured run
# and four refused manual ranges; the legend's ticks being the range's own two
# numbers exactly; the five emptinesses as five pictures; the legend naming what
# the engine names with no unit invented; the drawn stream being the slice's own
# values placed by the same rule the ticks invert; the selected voxel exact
# against the tally with mode A's diagnostic named; a SAMPLED picture drawing a
# neighbour while the selection stays exact; and mode B's per-bin spectrum
# through the shared builder. 790, counted with `--list-tests` on this host.
# THE G6e REVIEW ADDS ONE, in the heatmap's file, and it is the frame that is
# BEHIND THE CONTROLS: the view named the requested plane over the previous
# plane's numbers, so a picture that had just been refused a rectangle to sit in
# still reported itself `shown`. It now names the plane the numbers are of and
# carries the requested one beside it. 791, recounted with `--list-tests`.
# G6f ADDS NINE. Eight are the picture's own (tests/app/test_heatmap_buffer
# .cpp): every cell's six vertices against `mesh_plane_point` of the cell grid's
# spans, unsampled AND sampled, which is the same placement the picking ray is
# answered with; one unrepresentable corner clearing the whole buffer with a
# representable PREFIX to discard, and the prefix asserted representable so the
# clearing is a choice rather than an accident of the input; the three sample
# kinds reaching their own attribute, with neither off-ramp kind carrying a
# position on the ramp; the two upload keys moving on exactly what they are
# meant to move on and on nothing else, which is what makes "a scale change
# re-reads no engine object" a counted fact; the draw-time fence's three clauses
# and the EMPTY buffer that clears a suppressed picture; the display cost
# against the buffers it describes; and the LAYOUT rule (F-D8), which decides
# whether a panel is reachable at all - the question that has now gone wrong
# twice. THE NINTH is the committed mode-B identity G6e handed to the panel that
# shows it (tests/app/test_heatmap_view.cpp): a mode-B run's drawn values and
# selected voxel compared with `sim::write_mesh_slice_csv`'s own rows on all
# three axes, so the fold is pinned against the ENGINE's writer rather than
# against a review's probes. Two of the nine are generated over three axes or
# two grids, which Catch counts as one case each. 800, counted with
# `--list-tests` on this host.
# THE G6f REVIEW ADDS ONE, in the picture's own file, and it is the click that
# could be RECORDED in the wrong plane: a pick is answered against the plane on
# screen and recorded against the plane the request names, so the two must index
# the same grid axes. The frame's axis lags the requested one until the next
# publisher callback - tens of seconds on the committed cask - so a click in
# that window recorded a voxel the user never pointed at. The same case also
# covers the hidden slice not being pickable; the ini's version write-back joins
# the existing layout case rather than adding one, because it is the same rule's
# other half. 801, recounted with `--list-tests` on this host.
# THE REVIEW OF THAT REVIEW ADDS NONE, deliberately: its two defects - a pick
# answered against a plane that had never been drawn, and a picture with no
# cells still being clickable - are the same question that case already asks, so
# it grew clauses rather than gaining a sibling. Still 801, recounted.
# G6g ADDS NONE, and the reason is the part: its one piece of C++ is two READERS
# on `SceneView` - the vertex counts `render()` draws from - and `SceneView`
# owns a GL context, which nothing in this binary may create. They are asserted
# where a window exists, by the app-smoke arm that requires both to be non-zero
# after a real run (G6g-D3). What G6g does add is one SCRIPT case, the new arm's
# own rules, which is counted through NSE_SCRIPT_CASES and moves no floor here.
# Still 801, recounted with `--list-tests` on this host.
# GUI Overhaul Part 1 adds 7 unconditional [threads] cases (3 in
# test_reduction.cpp, 4 in test_async_run.cpp) for 808.
# GUI Overhaul Part 2 adds 12 unconditional cases (3 in test_data_loader.cpp,
# 3 in test_edit_model.cpp, 1 in test_results_export.cpp, 5 in
# test_run_controller.cpp) for 820.
# GUI Overhaul Part 3 adds 7 unconditional cases in test_settings.cpp for 827.
# GUI Overhaul Part 5 adds 2 unconditional cases (1 in test_heatmap_buffer.cpp,
# 1 in test_file_model.cpp) for 829.
# GUI Overhaul Part 6 adds 3 unconditional cases (2 in test_results_view.cpp,
# 1 in test_attenuation_cache.cpp) for 832.
# GUI Stop immediate abort fix adds 1 case in test_run_controller.cpp for 833.
# GUI UX Polish Part 1 adds 9 cases (5 in test_edit_model.cpp, 1 in
# test_heatmap_buffer.cpp, 3 in test_viewport_guides.cpp) for 842.
# GUI UX Polish Part 3 adds 4 cases (2 in test_run_controller.cpp, 1 in
# test_file_model.cpp, 1 in test_results_view.cpp) for 846.
# GUI UX Polish Part 4 adds 2 cases in test_camera.cpp for 848.
set(NSE_CATCH_CASE_FLOOR 848)

# AND A FLOOR ON THE ONE TAG SOMETHING ELSE SELECTS ON. The sanitiser leg's
# `tsan` job runs `ctest -L threads` and nothing else, so the cases carrying
# [threads] are that job's entire content: a case that quietly stopped being
# tagged would shrink the only check in this project that can see a data race,
# and would do it silently - `--no-tests=error` there catches the selection
# emptying, never its thinning. 19 cases carry the tag today (8 in
# test_async_run.cpp, 7 in test_reduction.cpp, 1 in
# test_shared_graph_threads.cpp, 3 in test_track_reduction.cpp).
#
# Asserted HERE rather than in the tsan job so it is checked on every ordinary
# run, on every platform, instead of only when someone dispatches a leg that
# costs tens of minutes. Same argument as the process-case floor above, and the
# same rule: adding cases never needs a bump, losing them does.
#
# THE COUNT IS NOT THE WHOLE STORY AND G3b IS WHERE THAT SHOWED. What the tsan
# job can see is what these cases exercise, and until G3b none of them ran a
# MESH - so the four-thread-count reduction cases in test_reduction.cpp now
# carry one (the same mesh V-P9a compares per voxel), which is the stage gate's
# answer to G2-O2. No case was added or removed for it, so this number did not
# move; a future change that took the mesh back out would not move it either,
# which is why the fact is written down here rather than left to the count.
#
# G4c IS THE SECOND TIME THAT MATTERED, and this time the count DID move. Until
# T7 the tsan job exercised no TRACK RECORDER at all - the loops that push into
# one were driven only by single-threaded cases - so the frozen-track-set case
# joined the tag with the observer parameter it is for, and T8's invariance case
# with the reduction it is for. Both run a RECORDING run over several workers,
# which is the interleaving a recorder can go wrong in. The G4c REVIEW's second
# pass added the third, for the same reason and at the same two thread counts:
# the OTHER branch of the observer's freeze moment, where the run is shorter
# than its own history gate.
#
# G5a ADDS FIVE, and they are the ones this floor exists for more than any
# before them: until now every [threads] case was an ENGINE case, and the
# object they cover - the app's snapshot publisher - is the first thing in the
# project deliberately holding shared mutable state behind a mutex. The
# thread-safety checker cannot have an opinion about it (its rule is that the
# ENGINE declares none, and app/core is outside its scan roots on purpose), so
# TSan by way of this tag is the only instrument that can see a race in it -
# which is what G5-D1's unconditional core is for. 24 cases carry the tag: the
# 19 above plus 5 in tests/app/test_snapshot_publisher.cpp.
#
# G5b ADDS FIVE MORE, and they are the OTHER half of the same argument. The
# publisher is the object two threads touch; the RUN CONTROLLER is the object
# that owns the thread - it starts the worker, holds the RunSetup the worker
# writes through, and is destroyed while that worker may still be going. The
# five are the ones where those two facts meet: a real run driven start to
# finish, a run that threw, a second start refused under a live one, Stop
# pressed mid-run, and the controller destroyed mid-run - which is the
# use-after-free G5-D5 exists to prevent and the one TSan can actually see.
# 29 cases carry the tag: the 24 above plus 5 in
# tests/app/test_run_controller.cpp.
#
# G5c ADDS ONE, and it is the only case in the part that needs the tag: the
# results EXPORT refused while a run is in flight (G5c-D6). The engine's CSV
# writers read the MASTER tallies with no lock, and a worker folds into those
# same objects under the merge lock which a UI-thread writer does not hold - so
# an export taken mid-flight is a torn read, and the controller's refusal is
# the only thing standing between that and a button press. No ordinary case
# would produce it by accident, because only a button press produces it. The
# view-model's own cases are NOT tagged and deliberately: they are pure
# functions over a frame that has already been published, and the publishing is
# what the five above already cover. 30 cases carry the tag: the 29 above plus
# 1 in tests/app/test_results_export.cpp.
#
# G5d ADDS FOUR, AND THEY ARE FOUR DIFFERENT SUBJECTS (G5-D5's list, which is
# why the plan names them one by one rather than as "the edit cases"). Apply
# while running - the sequence in order, with nothing replaced under a live
# worker; the whole working scenario REPLACED mid-run, which is what G5e's Open
# will take; cancel-then-apply-then-run-again, the one that catches a controller
# that survives a cancel by wedging itself; and the model destroyed under a live
# run with an Apply outstanding, which is where a controller holding a REFERENCE
# to the model's scenario rather than a copy would read freed memory. 34 cases
# carry the tag: the 30 above plus 4 in tests/app/test_edit_model.cpp.
#
# G5e ADDS ONE, and it is the only case in the part that needs the tag: an OPEN
# during a live run (G5e-D8). Replacing the scenario is safe by construction
# since G5d-D1 and the case for that is already above; what is new is the
# DISCARD, which drops the compiled RunSetup a worker is writing through - so it
# is a request rather than an act (cancel, wait, drop) and TSan is what can see
# a version of it that got the order wrong. Nothing else in the part is
# threaded: a save, a read and a recent list are idle-side operations over a
# file. 35 cases carry the tag: the 34 above plus 1 in
# tests/app/test_file_model.cpp.
#
# G6a ADDS FOUR. They exercise the controller's copied scene identity across a
# live run, Apply, New and Open. Each crosses the worker/UI boundary whose
# lifetime the tag exists to put under TSan. 39 cases carry the tag: the 35
# above plus 4 in tests/app/test_run_scene.cpp.
#
# G6c ADDS TWO, and they are the part's own reason for the tag (C-D7). The
# request stopped being three independent atomics and became one value behind
# one small mutex, because a display budget and a VOXEL SELECTION cannot be read
# half changed the way an axis and an index could: a voxel read against the
# other plane's axis belongs to neither plane. One case drives two coherent
# requests from a writer thread while a threaded run publishes and requires
# every snapshot taken to be an answer to one of them WHOLE; the other moves the
# same controls through the CONTROLLER from another thread, and then races a
# finished-run refresh against a run that is completing - the UI thread reading
# master tallies the moment the worker is joined, which is the one interleaving
# the new read introduces. 41 cases carry the tag: the 39 above plus 1 in
# tests/app/test_snapshot_publisher.cpp and 1 in
# tests/app/test_run_controller.cpp.
# G6d ADDS NONE, AND SAYING SO IS PART OF ITS CONTRACT (D-D8). The payload it
# consumes is immutable and shared, the request door is unchanged, and the
# retired per-field setters were UI-thread-only - so nothing the part adds is
# threaded, and a new case that wanted this tag would mean it had grown a second
# thread nobody asked it for. 41, unchanged and recounted with
# `--list-tests "[threads]"`.
# G6e ADDS NONE EITHER, and for the same reason said one part later: everything
# it adds is a pure function over values already copied out of the merge
# critical section - a plane's geometry, a colour, a normalised position - and
# the publisher, the request door and the observer window are untouched. 41,
# unchanged and recounted with `--list-tests "[threads]"`.
# G6f ADDS NONE, for the third part running and for the same reason. The two
# vertex streams, the two upload keys, the draw-time fence and the layout rule
# are pure functions over values a frame already holds; the click reaches the
# controller through `select_mesh_voxel`, which is the same UI-thread request
# door G6c put behind one lock and which its own `[threads]` case already
# drives. The publisher, the observer window and the request door are untouched.
# 41, unchanged and recounted with `--list-tests "[threads]"`.
# G6g ADDS NONE, for the fourth part running: it adds no engine and no app-core
# code at all, and its two new readers are plain member reads on an object only
# the UI thread ever touches. The publisher, the observer window and the request
# door are untouched. 41, unchanged and recounted with
# `--list-tests "[threads]"`.
# GUI Overhaul Part 1 adds 7 [threads] cases (3 in test_reduction.cpp, 4 in
# test_async_run.cpp) for 48.
# GUI Overhaul Part 2 adds 8 [threads] cases (3 in test_data_loader.cpp, 1 in
# test_results_export.cpp, 4 in test_run_controller.cpp) for 56.
# GUI Stop immediate abort fix adds 1 [threads] case in test_run_controller.cpp
# for 57.
set(NSE_THREADS_CASE_FLOOR 57)

get_property(nse_process_cases GLOBAL PROPERTY NSE_PROCESS_CASES)
list(LENGTH nse_process_cases NSE_PROCESS_CASE_COUNT)
if(NSE_PROCESS_CASE_COUNT LESS NSE_PROCESS_CASE_FLOOR)
  message(FATAL_ERROR
    "only ${NSE_PROCESS_CASE_COUNT} process cases registered, floor is "
    "${NSE_PROCESS_CASE_FLOOR}. A platform guard is dropping cases that are "
    "meant to run everywhere - see run_process_case.cmake on why <EMPTY> "
    "needs no shell, and docs/edge_cases.txt on the one gap that is real.")
endif()

# CMake-script ctest cases that are neither a Catch2 case nor a process case.
# Counted for the same reason the process cases are: the inventory case below
# balances the books over EVERY registered test, so one of these appearing
# without being counted would fail it - which is how the first one of them
# announced itself.
function(nse_add_script_test name)
  set_property(GLOBAL APPEND PROPERTY NSE_SCRIPT_CASES "${name}")
  add_test(NAME "${name}" COMMAND ${ARGN})
endfunction()

# That every workflow and the runners reproducing it still describe the same
# jobs on the same platforms. TWO legs now - ci.yml with scripts/ci-*, and
# sanitisers.yml with scripts/sanitiser/* - and a workflow belonging to neither
# is itself an error there, so a third CI definition cannot appear unwatched.
# A source-level property, so one platform running it is enough - but it is a
# plain ctest case rather than a configure-time check because it reads
# scripts/ and .github/, neither of which the build otherwise touches, and a
# red test is a better report than a refused configure.
nse_add_script_test("ci parity: every workflow and its local runners describe the same jobs"
  "${CMAKE_COMMAND}" "-DREPO=${CMAKE_SOURCE_DIR}"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/process/check_ci_parity.cmake")

# That the two sanitiser options refuse to be combined (Phase 9 G2c C8). The
# rule this project applies to flags applies to build options too: a thing that
# is accepted-and-refused gets a case. It costs one CONFIGURE of the project -
# the refusal is above every add_subdirectory, so nothing is fetched or built -
# and it is what keeps the sanitiser leg's two jobs in two build directories
# from being an unexplained convention.
nse_add_script_test("sanitiser options refuse to be combined"
  "${CMAKE_COMMAND}" "-DREPO=${CMAKE_SOURCE_DIR}"
    "-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/sanitiser-exclusion"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/process/check_sanitiser_exclusion.cmake")

# That a checkout with missing nuclear-data binaries or leftover Git LFS pointer
# files is refused at configure time. Same doctrine as the case above:
# accepted-and-refused gets a case. This one earns it more than most, because
# its whole value is a MESSAGE on a branch no ordinary build ever reaches -
# every real checkout has the data - so a broken or deleted guard would keep
# every run green while the failure it exists to explain went back to reading
# as missing or corrupt nuclear data. Three-sided: it must fire on a missing
# binary, fire on a leftover LFS pointer, AND stay silent on a healthy tree
# (while ignoring validation report JSONs). Costs three configures of a STUB
# (the root CMakeLists alone in a scratch directory), not of the project.
nse_add_script_test("nuclear data guard: missing binaries and LFS pointers are refused"
  "${CMAKE_COMMAND}" "-DREPO=${CMAKE_SOURCE_DIR}"
    "-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/nuclear-data-guard"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/process/check_nuclear_data_guard.cmake")

# That the app's core cannot take a GUI dependency (Phase 9 G5-D1). The scan
# itself (cmake/no_gui_includes.cmake) runs at every configure of app/core; this
# is the other half - a check whose rules are part of the check. Two-sided for
# the LFS guard's reason: it must refuse a planted `#include <imgui.h>` AND
# leave the tree as it stands alone, since a scan that fired on healthy sources
# would block every build rather than catch anything. One plant per pattern, and
# the samples come out of the module beside the patterns, so a pattern added
# without one fails here rather than joining the rule set unexercised.
#
# It is a SCRIPT case and not a process case, so no floor moves for it: the
# inventory case below counts it through NSE_SCRIPT_CASES.
nse_add_script_test("no-GUI scan: the app's core cannot include a GUI header"
  "${CMAKE_COMMAND}" "-DREPO=${CMAKE_SOURCE_DIR}"
    "-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/no-gui-includes"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/process/check_no_gui_includes.cmake")

# And the same rule applied to the CI step that compares two thread counts'
# CSVs (Phase 9 G2c C7). That script states three things it must not get wrong,
# and shipped with none of them exercised - one of them, "every compared file
# carries a non-zero score", was inoperative for two of the three files it
# compares, because it read a column NAME containing a digit as a score. The
# step itself is 20 seconds of transport and belongs in CI; its RULES cost
# nothing and belong here, where they are driven on every ordinary run.
nse_add_script_test("cross-thread CSV check: its own rules can be made to fail"
  "${CMAKE_COMMAND}"
    "-DSCRIPT=${CMAKE_SOURCE_DIR}/scripts/check_cross_thread_csv.cmake"
    "-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/cross-thread-csv-rules"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/process/check_cross_thread_csv_rules.cmake")

# And the same rule applied to the app-smoke arm that draws a real result
# (Phase 9 G6g, S14(a)). That script DERIVES its scenario - the committed cask
# with `[tracks] enabled` flipped - and the derivation is exactly the kind of
# thing that fails silently: `enabled` is a key in six sections of this format,
# the first one a blind scan meets is `[tally.flux.electron]`, and an edit that
# missed would run the whole arm with tracks off, draw nothing, and report a
# frame-budget failure. So each of its rules is DRIVEN to failure here - the
# missed edit, the doubled edit, the identical fixture, the two-line
# difference, the one difference in the wrong section, the line count, and both
# halves of the budget arithmetic - through the script's RULES_ONLY seam, over
# output the real derivation produced. The windowed arm costs ~8 seconds and
# belongs in CI; its rules cost no run, no window and no build, and belong
# here, where they are driven on every ordinary run.
nse_add_script_test("app-draws-a-result arm: its own rules can be made to fail"
  "${CMAKE_COMMAND}"
    "-DSCRIPT=${CMAKE_SOURCE_DIR}/scripts/check_app_draws_result.cmake"
    "-DCASK=${CMAKE_SOURCE_DIR}/examples/cask.nse"
    "-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/app-draws-result-rules"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/process/check_app_draws_result_rules.cmake")

# THE THREAD-SAFETY GUARD IS NOT HERE ANY MORE, and where it went is worth a
# note rather than a silent absence. It was two ctest cases (a cmake -P scan of
# the engine's source text, and a self-test driving it); it is now
# scripts/lint/check_thread_safety.py, an AST query put to clang, run in the
# LINT job beside the formatters. The reason is in plan_finished.txt ("THE
# READING TO CARRY INTO G2b"): the text scan never reported a wrong number
# about the engine, but it never converged either - five review passes closed
# twenty-one gaps in it, every one a spelling of C++ its string operations had
# not been
# taught, and the only thing that answers those correctly by construction is a
# compiler. What this costs is honest and recorded: the check now runs on Linux
# only, like the formatters, instead of everywhere ctest runs.

# The other half of the inventory - that every case nse_tests holds actually
# reached ctest - can only be seen once the binary exists, so it is a ctest
# case rather than a configure-time check.
#
# Registered LAST, and it counts itself: what it needs is the number of ctest
# tests that did NOT come from Catch2 discovery, which is only final once
# every other case is declared. Add further script cases ABOVE this one.
set_property(GLOBAL APPEND PROPERTY NSE_SCRIPT_CASES
             "test inventory: nothing vanished between the binary and ctest")
get_property(nse_script_cases GLOBAL PROPERTY NSE_SCRIPT_CASES)
list(LENGTH nse_script_cases NSE_SCRIPT_CASE_COUNT)
math(EXPR NSE_NON_CATCH_CASE_COUNT
     "${NSE_PROCESS_CASE_COUNT} + ${NSE_SCRIPT_CASE_COUNT}")
add_test(NAME "test inventory: nothing vanished between the binary and ctest"
  COMMAND "${CMAKE_COMMAND}"
    "-DNSE_TESTS_EXE=$<TARGET_FILE:nse_tests>"
    "-DBUILD_DIR=${CMAKE_BINARY_DIR}"
    "-DCTEST_EXE=${CMAKE_CTEST_COMMAND}"
    "-DNON_CATCH_COUNT=${NSE_NON_CATCH_CASE_COUNT}"
    "-DCATCH_FLOOR=${NSE_CATCH_CASE_FLOOR}"
    "-DTHREADS_LABEL_FLOOR=${NSE_THREADS_CASE_FLOOR}"
    "-DCONFIG=$<CONFIG>"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/process/check_inventory.cmake")

# A test that skips itself must SAY so. Catch2's SUCCEED() reports a pass, so
# `SUCCEED("not supported on this host")` is indistinguishable in every report
# from a check that ran - which is exactly how the locale assertion in
# test_run_setup.cpp stayed broken through every Linux CI run since it landed.
# SKIP() is the spelling that tells the truth; prefer a construction that needs
# nothing from the host at all (a synthetic std::numpunct facet rather than a
# named system locale, say).
file(GLOB_RECURSE nse_test_sources CONFIGURE_DEPENDS
     "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp")
foreach(source IN LISTS nse_test_sources)
  file(STRINGS "${source}" offending REGEX "SUCCEED[ \t]*\\(")
  if(offending)
    string(REPLACE ";" "\n    " offending "${offending}")
    message(FATAL_ERROR
      "SUCCEED() in ${source}:\n    ${offending}\n"
      "  SUCCEED() reports a PASS, so a host-conditional one hides a check "
      "that never ran. Use SKIP() if the case genuinely cannot run here, or "
      "remove the host dependency.")
  endif()
endforeach()
