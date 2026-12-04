# Gridline - the redrawn editors of Halftone, Facet, Alloy and String Model in the real app (hidden,
# isolated config, SDL's dummy audio driver), in each of the four layouts (Studio, Clips, Smooth, Tracker):
#   1. a knob dragged with the pointer changes its parameter as one undo step, and one undo takes it back;
#   2. a switch clicked with the pointer flips its parameter as one undo step;
#   3. a right-click on the knob opens the parameter menu (automation, MIDI link, macros).
# "atparam <k> [dx dy]" puts the pointer on the last drawn control of parameter k (plus logical px),
# "plug <k...>" prints the undo position and the values, "instview" whether a popup is open.
#   cmake -DAPP=<gridline-app> -DOUT=<dir> -P k401_models_b11_app.cmake
cmake_minimum_required(VERSION 3.18)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")

function(run tag type layout script)
  file(REMOVE_RECURSE "${OUT}/cfg_${tag}")
  file(MAKE_DIRECTORY "${OUT}/cfg_${tag}")
  set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/cfg_${tag}")
  set(ENV{HOME} "${OUT}/cfg_${tag}")
  file(WRITE "${OUT}/${tag}.txt" "${script}")
  execute_process(COMMAND "${APP}" --hidden --no-ui-sounds --no-update-check --size 1600x1000 --layout ${layout} --plugin ${type} --frames 120
                          --dev-input "${OUT}/${tag}.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 180)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${tag}: gridline-app failed (${rc}): ${err}\n${out}")
  endif()
  set(out "${out}" PARENT_SCOPE)
  file(REMOVE_RECURSE "${OUT}/cfg_${tag}")
endfunction()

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

# "plug frame N: undo P ...\n  param K V": the undo position and the value of parameter K at frame N.
function(plugv frame k)
  if(out MATCHES "plug frame ${frame}: undo ([0-9]+) [^\n]*\n  param ${k} ([-0-9.]+)")
    set(pos ${CMAKE_MATCH_1} PARENT_SCOPE)
    set(val ${CMAKE_MATCH_2} PARENT_SCOPE)
  else()
    set(pos -1 PARENT_SCOPE)
    set(val -1 PARENT_SCOPE)
  endif()
endfunction()

# <type> <knob parameter> <switch parameter> (Halftone: part A tremolo, velocity to attack time;
# Facet: filter width, velocity to attack; Alloy: unison phase, flat resonance; String Model: damping, cabinet).
set(editors "gl.harmor 19 16" "gl.additive 16 112" "gl.alloy 16 54" "gl.string 6 28")
set(layouts studio live logic tracker)

foreach(e IN LISTS editors)
  separate_arguments(e)
  list(GET e 0 type)
  list(GET e 1 kn)
  list(GET e 2 sw)
  foreach(layout IN LISTS layouts)
    string(REPLACE "." "_" tag "${type}_${layout}")
    run(${tag} ${type} ${layout} "10 plug ${kn} ${sw}
12 atparam ${kn}
14 down 0
16 atparam ${kn} 0 -12
18 atparam ${kn} 0 -30
20 atparam ${kn} 0 -45
22 up 0
26 plug ${kn} ${sw}
30 undo
34 plug ${kn} ${sw}
38 atparam ${sw}
40 down 0
41 up 0
44 plug ${kn} ${sw}
48 atparam ${kn}
50 down 1
51 up 1
54 instview
56 key escape
70 quit discard
")
    set(what "${type} (${layout})")
    check("NOT out MATCHES \"param ${kn} not shown\"" "${what}: knob ${kn} is drawn")
    check("NOT out MATCHES \"param ${sw} not shown\"" "${what}: switch ${sw} is drawn")
    plugv(10 ${kn})
    set(pos0 ${pos})
    set(v0 ${val})
    plugv(26 ${kn})
    math(EXPR want "${pos0} + 1")
    check("NOT val STREQUAL \"${v0}\" AND pos EQUAL ${want}" "${what}: dragging knob ${kn} changes it (${v0} -> ${val}) as one undo step (${pos0} -> ${pos})")
    plugv(34 ${kn})
    check("val STREQUAL \"${v0}\" AND pos EQUAL ${pos0}" "${what}: one undo takes the drag back (${val})")
    if(out MATCHES "plug frame 34: undo [0-9]+ [^\n]*\n  param ${kn} [-0-9.]+\n  param ${sw} ([-0-9.]+)")
      set(s0 ${CMAKE_MATCH_1})
    else()
      set(s0 -1)
    endif()
    if(out MATCHES "plug frame 44: undo ([0-9]+) [^\n]*\n  param ${kn} [-0-9.]+\n  param ${sw} ([-0-9.]+)")
      set(p1 ${CMAKE_MATCH_1})
      set(s1 ${CMAKE_MATCH_2})
    else()
      set(p1 -1)
      set(s1 -1)
    endif()
    check("NOT s1 STREQUAL \"${s0}\" AND p1 EQUAL ${want}" "${what}: clicking switch ${sw} flips it (${s0} -> ${s1}) as one undo step")
    check("out MATCHES \"instview frame 54:[^\\n]* popup 1\"" "${what}: right-click on knob ${kn} opens the parameter menu")
  endforeach()
endforeach()

message(STATUS "${passes} passed, ${failures} failed")
if(failures GREATER 0)
  message(FATAL_ERROR "${failures} check(s) failed")
endif()
