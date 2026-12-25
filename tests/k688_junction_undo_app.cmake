# Gridline - K-688: undo in a Junction of a collaborative project. Two hidden app windows over the app's real network path:
# Sam has the plugin's own window open (so that computer writes the plugin's state into the project as it follows Alex).
#   1. Alex turns a value in the plugin's interface: undo and redo take it back and bring it again, for both;
#   2. Sam puts another value of the plugin on the Junction's Panel and closes the window: Alex's undo still works, and
#      Sam's change stays;
#   3. the state saved for the plugin is the one it has after the undo, so the project opens again like that.
#   4. K-699: Alex adds an installed plugin, undoes it, brings it back and undoes it again: it is gone, for both.
#   cmake -DAPP=<gridline-app> -DDEMO=<test_song.gridline.json> -DCLAP=<GridlineTest.clap> -DOUT=<dir> -P k688_junction_undo_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_QUIET_WINDOWS} "1")
set(ENV{GRIDLINE_TEST_PLAIN_GUI} "1")
configure_file("${DEMO}" "${OUT}/song.gridline.json" COPYONLY)
foreach(who A B)
  file(MAKE_DIRECTORY "${OUT}/cfg${who}/gridline" "${OUT}/home${who}")
  file(WRITE "${OUT}/cfg${who}/gridline/settings.json" "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true}}\n")
