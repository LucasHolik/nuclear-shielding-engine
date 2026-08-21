# check_sanitiser_exclusion.cmake - NSE_SANITIZE and NSE_SANITIZE_THREAD refuse
# to be combined.
#
# In this project a thing that is ACCEPTED AND REFUSED gets a case (the doctrine
# nse_cli's flags are built on), and this is one: ThreadSanitizer and
# AddressSanitizer claim the same shadow memory, so the root CMakeLists makes
# the two options together a FATAL_ERROR rather than letting the build discover
# it at link, or - worse - quietly drop one.
#
# WHY IT IS WORTH A CASE RATHER THAN A COMMENT. The refusal is what keeps the
# sanitiser leg's two jobs in two build directories: a shared one would find the
# first job's option still in the cache and configure straight into this error,
# and the person who met that would be whoever ran the leg the ordinary way, not
# whoever wrote the job. Nothing else in the suite configures the project with
# an option set at all, so without this the message could rot into any shape
# and no build would notice.
#
# COSTS A CONFIGURE, not a build: the check is at the top of the root
# CMakeLists, above every add_subdirectory, so it fires before FetchContent
# fetches anything. NSE_BUILD_TESTS=OFF and NSE_BUILD_APP=OFF are belt and
# braces for the day that stops being true.
#
# Invoked from tests/CMakeLists.txt as
#     cmake -DREPO=<source dir> -DWORKDIR=<dir> -P check_sanitiser_exclusion.cmake

cmake_minimum_required(VERSION 3.24)

if(NOT DEFINED REPO OR NOT DEFINED WORKDIR)
  message(FATAL_ERROR
    "check_sanitiser_exclusion.cmake: REPO and WORKDIR are required")
endif()

# Emptied, because a CMake cache from a previous run would answer a different
# question than the one being asked.
file(REMOVE_RECURSE "${WORKDIR}")
file(MAKE_DIRECTORY "${WORKDIR}")

execute_process(
  COMMAND "${CMAKE_COMMAND}" -S "${REPO}" -B "${WORKDIR}"
          -DNSE_SANITIZE=ON -DNSE_SANITIZE_THREAD=ON
          -DNSE_BUILD_APP=OFF -DNSE_BUILD_TESTS=OFF
  OUTPUT_VARIABLE out
  ERROR_VARIABLE err
  RESULT_VARIABLE code)

set(failures "")
if(code EQUAL 0)
  list(APPEND failures
    "configuring with both NSE_SANITIZE=ON and NSE_SANITIZE_THREAD=ON \
SUCCEEDED. They claim the same shadow memory and cannot be combined - the root \
CMakeLists is supposed to refuse the pair outright")
endif()
# The MESSAGE matters as much as the exit code: a configure can fail for a
# hundred reasons, and this case would go green on every one of them if it only
# read the status. Matched on the distinctive half of the sentence rather than
# the whole of it, so rewording the explanation does not break the case while
# deleting the check does.
if(NOT "${out}${err}" MATCHES "cannot both be ON")
  list(APPEND failures
    "the configure failed, but not with the mutual-exclusion message - so this \
case cannot tell the refusal from any other configure failure. Output:\n\
${out}${err}")
endif()

# NO SEMICOLON IN A FAILURE MESSAGE: `failures` is a CMake list, the split
# happens at `list(APPEND)` rather than here, and one thing going wrong would be
# reported as two bullets. Use `-` or `,`. Same seam as CLAUDE.md's rule about a
# semicolon in a TEST_CASE name.
if(NOT failures STREQUAL "")
  string(REPLACE ";" "\n  - " report "${failures}")
  message(FATAL_ERROR "sanitiser mutual-exclusion check failed:\n  - ${report}")
endif()

message(STATUS "sanitiser options refuse to be combined, as intended")
