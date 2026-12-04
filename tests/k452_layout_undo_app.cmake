# Gridline - undo with a plugin window focused, in every layout (Studio, Clips, Smooth, Tracker), each with
# its own default key set: a knob drag in the instrument's editor is one undo step, the set's undo chord
# typed while that window has the keyboard takes it back and its redo chord brings it again. On macOS the
# Smooth set keeps Command apart from Control, so its chords are Cmd+Z and Cmd+Shift+Z there.
#   cmake -DAPP=<gridline-app> -DDEMO=<demo.gridline.json> -DOUT=<dir> -P k452_layout_undo_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
file(READ "${DEMO}" demo)
set(failed 0)

foreach(L studio live logic tracker)
  set(cfg "${OUT}/cfg_${L}")
  file(MAKE_DIRECTORY "${cfg}/gridline" "${cfg}/home")
  file(WRITE "${cfg}/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true, \"ui.layout\": \"${L}\", \"keys.profile\": \"${L}\", \"ui.menuStyle\": \"${L}\"}}\n")
  file(WRITE "${cfg}/song.gridline.json" "${demo}")
  set(mod "ctrl")
  if(CMAKE_HOST_APPLE AND L STREQUAL "logic")
    set(mod "super")
  endif()
  file(WRITE "${cfg}/input.txt" "10 plug 0
12 atparam 0
14 down 0
16 atparam 0 0 -10
18 atparam 0 0 -20
20 atparam 0 0 -30
22 up 0
26 plug 0
30 sdlkey z down ${mod}
31 sdlkey z up
36 plug 0
40 sdlkey z down ${mod}+shift
41 sdlkey z up
46 plug 0
")
  set(ENV{GRIDLINE_CONFIG_HOME} "${cfg}")
  set(ENV{HOME} "${cfg}/home")
  execute_process(COMMAND "${APP}" "${cfg}/song.gridline.json" --hidden --no-ui-sounds --size 1440x900 --frames 52 --plugin gl.wavetable
                          --dev-input "${cfg}/input.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 180)
  file(WRITE "${OUT}/${L}.log" "${out}\n---- stderr ----\n${err}")
  if(NOT rc EQUAL 0)
    message(SEND_ERROR "FAIL: ${L}: gridline-app failed (${rc})")
    set(failed 1)
    continue()
  endif()
  set(vals "")
  set(poss "")
  foreach(f 10 26 36 46)
    if(NOT out MATCHES "plug frame ${f}: undo ([0-9]+) of [0-9]+ undoLabel \"[^\"]*\" redoLabel \"[^\"]*\" data [0-9a-f]+\n  param 0 ([-0-9.]+)")
      message(SEND_ERROR "FAIL: ${L}: no plugin dump at frame ${f} (log ${OUT}/${L}.log)")
      set(failed 1)
      break()
    endif()
    list(APPEND poss "${CMAKE_MATCH_1}")
    list(APPEND vals "${CMAKE_MATCH_2}")
  endforeach()
  list(LENGTH vals nv)
  if(NOT nv EQUAL 4)
    continue()
  endif()
  list(GET vals 0 v0)
  list(GET vals 1 v1)
  list(GET vals 2 v2)
  list(GET vals 3 v3)
  list(GET poss 0 p0)
  list(GET poss 1 p1)
  math(EXPR want "${p0} + 1")
  if(v1 STREQUAL v0 OR NOT p1 EQUAL want)
    message(SEND_ERROR "FAIL: ${L}: the knob drag in the plugin window should be one undo step (${v0} -> ${v1}, position ${p0} -> ${p1})")
    set(failed 1)
  elseif(NOT v2 STREQUAL v0)
    message(SEND_ERROR "FAIL: ${L}: the undo chord (${mod}+Z) with the plugin window focused should restore ${v0} (got ${v2})")
    set(failed 1)
  elseif(NOT v3 STREQUAL v1)
    message(SEND_ERROR "FAIL: ${L}: the redo chord (${mod}+Shift+Z) should bring back ${v1} (got ${v3})")
    set(failed 1)
  else()
    message(STATUS "ok - ${L}: undo and redo with the plugin window focused (${mod}+Z, ${mod}+Shift+Z)")
  endif()
endforeach()
if(failed)
  message(FATAL_ERROR "k452 layout undo: failures above")
endif()
