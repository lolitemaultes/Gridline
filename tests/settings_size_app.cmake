# Gridline - GitHub #116: the Settings window opens at the size and place it was left at, in the real
# app (hidden, isolated config, SDL's dummy audio driver, 1440x900):
#   1. the first time it has its default size, centred;
#   2. moved and resized, closed and opened again: as it was left;
#   3. the same after a restart;
#   4. the Tracker, which docks it as a page, leaves it as it was, also after a restart there;
#   5. on a smaller main window it still fits inside, and on a larger one it is as it was left again;
#   6. never moved or resized, it opens at its default size, centred, whatever main window it was on.
#   cmake -DAPP=<gridline-app> -DDEMO=<demo.gridline.json> -DOUT=<dir> -P settings_size_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/cfg/home")
set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/cfg")
set(ENV{HOME} "${OUT}/cfg/home")
set(ENV{GRIDLINE_SAVE_LAYOUT} "1")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
file(READ "${DEMO}" demo)
file(WRITE "${OUT}/fixture.gridline.json" "${demo}")

function(run tag size frames script)
  file(WRITE "${OUT}/${tag}.txt" "${script}")
  execute_process(COMMAND "${APP}" "${OUT}/fixture.gridline.json" --hidden --no-ui-sounds --size ${size} --frames ${frames}
                          --screenshot "${OUT}/${tag}.ppm" --dev-input "${OUT}/${tag}.txt" ${ARGN}
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 120)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${tag}: gridline-app failed (${rc}): ${err}\n${out}")
  endif()
  set(${tag}_out "${out}" PARENT_SCOPE)
endfunction()
# The Settings window in the "windows" report asked for at <frame> (printed on the next one): x y w h.
function(settings tag frame)
  math(EXPR frame "${frame} + 1")
  string(REGEX MATCH "windows frame ${frame}:[^\n]*\n(  window [^\n]*\n)*" d "${${tag}_out}")
  if(NOT d MATCHES "window \"Settings\" pos ([-0-9]+)[.0-9]*,([-0-9]+)[.0-9]* size ([0-9]+)[.0-9]*x([0-9]+)")
    message(FATAL_ERROR "FAIL (${tag}): no Settings window at frame ${frame}\n${${tag}_out}")
  endif()
  set(x ${CMAKE_MATCH_1} PARENT_SCOPE)
  set(y ${CMAKE_MATCH_2} PARENT_SCOPE)
  set(w ${CMAKE_MATCH_3} PARENT_SCOPE)
  set(h ${CMAKE_MATCH_4} PARENT_SCOPE)
endfunction()
function(check msg)
  if(NOT (${ARGN}))
    message(FATAL_ERROR "FAIL: ${msg}")
  endif()
  message(STATUS "ok - ${msg}")
endfunction()

run(first 1440x900 24 "8 layout open Settings\n16 windows\n18 layout close Settings\n")
settings(first 16)
check("the first time: the default size (${w}x${h})" w EQUAL 860 AND h EQUAL 560)
math(EXPR cx "${x} + ${w} / 2")
check("... centred (${cx})" cx EQUAL 720)
set(first_place "${x} ${y} ${w} ${h}")
run(cut 900x560 24 "8 layout open Settings\n16 windows\n")
settings(cut 16)
check("cut to a small main window (${w}x${h})" h LESS 560)
run(uncut 1440x900 24 "8 layout open Settings\n16 windows\n")
settings(uncut 16)
set(now "${x} ${y} ${w} ${h}")
check("... and back at its default on a larger one (${now})" now STREQUAL first_place)

file(REMOVE_RECURSE "${OUT}/cfg/gridline")
math(EXPR gx "${x} + ${w} - 4")
math(EXPR gy "${y} + ${h} - 4")
math(EXPR gx2 "${gx} + 120")
math(EXPR gy2 "${gy} + 40")
math(EXPR tx "${x} + 300")
math(EXPR ty "${y} + 10")
math(EXPR tx2 "${tx} - 90")
math(EXPR ty2 "${ty} - 30")
run(resized 1440x900 70 "8 layout open Settings
14 move ${gx} ${gy}
16 down 0
18 move ${gx2} ${gy2}
20 up 0
24 move ${tx} ${ty}
26 down 0
28 move ${tx2} ${ty2}
30 up 0
34 windows
36 layout close Settings
44 layout open Settings
54 windows
")
set(x0 ${x})
settings(resized 34)
set(left "${x} ${y} ${w} ${h}")
check("dragging its corner and title bar resizes and moves it (${left})" w EQUAL 980 AND h EQUAL 600 AND x LESS x0)
settings(resized 54)
set(now "${x} ${y} ${w} ${h}")
check("closed and opened again it is as it was left (${now})" now STREQUAL left)

run(restart 1440x900 24 "8 layout open Settings\n16 windows\n")
settings(restart 16)
set(now "${x} ${y} ${w} ${h}")
check("... and after a restart (${now})" now STREQUAL left)

run(tracker 1440x900 110 "8 layout open Settings
16 windows
50 windows
54 layout close Settings
80 layout open Settings
100 windows
" --layout-dev --switch-layout tracker@24 --switch-layout studio@64)
if(NOT tracker_out MATCHES "windows frame 51:" OR tracker_out MATCHES "windows frame 51:[^\n]*\n(  window [^\n]*\n)*  window \"Settings\"")
  message(FATAL_ERROR "FAIL: Settings is not a docked page in the Tracker\n${tracker_out}")
endif()
settings(tracker 100)
set(now "${x} ${y} ${w} ${h}")
check("... and after it was a page of the Tracker (${now})" now STREQUAL left)

set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/cfg-tracker")
run(page 1440x900 30 "8 layout open Settings\n" --layout-dev --layout tracker)
run(unpaged 1440x900 60 "36 layout open Settings\n50 windows\n" --layout-dev --layout tracker --switch-layout studio@15)
set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/cfg")
settings(unpaged 50)
check("a page of the Tracker at the last exit opens at the default size (${w}x${h})" w EQUAL 860 AND h EQUAL 560)

run(small 900x560 24 "8 layout open Settings\n16 windows\n")
settings(small 16)
math(EXPR right "${x} + ${w}")
math(EXPR bottom "${y} + ${h}")
check("on a smaller main window it fits inside (${x} ${y} ${w} ${h})" x GREATER_EQUAL 0 AND y GREATER_EQUAL 0 AND right LESS_EQUAL 900 AND bottom LESS_EQUAL 560)

run(large 1440x900 24 "8 layout open Settings\n16 windows\n")
settings(large 16)
set(now "${x} ${y} ${w} ${h}")
check("... and on a larger one again it is as it was left (${now})" now STREQUAL left)