endforeach()
file(WRITE "${OUT}/a.txt" "5 collab profile Alex
6 toasts clear
7 plugwin scan clap ${CLAP}
8 plugwin inst 0 gl.patcher
14 junction add clap:org.gridline.test.synth
20 collab new \"${OUT}/Alex/Song\"
30 collab invite \"${OUT}/invite.txt\"
31 waitfor collab-invite-ready 60
40 waitfor collab-connected 240
41 waitfor collab-synced 120
42 plugwin chan 0
50 junction value last 0
51 waitfor \"file:${OUT}/b0.json\" 300
60 junction cc 20 127
61 waitfor never 4
62 waitfor collab-synced 120
63 junction value last 0
70 undo
71 waitfor never 4
72 waitfor collab-synced 120
73 junction value last 0
74 collab report \"${OUT}/a1.json\"
75 waitfor \"file:${OUT}/b1.json\" 300
80 redo
81 waitfor never 4
82 waitfor collab-synced 120
83 junction value last 0
84 collab report \"${OUT}/a2.json\"
85 waitfor \"file:${OUT}/b2.json\" 300
86 waitfor collab-synced 120
90 undo
91 waitfor never 4
92 waitfor collab-synced 120
93 junction value last 0
94 junction dump
200 junction add clap:org.gridline.test.synth
201 waitfor never 2
202 waitfor collab-synced 120
203 junction dump
210 undo
211 waitfor never 2
212 waitfor collab-synced 120
213 junction dump
220 redo
221 waitfor never 2
222 waitfor collab-synced 120
223 junction dump
230 undo
231 waitfor never 2
232 waitfor collab-synced 120
233 junction dump
295 collab report \"${OUT}/a3.json\"
296 waitfor \"file:${OUT}/b3.json\" 300
300 quit discard
")
file(WRITE "${OUT}/b.txt" "5 collab profile Sam
6 toasts clear
7 plugwin scan clap ${CLAP}
10 collab join \"${OUT}/invite.txt\" \"${OUT}/Sam/Song\"
11 waitfor collab-joined 240
12 waitfor collab-synced 120
13 waitfor never 2
14 plugwin chan 0
30 junction open 19
40 junction value 19 0
41 collab report \"${OUT}/b0.json\"
42 waitfor \"file:${OUT}/a1.json\" 300
43 waitfor never 2
50 junction value 19 0
51 collab report \"${OUT}/b1.json\"
52 waitfor \"file:${OUT}/a2.json\" 300
53 waitfor never 2
60 junction value 19 0
61 junction expose 19 1
62 waitfor never 4
63 junction dump
64 plugwin close
65 waitfor collab-synced 120
66 collab report \"${OUT}/b2.json\"
67 waitfor \"file:${OUT}/a3.json\" 300
68 waitfor never 2
69 plugwin chan 0
70 junction value 19 0
71 junction dump
72 collab report \"${OUT}/b3.json\"
73 waitfor never 1
80 quit discard
")
execute_process(
  COMMAND ${CMAKE_COMMAND} -E env GRIDLINE_CONFIG_HOME=${OUT}/cfgA HOME=${OUT}/homeA
          sh -c "exec \"$0\" \"$1\" --hidden --no-ui-sounds --no-update-check --size 1440x900 --dev-input \"$2\" > \"$3\" 2>&1" "${APP}" "${OUT}/song.gridline.json" "${OUT}/a.txt" "${OUT}/a.out"
  COMMAND ${CMAKE_COMMAND} -E env GRIDLINE_CONFIG_HOME=${OUT}/cfgB HOME=${OUT}/homeB
          "${APP}" --hidden --no-ui-sounds --no-update-check --size 1440x900 --dev-input "${OUT}/b.txt"
  RESULTS_VARIABLE rcs OUTPUT_FILE "${OUT}/b.out" ERROR_FILE "${OUT}/b.err" TIMEOUT 1500)
if(NOT rcs STREQUAL "0;0")
  message(FATAL_ERROR "FAIL: exit codes ${rcs}")
endif()
foreach(who a b)
  file(READ "${OUT}/${who}.out" out)
  string(REGEX MATCHALL "junction value [a-z0-9]+ 0 = [-0-9.]+" ${who} "${out}")
  string(REGEX REPLACE "junction value [a-z0-9]+ 0 = " "" ${who} "${${who}}")
endforeach()
if(NOT a STREQUAL "0.5000;1.0000;0.5000;1.0000;0.5000")
  message(FATAL_ERROR "FAIL: Alex's value: at first, turned, undone, redone, undone: ${a}")
endif()
if(NOT b STREQUAL "0.5000;0.5000;1.0000;0.5000")
  message(FATAL_ERROR "FAIL: Sam's value: at first, undone, redone, undone by Alex: ${b}")
endif()
message(STATUS "ok - undo and redo of a value turned in a plugin in a Junction work for both, while the other has its window open")
foreach(who a b)
  file(READ "${OUT}/${who}.out" out)
  string(REGEX MATCHALL "controls [0-9]+" knobs "${out}")
  list(GET knobs -1 knobs)
  if(NOT knobs STREQUAL "controls 9")
    message(FATAL_ERROR "FAIL: Sam's knob on the Panel did not survive Alex's undo (${who})")
  endif()
endforeach()
message(STATUS "ok - what Sam put on the Panel stays")
file(READ "${OUT}/a.out" out)
string(REGEX MATCHALL "junction modules [0-9]+" there "${out}")
string(REPLACE "junction modules " "" there "${there}")
if(NOT there STREQUAL "4;5;4;5;4")
  message(FATAL_ERROR "FAIL: Alex's modules before, with a plugin added, undone, redone, undone: ${there}")
endif()
file(READ "${OUT}/b.out" out)
string(REGEX MATCHALL "junction modules [0-9]+" there "${out}")
if(NOT there MATCHES "junction modules 4$")
  message(FATAL_ERROR "FAIL: Sam still has the plugin that Alex took back: ${there}")
endif()
message(STATUS "ok - an installed plugin added, undone, redone and undone again is gone, for both")
# The plugin's state in the saved projects is the one the plugin has now (as printed at the end).
string(REGEX MATCHALL "instance clap1:[A-Za-z0-9+/=]+" states "${out}")
list(GET states 0 before)
list(GET states -1 now)
list(GET states -2 turned)
if(NOT now STREQUAL before OR now STREQUAL turned)
  message(FATAL_ERROR "FAIL: the plugin's state: ${states}")
endif()
string(REPLACE "instance " "" now "${now}")
foreach(who Alex Sam)
  file(READ "${OUT}/${who}/Song/Song.gridline" song)
  string(FIND "${song}" "${now}" at)
  if(at EQUAL -1)
    message(FATAL_ERROR "FAIL: ${who}'s project keeps a state of the plugin from before the undo")
  endif()
endforeach()
message(STATUS "ok - the saved state is the one after the undo")
