# check_lfs_pointer_guard.cmake - the root CMakeLists refuses a checkout whose
# nuclear data is Git LFS POINTER files rather than the data.
#
# In this project a thing that is ACCEPTED AND REFUSED gets a case, and this is
# one. data/processed/*.bin are LFS objects; a clone made without git-lfs, or a
# CI job whose actions/checkout lacks `lfs: true`, gets ~130-byte pointers in
# their place. Everything then BUILDS, and the failure surfaces much later
# inside DataLibrary's payload SHA-256 check, whose honest complaint is that the
# nuclear data does not match its digest - sending the reader after a
# data-corruption bug that does not exist. The guard turns that into a
# configure-time refusal naming the actual remedy.
#
# WHY IT IS WORTH A CASE RATHER THAN A COMMENT. The guard's whole value is its
# MESSAGE, and a message is exactly the thing that rots unnoticed: no ordinary
# build ever reaches this branch, because every ordinary checkout has the data.
# Without a case the guard could be broken - or deleted - for a year and every
# run would stay green.
#
# TWO-SIDED, deliberately. A guard that fires is only half the claim; one that
# fires on a HEALTHY tree would be worse than none, because it would block every
# build. So the negative case drives a binary that is not a pointer and requires
# the message to be absent.
#
# COSTS TWO CONFIGURES OF A STUB, not of the project: the fixture is the root
# CMakeLists alone in a scratch directory, and the guard sits above every
# add_subdirectory, so nothing is fetched or built. The stub configure fails
# either way once the guard passes (there is no engine/ beside it) - which is
# why both halves assert on the MESSAGE and never on the exit code.
#
# Invoked from tests/CMakeLists.txt as
#     cmake -DREPO=<source dir> -DWORKDIR=<dir> -P check_lfs_pointer_guard.cmake

cmake_minimum_required(VERSION 3.24)

if(NOT DEFINED REPO OR NOT DEFINED WORKDIR)
  message(FATAL_ERROR
    "check_lfs_pointer_guard.cmake: REPO and WORKDIR are required")
endif()

# The distinctive half of the sentence, so rewording the advice does not break
# the case while deleting the check does.
set(expected "Git LFS POINTER files")
set(failures "")

# Builds a stub tree: the real root CMakeLists, and one .bin of the caller's
# choosing. Configures it and hands back the combined output.
function(_configure_stub tag payload out_var)
  set(src "${WORKDIR}/${tag}/src")
  set(bld "${WORKDIR}/${tag}/build")
  file(REMOVE_RECURSE "${WORKDIR}/${tag}")
  file(MAKE_DIRECTORY "${src}/data/processed")
  configure_file("${REPO}/CMakeLists.txt" "${src}/CMakeLists.txt" COPYONLY)
  file(WRITE "${src}/data/processed/probe.bin" "${payload}")
  execute_process(
    COMMAND "${CMAKE_COMMAND}" -S "${src}" -B "${bld}"
            -DNSE_BUILD_APP=OFF -DNSE_BUILD_TESTS=OFF
    OUTPUT_VARIABLE out ERROR_VARIABLE err RESULT_VARIABLE code)
  set(${out_var} "${out}${err}" PARENT_SCOPE)
endfunction()

# 1. A pointer file MUST be refused, by name.
_configure_stub(pointer
  "version https://git-lfs.github.com/spec/v1\noid sha256:0123456789abcdef\nsize 3318864\n"
  pointer_out)
if(NOT pointer_out MATCHES "${expected}")
  list(APPEND failures
    "a data/processed/*.bin holding a Git LFS pointer did NOT trigger the \
guard - a checkout made without git-lfs would build, and fail later inside the \
payload SHA-256 check as though the nuclear data were corrupt")
endif()
if(NOT pointer_out MATCHES "probe\\.bin")
  list(APPEND failures
    "the guard fired but did not NAME the offending file, so it cannot tell \
anyone which binary to go and fetch")
endif()

# 2. A binary that is not a pointer must NOT be refused. A guard that fires on
#    a healthy tree blocks every build, which is worse than not having one.
_configure_stub(healthy
  "NSEDATA binary payload: short, but emphatically not an LFS pointer"
  healthy_out)
if(healthy_out MATCHES "${expected}")
  list(APPEND failures
    "a data/processed/*.bin that is NOT a pointer was refused anyway - the \
guard would block a healthy checkout")
endif()

if(failures)
  string(REPLACE ";" "\n  - " failures_str "${failures}")
  message(FATAL_ERROR "LFS pointer guard:\n  - ${failures_str}")
endif()

message(STATUS "LFS pointer guard: refuses pointers, passes real data")
