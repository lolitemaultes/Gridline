# Gridline - K-479 P6b: Capture what I just played in a shared project, two hidden apps over the app's real network
# path (isolated config and home each, SDL's dummy audio, a stand-in MIDI keyboard each: GRIDLINE_TEST_MIDI=fake):
#   1. Alex (the admin) plays two notes and captures: one undo step "Capture 2 notes"; the notes reach Sam's song (the
#      capture is an ordinary edit); Alex's undo takes them back for Sam too;
#   2. Sam captures what he played (his own played log: Alex's notes were never sent to him as played): his take
#      reaches Alex's song;
#   3. the played log itself never travels: neither app's shared folder holds a played event (the op log and the
#      project hold notes, never the log);
#   4. Alex removes Sam; Sam captures what he plays after: one undo step on his own computer, never in Alex's song, and
#      nothing new in Sam's shared folder.
#   cmake -DAPP=<gridline-app> -DOUT=<dir> -P k479_collab_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")
set(ENV{GRIDLINE_TEST_MIDI} "fake")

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
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true, \"ui.layout\": \"studio\", \"keys.profile\": \"studio\", \"ui.menuStyle\": \"studio\"}}\n")
  file(WRITE "${OUT}/cfg${who}/gridline/midi.json"
       "{\"inputs\": [{\"name\": \"K479 Keys ${who}\", \"enabled\": 1, \"port\": 0, \"controller\": \"\", \"notes\": 1}]}\n")
endforeach()

