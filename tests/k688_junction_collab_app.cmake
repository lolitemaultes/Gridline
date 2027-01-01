# Gridline - K-688: the shared copy of a Junction's data in a collaborative project. Two hidden app windows over the app's
# real network path: Alex works on an installed plugin in a Junction while Sam has that plugin's own window open.
#   1. Alex's edit in the plugin reaches Sam's copy; 2. so does a second one;
#   3. Alex replaces the Junction: Sam's device is gone and its window closed.
#   cmake -DAPP=<gridline-app> -DDEMO=<test_song.gridline.json> -DCLAP=<GridlineTest.clap> -DOUT=<dir> -P k688_junction_collab_app.cmake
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
61 waitfor never 3
62 waitfor collab-synced 120
63 junction value last 0
64 collab report \"${OUT}/a1.json\"
65 waitfor \"file:${OUT}/b1.json\" 300
70 junction cc 20 0
71 waitfor never 2
72 waitfor collab-synced 120
73 junction value last 0
74 collab report \"${OUT}/a2.json\"
75 waitfor \"file:${OUT}/b2.json\" 300
80 plugwin inst 0 gl.sampler
81 waitfor never 2
82 waitfor collab-synced 120
83 collab report \"${OUT}/a3.json\"
84 waitfor \"file:${OUT}/b3.json\" 300
90 quit discard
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
40 plugwin info
41 junction value 19 0
42 collab report \"${OUT}/b0.json\"
43 waitfor \"file:${OUT}/a1.json\" 300
44 waitfor never 3
50 junction value 19 0
51 collab report \"${OUT}/b1.json\"
52 waitfor \"file:${OUT}/a2.json\" 300
53 waitfor never 3
60 junction value 19 0
61 plugwin info
62 collab report \"${OUT}/b2.json\"
63 waitfor \"file:${OUT}/a3.json\" 300
64 waitfor never 3
70 junction value 19 0
71 plugwin info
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
string(REGEX MATCHALL "plugwin frame [0-9]+: [0-9]+ windows" windows "${out}")
string(REGEX REPLACE "plugwin frame [0-9]+: ([0-9]+) windows" "\\1" windows "${windows}")
if(NOT a STREQUAL "0.5000;1.0000;0.0000")
  message(FATAL_ERROR "FAIL: Alex's value: ${a}")
endif()
if(NOT b STREQUAL "0.5000;1.0000;0.0000;-1.0000")
  message(FATAL_ERROR "FAIL: Sam's value at first, after Alex's two edits, after the Junction was replaced: ${b}")
endif()
message(STATUS "ok - Sam's device follows Alex's edits, and is gone with the Junction")
if(NOT windows STREQUAL "1;1;0")
  message(FATAL_ERROR "FAIL: the plugin's own windows on Sam's side: ${windows}")
endif()
message(STATUS "ok - its window on Sam's side stays open meanwhile and closes with the Junction")
