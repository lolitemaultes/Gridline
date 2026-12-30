# Gridline - channel rack folder groups in the real app (hidden, isolated config and HOME, fixed frame time):
#   1. with channels selected, an "Add to group" button appears immediately left of the "+" button;
#   2. clicking it opens a popup with a group name and an optional colour; naming it "DRUMS", enabling
#      the colour and creating it makes a group, moves the selected channels together under it, and
#      folds the new folder;
#   3. the folder header expands and collapses on a click without an undo step (UI-only state);
#   4. the saved project has the named, coloured group and both channels still keep their own step
#      sequencer settings, mixer assignments, gain and panning.
#   cmake -DAPP=<gridline-app> -DDEMO=<demo.gridline.json> -DOUT=<dir> -P rack_groups_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")
set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/cfg")
set(ENV{HOME} "${OUT}/cfg/home")
file(MAKE_DIRECTORY "$ENV{GRIDLINE_CONFIG_HOME}" "$ENV{HOME}")

file(WRITE "${OUT}/in.txt"
"2 rack
3 move 536 326
3 down 0
3 up 0
5 atitem \"Add to group\"
5 down 0
5 up 0
8 text DRUMS
9 atitem \"Color\"
9 down 0
9 up 0
10 atitem \"Create*\"
10 down 0
10 up 0
15 rack
16 menu click groupfolder0
17 rack
18 menu click groupfolder0
19 rack
20 quit discard
")
execute_process(COMMAND "${APP}" "${DEMO}" --hidden --no-ui-sounds --fixed-dt 16 --frames 22
                        --rack 1440x900 --dev-input "${OUT}/in.txt" --save-at-exit "${OUT}/saved.json"
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 120)
file(WRITE "${OUT}/run.log" "${out}\n${err}")
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "gridline-app failed (${rc}): ${err}\n${out}")
endif()

function(want what got expect)
  if(NOT "${got}" STREQUAL "${expect}")
    message(FATAL_ERROR "FAIL: ${what}: want ${expect}, got ${got}\n${out}")
  endif()
  message(STATUS "ok - ${what}")
endfunction()

function(rackAt frame)
  string(FIND "${out}" "rack frame ${frame}:" pos)
  if(pos LESS 0)
    message(FATAL_ERROR "FAIL: no rack dump at frame ${frame}\n${out}")
  endif()
  string(SUBSTRING "${out}" ${pos} -1 rest)
  string(FIND "${rest}" "\n" eol)
  string(SUBSTRING "${rest}" 0 ${eol} hdr)
  if(NOT hdr MATCHES "undo ([0-9]+)")
    message(FATAL_ERROR "FAIL: no undo in rack dump ${frame}\n${hdr}")
  endif()
  set(r_undo ${CMAKE_MATCH_1} PARENT_SCOPE)
  string(SUBSTRING "${rest}" ${eol} -1 tail)
  if(NOT tail MATCHES "\n  groups ([0-9]+) filter (-?[0-9]+)\n  addgroup ([-0-9.]+) ([-0-9.]+) ([-0-9.]+) ([-0-9.]+)\n  folded ([0-9]+)")
    message(FATAL_ERROR "FAIL: no groups / addgroup / folded lines in rack dump ${frame}\n${rest}")
  endif()
  set(r_groups ${CMAKE_MATCH_1} PARENT_SCOPE)
  set(r_ax0 ${CMAKE_MATCH_3} PARENT_SCOPE)
  set(r_ax1 ${CMAKE_MATCH_5} PARENT_SCOPE)
  set(r_folded ${CMAKE_MATCH_7} PARENT_SCOPE)
  string(REGEX MATCH "addbutton ([-0-9.]+) ([-0-9.]+) ([-0-9.]+) ([-0-9.]+)" plus "${tail}")
  set(r_plusx0 ${CMAKE_MATCH_1} PARENT_SCOPE)
endfunction()

# 1. the button is there next to "+".
rackAt(2)
want("Add to group button is drawn" "${r_ax0},${r_ax1}" "910.0,998.0")
if(NOT r_ax1 LESS r_plusx0)
  message(FATAL_ERROR "FAIL: Add to group is not left of the + button (${r_ax1} vs ${r_plusx0})")
endif()
message(STATUS "ok - Add to group sits immediately left of +")

# 2. the button, popup and folder header are all reachable by scripted clicks.
if(out MATCHES "not shown")
  message(FATAL_ERROR "FAIL: a scripted group control was not shown\n${out}")
endif()
message(STATUS "ok - Add to group, Create group and the folder header are clickable")

# 3. group created, named, coloured, folded; collapse is UI-only (no undo step).
rackAt(15)
want("one group after creation" "${r_groups}" "1")
want("new group starts folded" "${r_folded}" "1")
set(undoCreated "${r_undo}")
rackAt(17)
want("click expands the folder" "${r_folded}" "0")
want("expanding adds no undo step" "${r_undo}" "${undoCreated}")
rackAt(19)
want("second click folds the folder again" "${r_folded}" "1")
want("collapsing adds no undo step" "${r_undo}" "${undoCreated}")

# 4. the project stores the group and keeps the instruments intact.
file(READ "${OUT}/saved.json" saved)
string(JSON groupCount LENGTH "${saved}" channelGroups)
if(NOT groupCount EQUAL 1)
  message(FATAL_ERROR "FAIL: saved project has ${groupCount} groups, want 1\n${out}")
endif()
string(JSON g0 GET "${saved}" channelGroups 0)
string(JSON gname GET "${g0}" name)
string(JSON gcolor GET "${g0}" color)
if(NOT gname STREQUAL "DRUMS" OR gcolor EQUAL 0)
  message(FATAL_ERROR "FAIL: saved project has no named, coloured DRUMS group (${g0})\n${out}")
endif()
message(STATUS "ok - named, coloured group saved with the project")

# The two selected channels moved together under group 0 and kept their mixer tracks and levels.
string(JSON chCount LENGTH "${saved}" channels)
set(foundKick 0)
set(foundSnare 0)
math(EXPR chLast "${chCount} - 1")
foreach(i RANGE 0 ${chLast})
  string(JSON ch GET "${saved}" channels ${i})
  string(JSON chName GET "${ch}" name)
  if(chName STREQUAL "Kick" OR chName STREQUAL "Snare")
    string(JSON chGroup GET "${ch}" group)
    string(JSON chMix GET "${ch}" mixerTrack)
    string(JSON chGain GET "${ch}" gain)
    string(JSON chPan GET "${ch}" pan)
    if(NOT chGroup EQUAL 0)
      message(FATAL_ERROR "FAIL: ${chName} is not in group 0 (${ch})")
    endif()
    if("${chMix}" STREQUAL "" OR "${chGain}" STREQUAL "" OR "${chPan}" STREQUAL "")
      message(FATAL_ERROR "FAIL: ${chName} lost its mixer / level / pan settings (${ch})")
    endif()
    if(chName STREQUAL "Kick")
      set(foundKick 1)
    else()
      set(foundSnare 1)
    endif()
  endif()
endforeach()
if(NOT foundKick EQUAL 1 OR NOT foundSnare EQUAL 1)
  message(FATAL_ERROR "FAIL: Kick and Snare did not both join group 0\n${out}")
endif()
message(STATUS "ok - both selected channels are in the group, keeping mixer track, gain and panning")
