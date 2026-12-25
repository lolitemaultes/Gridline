# Gridline - K-630: the Device chain's round "+" list, opened with a real click, in the row and in the stack:
#   1. every plugin icon is whole (the left half was cut off: the list had no margin of its own);
#   2. the list ends under a whole row (the last name was cut through);
#   3. it opens beside the "+" and never over it;
#   4. each icon stands on the middle of its name's capitals (K-639: it stood 1 px higher);
#   5. the same holds for what a search finds, several rows or one, and Enter adds the first one.
#   cmake -DAPP=<gridline-app> -DDEMO=<song> -DOUT=<dir> -P k630_addlist_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_QUIET_WINDOWS} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")

set(failures 0)
macro(check msg)
  if(NOT (${ARGN}))
    message(SEND_ERROR "FAIL: ${msg}")
    math(EXPR failures "${failures} + 1")
  else()
    message(STATUS "ok - ${msg}")
  endif()
endmacro()

foreach(run row stack scaled)
  set(cfg "${OUT}/${run}/cfg")
  file(MAKE_DIRECTORY "${cfg}/gridline" "${cfg}/home")
  set(scale "")
  if(run STREQUAL "scaled")
    set(scale ", \"ui.scale\": 1.5")
  endif()
  file(WRITE "${cfg}/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true${scale}}}\n")
  set(ENV{GRIDLINE_CONFIG_HOME} "${cfg}")
  set(ENV{HOME} "${cfg}/home")
  set(ENV{GRIDLINE_CRASH_TEST_SENTINEL} "${cfg}/sentinel")
  configure_file("${DEMO}" "${OUT}/${run}/song.gridline.json" COPYONLY)
  set(size "1100 480")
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
30 pickrows
30 shot \"${OUT}/${run}/list.ppm\"
32 text li
38 pickrows
38 shot \"${OUT}/${run}/several.ppm\"
44 text mit
50 pickrows
50 shot \"${OUT}/${run}/found.ppm\"
52 key enter
58 parts chain stats
")
  execute_process(COMMAND "${APP}" "${OUT}/${run}/song.gridline.json" --hidden --no-ui-sounds --size 1920x1080 --fixed-dt 16
                          --dev-input "${cfg}/input.txt" --frames 62
                  RESULT_VARIABLE rc OUTPUT_VARIABLE log ERROR_VARIABLE err TIMEOUT 300)
  file(WRITE "${OUT}/${run}/run.log" "${log}\n---- stderr ----\n${err}")
  check("${run}: gridline-app exited cleanly (${rc})" rc EQUAL 0)
  string(REGEX MATCHALL "pickrows shown [0-9]+ of [0-9]+ cut icons [0-9]+ cut names [0-9]+ covers button [0-9] icons high [0-9.]+ low [0-9.]+" got "${log}")
  list(LENGTH got n)
  check("${run}: the list was open all three times (${n})" n EQUAL 3)
  string(REGEX MATCHALL "devchain frame [0-9]+: devices [0-9]+" st "${log}")
  string(REGEX REPLACE "devchain frame [0-9]+: devices " "" st "${st}")
  list(GET st 0 before)
  list(GET st -1 after)
  math(EXPR want "${before} + 1")
  check("${run}: Enter adds the effect found first (${before} -> ${after} devices)" after EQUAL want)
  # the popup keeps its place and height while a search shortens the list
  string(REGEX MATCHALL "popup [0-9.]+ [0-9.]+ [0-9.]+ [0-9.]+ button" boxes "${log}")
  list(GET boxes 0 box0)
  list(GET boxes -1 box1)
  check("${run}: the popup stands still while typing (${box0} -> ${box1})" box0 STREQUAL box1)
  set(leasts 5 5 0)  # the whole list; a search that finds several ("li"); typed on, the one ("limit")
  foreach(line ${got})
    list(POP_FRONT leasts least)
    string(REGEX MATCH "shown ([0-9]+) of [0-9]+ cut icons ([0-9]+) cut names ([0-9]+) covers button ([0-9]) icons high ([0-9.]+) low ([0-9.]+)" _ "${line}")
    set(shown "${CMAKE_MATCH_1}")
    set(icons "${CMAKE_MATCH_2}")
    set(names "${CMAKE_MATCH_3}")
    set(cover "${CMAKE_MATCH_4}")
    set(high "${CMAKE_MATCH_5}")
    set(low "${CMAKE_MATCH_6}")
    check("${run}: several plugins are listed (${shown})" shown GREATER least)
    check("${run}: no plugin icon is cut (${icons} of ${shown})" icons EQUAL 0)
    check("${run}: no plugin name is cut (${names} of ${shown})" names EQUAL 0)
    # (half a pixel low is the nearest whole place at 100 %; as much too high looks a pixel off, the capitals' top row is faint)
    check("${run}: the icons stand on the middle of their names (${high} px high, ${low} px low)" high LESS 0.4 AND low LESS_EQUAL 0.5)
    check("${run}: the list does not cover the + (${cover})" cover EQUAL 0)
  endforeach()
endforeach()

# K-631: the Junction has a line of its own in the list, and the search finds it by what it does
file(WRITE "${cfg}/input.txt" "5 toasts clear
10 layout open Device chain
12 parts chain resize 900 480
20 atitem \"Add effect\"
21 down 0
22 up 0
30 atitem \"Junction (branches)\"
32 text branches
40 key enter
46 parts chain stats
")
execute_process(COMMAND "${APP}" "${OUT}/scaled/song.gridline.json" --hidden --no-ui-sounds --size 1920x1080 --fixed-dt 16
                        --dev-input "${cfg}/input.txt" --frames 50
                RESULT_VARIABLE rc OUTPUT_VARIABLE log ERROR_VARIABLE err TIMEOUT 300)
file(WRITE "${OUT}/junction.log" "${log}\n---- stderr ----\n${err}")
check("junction: gridline-app exited cleanly (${rc})" rc EQUAL 0)
string(FIND "${log}" "\"Junction (branches)\" not shown" shown)
check("junction: it has a line in the list" shown EQUAL -1)
check("junction: \"branches\" finds it and Enter adds it" log MATCHES "type gl[.]patcherfx slot")

if(failures GREATER 0)
  message(FATAL_ERROR "${failures} check(s) failed")
endif()
