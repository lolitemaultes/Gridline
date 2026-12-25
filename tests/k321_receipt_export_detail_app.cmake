# Gridline - K-321k (0.8.0): "Include how each sample is used" at the foot of the Track Receipt's Save as menu, in the
# real app (the fixture's "entered" and "compare" projects):
#   1. off by default: Save as writes the spreadsheet and the CSV without the detail;
#   2. ticked (`receipt detail 1`, as the menu item): the spreadsheet has the detail columns and the Not measured
#      sheet, the CSV the detail columns, the PDF says how each sample is used; no Changes sheet without a comparison;
#   3. with a comparison open (the "compare" project against the JSON saved from "entered"): a Changes sheet naming
#      what it compares with, and the CSV's Changes section;
#   4. unticked again: the spreadsheet is the same bytes as the first one saved with it off.
#   cmake -DAPP=<gridline-app> -DFIXTURE=<gridline_track_receipt_fixture> -DOUT=<dir> -P k321_receipt_export_detail_app.cmake
cmake_minimum_required(VERSION 3.18)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_NO_NETWORK} "1")
set(ENV{GRIDLINE_TRACK_RECEIPT_DEMO} "results")
set(cfg "${OUT}/cfg")
file(MAKE_DIRECTORY "${cfg}/gridline" "${cfg}/home")
file(WRITE "${cfg}/gridline/settings.json"
     "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layout\": \"studio\"}}\n")
set(ENV{GRIDLINE_CONFIG_HOME} "${cfg}")
set(ENV{HOME} "${cfg}/home")

foreach(kind entered compare)
  execute_process(COMMAND "${FIXTURE}" "${OUT}/proj" ${kind} "${cfg}/gridline" RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE err)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "fixture ${kind} failed (${rc}): ${err}${o}")
  endif()
endforeach()

function(run tag project script)
  file(WRITE "${OUT}/${tag}.txt" "${script}")
  execute_process(COMMAND "${APP}" "${OUT}/proj/${project}.json" --hidden --no-ui-sounds --no-update-check --size 1440x1200 --frames 60
                          --dev-input "${OUT}/${tag}.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE err TIMEOUT 300)
  file(WRITE "${OUT}/${tag}.log" "${o}\n${err}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${tag}: gridline-app failed (${rc}): ${err}\n${o}")
  endif()
endfunction()

set(failures 0)
set(passes 0)
macro(check cond msg)
  cmake_language(EVAL CODE "if(${cond})\n set(_ok 1)\nelse()\n set(_ok 0)\nendif()")
  if(_ok)
    math(EXPR passes "${passes} + 1")
    message(STATUS "ok - ${msg}")
  else()
    math(EXPR failures "${failures} + 1")
    message(STATUS "FAIL - ${msg}")
  endif()
endmacro()
function(slurp var path)
  set(t "")
  if(EXISTS "${path}")
    file(READ "${path}" t)
  endif()
  set(${var} "${t}" PARENT_SCOPE)
endfunction()
function(contains var text what)
  string(FIND "${text}" "${what}" i)
  if(i GREATER -1)
    set(${var} 1 PARENT_SCOPE)
  else()
    set(${var} 0 PARENT_SCOPE)
  endif()
endfunction()
set(base "${OUT}/proj/entered_trackreceipt")
set(cmp "${OUT}/proj/compare_trackreceipt")

# 1. Off by default.
run(off entered "30 receipt saveas 0\n32 receipt saveas 2\n34 receipt saveas 3\n")
slurp(x "${base}.xml")
slurp(c "${base}.csv")
file(COPY_FILE "${base}.xml" "${OUT}/off.xml" ONLY_IF_DIFFERENT)
contains(x1 "${x}" "Plays in song (s)")
contains(c1 "${c}" "Plays in song (s)")
contains(n1 "${x}" "<Worksheet ss:Name=\"Not measured\">")
string(LENGTH "${x}" xl)
string(LENGTH "${c}" cl)
check("NOT x1 AND NOT n1 AND xl GREATER 0" "off by default: the spreadsheet without the detail")
check("NOT c1 AND cl GREATER 0" "off by default: the CSV without the detail")

# 2. Ticked.
run(on entered "28 receipt detail 1\n30 receipt saveas 0\n32 receipt saveas 1\n34 receipt saveas 2\n")
slurp(x "${base}.xml")
slurp(c "${base}.csv")
contains(x1 "${x}" "Plays in song (s)")
contains(n1 "${x}" "<Worksheet ss:Name=\"Not measured\">")
contains(ch "${x}" "<Worksheet ss:Name=\"Changes\">")
contains(c1 "${c}" "Measured,Plays in song (s),Heard (s),Licence based on,Source")
check("x1 AND n1" "ticked: the spreadsheet has the detail columns and the Not measured sheet")
check("NOT ch" "ticked: no Changes sheet without a comparison")
check("c1" "ticked: the CSV's detail columns follow its old ones")
execute_process(COMMAND pdftotext "${base}.pdf" - OUTPUT_VARIABLE ptext RESULT_VARIABLE prc ERROR_QUIET)
if(prc EQUAL 0)
  contains(p1 "${ptext}" "How each sample is used")
  check("p1" "ticked: the PDF says how each sample is used")
else()
  file(SIZE "${base}.pdf" psize)
  check("psize GREATER 1000" "ticked: the PDF is written (no pdftotext here to read it)")
endif()

# 3. With a comparison open: the "compare" project against the JSON saved from "entered".
run(changes compare "24 receipt compare ${base}.json\n28 receipt detail 1\n30 receipt saveas 0\n32 receipt saveas 2\n")
slurp(x "${cmp}.xml")
slurp(c "${cmp}.csv")
contains(ch "${x}" "<Worksheet ss:Name=\"Changes\">")
contains(since "${x}" "Changes since entered_trackreceipt.json")
contains(cc "${c}" "Change,Song or file,What,Before,After")
check("ch AND since" "with a comparison open: a Changes sheet naming what it compares with")
check("cc" "with a comparison open: the CSV's Changes section")

# 4. Unticked again: the same bytes as with it off.
run(again entered "28 receipt detail 0\n30 receipt saveas 0\n")
file(SHA256 "${OUT}/off.xml" h0)
file(SHA256 "${base}.xml" h1)
check("h0 STREQUAL h1" "unticked again: the spreadsheet as with it off")

message(STATUS "${passes} passed, ${failures} failed")
if(failures GREATER 0)
  message(FATAL_ERROR "Track Receipt export detail: ${failures} failed")
endif()
