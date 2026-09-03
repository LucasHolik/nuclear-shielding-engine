# check_cross_thread_csv.cmake - the same scenario run at two thread counts
# emits byte-identical CSVs (Phase 9 G2-D13, V-P9a at the PROCESS level).
#
# WHAT IT PROVES, and why it is worth a CI step rather than only a ctest case.
# V-P9a already pins (count, mean, m2, max) across thread counts inside the test
# binary. This asks the same question of the SHIPPED TOOL on the real scenario:
# nse_cli's own main(), its flag parsing, the compiled RunSetup, the reduction
# and the CSV writers, on three OSes and both architectures. If the reduction
# ever stopped being order-independent, the two files below would differ in
# their last ulps and nothing else about a run would say so.
#
# THE THREE THINGS IT MUST NOT GET WRONG, each of which would leave a green
# check over nothing:
#
#   1. THE ARMS MUST ACTUALLY BE THREADED. Workers are capped at the CHUNK
#      COUNT (G2-D6), so at the default chunk of 1024 a few hundred histories is
#      ONE chunk and both arms run on the calling thread alone - two sequential
#      runs, compared, passing, testing nothing. Hence an explicit --chunk,
#      identical in both arms, small enough that the chunk count comfortably
#      exceeds the thread count: HISTORIES/CHUNK below is 8 chunks over 4
#      workers. --threads is the ONLY difference between the two command lines.
#   2. SUMMARY.CSV IS EXCLUDED, and that is the point rather than an oversight.
#      It carries `seconds` and `threads` (G2-D10), both of which differ BY
#      DESIGN between the arms. (Not the FOM: that is on the stdout report,
#      which this check does not read - it is derived from `seconds` and would
#      differ too.) Diffing it would produce a red check that looks exactly
#      like a determinism failure and is not one.
#      The files that ARE compared carry no clock and no thread count -
#      ids, labels, edges, volumes, flux, deposit and relative error, every one
#      a function of the moments V-P9a pins.
#   3. IDENTICAL FILES OF ZEROS DIFF CLEAN. A scenario that scored nothing, or a
#      history count too small to reach the shield, would pass the comparison
#      while proving nothing at all - so each compared file is required to be
#      non-empty AND to carry at least one non-zero score.
#
# ONE DEFINITION, FIVE CALLERS. ci.yml, ci-linux.sh, ci-linux-docker.sh,
# ci-mac.sh and ci-windows.bat each run this file; the numbers, the comparison
# set and the three rules above live here once. (`ci parity` compares job NAMES
# and platforms, never a job's body, so five hand-written copies of this could
# have drifted apart in green - the same argument that put the thread-safety
# trio behind check_thread_safety_all.py.) cmake -P is the one interpreter every
# caller already has, which is also what keeps the Windows half from being a
# second implementation in cmd.
#
# Invoked FROM THE REPOSITORY ROOT as
#     cmake -DNSE_CLI=<exe> -DNSE_CASK=<scenario> -DWORKDIR=<dir>
#           [-DHISTORIES=n] [-DCHUNK=n] [-DTHREADS=n]
#           -P scripts/check_cross_thread_csv.cmake
# The three paths may be relative to that root; they are resolved below.
#
# -DCOMPARE_ONLY=ON runs the comparison half over CSVs ALREADY in WORKDIR/t1 and
# WORKDIR/tn instead of producing them, and needs no CLI and no scenario. It is
# not an option a caller in CI has any use for: it exists so the three rules
# above can be DRIVEN over files chosen to break each one, which is what
# tests/process/check_cross_thread_csv_rules.cmake does on every ordinary run.
# The three rules shipped unexercised and rule 3 was inoperative for two of the
# three compared files - a check nobody has made to fail is a check that reports
# green over nothing, which is the whole reason the rules exist.

cmake_minimum_required(VERSION 3.24)

if(NOT DEFINED WORKDIR)
  message(FATAL_ERROR "check_cross_thread_csv.cmake: WORKDIR is required")
