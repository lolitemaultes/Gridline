# Gridline - K-525: the Slots view's effect list, used with the pointer in the real app (hidden, isolated
# config and HOME, SDL's dummy audio), on a project whose insert 1 holds 14 effects (the box shows 10):
#   1. the list shows the first 10 effects and no add row yet (it is the list's 15th row);
#   2. the plain wheel over the list scrolls it to its end: effects 5..14 and the add row (slot 15);
#   3. a click on the add row opens the effect picker; its search and Enter add the Reverb as effect 15,
#      after the last one, and the list stays at its end (the new effect and the add row in view);
#   4. Alt + wheel over an effect moves it past its neighbour (one notch up: effect 14 above effect 13),
#      while the plain wheel never moves an effect.
#   cmake -DAPP=<gridline-app> -DSONG=<k525_fx14.gridline.json> -DOUT=<dir> -P k525_list_app.cmake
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

# run(<tag> <dev input>): stdout in ${tag}_out
function(run tag script)
  configure_file("${SONG}" "${OUT}/${tag}.gridline.json" COPYONLY)
  file(WRITE "${OUT}/${tag}.txt" "3 move 3 895\n${script}")
  execute_process(COMMAND "${APP}" "${OUT}/${tag}.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size 1440x900
                          --layout studio --show mixer --mixer-view ext,sel1-1 --frames 60 --dev-input "${OUT}/${tag}.txt"
                          --screenshot "${OUT}/${tag}.ppm"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 180)
  file(WRITE "${OUT}/${tag}.log" "${out}\n---- stderr ----\n${err}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${tag}: gridline-app failed (${rc}): ${err}")
  endif()
  set(${tag}_out "${out}" PARENT_SCOPE)
endfunction()

# The rows of insert 1 in one "mixer" dump (the last dump of the run when there are several).
function(rows_of text var addvar)
  string(REGEX MATCHALL "  row track 1 slot [0-9]+ " r "${text}")
  set(ks "")
  foreach(x ${r})
    string(REGEX MATCH "slot ([0-9]+)" _ "${x}")
    list(APPEND ks "${CMAKE_MATCH_1}")
  endforeach()
  list(LENGTH ks n)
  string(REPLACE ";" "," ks "${ks}")
  set(${var} "${ks}" PARENT_SCOPE)
  set(${var}_n "${n}" PARENT_SCOPE)
  if(text MATCHES "addrow track 1 slot ([0-9]+) y ([0-9.]+)")
    set(${addvar} "${CMAKE_MATCH_1}" PARENT_SCOPE)
  else()
    set(${addvar} "-" PARENT_SCOPE)
  endif()
endfunction()

# 0. where the list's box is
run(box "20 rectof slotbox1\n")
if(NOT box_out MATCHES "slotbox1 ([0-9.]+) ([0-9.]+) ([0-9.]+) ([0-9.]+)")
  message(FATAL_ERROR "the Slots box of insert 1 is not drawn:\n${box_out}")
endif()
set(m1 "${CMAKE_MATCH_1}")
set(m2 "${CMAKE_MATCH_2}")
set(m3 "${CMAKE_MATCH_3}")
set(m4 "${CMAKE_MATCH_4}")
string(REGEX REPLACE "\\..*" "" bx0 "${m1}")
string(REGEX REPLACE "\\..*" "" by0 "${m2}")
string(REGEX REPLACE "\\..*" "" bx1 "${m3}")
string(REGEX REPLACE "\\..*" "" by1 "${m4}")
math(EXPR cx "(${bx0} + ${bx1}) / 2 - 6")
math(EXPR cy "(${by0} + ${by1}) / 2")
math(EXPR lasty "${by1} - 12")  # the last row of the box (3 px pad, 18 px rows)
math(EXPR topy "${by0} + 12")   # the first row

# 1. as opened
run(open "20 mixer\n")
rows_of("${open_out}" r0 add0)
check("open: the box shows 10 effects (${r0_n})" r0_n EQUAL 10)
check("open: the first is effect 1, the last effect 10 (${r0})" r0 MATCHES "^0,.*,9$")
check("open: the add row is out of view (${add0})" add0 STREQUAL "-")

# 2. the plain wheel scrolls the list to its end; it never moves an effect
run(scroll "20 move ${cx} ${cy}\n22 wheel -3\n24 wheel -3\n26 wheel -3\n30 mixer\n32 docstate\n")
rows_of("${scroll_out}" r1 add1)
check("scroll: the box still shows 10 rows, 9 effects and the add row (${r1_n} effects, add ${add1})" r1_n EQUAL 9 AND add1 STREQUAL "14")
check("scroll: effects 6..14 in view (${r1})" r1 MATCHES "^5,.*,13$")

# 3. the add row: a click opens the picker; Reverb goes in after the last effect
run(add "20 move ${cx} ${cy}\n22 wheel -9\n26 move ${cx} ${lasty}\n28 down 0\n29 up 0\n33 text Reverb\n36 key enter\n44 mixer\n")
rows_of("${add_out}" r2 add2)
check("add: Reverb is effect 15, in view at the list's end (${r2}, add row ${add2})" r2 MATCHES ",14$" AND add2 STREQUAL "15")
check("add: the new row reads Reverb" add_out MATCHES "row track 1 slot 14 [^\n]*name Reverb")

# 4. Alt + wheel over the first effect moves it down one place; the plain wheel never does
run(move "20 move ${cx} ${topy}\n22 mixer\n24 mod alt 1\n25 wheel -1\n27 mod alt 0\n30 mixer\n")
string(REGEX MATCHALL "row track 1 slot 0 [^\n]*name [^\n]*" first "${move_out}")
list(LENGTH first nf)
if(nf EQUAL 2)
  list(GET first 0 f0)
  list(GET first 1 f1)
  string(REGEX MATCH "name (.*)$" _ "${f0}")
  set(n_before "${CMAKE_MATCH_1}")
  string(REGEX MATCH "name (.*)$" _ "${f1}")
  set(n_after "${CMAKE_MATCH_1}")
  string(REGEX MATCH "row track 1 slot 1 [^\n]*name ([^\n]*)" _ "${move_out}")
  check("move: Alt + wheel down moves effect 1 below effect 2 (${n_before} -> ${n_after})" NOT n_before STREQUAL n_after)
  string(FIND "${move_out}" "row track 1 slot 1 " _p)
  string(SUBSTRING "${move_out}" ${_p} -1 tail)
  check("move: the moved effect is now second" tail MATCHES "name ${n_before}")
else()
  check("move: two dumps of the list (${nf})" FALSE)
endif()
check("scroll: the plain wheel moved nothing (the project is unchanged)" scroll_out MATCHES "docstate modified 0")

if(fails GREATER 0)
  message(FATAL_ERROR "FAIL: ${fails} check(s) failed")
endif()
