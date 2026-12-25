# Gridline - K-538: a docked window's tab carries its own window's path. In the studio layout the Playlist and the
# Piano roll share a dock node; ImGui reports a tab's label before it adds the tab, and that label used to name the
# item drawn before it, so the Playlist's tab read dockHost/pianoRoll and F1 on it opened nothing (or the wrong help).
#   1. each docked tab is <window>/tab, on its own rectangle; no dock button or tab is named after a window
#      (dockHost/playlist, dockHost/pianoRoll, ...);
#   2. F1 on the Playlist's tab, pointed at by its path, opens the Playlist's help; on the Piano roll's tab, the
#      Piano roll's.
#   3. a dock tab under the pointer is reported as hovered (hoverpath).
#   cmake -DAPP=<gridline-app> -DOUT=<dir> -P k538_dock_tabs_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/home" "${OUT}/cfg/gridline")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")
set(ENV{GRIDLINE_QUIET_WINDOWS} "1")
set(ENV{HOME} "${OUT}/home")
set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/cfg")
set(ENV{GRIDLINE_CACHE_DIR} "${OUT}/cache")
file(WRITE "${OUT}/cfg/gridline/settings.json" "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true}}\n")

set(fails 0)
macro(check msg)
  if(NOT (${ARGN}))
    message(STATUS "not ok - ${msg}")
    math(EXPR fails "${fails} + 1")
  else()
    message(STATUS "ok - ${msg}")
  endif()
endmacro()

file(WRITE "${OUT}/in.txt" "3 move 700 895
5 pathcoverage on
8 gsfrequest 3
10 atpath playlist/tab
13 hoverpath
14 key f1
20 helpcard
21 key escape
23 gsfrequest 3
25 atpath pianoRoll/tab
28 hoverpath
29 key f1
35 helpcard
36 key escape
38 paths dockHost
38 paths playlist/tab
38 paths pianoRoll/tab
")
execute_process(COMMAND "${APP}" --hidden --no-ui-sounds --fixed-dt 16 --size 1440x900 --layout studio --frames 40
                        --dev-input "${OUT}/in.txt"
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 180)
set(out "${out}${err}")
file(WRITE "${OUT}/out.txt" "${out}")
check("the app ran (rc ${rc})" rc EQUAL 0)

string(REGEX MATCH "path playlist/tab at ([0-9]+,[0-9]+ [0-9]+x[0-9]+)" m "${out}")
set(plRect "${CMAKE_MATCH_1}")
string(REGEX MATCH "path pianoRoll/tab at ([0-9]+,[0-9]+ [0-9]+x[0-9]+)" m "${out}")
set(prRect "${CMAKE_MATCH_1}")
string(LENGTH "${plRect}" plLen)
string(LENGTH "${prRect}" prLen)
check("the Playlist's tab is playlist/tab (${plRect})" plLen GREATER 0)
check("the Piano roll's tab is pianoRoll/tab (${prRect})" prLen GREATER 0)
check("each on its own rectangle" NOT plRect STREQUAL prRect)
string(REGEX MATCHALL "path dockHost/[a-zA-Z]+ at" byWindow "${out}")
list(REMOVE_ITEM byWindow "path dockHost/dockSpace at")
list(LENGTH byWindow nByWindow)
check("no dock item is named after a window (${byWindow})" nByWindow EQUAL 0)

# 3. the app reports a dock tab as hovered while the pointer is on it (its chrome item was recorded before ImGui set
#    this frame's hovered id, so a tab never read as hovered)
string(REGEX MATCH "hoverpath frame 13: [^\n]*" h13 "${out}")
string(REGEX MATCH "hoverpath frame 28: [^\n]*" h28 "${out}")
set(plHover FALSE)
set(prHover FALSE)
if(h13 STREQUAL "hoverpath frame 13: playlist/tab")
  set(plHover TRUE)
endif()
if(h28 STREQUAL "hoverpath frame 28: pianoRoll/tab")
  set(prHover TRUE)
endif()
check("pointing at playlist/tab hovers it (${h13})" plHover)
check("pointing at pianoRoll/tab hovers it (${h28})" prHover)

# (a regex with spaces cannot go through check()'s arguments: each match is tested here and check() gets the result)
string(REGEX MATCH "helpcard frame 20: [^\n]*" c20 "${out}")
string(REGEX MATCH "helpcard frame 35: [^\n]*" c35 "${out}")
set(plHelp FALSE)
set(prHelp FALSE)
if(c20 MATCHES "^helpcard frame 20: open playlist/tab [|] [^|]+ [|] playlist$")
  set(plHelp TRUE)
endif()
if(c35 MATCHES "^helpcard frame 35: open pianoRoll/tab [|] [^|]+ [|] pianoRoll$")
  set(prHelp TRUE)
endif()
check("F1 on the Playlist's tab, pointed at by its path, opens the Playlist's help (${c20})" plHelp)
check("F1 on the Piano roll's tab opens the Piano roll's help (${c35})" prHelp)

if(fails GREATER 0)
  message(FATAL_ERROR "${fails} check(s) failed")
endif()