endif()
if(NOT COMPARE_ONLY AND (NOT DEFINED NSE_CLI OR NOT DEFINED NSE_CASK))
  message(FATAL_ERROR
    "check_cross_thread_csv.cmake: NSE_CLI, NSE_CASK and WORKDIR are required")
endif()

# ALL THREE MAY BE RELATIVE, and are resolved HERE, against the working
# directory - which for every caller is the repository root. Two reasons it is
# done here rather than left to the callers:
#   * the arms below run with a WORKING_DIRECTORY of their own, so a relative
#     path handed through unchanged would be resolved against the wrong place;
#   * the callers would otherwise each have to spell an absolute path, and on
#     the Windows runner the CI step's shell is Git Bash, whose `$PWD` is an
#     MSYS path (`/d/a/repo`) that CMake does not read as absolute. Relative in,
#     native absolute out, on every platform.
get_filename_component(WORKDIR "${WORKDIR}" ABSOLUTE)
if(NOT COMPARE_ONLY)
  get_filename_component(NSE_CLI "${NSE_CLI}" ABSOLUTE)
  get_filename_component(NSE_CASK "${NSE_CASK}" ABSOLUTE)
  if(NOT EXISTS "${NSE_CLI}")
    message(FATAL_ERROR
      "check_cross_thread_csv.cmake: no nse_cli at ${NSE_CLI}. Paths are "
      "resolved against the working directory, which is meant to be the "
      "repository root.")
  endif()
  if(NOT EXISTS "${NSE_CASK}")
    message(FATAL_ERROR
      "check_cross_thread_csv.cmake: no scenario at ${NSE_CASK}")
  endif()
endif()

# THE COST, measured rather than guessed, because this runs on five runner
# labels and two of them are arm64. examples/cask.nse is a Watt neutron source
# through the full cask with the photon cascade and neutrons on - the expensive
# arm, ~26 ms/history - so the two arms below are the whole price of the check:
# 11.5 s at one thread and 4.1 s at four, 15.6 s together, on a 4-core x86-64
# Linux box (g++ 13.3.0, Release). A slower or busier hosted runner is the same
# work at its own rate; a 2-core one pays roughly 11.5 + 6.
#
# Raising HISTORIES buys tighter statistics this check does not use - it
# compares bytes, and two arms of 40 histories are as bit-identical as two of
# 40000. What the count has to be large enough for is (a) more chunks than
# threads and (b) non-zero scores in every compared file, which is what the
# assertions at the foot enforce.
if(NOT DEFINED HISTORIES)
  set(HISTORIES 400)
endif()
if(NOT DEFINED CHUNK)
  set(CHUNK 50)
endif()
if(NOT DEFINED THREADS)
  set(THREADS 4)
endif()

math(EXPR chunks "(${HISTORIES} + ${CHUNK} - 1) / ${CHUNK}")
if(chunks LESS_EQUAL THREADS)
  message(FATAL_ERROR
    "check_cross_thread_csv.cmake: ${HISTORIES} histories at chunk ${CHUNK} is "
    "${chunks} chunks, which is not more than ${THREADS} threads. Workers are "
    "capped at the chunk count, so the threaded arm would spawn fewer workers "
    "than asked - and at chunks <= 1 it would spawn none, leaving this check "
    "comparing two sequential runs.")
endif()

# A private, emptied directory per run, so nothing here can be satisfied by a
# file an earlier invocation left behind. Not under COMPARE_ONLY, where the
# directory IS the input.
if(NOT COMPARE_ONLY)
  file(REMOVE_RECURSE "${WORKDIR}")
  file(MAKE_DIRECTORY "${WORKDIR}")
endif()

