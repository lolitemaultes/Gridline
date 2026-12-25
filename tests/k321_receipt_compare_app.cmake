# Gridline - K-321j (0.8.0): Track Receipt versions in the real app (the projects from
# gridline_track_receipt_fixture: "entered", and "compare", the same with the original used longer):
#   1. "Keep this version" keeps one version in the project; keeping it again at once keeps no second copy;
#      comparing with it shows no changes;
#   2. "Save as..." writes each format into the project's folder: .xml, .pdf, .csv and .json; the JSON is a
#      version ("receiptSnapshot": 1) naming files by name and SHA-256, never by path;
#   3. the "compare" project compared with the JSON saved from "entered": the song's seconds changed and
#      its tier crossed (over 15 s: tier 60), on the compare page;
#   4. a file that is not a saved Track Receipt is refused (the results stay).
#   cmake -DAPP=<gridline-app> -DFIXTURE=<gridline_track_receipt_fixture> -DOUT=<dir> -P k321_receipt_compare_app.cmake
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
  set(out "${o}" PARENT_SCOPE)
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
macro(has var re)
  if("${out}" MATCHES "${re}")
    set(${var} 1)
  else()
    set(${var} 0)
  endif()
endmacro()

# 1 + 2: keep, keep again, compare with it; save every format.
run(keep entered "20 receipt keep\n21 receipt keep\n24 receipt compare 0\n30 receipt page 2\n32 receipt saveas 0\n34 receipt saveas 1\n36 receipt saveas 2\n38 receipt saveas 3\n")
string(REGEX MATCHALL "receipt (keep|compare)[^\n]*" lines "${out}")
message(STATUS "${lines}")
has(kept1 "receipt keep frame 20: kept 1\n")
has(kept1b "receipt keep frame 21: kept 1\n")
has(same "receipt compare frame 24: page 3 songs 0 files 0\n")
check("kept1" "Keep this version keeps one version")
check("kept1b" "keeping it again at once keeps no second copy")
check("same" "compared with that version: the compare page, no changes")
foreach(ext xml pdf csv json)
  check("EXISTS \"${OUT}/proj/entered_trackreceipt.${ext}\"" "Save as writes the .${ext} beside the project")
endforeach()
set(json "")
if(EXISTS "${OUT}/proj/entered_trackreceipt.json")
  file(READ "${OUT}/proj/entered_trackreceipt.json" json)
endif()
string(FIND "${json}" "\"receiptSnapshot\": 1" isSnap)
string(REGEX MATCHALL "\"sha256\": \"[0-9a-f]+\"" hashes "${json}")
list(LENGTH hashes nHashes)
string(FIND "${json}" "${OUT}" hasPath)
check("isSnap GREATER -1" "the JSON is a Track Receipt version")
check("nHashes EQUAL 2" "the JSON knows both files by SHA-256 (${nHashes})")
check("hasPath EQUAL -1" "the JSON names no path")

# 3: the other project against the saved version.
run(cmp compare "20 receipt compare ${OUT}/proj/entered_trackreceipt.json\n")
string(REGEX MATCHALL "receipt compare[^\n]*" lines "${out}")
message(STATUS "${lines}")
has(page "receipt compare frame 20: page 3 songs 1 files 0\n")
has(cross "change 2 used 8500->15500 tier 15->60 cross 1 over 15 tier 60")
check("page" "the compare page shows one song changed, no file changed")
check("cross" "the song's seconds changed and it is now over 15 s: tier 60")

# 4: not a saved Track Receipt.
file(WRITE "${OUT}/proj/not-a-receipt.json" "{\"hello\": 1}\n")
run(bad compare "20 receipt compare ${OUT}/proj/not-a-receipt.json\n")
has(stays "receipt compare frame 20: page 2 songs 0 files 0\n")
check("stays" "a file that is not a saved Track Receipt is refused: the results stay")

message(STATUS "${passes} passed, ${failures} failed")
if(failures GREATER 0)
  message(FATAL_ERROR "${failures} of ${passes}+${failures} checks failed")
endif()
