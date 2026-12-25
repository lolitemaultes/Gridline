# Gridline - K-321 d: Loupe keeps the Track Receipt's trail through its edits, in the real app (hidden,
# isolated config and HOME, SDL's dummy audio driver, real SDL keys). A file opened in Loupe (the
# browser's Edit in Loupe) names its own seconds; Ctrl+X on 0.2 .. 0.4 s cuts that part, and the
# version shown maps its trail through the cut (0 .. 0.2 s and 0.4 .. 0.8 s of the file, one after
# the other); the version saved for it carries that trail beside it; undo brings the file's own
# trail back and redo the cut's.
#   cmake -DAPP=<gridline-app> -DDEMO=<song.gridline.json> -DOUT=<dir> -P k321d_loupe_trail_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/home" "${OUT}/cfg")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")
set(ENV{HOME} "${OUT}/home")
set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/cfg")
set(ENV{GRIDLINE_CACHE_DIR} "${OUT}/cache")
file(READ "${DEMO}" demo)
file(WRITE "${OUT}/fixture.gridline.json" "${demo}")
get_filename_component(src "${DEMO}" DIRECTORY)
configure_file("${src}/../../assets/sounds/classic/open.wav" "${OUT}/Snap.wav" COPYONLY)  # 0.8 s, 48 kHz

function(check msg)
  if(NOT (${ARGN}))
    message(FATAL_ERROR "FAIL: ${msg}\nOutput:\n${out}")
  endif()
  message(STATUS "ok - ${msg}")
endfunction()

file(WRITE "${OUT}/edit.txt" "6 loupe file \"${OUT}/Snap.wav\"
30 loupe trail
32 loupe sel 9600 19200
34 sdlkey x down ctrl
35 sdlkey x up ctrl
90 loupe trail
92 loupe undo
150 loupe trail
152 loupe redo
210 loupe trail
")
execute_process(COMMAND "${APP}" "${OUT}/fixture.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size 1440x900 --frames 230
                        --dev-input "${OUT}/edit.txt"
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 240)
file(WRITE "${OUT}/edit.out" "${out}")
check("gridline-app ran (${rc}): ${err}" rc EQUAL 0)
check("Edit in Loupe opened the file" out MATCHES "loupe file: opened")
string(REGEX MATCHALL "loupe trail: [^\n]*" trails "${out}")
list(LENGTH trails n)
check("four trail lines (${n})" n EQUAL 4)
list(GET trails 0 t0)
list(GET trails 1 t1)
list(GET trails 2 t2)
list(GET trails 3 t3)
set(whole "maps 1 complete 1 \\[Snap.wav 0.000 0.800 <- 0.000 0.800\\]$")
set(cut "maps 1 complete 1 \\[Snap.wav 0.000 0.200 <- 0.000 0.200\\] \\[Snap.wav 0.200 0.600 <- 0.400 0.800\\]$")
check("the file opened names its own seconds (${t0})" t0 MATCHES "frames 38400 .*${whole}")
check("Ctrl+X maps the trail through the cut (${t1})" t1 MATCHES "frames 28800 .*${cut}")
string(REGEX MATCH "committed (.+) maps -?[0-9]" _ "${t1}")
set(saved "${CMAKE_MATCH_1}")
check("the cut is saved as a version of its own (${saved})" EXISTS "${saved}" AND NOT saved MATCHES "Snap.wav$")
set(side "")
if(EXISTS "${saved}.origin.json")
  file(READ "${saved}.origin.json" side)
endif()
check("... with its trail beside it (${side})" side MATCHES "Snap.wav" AND side MATCHES "\"gridlineOrigin\": *2")
check("undo brings the file's own trail back (${t2})" t2 MATCHES "frames 38400 .*${whole}")
check("redo brings the cut's trail back (${t3})" t3 MATCHES "frames 28800 .*${cut}")