# One arm. --quiet regardless of the shape of the progress stream: what this
# reads is the CSV files, not stderr.
function(run_arm threads out_dir)
  message(STATUS "==> nse_cli run --histories ${HISTORIES} --chunk ${CHUNK} "
                 "--threads ${threads}")
  execute_process(
    COMMAND "${NSE_CLI}" run "${NSE_CASK}"
            --histories "${HISTORIES}" --chunk "${CHUNK}"
            --threads "${threads}" --quiet --csv "${out_dir}"
    WORKING_DIRECTORY "${WORKDIR}"
    OUTPUT_QUIET
    RESULT_VARIABLE code
    ERROR_VARIABLE err)
  if(NOT code EQUAL 0)
    message(FATAL_ERROR
      "nse_cli run at --threads ${threads} exited ${code}:\n${err}")
  endif()
endfunction()

if(NOT COMPARE_ONLY)
  run_arm(1 "${WORKDIR}/t1")
  run_arm("${THREADS}" "${WORKDIR}/tn")
endif()

# summary.csv is NOT here, and rule 2 above says why.
#
# NEITHER IS electron_spectrum.csv, for rule 3's reason and not by oversight:
# examples/cask.nse declares `[tally.flux.electron] enabled = false`, so that
# file is one header line and no data rows in both arms. Byte-comparing it would
# add a fourth green tick over nothing - which is exactly what rule 3 refuses
# elsewhere in this file, and it was rule 3 that found it. If that tally is ever
# enabled in the committed scenario, add the file back here.
#
# AND NEITHER IS tracks.csv (G4e), for exactly that reason and for a second one
# rule 3 alone would not have caught. examples/cask.nse declares
# `[tracks] enabled = false`, so that file too is one header line and no data
# rows in both arms - a fifth green tick over nothing. The second reason is why
# it is not enough to enable tracks in a derived fixture and add it back: rule 3
# reads the SECOND-TO-LAST column of a data row as "the score", and on a track
# row that column is a COORDINATE. A z of exactly 0 is an ordinary place for a
# particle to be, so the non-zero scan would be asserting something untrue about
# a file it had misread. The thread- and chunk-invariance of the recorded set is
# asserted where it can be asserted properly, over BOTH axes and against the
# whole recorded state, inside the test binary (test_reduction.cpp, G4c T8) -
# which is a stronger check than this one, not a substitute for it.
#
# mesh_slice.csv IS here, and it is the file this comparison buys the most
# from: a mesh is a PER-VOXEL reduction, which is the hardest thing in the
# tally stack to keep thread-count-invariant, and a mesh's zero samples are
# folded in per CHUNK (the settle step, G3-D4) rather than per history - so
# the number of chunks a thread claimed is arithmetic that has to cancel out
# exactly. It qualifies on rule 3's own terms, and MEASURED rather than
# assumed: at the 400 histories below, all 64 voxels of the cask's compared
# slice (z, the middle plane of an 8 x 8 x 8 mesh) carry a non-zero score.
set(compared deposition.csv photon_spectrum.csv neutron_spectrum.csv
             mesh_slice.csv)