set(A "5 collab profile Alex
10 collab new \"${OUT}/Alex/Song\"
20 collab invite \"${OUT}/invite.txt\"
21 waitfor collab-invite-ready 30
30 waitfor collab-connected 120
31 waitfor collab-synced 60
32 waitfor \"file:${OUT}/b0.txt\" 150
33 midifake in add \"K479 Keys A\"
34 waitfor \"midi-open:K479 Keys A\" 10
36 midifake send \"K479 Keys A\" 0x90 60 100
38 midifake send \"K479 Keys A\" 0x80 60 0
39 midifake send \"K479 Keys A\" 0x90 67 90
41 midifake send \"K479 Keys A\" 0x80 67 0
44 capture
45 recopt list
46 waitfor collab-synced 60
47 collab report \"${OUT}/a1.txt\"
48 waitfor \"file:${OUT}/b1.txt\" 150
50 undo
51 recopt list
52 waitfor collab-synced 60
53 collab report \"${OUT}/a2.txt\"
54 waitfor \"file:${OUT}/b2.txt\" 150
56 waitfor never 3
57 recopt list
60 collab report \"${OUT}/a3.txt\"
62 waitfor \"file:${OUT}/b3.txt\" 150
63 collab remove Sam Testing capture
64 waitfor \"file:${OUT}/b5.txt\" 300
65 waitfor never 3
66 recopt list
70 quit discard
")
set(B "5 collab profile Sam
6 waitfor never 3
10 collab join \"${OUT}/invite.txt\" \"${OUT}/Sam/Song\"
11 waitfor collab-joined 120
12 waitfor never 2
13 midifake in add \"K479 Keys B\"
14 waitfor \"midi-open:K479 Keys B\" 10
15 collab report \"${OUT}/b0.txt\"
20 waitfor \"file:${OUT}/a1.txt\" 300
21 waitfor never 3
22 recopt list
23 capture state
24 collab report \"${OUT}/b1.txt\"
30 waitfor \"file:${OUT}/a2.txt\" 300
31 waitfor never 3
32 recopt list
34 midifake send \"K479 Keys B\" 0x90 72 100
36 midifake send \"K479 Keys B\" 0x80 72 0
38 capture
39 recopt list
40 waitfor collab-synced 60
41 collab report \"${OUT}/b2.txt\"
45 waitfor \"file:${OUT}/a3.txt\" 300
46 collab report \"${OUT}/b3.txt\"
47 waitfor collab-removed 120
48 collab report \"${OUT}/b4.txt\"
49 waitfor never 1.5
50 midifake send \"K479 Keys B\" 0x90 76 100
51 midifake send \"K479 Keys B\" 0x80 76 0
53 capture
54 recopt list
55 waitfor never 2
56 collab report \"${OUT}/b5.txt\"
60 quit discard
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
string(REGEX MATCH "capture frame 44: [^\n]*" a44 "${aout}")
string(REGEX MATCH "recnotes frame 45: [^\n]*" a45 "${aout}")
string(REGEX MATCH "recnotes frame 51: [^\n]*" a51 "${aout}")
string(REGEX MATCH "recnotes frame 22: [^\n]*" b22 "${bout}")
string(REGEX MATCH "capture frame 23: [^\n]*" b23 "${bout}")
string(REGEX MATCH "recnotes frame 32: [^\n]*" b32 "${bout}")
string(REGEX MATCH "capture frame 38: [^\n]*" b38 "${bout}")
check("a44 MATCHES \"notes 2 .* undo .Capture 2 notes.\"" "Alex captures his two notes, one undo step: ${a44}")
check("a45 MATCHES \" 60@[0-9]+[+][0-9]+ 67@\"" "... into his current pattern: ${a45}")
check("b22 MATCHES \" 60@[0-9]+[+][0-9]+ 67@\"" "the capture reached Sam's song (an ordinary edit): ${b22}")
check("b23 MATCHES \" new 0 kept 0 \"" "Alex's playing is not in Sam's played log (only Sam's own): ${b23}")
check("a51 MATCHES \"notes 0\"" "Alex's undo takes the capture back: ${a51}")
check("b32 MATCHES \"notes 0\"" "... for Sam too: ${b32}")
check("b38 MATCHES \"notes 1 .* undo .Capture 1 note.\"" "Sam captures his own note, one undo step: ${b38}")
string(REGEX MATCH "recnotes frame 57: [^\n]*" a57 "${aout}")
check("a57 MATCHES \" 72@[0-9]+[+][0-9]+ \"" "Sam's take reached Alex's song: ${a57}")
# The played log never travels: the shared folders hold the project and its op log, never a played event.
file(GLOB_RECURSE shared "${OUT}/Alex/*" "${OUT}/Sam/*")
list(LENGTH shared nshared)
check("nshared GREATER 2" "the shared folders were written (${nshared} files)")
set(leak "")
foreach(f ${shared})
  file(STRINGS "${f}" hits REGEX "playedLog|PlayedEvent|K479 Keys" LIMIT_COUNT 1)
  if(hits)
    list(APPEND leak "${f}")
  endif()
endforeach()
check("\"${leak}\" STREQUAL \"\"" "no shared file holds the played log or an input's name (${leak})")
# 4. removed: Sam's capture is his own (one local undo step), never Alex's; his shared folder gets nothing new after it
string(REGEX MATCH "capture frame 53: [^\n]*" b53 "${bout}")
string(REGEX MATCH "recnotes frame 54: [^\n]*" b54 "${bout}")
string(REGEX MATCH "recnotes frame 66: [^\n]*" a66 "${aout}")
check("EXISTS \"${OUT}/b4.txt\"" "Sam was removed by Alex")
check("b53 MATCHES \"notes 1 .* undo .Capture 1 note.\"" "removed, Sam still captures on his own computer, one undo step: ${b53}")
check("b54 MATCHES \" 76@\"" "... the take is in his song: ${b54}")
check("NOT a66 MATCHES \" 76@\" AND a66 MATCHES \" 72@\"" "the take never reaches Alex (who still has Sam's earlier one): ${a66}")
set(newer "")
if(EXISTS "${OUT}/b4.txt")
  file(GLOB_RECURSE samFiles "${OUT}/Sam/*")
  foreach(f ${samFiles})
    if("${f}" IS_NEWER_THAN "${OUT}/b4.txt" AND NOT "${OUT}/b4.txt" IS_NEWER_THAN "${f}")
      list(APPEND newer "${f}")
    endif()
  endforeach()
endif()
check("\"${newer}\" STREQUAL \"\"" "Sam's shared folder gets nothing new after the removal (${newer})")
check("rcs STREQUAL \"0;0\"" "both apps quit cleanly (${rcs})")

message(STATUS "k479_collab_app: ${passes} passed, ${failures} failed")
if(failures GREATER 0)
  message(FATAL_ERROR "k479_collab_app: ${failures} failed")
endif()
file(REMOVE_RECURSE "${OUT}")
