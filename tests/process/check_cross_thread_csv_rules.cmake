# check_cross_thread_csv_rules.cmake - the cross-thread CSV check's three rules,
# each made to fail on purpose.
#
# WHY THIS EXISTS. scripts/check_cross_thread_csv.cmake states three things it
# must not get wrong, each of which would leave a green check over nothing: the
# arms must really be threaded, summary.csv must stay out of the comparison, and
# a file of zeros must not pass. It shipped with all three unexercised, and one
# of them did not work: the "carries a non-zero score" test reads the
# SECOND-TO-LAST column, and the spectra's is `flux_per_cm2_per_history`, whose
# `cm2` carries a digit, so the HEADER LINE scored on its own and the rule was
# inoperative for two of the three compared files. A rule nobody has watched go
# red is a rule nobody knows is connected.
#
# AND THE FIX FOR THAT NEEDED WATCHING TOO, which is why the non-zero rule is
# driven twice below. Dropping the header with list(POP_FRONT) un-escapes the
# semicolons file(STRINGS) escaped, so every row carrying one was read as two
# FRAGMENTS and the scan tested a fragment's second-to-last field - the same
# wrong-field defect, arriving through its own remedy. Cell labels come from
# the scenario, so that is data a run can really hold.
#
# WHAT IT COSTS: no run and no build. The comparison half is driven over CSVs
# this file writes, through the script's COMPARE_ONLY seam, so the whole case is
# five cmake -P invocations over a handful of small files - which is why it sits
# in the ordinary suite rather than beside the 20-second CI step it guards.
#
# Invoked from tests/CMakeLists.txt as
#     cmake -DSCRIPT=<check_cross_thread_csv.cmake> -DWORKDIR=<dir>
#           -P check_cross_thread_csv_rules.cmake

cmake_minimum_required(VERSION 3.24)

if(NOT DEFINED SCRIPT OR NOT DEFINED WORKDIR)
  message(FATAL_ERROR
    "check_cross_thread_csv_rules.cmake: SCRIPT and WORKDIR are required")
endif()

set(failures "")

# The headers are the SHIPPED ones, copied from write_deposition_csv,
# write_spectrum_csv and write_mesh_slice_csv in engine/src/sim/report.cpp. If a column is ever renamed
# there these fixtures go stale - but stale in the direction that matters is
# impossible: the rule under test now ignores the header entirely, and these are
# here so that a header which once satisfied it cannot start doing so again.
set(dep_header "cell,label,material,volume_cm3,deposited_MeV_per_history,rel_error")
set(spec_header "cell,label,bin,e_lo_MeV,e_hi_MeV,flux_per_cm2_per_history,rel_error")
# And write_mesh_slice_csv's. Its second-to-last column is `value`, a column
# name with no digit in it, so this header could not satisfy the non-zero rule
# even under the OLD scan that read the first line - which is worth knowing,
# and is belt-and-braces rather than the live mechanism: the scan skips the
# header outright now, so no header can score whatever it is called. MEASURED,
# because the difference matters: renaming this fixture's column to
# `value_cm2` - the exact shape that once killed the rule for two files - does
# NOT redden this case, and it should not, because the script is immune to it
# by construction rather than by the column's spelling. The three headers are
# here to stay realistic against the day that changes.
set(mesh_header "i,j,axis,slice_index,x_cm,y_cm,z_cm,value,rel_error")

# Write one arm pair. `t1` and `tn` get the SAME bytes unless `tn_body` says
# otherwise, because every rule but the comparison itself is about files that
# already agree.
function(write_case dir header body)
  set(tn_body "${body}")
  if(ARGC GREATER 3)
    set(tn_body "${ARGV3}")
  endif()
  file(REMOVE_RECURSE "${WORKDIR}/${dir}")
  file(MAKE_DIRECTORY "${WORKDIR}/${dir}/t1" "${WORKDIR}/${dir}/tn")
  foreach(name deposition.csv photon_spectrum.csv neutron_spectrum.csv
               mesh_slice.csv)
    set(h "${spec_header}")
    if(name STREQUAL "deposition.csv")
      set(h "${dep_header}")
    elseif(name STREQUAL "mesh_slice.csv")
      set(h "${mesh_header}")
    endif()
    file(WRITE "${WORKDIR}/${dir}/t1/${name}" "${h}\n${body}")
    file(WRITE "${WORKDIR}/${dir}/tn/${name}" "${h}\n${tn_body}")
  endforeach()
endfunction()

# Run the comparison half and report what it did.
function(compare dir out_code out_text)
  execute_process(
    COMMAND "${CMAKE_COMMAND}" -DCOMPARE_ONLY=ON
            "-DWORKDIR=${WORKDIR}/${dir}" -P "${SCRIPT}"
    OUTPUT_VARIABLE out ERROR_VARIABLE err RESULT_VARIABLE code)
  set(${out_code} "${code}" PARENT_SCOPE)
  set(${out_text} "${out}${err}" PARENT_SCOPE)
endfunction()

# 1. THE POSITIVE CONTROL. Without it every red below could be a script that
#    refuses everything, which passes this file and checks nothing.
write_case(good "" "0,Steel liner,Steel,3.5,0.98060333435084757,0.404062668945\n")
compare(good code text)
if(NOT code EQUAL 0)
  list(APPEND failures
    "two identical files carrying a real score should PASS, and did not:\n${text}")