set(failures "")
foreach(name IN LISTS compared)
  set(a "${WORKDIR}/t1/${name}")
  set(b "${WORKDIR}/tn/${name}")
  if(NOT EXISTS "${a}" OR NOT EXISTS "${b}")
    list(APPEND failures "${name} was not written by both arms")
    continue()
  endif()

  execute_process(COMMAND "${CMAKE_COMMAND}" -E compare_files "${a}" "${b}"
                  RESULT_VARIABLE same OUTPUT_QUIET ERROR_QUIET)
  if(NOT same EQUAL 0)
    list(APPEND failures
      "${name} differs between --threads 1 and --threads ${THREADS}. The \
reduction is supposed to be a left fold in ascending chunk index whatever the \
thread count (G2-D3), so this is a determinism failure, not a rounding one")
  endif()

  # Non-empty, and carrying a real score. Both arms write the same bytes by the
  # comparison above, so reading one is reading both.
  #
  # Read from the END of the line, which is what makes this independent of the
  # two files' different column counts AND of a cell label that contains a
  # comma (csv_field quotes those, and a quoted comma would shift every count
  # from the left). Both writers put the score in the second-to-last column and
  # its relative error last, so `,<score>,<rel_error>` is the tail of every data
  # row. full() writes 17 significant figures and an exact zero as the single
  # character `0`, so "scored" is "the score field contains a digit 1-9" - no
  # float parsing, no locale.
  #
  # THE HEADER IS KEPT OUT OF THE SCAN RATHER THAN ARGUED TO BE HARMLESS.
  # It was argued to be harmless - "its tail is `,rel_error`, which has no
  # digits" - and the argument read the wrong field: the test looks at the
  # SECOND-TO-LAST column, and the spectra's is `flux_per_cm2_per_history`,
  # whose `cm2` carries a digit. The header therefore scored on its own and
  # rule 3 was inoperative for photon_spectrum.csv and neutron_spectrum.csv,
  # which is two of the three files compared here; deposition.csv escaped only
  # because `deposited_MeV_per_history` happens to have no digit in it, which
  # is a property of a column NAME and one rename away from going the same way.
  # A column name is not data. Only data rows can score.
  #
  # THE HEADER IS SKIPPED, NEVER REMOVED, and the difference is the whole of
  # CLAUDE.md's semicolon rule one file over. file(STRINGS) hands back a list
  # with any `;` in the DATA escaped as `\;`, so `lines` is one element per
  # line and LENGTH is the line count - but a list is only a string, and EVERY
  # list() command that rebuilds one drops that escaping: `list(POP_FRONT)`
  # (and `list(SUBLIST)`, measured the same way) hands back `c;d,e` as the two
  # elements `c` and `d,e`. Dropping the header with POP_FRONT therefore
  # shattered every row containing a semicolon into FRAGMENTS, and this scan
  # then read a fragment's second-to-last field - which is the very defect the
  # paragraph above describes, reading the wrong field, arriving through the
  # fix for it. A cell label carries whatever the scenario says: `Shield 1,
  # layer 2; inner` splits into `0,"Shield 1, layer 2` and ` inner",...`, and
  # the first of those scores on `"Shield 1`, so three files of zeros passed.
  # Skipping the first element mutates nothing and leaves every row whole.
  file(STRINGS "${a}" lines)
  list(LENGTH lines n)
  if(n LESS 2)
    list(APPEND failures "${name} has a header and no data rows")
    continue()
  endif()
  math(EXPR data_rows "${n} - 1")
  set(scored FALSE)
  set(is_header TRUE)
  foreach(line IN LISTS lines)
    if(is_header)
      set(is_header FALSE)
      continue()
    endif()
    if(line MATCHES ",([^,]*),[^,]*$")
      # Copied out before the next regex runs: CMAKE_MATCH_n is global and the
      # very next `if` is another match, which would overwrite the group being
      # tested. The habit is what keeps that true here as elsewhere in this
      # tree.
      set(score "${CMAKE_MATCH_1}")
      if(score MATCHES "[1-9]")
        set(scored TRUE)
        break()
      endif()
    endif()
  endforeach()
  if(NOT scored)
    list(APPEND failures
      "${name} has ${data_rows} data rows and not one non-zero score in any of \
them. Two identical files of zeros diff clean, so this check would have passed \
over a run that scored nothing")
  endif()
endforeach()

if(NOT failures STREQUAL "")
  string(REPLACE ";" "\n  - " report "${failures}")
  message(FATAL_ERROR
    "cross-thread-count CSV comparison failed:\n  - ${report}\n"
    "  arms   : --histories ${HISTORIES} --chunk ${CHUNK} (${chunks} chunks), "
    "--threads 1 vs ${THREADS}\n"
    "  outputs: ${WORKDIR}/t1 and ${WORKDIR}/tn")
endif()

list(LENGTH compared n)
message(STATUS
  "cross-thread-count CSV comparison ok: ${n} files byte-identical at "
  "--threads 1 and ${THREADS} (${HISTORIES} histories, ${chunks} chunks)")
