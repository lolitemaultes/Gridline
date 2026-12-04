# Gridline - K-405: Braid edits reach the other person in a collaborative project, across layouts.
# Two hidden app windows (each with its own config) over the app's real network path, driven by
# dev-input "collab" commands: Alex works in Studio's Braid, Sam watches in Clips (the Live layout).
#   1. Alex adds devices and wires a parallel path (a Junction island): Sam's song is Alex's;
#   2. Alex splits a device into two bands and puts a knob on the Front panel: Sam's song is Alex's;
#   3. Alex wires a channel modulator onto the shared track's effect: Braid says no and offers to
#      move the modulator across; Alex takes the offer (the toast's button): Sam's song is Alex's;
#   4. Alex undoes that: Sam's song is Alex's again, the one from step 2.
#   cmake -DAPP=<gridline-app> -DDEMO=<test_song.gridline.json> -DOUT=<dir> -P k405_braid_collab_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")
set(ENV{GRIDLINE_QUIET_WINDOWS} "1")
configure_file("${DEMO}" "${OUT}/song.gridline.json" COPYONLY)
foreach(who A B)
  if(who STREQUAL "A")
    set(lay studio)
  else()
    set(lay live)
  endif()
  file(MAKE_DIRECTORY "${OUT}/cfg${who}/gridline" "${OUT}/home${who}")
  file(WRITE "${OUT}/cfg${who}/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true, \"ui.layout\": \"${lay}\", \"keys.profile\": \"studio\", \"ui.menuStyle\": \"studio\"}}\n")
endforeach()

set(A "5 collab profile Alex
6 toasts clear
10 collab new \"${OUT}/Alex/Song\"
20 collab invite \"${OUT}/invite.txt\"
21 waitfor collab-invite-ready 30
30 waitfor collab-connected 120
31 waitfor collab-synced 60
32 waitfor never 3
33 collab report \"${OUT}/a0.json\"
36 parts braid on
37 layout open Device chain
40 parts braid add gl.eq
42 parts braid add gl.comp s0
44 parts braid add gl.reverb s1
46 parts braid wire s0 0 s2 0
48 waitfor collab-synced 60
49 waitfor never 3
50 collab report \"${OUT}/a1.json\"
51 waitfor \"file:${OUT}/b1.json\" 150
54 parts braid split s1/17 bands2
56 parts braid front s0 1
58 waitfor collab-synced 60
59 waitfor never 3
60 collab report \"${OUT}/a2.json\"
61 waitfor \"file:${OUT}/b2.json\" 150
64 toasts clear
65 parts braid add gl.peakctl ch
67 parts braid state
68 waitfor collab-synced 60
69 waitfor never 3
70 collab report \"${OUT}/a3.json\"
71 waitfor \"file:${OUT}/b3.json\" 150
72 toasts clear
74 parts braid wire sel 2 s0 1 param
75 toastlist
76 toastaction 0
80 parts braid state
81 waitfor collab-synced 60
82 waitfor never 3
83 collab report \"${OUT}/a4.json\"
84 waitfor \"file:${OUT}/b4.json\" 150
86 undo
87 waitfor collab-synced 60
88 waitfor never 3
89 collab report \"${OUT}/a5.json\"
90 waitfor \"file:${OUT}/b5.json\" 150
95 quit discard
")
set(B "5 collab profile Sam
6 waitfor never 3
10 collab join \"${OUT}/invite.txt\" \"${OUT}/Sam/Song\"
11 waitfor collab-joined 120
12 parts braid on
13 layout open Device chain
20 waitfor \"file:${OUT}/a1.json\" 300
21 waitfor never 3
22 collab report \"${OUT}/b1.json\"
30 waitfor \"file:${OUT}/a2.json\" 150
31 waitfor never 3
32 collab report \"${OUT}/b2.json\"
35 waitfor \"file:${OUT}/a3.json\" 150
36 waitfor never 3
37 collab report \"${OUT}/b3.json\"
40 waitfor \"file:${OUT}/a4.json\" 150
41 waitfor never 3
42 collab report \"${OUT}/b4.json\"
45 waitfor \"file:${OUT}/a5.json\" 150
46 waitfor never 3
47 collab report \"${OUT}/b5.json\"
48 parts braid state
50 quit discard
")
file(WRITE "${OUT}/a.txt" "${A}")
file(WRITE "${OUT}/b.txt" "${B}")
execute_process(
  # (Sam first: the output file is the last command's, Alex's)
  COMMAND ${CMAKE_COMMAND} -E env GRIDLINE_CONFIG_HOME=${OUT}/cfgB HOME=${OUT}/homeB "${APP}" --hidden --no-ui-sounds --no-update-check --dev-input "${OUT}/b.txt"
  COMMAND ${CMAKE_COMMAND} -E env GRIDLINE_CONFIG_HOME=${OUT}/cfgA HOME=${OUT}/homeA "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --no-update-check --dev-input "${OUT}/a.txt"
  RESULTS_VARIABLE rcs OUTPUT_FILE "${OUT}/run.out" ERROR_FILE "${OUT}/run.err" TIMEOUT 600)
message(STATUS "exit codes: ${rcs}")

function(digest name out)
  if(NOT EXISTS "${OUT}/${name}.json")
    message(FATAL_ERROR "FAIL: no report ${name}.json (exit codes ${rcs})")
  endif()
  file(READ "${OUT}/${name}.json" j)
  string(JSON d GET "${j}" song)
  set(${out} "${d}" PARENT_SCOPE)
endfunction()
function(must what)
  if(${ARGN})
    message(STATUS "ok: ${what}")
  else()
    message(FATAL_ERROR "FAIL: ${what}")
  endif()
endfunction()

file(READ "${OUT}/run.out" alexOut)
must("Alex's edits went through (adds, wire, split, Front panel)" alexOut MATCHES "braid: wire ok" AND alexOut MATCHES "braid: split ok" AND alexOut MATCHES "braid: front ok")
must("a channel modulator onto the shared track's effect is refused with the offer" alexOut MATCHES "braid: wire refused: move-modulator")
must("the offer's button moved the modulator across" alexOut MATCHES "Move the modulator to the track" AND alexOut MATCHES "toastaction 0 frame [0-9]+: ran")
foreach(n 0 1 2 3 4 5)
  digest(a${n} A${n})
  if(n GREATER 0)
    digest(b${n} B${n})
  endif()
endforeach()
must("the Braid edits changed Alex's song" NOT A1 STREQUAL A0)
must("Sam has Alex's song after the wire (an island)" B1 STREQUAL A1)
must("the split and the Front panel knob changed Alex's song" NOT A2 STREQUAL A1)
must("Sam has Alex's song after the split and the Front panel knob" B2 STREQUAL A2)
must("Sam has Alex's song after the channel modulator" B3 STREQUAL A3)
must("moving the modulator across changed Alex's song" NOT A4 STREQUAL A3)
must("Sam has Alex's song after the modulator moved across" B4 STREQUAL A4)
must("undo brought Alex's song back" A5 STREQUAL A3)
must("Sam has Alex's song after the undo" B5 STREQUAL A5)
if(NOT rcs STREQUAL "0;0")
  message(FATAL_ERROR "FAIL: exit codes ${rcs}")
endif()