endif()

# 2. THE COMPARISON ITSELF. One digit different in the threaded arm - which is
#    what a reduction that stopped being order-independent would look like.
write_case(differ ""
  "0,Steel liner,Steel,3.5,0.98060333435084757,0.404062668945\n"
  "0,Steel liner,Steel,3.5,0.98060333435084758,0.404062668945\n")
compare(differ code text)
if(code EQUAL 0)
  list(APPEND failures "arms differing in one digit passed the comparison")
elseif(NOT text MATCHES "determinism failure")
  list(APPEND failures
    "arms differing in one digit failed, but not as a determinism failure:\n${text}")
endif()

# 3. RULE 3, ON EVERY COMPARED FILE. This is the one that was broken: the two
#    spectra passed on their header alone while deposition.csv was caught, so a
#    case reading only "did it fail" would have gone green over a check working
#    for one file in three. Each name must appear in the report - which is why
#    mesh_slice.csv was added to the list ABOVE as well as to the script: a
#    fourth compared file that nothing here names is a fourth file whose rule 3
#    nobody has watched go red.
write_case(zeros "" "0,Steel liner,Steel,3.5,0,0\n")
compare(zeros code text)
if(code EQUAL 0)
  list(APPEND failures
    "four identical files of zeros passed - rule 3 is not connected")
else()
  foreach(name deposition.csv photon_spectrum.csv neutron_spectrum.csv
               mesh_slice.csv)
    if(NOT text MATCHES "${name} has [0-9]+ data rows and not one non-zero")
      list(APPEND failures
        "${name} scored nothing and was NOT reported. A column name is not \
data: if this file's header satisfies the non-zero rule, the rule is dead for \
it. Output:\n${text}")
    endif()
  endforeach()
endif()

# 4. RULE 1, THE ARITHMETIC. A chunk count that does not exceed the thread count
#    means the threaded arm spawns fewer workers than asked - at one chunk, none
#    at all - and the check would compare two sequential runs. Driven at the
#    LESS_EQUAL boundary, which is the side an off-by-one lands on.
execute_process(
  COMMAND "${CMAKE_COMMAND}" -DCOMPARE_ONLY=ON "-DWORKDIR=${WORKDIR}/good"
          -DHISTORIES=200 -DCHUNK=50 -DTHREADS=4 -P "${SCRIPT}"
  OUTPUT_VARIABLE out ERROR_VARIABLE err RESULT_VARIABLE code)
if(code EQUAL 0)
  list(APPEND failures
    "4 chunks over 4 threads was accepted; the threaded arm would spawn no \
more workers than the sequential one")
elseif(NOT "${out}${err}" MATCHES "not more than 4 threads")
  list(APPEND failures
    "4 chunks over 4 threads failed, but not on the arithmetic:\n${out}${err}")
endif()

# 5. RULE 3 AGAIN, WITH A SEMICOLON IN A CELL LABEL - which is a CMake list
#    separator and not a CSV one. file(STRINGS) escapes a `;` in the data, so
#    the lines come back one element per line; but a list is only a string and
#    every list() command that REBUILDS one drops that escaping. Dropping the
#    header with list(POP_FRONT) therefore shattered any row carrying a
#    semicolon into fragments, and the scan read a FRAGMENT's second-to-last
#    field - the same wrong-field defect the header fix was written for,
#    arriving through the fix itself. A label of `Shield 1, layer 2; inner`
#    splits into `0,"Shield 1, layer 2` and ` inner",...`; the first scores on
#    `"Shield 1`, and three files of zeros pass.
#
#    Two assertions, because the split shows in two places: the files must be
#    REPORTED, and the count in the report must be the number of data rows
#    rather than the number of fragments. Driven both ways - this fixture
#    passes the check with the header dropped by POP_FRONT and fails it with
#    the header skipped.
write_case(semicolon ""
  "0,\"Shield 1, layer 2; inner\",Steel,3.5,0,0\n1,Steel liner,Steel,3.5,0,0\n")
compare(semicolon code text)
if(code EQUAL 0)
  list(APPEND failures
    "four files of zeros passed because one cell label carries a semicolon - \
the rows were read as CMake list fragments and a fragment of the LABEL scored, \
so rule 3 is dead for any run whose labels contain one")
else()
  foreach(name deposition.csv photon_spectrum.csv neutron_spectrum.csv
               mesh_slice.csv)
    if(NOT text MATCHES "${name} has 2 data rows and not one non-zero")
      list(APPEND failures
        "${name} has 2 data rows, one of them carrying a semicolon in its cell \
label, and the report did not say so - a row split into fragments is counted \
twice and scanned in the wrong field. Output:\n${text}")
    endif()
  endforeach()
endif()

if(NOT failures STREQUAL "")
  string(REPLACE ";" "\n  - " report "${failures}")
  message(FATAL_ERROR
    "cross-thread CSV check's own rules failed:\n  - ${report}")
endif()

message(STATUS
  "cross-thread CSV check: the comparison, the non-zero rule on all four "
  "files - including with a semicolon in a cell label - and the "
  "chunks-over-threads arithmetic each made to fail")
