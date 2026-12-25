# Gridline - K-491: the Device chain's end card ("Add effect" in the empty insert column) and (K-631) its
# menu's "Add a Junction" take real pointer clicks. The card's whole area is also a drop target (browser plugins and
# files); its buttons sit over it and must get the clicks (they did not: the drop target, submitted
# first, took the hover, so the buttons never saw a click). The card lives in Studio's Device chain, in
# both of its orientations: the row (a wide panel) and the stack (a narrow, tall panel). The Tracker
# layout shows the chain with its own part (no end card): checked to stay so.
#   1. a click on the card's "+ Add effect" opens the effect picker;
#   2. "Add a Junction (branches)" in the chain's menu adds a Junction to the track (one more device).
#   cmake -DAPP=<gridline-app> -DDEMO=<song> -DOUT=<dir> [-DRUNS="row;stack"] -P k491_devicechain_add_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_QUIET_WINDOWS} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")

set(failures 0)
macro(fail msg)
  message(SEND_ERROR "FAIL: ${msg}")
  math(EXPR failures "${failures} + 1")
endmacro()
macro(check msg)
  if(NOT (${ARGN}))
    fail("${msg}")
  else()
    message(STATUS "ok - ${msg}")
  endif()
endmacro()

if(NOT RUNS)
  set(RUNS row stack tracker)
endif()

foreach(run ${RUNS})
  set(cfg "${OUT}/${run}/cfg")
  file(MAKE_DIRECTORY "${cfg}/gridline" "${cfg}/home")
  file(WRITE "${cfg}/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true}}\n")
  set(ENV{GRIDLINE_CONFIG_HOME} "${cfg}")
  set(ENV{HOME} "${cfg}/home")
  set(ENV{GRIDLINE_CRASH_TEST_SENTINEL} "${cfg}/sentinel")
  configure_file("${DEMO}" "${OUT}/${run}/song.gridline.json" COPYONLY)
  set(size "1300 480")
  if(run STREQUAL "stack")
    set(size "380 760")
  endif()
  file(WRITE "${cfg}/input.txt" "5 toasts clear
10 layout open Device chain
12 parts chain resize ${size}
18 parts chain stats
20 atitem \"+ Add effect\"
21 down 0
22 up 0
26 text Reverb
28 key enter
32 parts chain stats
33 parts chain scroll 5000
36 atitem \"Device chain menu\"
37 down 0
38 up 0
41 atitem \"Add a Junction (branches)\"
42 down 0
43 up 0
48 parts chain stats
")
  set(swl)
  if(NOT run STREQUAL "row" AND NOT run STREQUAL "stack")
    set(swl --switch-layout ${run}@3)
  endif()
  execute_process(COMMAND "${APP}" "${OUT}/${run}/song.gridline.json" --hidden --no-ui-sounds --size 1440x900 --fixed-dt 16
                          --dev-input "${cfg}/input.txt" ${swl} --frames 52 --screenshot "${OUT}/${run}/chain.ppm"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE log ERROR_VARIABLE err TIMEOUT 300)
  file(WRITE "${OUT}/${run}/run.log" "${log}\n---- stderr ----\n${err}")
  check("${run}: gridline-app exited cleanly (${rc})" rc EQUAL 0)
  string(FIND "${log}" "\"+ Add effect\" not shown" noAdd)
  string(FIND "${log}" "\"Add a Junction (branches)\" not shown" noJunc)
  if(NOT run STREQUAL "row" AND NOT run STREQUAL "stack")
    check("${run}: this layout's chain has no end card (its own part adds devices)" NOT noAdd EQUAL -1 AND NOT noJunc EQUAL -1)
    continue()
  endif()
  check("${run}: the end card's + Add effect is drawn" noAdd EQUAL -1)
  check("${run}: the chain's menu offers a Junction" noJunc EQUAL -1)
  string(REGEX MATCHALL "devchain frame [0-9]+: devices [0-9]+" st "${log}")
  list(LENGTH st nst)
  if(nst EQUAL 3)
    set(d "")
    foreach(i 0 1 2)
      list(GET st ${i} si)
      string(REGEX MATCH "devices ([0-9]+)$" _ "${si}")
      list(APPEND d "${CMAKE_MATCH_1}")
    endforeach()
    list(GET d 0 d0)
    list(GET d 1 d1)
    list(GET d 2 d2)
    math(EXPR w1 "${d0} + 1")
    math(EXPR w2 "${d1} + 1")
    check("${run}: a click on + Add effect opens the effect picker; its search and Enter add the Reverb (${d0} -> ${d1} devices)" d1 EQUAL w1)
    check("${run}: a click on it adds a Junction (${d1} -> ${d2} devices)" d2 EQUAL w2 AND log MATCHES "type gl\\.patcherfx")
  else()
    fail("${run}: three chain stats lines (${nst})")
  endif()
  if(run STREQUAL "stack")
    check("${run}: the panel is in its stacked (narrow) orientation" log MATCHES "devchain frame [0-9]+: [^\n]*orient V")
  endif()
endforeach()

if(failures GREATER 0)
  message(FATAL_ERROR "${failures} check(s) failed")
endif()
