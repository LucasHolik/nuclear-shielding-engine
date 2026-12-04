# check_nuclear_data_guard.cmake - the root CMakeLists refuses missing
# nuclear-data binaries and leftover Git LFS pointer files at configure time.
#
# Three arms over a lightweight stub (the root CMakeLists alone in a scratch
# directory, above add_subdirectory(engine) so nothing is fetched or built):
#   1. Missing binary: manifest probe.json + validation report, no probe.bin.
#      Must fail naming probe.bin, scripts/fetch_data.py, and data_pipeline,
#      and must ignore xcom_validation_report.json.
#   2. Leftover LFS pointer: probe.json + LFS-pointer probe.bin.
#      Must fail naming probe.bin, Git LFS pointer, and scripts/fetch_data.py.
#   3. Healthy tree: probe.json + non-pointer probe.bin + validation report.
#      Must pass the guard and reach add_subdirectory(engine) (anchor check).
#
# Invoked from tests/CMakeLists.txt as
#     cmake -DREPO=<source dir> -DWORKDIR=<dir> -P check_nuclear_data_guard.cmake

cmake_minimum_required(VERSION 3.24)

if(NOT DEFINED REPO OR NOT DEFINED WORKDIR)
  message(FATAL_ERROR
    "check_nuclear_data_guard.cmake: REPO and WORKDIR are required")
endif()

set(guard_header "Nuclear data missing or invalid")
set(failures "")

set(_probe_manifest
  "{\"library\": \"probe\", \"payload_sha256\": \"0000000000000000000000000000000000000000000000000000000000000000\"}\n")
set(_validation_report
  "{\"config\": {}, \"pass\": true, \"counts\": {\"compared\": 1, \"failed\": 0}}\n")

function(_configure_stub tag write_bin bin_payload out_var)
  set(src "${WORKDIR}/${tag}/src")
  set(bld "${WORKDIR}/${tag}/build")
  file(REMOVE_RECURSE "${WORKDIR}/${tag}")
  file(MAKE_DIRECTORY "${src}/data/processed")
  configure_file("${REPO}/CMakeLists.txt" "${src}/CMakeLists.txt" COPYONLY)
  file(WRITE "${src}/data/processed/probe.json" "${_probe_manifest}")
  file(WRITE "${src}/data/processed/xcom_validation_report.json" "${_validation_report}")
  if(write_bin)
    file(WRITE "${src}/data/processed/probe.bin" "${bin_payload}")
  endif()
  execute_process(
    COMMAND "${CMAKE_COMMAND}" -S "${src}" -B "${bld}"
            -DNSE_BUILD_APP=OFF -DNSE_BUILD_TESTS=OFF
    OUTPUT_VARIABLE out ERROR_VARIABLE err RESULT_VARIABLE code)
  set(${out_var} "${out}${err}" PARENT_SCOPE)
endfunction()

# 1. Missing binary must be refused, naming probe.bin and remedies, and ignoring
#    validation report JSONs.
_configure_stub(missing FALSE "" missing_out)
if(NOT missing_out MATCHES "${guard_header}")
  list(APPEND failures
    "missing probe.bin did NOT trigger the configure-time nuclear data guard")
endif()
if(NOT missing_out MATCHES "probe\\.bin")
  list(APPEND failures
    "missing-binary guard fired but did not name probe.bin")
endif()
if(NOT missing_out MATCHES "scripts/fetch_data\\.py")
  list(APPEND failures
    "missing-binary guard fired but did not name scripts/fetch_data.py")
endif()
if(NOT missing_out MATCHES "data_pipeline")
  list(APPEND failures
    "missing-binary guard fired but did not name data_pipeline")
endif()
if(missing_out MATCHES "xcom_validation_report\\.bin")
  list(APPEND failures
    "missing-binary guard mistakenly treated xcom_validation_report.json as a library manifest")
endif()

# 2. Leftover Git LFS pointer file must be refused.
_configure_stub(pointer TRUE
  "version https://git-lfs.github.com/spec/v1\noid sha256:0123456789abcdef\nsize 3318864\n"
  pointer_out)
if(NOT pointer_out MATCHES "${guard_header}")
  list(APPEND failures
    "leftover Git LFS pointer did NOT trigger the nuclear data guard")
endif()
if(NOT pointer_out MATCHES "probe\\.bin")
  list(APPEND failures
    "LFS-pointer guard fired but did not name probe.bin")
endif()
if(NOT pointer_out MATCHES "Git LFS pointer")
  list(APPEND failures
    "LFS-pointer guard fired but did not mention Git LFS pointer")
endif()
if(NOT pointer_out MATCHES "scripts/fetch_data\\.py")
  list(APPEND failures
    "LFS-pointer guard fired but did not name scripts/fetch_data.py")
endif()

# 3. Healthy tree (manifest + non-pointer binary + validation report) must pass
#    the guard and reach add_subdirectory(engine).
_configure_stub(healthy TRUE
  "NSDB binary payload: short, but emphatically not an LFS pointer"
  healthy_out)
if(healthy_out MATCHES "${guard_header}")
  list(APPEND failures
    "healthy stub tree triggered the nuclear data guard")
endif()
if(NOT healthy_out MATCHES "engine")
  list(APPEND failures
    "healthy-tree configure never reached add_subdirectory(engine), so the guard was not exercised")
endif()

if(failures)
  string(REPLACE ";" "\n  - " failures_str "${failures}")
  message(FATAL_ERROR "Nuclear data guard:\n  - ${failures_str}")
endif()

message(STATUS "Nuclear data guard: refuses missing binaries and LFS pointers, passes healthy data")
