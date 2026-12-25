# Gridline - K-524: the record set-up question in a shared project, two hidden apps over the app's real
# network path (isolated config and home each, SDL's dummy audio, no input device chosen):
#   1. Alex presses Record then Play with nothing armed: only Alex is asked; "Set up and record" arms a
#      mixer track and names it "Audio 1". The name is a song edit and reaches Sam's song; the arm and the
#      input stay on Alex's computer (collab/LocalState.h: record arm and inputs are local, so Sam's
#      computer never starts recording from Sam's microphone because Alex armed a track);
#   2. Sam has Record on and follows Alex's playhead: Alex's start rolls Sam's transport, and Sam is never
#      asked (a collaborator's start is not his own Record and Play).
#   cmake -DAPP=<gridline-app> -DOUT=<dir> -P k524_record_setup_collab_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")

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

foreach(who A B)
  file(MAKE_DIRECTORY "${OUT}/cfg${who}/gridline" "${OUT}/cfg${who}/home" "${OUT}/sentinel${who}")
  file(WRITE "${OUT}/cfg${who}/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true, \"ui.layout\": \"studio\", \"keys.profile\": \"studio\", \"ui.menuStyle\": \"studio\", \"record.window\": 2}}\n")
endforeach()

set(A "5 collab profile Alex
10 collab new \"${OUT}/Alex/Song\"
20 collab invite \"${OUT}/invite.txt\"
21 waitfor collab-invite-ready 30
30 waitfor collab-connected 120
31 waitfor collab-synced 60
32 waitfor \"file:${OUT}/b0.txt\" 150
33 recsetup enable
34 playmode song
35 recopt arm 1
36 recopt play
40 recsetup state
41 atitem \"Set up and record\"
42 down 0
43 up 0
50 recsetup state
51 waitfor collab-synced 60
52 collab report \"${OUT}/a1.json\"
53 waitfor \"file:${OUT}/b1.txt\" 150
54 recopt stop
55 waitfor never 1.5
60 quit discard
")
set(B "5 collab profile Sam
6 waitfor never 3
10 collab join \"${OUT}/invite.txt\" \"${OUT}/Sam/Song\"
11 waitfor collab-joined 120
12 waitfor never 2
13 recsetup enable
14 playmode song
15 recopt arm 1
16 collab follow
17 collab report \"${OUT}/b0.txt\"
20 waitfor \"file:${OUT}/a1.json\" 300
21 waitfor never 2
22 recsetup state
22 recsetup mixer 6
23 transport
24 collab report \"${OUT}/b1.txt\"
30 waitfor never 3
31 recsetup state
35 quit discard
")
file(WRITE "${OUT}/a.txt" "${A}")
file(WRITE "${OUT}/b.txt" "${B}")
execute_process(
  COMMAND ${CMAKE_COMMAND} -E env GRIDLINE_CONFIG_HOME=${OUT}/cfgB HOME=${OUT}/cfgB/home GRIDLINE_CRASH_TEST_SENTINEL=${OUT}/sentinelB
          sh -c "exec \"$0\" --hidden --no-ui-sounds --no-update-check --dev-input \"$1\" > \"$2\" 2>&1" "${APP}" "${OUT}/b.txt" "${OUT}/sam.out"
  COMMAND ${CMAKE_COMMAND} -E env GRIDLINE_CONFIG_HOME=${OUT}/cfgA HOME=${OUT}/cfgA/home GRIDLINE_CRASH_TEST_SENTINEL=${OUT}/sentinelA
          "${APP}" --hidden --no-ui-sounds --no-update-check --dev-input "${OUT}/a.txt"
  RESULTS_VARIABLE rcs OUTPUT_FILE "${OUT}/collab.out" ERROR_FILE "${OUT}/collab.err" TIMEOUT 600)
file(READ "${OUT}/collab.out" aout)
set(bout "")
if(EXISTS "${OUT}/sam.out")
  file(READ "${OUT}/sam.out" bout)
endif()
string(REGEX MATCH "recsetup frame 40: [^\n]*" a40 "${aout}")
string(REGEX MATCH "recsetup frame 50: [^\n]*(\n  armed [^\n]*)*" a50 "${aout}")
string(REGEX MATCH "recsetup frame 22: [^\n]*(\n  armed [^\n]*)*" b22 "${bout}")
string(REGEX MATCH "recsetup frame 31: [^\n]*" b31 "${bout}")
string(REGEX MATCH "transport frame 23: [^\n]*" bt "${bout}")
check("a40 MATCHES \"asking 1 stopped 1 asks 1 \"" "Alex (who pressed Record and Play) is asked: ${a40}")
check("a50 MATCHES \"last setup playing 1 record 1 \" AND a50 MATCHES \"\n  armed ([0-9]+) .Audio 1. armed 1 input 0 stereo 1\"" "Alex's set-up armed a track and his transport rolls: ${a50}")
set(ai "${CMAKE_MATCH_1}")
check("bout MATCHES \"collab follow frame 16: [1-9]\"" "Sam follows Alex's playhead")
check("bt MATCHES \"playing 1\"" "Alex's start rolled Sam's transport: ${bt}")
check("b22 MATCHES \"asking 0 .* asks 0 .* playing 1 record 1 \"" "Sam, with Record on, is never asked for a collaborator's start: ${b22}")
string(REGEX MATCH "recsetup mixer frame 22: [^\n]*" bm "${bout}")
check("ai STREQUAL \"6\" AND bm MATCHES \": 6 .Audio 1. armed 0 input -1\"" "the set-up edit (the name) reached Sam's song; the arm and input stayed Alex's own: ${bm}")
check("b31 MATCHES \"asks 0 \"" "Sam is still never asked: ${b31}")
check("rcs STREQUAL \"0;0\"" "both apps quit cleanly (${rcs})")

message(STATUS "k524_record_setup_collab_app: ${passes} passed, ${failures} failed")
if(failures GREATER 0)
  message(FATAL_ERROR "k524_record_setup_collab_app: ${failures} failed")
endif()
file(REMOVE_RECURSE "${OUT}")
