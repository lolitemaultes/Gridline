# Gridline - K-476 M9 (plan 3.11): a modulation link made in one window layout shows its ring in a collaborator's other
# layout, both ways, in two hidden Gridline windows over real ICE (as k112_collab_layouts_app):
#   Alex (Studio) makes LFO 1 and LFO 2 and links LFO 2 to LFO 1's Phase: Sam (Tracker, the Mod page, LFO 1's settings
#   on show) draws that knob's ring;
#   Sam links LFO 1 to the first channel's pan: Alex's channel rack draws that knob's ring.
# Each side reports "modring" (rings drawn, links) before and after; the frames tell the sides apart.
#   cmake -DAPP=<gridline-app> -DOUT=<dir> -P k476_collab_layouts_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(D "${OUT}")
set(A "5 collab profile Alex
10 collab new \"${D}/Alex/Song\"
20 collab invite \"${D}/invite.txt\"
21 waitfor collab-invite-ready 30
30 waitfor collab-connected 120
31 waitfor collab-synced 60
32 modring
35 waitfor never 4
36 waitfor collab-synced 60
40 lfo new
41 lfo new
42 lfo linklfo 2 1 2
43 waitfor collab-synced 60
50 waitfor never 12
51 waitfor collab-synced 60
70 waitfor never 2
71 modring
72 modring links
90 quit
")
set(B "5 collab profile Sam
10 collab join \"${D}/invite.txt\" \"${D}/Sam/Song\"
11 waitfor collab-joined 120
12 waitfor collab-synced 60
20 lfo open
33 modring
40 waitfor never 10
41 waitfor collab-synced 60
45 lfo select 1
50 lfo link 1 20 1 0.3
51 waitfor collab-synced 60
60 waitfor never 2
61 modring
62 modring links
63 lfo page
90 quit
")
foreach(who A B)
  file(MAKE_DIRECTORY "${D}/cfg${who}/gridline" "${D}/home${who}")
  file(WRITE "${D}/cfg${who}/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true}}\n")
endforeach()
file(WRITE "${D}/a.txt" "${A}")
file(WRITE "${D}/b.txt" "${B}")
execute_process(
  COMMAND ${CMAKE_COMMAND} -E env GRIDLINE_CONFIG_HOME=${D}/cfgA HOME=${D}/homeA
          sh -c "exec \"$0\" --hidden --no-ui-sounds --layout studio --dev-input \"$1\" > \"$2\" 2>&1" "${APP}" "${D}/a.txt" "${D}/a.out"
  COMMAND ${CMAKE_COMMAND} -E env GRIDLINE_CONFIG_HOME=${D}/cfgB HOME=${D}/homeB
          "${APP}" --hidden --no-ui-sounds --layout tracker --dev-input "${D}/b.txt"
  RESULTS_VARIABLE rcs OUTPUT_FILE "${D}/run.out" ERROR_FILE "${D}/run.err" TIMEOUT 420)
file(READ "${D}/run.out" out)
file(READ "${D}/a.out" aout)
string(APPEND out "${aout}")  # (Alex's own: a pipeline's first command writes into the second's input)
if(NOT rcs STREQUAL "0;0")
  message(FATAL_ERROR "FAIL: exit codes ${rcs}\n${out}")
endif()
function(stats p frame)
  string(REGEX MATCH "modring frame ${frame}: overlays [0-9]+ skipped [0-9]+ rings ([0-9]+) [^\n]* links ([0-9]+)" m "${out}")
  if(m STREQUAL "")
    message(FATAL_ERROR "FAIL: no modring report at frame ${frame}\n${out}")
  endif()
  set(${p}_rings "${CMAKE_MATCH_1}" PARENT_SCOPE)
  set(${p}_links "${CMAKE_MATCH_2}" PARENT_SCOPE)
endfunction()
stats(a0 32)
stats(b0 33)
stats(a1 71)
stats(b1 61)
string(REGEX MATCH "\\[lfo\\] page \"([^\"]*)\"" m "${out}")
set(page "${CMAKE_MATCH_1}")
set(fail 0)
if(NOT a0_links EQUAL 0 OR NOT b0_links EQUAL 0 OR NOT a0_rings EQUAL 0 OR NOT b0_rings EQUAL 0)
  set(fail 1)
endif()
message(STATUS "before: Alex rings ${a0_rings} links ${a0_links}, Sam rings ${b0_rings} links ${b0_links}")
if(fail)
  message(FATAL_ERROR "FAIL: the new song already had links or rings\n${out}")
endif()
if(NOT a1_links EQUAL 2 OR NOT b1_links EQUAL 2)
  message(FATAL_ERROR "FAIL: both links reach both (Alex ${a1_links}, Sam ${b1_links})\n${out}")
endif()
message(STATUS "ok - both links reach both windows (Alex ${a1_links}, Sam ${b1_links})")
if(NOT page STREQUAL "Modulation" OR b1_rings LESS 1)
  message(FATAL_ERROR "FAIL: Sam (Tracker, page \"${page}\") draws no ring for Alex's link (${b1_rings})\n${out}")
endif()
message(STATUS "ok - Alex's link (Studio) shows its ring in Sam's Tracker Mod page (${b1_rings} rings)")
if(a1_rings LESS 1)
  message(FATAL_ERROR "FAIL: Alex (Studio) draws no ring for Sam's link (${a1_rings})\n${out}")
endif()
message(STATUS "ok - Sam's link (Tracker) shows its ring in Alex's Studio channel rack (${a1_rings} rings)")
