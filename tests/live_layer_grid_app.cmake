# Gridline - the Live layer grid in Clip Sources: the Live transport switches the window to the
# parent-pattern columns / channel-layer rows grid; a layer launches, another queues at its loop
# end, a queued launch cancels, a parent keeps an exact layer and replaces another, the row's
# style / MIDI transformations are saved, and Song / Pattern modes bring the list back.
#   cmake -DAPP=<gridline-app> -DDEMO=<demo.gridline.json> -DOUT=<dir> -P live_layer_grid_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")
set(ENV{GRIDLINE_NO_UPDATE_CHECK} "1")
set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/cfg")
set(ENV{HOME} "${OUT}/home")
file(MAKE_DIRECTORY "${OUT}/cfg" "${OUT}/home")
file(READ "${DEMO}" demo)
file(WRITE "${OUT}/fixture.gridline.json" "${demo}")

file(WRITE "${OUT}/in.txt" "5 layergrid mode live
10 plgeom
12 layergrid launch 0 0
20 layergrid state
24 layergrid launch 1 0
32 layergrid state
34 layergrid cancel 0
40 layergrid state
44 layergrid launch 0 p
50 layergrid state
54 layergrid launch 1 p
62 layergrid state
66 layergrid style 0 fill
67 layergrid transpose 0 12
68 layergrid reverse 0 1
69 layergrid subdiv 0 4
72 layergrid state
76 layergrid mode song
80 plgeom
84 layergrid mode pattern
88 plgeom
95 quit discard
")
execute_process(COMMAND "${APP}" "${OUT}/fixture.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size 1280x800 --show playlist
                        --frames 100 --screenshot "${OUT}/live.ppm" --dev-input "${OUT}/in.txt"
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 180)
file(WRITE "${OUT}/run.log" "${out}\n---- stderr ----\n${err}")
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "gridline-app failed (${rc}): ${err}\n${out}")
endif()

function(fail msg)
  message(FATAL_ERROR "FAIL: ${msg}\nOutput:\n${out}")
endfunction()
function(check msg)
  if(NOT (${ARGN}))
    fail("${msg}")
  endif()
  message(STATUS "ok - ${msg}")
endfunction()
# The livegrid block printed at <frame>.
function(state var frame)
  string(REGEX MATCH "layergrid frame ${frame} .*(\n  .*)*" block "${out}")
  set(${var} "${block}" PARENT_SCOPE)
endfunction()

# The grid replaces the list: parent pattern columns and channel rows.
check("Clip Sources draws the Live grid" "${out}" MATCHES "livegrid 1 rows [1-9][0-9]* cols [1-9][0-9]*")

state(st1 20)
string(REGEX MATCH "index 0 active ([0-9]+) queued 0" m "${st1}")
set(pat0 "${CMAKE_MATCH_1}")
check("a layer launches on its row (pattern ${pat0})" "${pat0}" GREATER 0)

state(st2 32)
string(REGEX MATCH "index 0 active ([0-9]+) queued ([0-9]+) qparent ([0-9]+) origin ([0-9]+) length ([0-9]+) qat ([0-9]+)" m "${st2}")
set(a2 "${CMAKE_MATCH_1}")
set(q2 "${CMAKE_MATCH_2}")
set(qp2 "${CMAKE_MATCH_3}")
set(o2 "${CMAKE_MATCH_4}")
set(len2 "${CMAKE_MATCH_5}")
set(qat2 "${CMAKE_MATCH_6}")
check("the playing layer stays while another waits" "${a2}" STREQUAL "${pat0}")
check("the other layer is queued (${q2})" "${q2}" GREATER 0)
check("it is an individual launch" "${qp2}" EQUAL 0)
check("it waits for the loop end (${qat2} from ${o2})" "${qat2}" GREATER_EQUAL "${o2}")
math(EXPR loopEnd "${o2} + ${len2}")
check("the queue is at the loop boundary" "${qat2}" EQUAL "${loopEnd}")

state(st3 40)
string(REGEX MATCH "index 0 active ([0-9]+) queued 0" m "${st3}")
check("a queued launch cancels" "${CMAKE_MATCH_1}" STREQUAL "${pat0}")

state(st4 50)
string(REGEX MATCH "index 0 active ([0-9]+) queued 0" m "${st4}")
check("a parent launch keeps its exact layer playing" "${CMAKE_MATCH_1}" STREQUAL "${pat0}")
check("the parent run is shown" "${st4}" MATCHES "parent pattern ${pat0} origin [0-9]+ length [0-9]+")

state(st5 62)
string(REGEX MATCH "index 0 active ([0-9]+) queued ([0-9]+) qparent ([0-9]+)" m "${st5}")
check("another parent queues its layer on the row" "${CMAKE_MATCH_1}" STREQUAL "${pat0}")
check("the queued source names its parent" "${CMAKE_MATCH_2}" STREQUAL "${CMAKE_MATCH_3}")
if("${CMAKE_MATCH_2}" STREQUAL "${pat0}")
  fail("the parent is the old one")
endif()
message(STATUS "ok - the parent is not the old one")

state(st6 72)
check("the row style is Fill" "${st6}" MATCHES "index 0 .* style 1 tr 12 rev 1 sub 4")

check("Song mode brings the source list back" "${out}" MATCHES "livegrid 0 rows 0 cols 0")
