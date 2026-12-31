# Gridline - K-688: installed plugins inside a Junction, each with 2 MB of saved data. Their data is looked at once per
# change of the song, for all of them together: not once per plugin in every frame. In the real app, hidden, with one and
# with four of the in-tree test plugin in a mixer slot's Junction, stopped and playing. (That edits, undo and redo reach
# the plugin and the song: k7_junction_hosted_app.)
#   cmake -DAPP=<gridline-app> -DDEMO=<test_song.gridline.json> -DCLAP=<GridlineTest.clap> -DOUT=<dir> -P k688_junction_reads_app.cmake
cmake_minimum_required(VERSION 3.19)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/gridline" "${OUT}/home")
file(WRITE "${OUT}/gridline/settings.json" "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true}}\n")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_QUIET_WINDOWS} "1")
set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}")
set(ENV{HOME} "${OUT}/home")
file(READ "${DEMO}" demo)
string(REPEAT "QUJD" 524288 blob)  # 2 MB
file(WRITE "${OUT}/input.txt" "5 toasts clear
8 plugwin scan clap ${CLAP}
60 plugwin reads
100 plugwin reads
101 tempo 131
110 plugwin reads
111 undo
120 plugwin reads
122 quit discard
")
set(failures 0)
macro(check msg)
  if(${ARGN})
    message(STATUS "ok - ${msg}")
  else()
    message(SEND_ERROR "FAIL: ${msg}")
    math(EXPR failures "${failures} + 1")
  endif()
endmacro()
foreach(count 1 4)
  set(nodes "")
  foreach(i RANGE 1 ${count})
    math(EXPR id "15 + ${i}")  # (the first ids are the Junction's own in and out)
    math(EXPR x "${i} * 200")
    if(nodes)
      string(APPEND nodes ",")
    endif()
    string(APPEND nodes "{\\\"id\\\":${id},\\\"type\\\":\\\"clap:org.gridline.test.gain\\\",\\\"params\\\":[],\\\"data\\\":\\\"@BLOB@\\\",\\\"x\\\":${x},\\\"y\\\":0}")
  endforeach()
  set(graph "{\\\"v\\\":3,\\\"next\\\":30,\\\"io\\\":[0,0,1200,0],\\\"nodes\\\":[${nodes}],\\\"links\\\":[]}")
  string(JSON song SET "${demo}" mixer 1 slots 0 plugin "{\"type\":\"gl.patcherfx\",\"params\":[],\"data\":\"@GRAPH@\"}")
  string(REPLACE "@GRAPH@" "${graph}" song "${song}")
  string(REPLACE "@BLOB@" "${blob}" song "${song}")
  file(WRITE "${OUT}/song${count}.gridline.json" "${song}")
  foreach(play "stopped" "playing")
    set(arg "")
    if(play STREQUAL "playing")
      set(arg "--play")
    endif()
    execute_process(COMMAND "${APP}" "${OUT}/song${count}.gridline.json" ${arg} --hidden --no-ui-sounds --no-update-check --fixed-dt 16 --size 1440x900
                            --frames 140 --dev-input "${OUT}/input.txt"
                    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 200)
    file(WRITE "${OUT}/run${count}-${play}.log" "${out}\n---- stderr ----\n${err}")
    if(NOT rc EQUAL 0)
      message(FATAL_ERROR "FAIL: gridline-app exited with ${rc}:\n${err}")
    endif()
    foreach(f 60 100 110 120)
      set(c${f} -1)
      set(r${f} -1)
      if(out MATCHES "plugwin frame ${f}: junctions compared ([0-9]+) read ([0-9]+)")
        set(c${f} ${CMAKE_MATCH_1})
        set(r${f} ${CMAKE_MATCH_2})
      endif()
    endforeach()
    set(who "${count} plugin(s), ${play}")
    check("${who}: the Junction is read once at the start (${r60})" r60 EQUAL 1)
    check("${who}: not looked at again in 40 frames without a change (${c100})" c100 EQUAL 0 AND r100 EQUAL 0)
    check("${who}: looked at once after an edit elsewhere, and not read again (${c110}, ${r110})" c110 EQUAL 1 AND r110 EQUAL 0)
    check("${who}: the same after its undo (${c120}, ${r120})" c120 EQUAL 1 AND r120 EQUAL 0)
  endforeach()
endforeach()
# Braid, with the built-in device beside them open and the others closed: its card and picture read the same copy.
file(WRITE "${OUT}/gridline/settings.json" "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true}}\n")
file(WRITE "${OUT}/input.txt" "5 toasts clear
8 plugwin scan clap ${CLAP}
10 layout open Device chain
12 parts chain resize 1300 600
20 parts braid on
40 parts braid open s0/16
79 parts braid state
80 plugwin reads
120 plugwin reads
122 quit discard
")
file(READ "${OUT}/song4.gridline.json" song)
string(REPLACE "\\\"id\\\":16,\\\"type\\\":\\\"clap:org.gridline.test.gain\\\",\\\"params\\\":[],\\\"data\\\":\\\"${blob}\\\"" "\\\"id\\\":16,\\\"type\\\":\\\"gl.filter\\\",\\\"params\\\":[]" song "${song}")
file(WRITE "${OUT}/song4.gridline.json" "${song}")
execute_process(COMMAND "${APP}" "${OUT}/song4.gridline.json" --hidden --no-ui-sounds --no-update-check --fixed-dt 16 --size 1440x900
                        --frames 140 --dev-input "${OUT}/input.txt"
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 200)
file(WRITE "${OUT}/braid.log" "${out}\n---- stderr ----\n${err}")
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "FAIL: gridline-app exited with ${rc}:\n${err}")
endif()
check("Braid: the filter's card is open" out MATCHES "open=s0/16 " AND out MATCHES "dev s0/16 Filter ")
set(seen "none")
if(out MATCHES "plugwin frame 120: junctions compared ([0-9]+) read ([0-9]+)")
  set(seen "${CMAKE_MATCH_1} ${CMAKE_MATCH_2}")
endif()
check("Braid, a card open: not looked at again in 40 frames without a change (compared and read: ${seen})" seen STREQUAL "0 0")
# The Junction's own editor open.
file(WRITE "${OUT}/input.txt" "5 toasts clear
8 plugwin scan clap ${CLAP}
70 junction dump
80 plugwin reads
120 plugwin reads
121 tempo 131
130 plugwin reads
132 quit discard
")
execute_process(COMMAND "${APP}" "${OUT}/song4.gridline.json" --fx 1 0 --hidden --no-ui-sounds --no-update-check --fixed-dt 16 --size 1440x900
                        --frames 150 --dev-input "${OUT}/input.txt"
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 200)
file(WRITE "${OUT}/editor.log" "${out}\n---- stderr ----\n${err}")
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "FAIL: gridline-app exited with ${rc}:\n${err}")
endif()
check("the Junction's editor is open with its four devices" out MATCHES "junction modules 4 ")
set(still "none")
set(edited "none")
if(out MATCHES "plugwin frame 120: junctions compared ([0-9]+) read ([0-9]+)")
  set(still "${CMAKE_MATCH_1} ${CMAKE_MATCH_2}")
endif()
if(out MATCHES "plugwin frame 130: junctions compared ([0-9]+) read ([0-9]+)")
  set(edited "${CMAKE_MATCH_1} ${CMAKE_MATCH_2}")
endif()
check("the Junction's editor: not looked at again in 40 frames without a change (compared and read: ${still})" still STREQUAL "0 0")
check("the Junction's editor: once more by it and once for its devices after an edit elsewhere (${edited})" edited STREQUAL "2 0")
file(REMOVE "${OUT}/song1.gridline.json" "${OUT}/song4.gridline.json")
if(failures GREATER 0)
  message(FATAL_ERROR "${failures} checks failed")
endif()
