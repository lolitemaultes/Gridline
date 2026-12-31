# Gridline - K-321i (0.8.0): listening for licensed samples in the real app (gridline_track_receipt_fixture
# "listen": "loop 7.wav" is 6-10 s of a Tracklib stem played 2 semitones up; the stem is in a folder of
# licensed samples, not in the project):
#   1. off by default: Calculate proposes nothing (the index is built all the same);
#   2. on: Calculate proposes the stem for "loop 7.wav" (the part, its pitch, how sure), and counts
#      nothing for it yet;
#   3. "Use this": the song counts that part of the stem;
#   4. "Not this": it counts for none again, and Calculate does not offer it again.
#   cmake -DAPP=<gridline-app> -DFIXTURE=<gridline_track_receipt_fixture> -DOUT=<dir> -P k321_receipt_listen_app.cmake
cmake_minimum_required(VERSION 3.18)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_NO_NETWORK} "1")
set(ENV{GRIDLINE_TRACK_RECEIPT_DEMO} "results")
set(cfg "${OUT}/cfg")
file(MAKE_DIRECTORY "${cfg}/gridline" "${cfg}/home")
set(ENV{GRIDLINE_CONFIG_HOME} "${cfg}")
set(ENV{HOME} "${cfg}/home")
execute_process(COMMAND "${FIXTURE}" "${OUT}/proj" listen RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE err)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "fixture failed (${rc}): ${err}${o}")
endif()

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
macro(run listen)
  file(WRITE "${cfg}/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layout\": \"studio\", ${listen}\"receipt.licensedFolder\": \"${OUT}/proj/licensed\"}}\n")
  execute_process(COMMAND "${APP}" "${OUT}/proj/listen.json" --hidden --no-ui-sounds --no-update-check --size 1440x1200 --frames 460 --dev-input "${OUT}/in.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 400)
  file(APPEND "${OUT}/app.log" "${out}\n${err}\n")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "gridline-app failed (${rc}): ${err}\n${out}")
  endif()
  string(REGEX MATCHALL "receipt (index|match|calculate)[^\n]*" lines "${out}")
  message(STATUS "${lines}")
endmacro()

# 1. Off (the default): the index is built, Calculate proposes nothing.
file(WRITE "${OUT}/in.txt" "5 receipt index\n60 receipt indexstate\n62 receipt calculate\n250 receipt matches\n")
run("")
has(indexed "receipt indexstate frame 60: running 0 files 1")
has(offNone "receipt matches frame 250: 0 songs 0")
check("indexed" "the licensed folder's index: its one file")
check("offNone" "off by default: Calculate proposes nothing")

# 2-4. On.
file(WRITE "${OUT}/in.txt" "62 receipt calculate\n250 receipt matches\n252 receipt match use 0\n256 receipt matches\n258 receipt match reject 0\n262 receipt matches\n264 receipt calculate\n450 receipt matches\n")
run("\"receipt.listenForLicensed\": true, ")
set(stem "\"Test Artist-Made Up Song-Master--120.00bpm-Am-.Clearance Required..wav\"")
has(proposed "receipt match frame 250: ${stem} proposed 0.0[0-9]-3.[3-6][0-9] of 6.[01][0-9]-(9.[89]|10.0)[0-9] semitones 2.0 score 0.9[0-9]\nreceipt matches frame 250: 1 songs 0")
has(used "receipt match frame 252: ${stem} used[^\n]*\nreceipt matches frame 252: 1 songs 1\nreceipt matchsong \"Test Artist-Made Up Song\": used 6.[01][0-9]-(9.[89]|10.0)[0-9]")
has(rejected "receipt match frame 258: ${stem} rejected[^\n]*\nreceipt matches frame 258: 1 songs 0")
has(notAgain "receipt match frame 450: ${stem} rejected[^\n]*\nreceipt matches frame 450: 1 songs 0")
check("proposed" "on: 6-10 s of the stem, 2 semitones up, at least 90 % sure, proposed and not counted yet")
check("used" "Use this: the song counts 6-10 s of the stem")
check("rejected" "Not this: it counts for none")
check("notAgain" "and Calculate does not offer it again")

message(STATUS "${passes} passed, ${failures} failed")
if(failures GREATER 0)
  message(FATAL_ERROR "${failures} of ${passes}+${failures} checks failed")
endif()
