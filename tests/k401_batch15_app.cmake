# Gridline - the redrawn tool editors (Shaper, Utility, Hardware Insert, MIDI Out, Pixel Tone, Finger Bass,
# Enhance, Overdrive) in the real app (hidden, isolated config and HOME, SDL's dummy audio), in each layout
# (Studio, Clips, Smooth, Tracker):
#   1. a right-click on one of the editor's switches and on one of its knobs opens the parameter menu;
#   2. a real pointer drag on the knob changes its value as one undo step, and Ctrl+Z takes it back;
#   3. a click on the switch flips it (an editor without switches, "-", checks a second knob's menu);
#   4. a pointer sweep over every item of the plugin window finds no conflicting ImGui ID, nor does Dear
#      ImGui on any frame of the run.
# "atparam <k> [dx dy]" puts the pointer on the last drawn control of parameter k (plus logical px),
# "plug <k...>" prints the undo position and the values, "instview" whether a popup is open.
#   cmake -DAPP=<gridline-app> -DOUT=<dir> -P k401_batch15_app.cmake
cmake_minimum_required(VERSION 3.18)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
# Command on macOS (Ctrl elsewhere): Undo in every shortcut set.
if(APPLE)
  set(M super)
else()
  set(M ctrl)
endif()

function(run tag layout type script)
  set(cfg "${OUT}/cfg_${tag}")
  file(REMOVE_RECURSE "${cfg}")
  file(MAKE_DIRECTORY "${cfg}/gridline" "${cfg}/home")
  file(WRITE "${cfg}/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true, \"ui.layout\": \"${layout}\", \"keys.profile\": \"${layout}\", \"ui.menuStyle\": \"${layout}\"}}\n")
  set(ENV{GRIDLINE_CONFIG_HOME} "${cfg}")
  set(ENV{HOME} "${cfg}/home")
  file(WRITE "${OUT}/${tag}.txt" "${script}")
  execute_process(COMMAND "${APP}" --hidden --no-ui-sounds --no-update-check --size 1440x900 --plugin ${type} --frames 600
                          --dev-input "${OUT}/${tag}.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE err TIMEOUT 300)
  file(WRITE "${OUT}/${tag}.log" "${o}\n${err}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${tag}: gridline-app failed (${rc}): ${err}\n${o}")
  endif()
  set(out "${o}" PARENT_SCOPE)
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

# plug(frame k): the undo position and parameter k's value printed at that frame.
function(plugv frame k)
  if(out MATCHES "plug frame ${frame}: undo ([0-9]+)[^\n]*\n  param ${k} ([-0-9.e]+)")
    set(pos ${CMAKE_MATCH_1} PARENT_SCOPE)
    set(val ${CMAKE_MATCH_2} PARENT_SCOPE)
  else()
    set(pos -1 PARENT_SCOPE)
    set(val "none" PARENT_SCOPE)
  endif()
endfunction()

# <type> <window name> <switch parameter> <knob parameter> <switch click offset, logical px> <fx|gen>
# (Finger Bass has no switch: its Treble knob stands in for the menu check, and the flip is skipped. A row of
# segments puts its pointer target on the first, lit, segment: the offset clicks the next one. An effect's
# window in Smooth carries the track's name, Kick.)
set(editors
  "gl.shaper Shaper 81 57 0 fx"
  "gl.utility Utility 10 0 0 fx"
  "gl.hwinsert Hardware 2 3 100 fx"
  "gl.midiout MIDI 7 8 100 gen"
  "gl.pixeltone Pixel 5 0 0 gen"
  "gl.fingerbass Finger - 0 0 gen"
  "gl.enhance Enhance 1 0 140 fx"
  "gl.overdrive Overdrive 3 2 0 fx")
set(layouts studio live logic tracker)

foreach(e IN LISTS editors)
  separate_arguments(e)
  list(GET e 0 type)
  list(GET e 1 win)
  list(GET e 2 sw)
  list(GET e 3 kn)
  list(GET e 4 dx)
  list(GET e 5 kind)
  set(flip 1)
  if(sw STREQUAL "-")
    set(sw 2)
    set(flip 0)
  endif()
  string(REPLACE "." "_" tname "${type}")
  foreach(layout IN LISTS layouts)
    set(tag "${tname}_${layout}")
    set(sweep "${win}")
    if(layout STREQUAL "logic" AND kind STREQUAL "fx")
      set(sweep "Kick")
    endif()
    run(${tag} ${layout} ${type} "20 atparam ${sw}
52 down 1
53 up 1
56 instview
58 key escape
62 atparam ${kn}
64 down 1
65 up 1
68 instview
70 key escape
80 plug ${kn} ${sw}
82 atparam ${kn}
84 down 0
86 atparam ${kn} 0 -10
88 atparam ${kn} 0 -30
90 atparam ${kn} 0 -50
92 up 0
96 plug ${kn} ${sw}
100 sdlkey z down ${M}
101 sdlkey z up
106 plug ${kn} ${sw}
110 atparam ${sw} ${dx} 0
112 down 0
113 up 0
118 plug ${kn} ${sw}
122 idsweep \"${sweep}\" 3000
123 waitfor idsweep-done 400
126 idconflicts
128 quit discard
")
    set(what "${type} (${layout})")
    check("NOT out MATCHES \"param ${sw} not shown\"" "${what}: switch ${sw} is drawn")
    check("out MATCHES \"instview frame 56:[^\\n]* popup 1\"" "${what}: right-click on switch ${sw} opens the parameter menu")
    check("NOT out MATCHES \"param ${kn} not shown\"" "${what}: knob ${kn} is drawn")
    check("out MATCHES \"instview frame 68:[^\\n]* popup 1\"" "${what}: right-click on knob ${kn} opens the parameter menu")
    plugv(80 ${kn})
    set(pos0 ${pos})
    set(v0 ${val})
    plugv(96 ${kn})
    set(pos1 ${pos})
    set(v1 ${val})
    math(EXPR want "${pos0} + 1")
    check("NOT v0 STREQUAL \"none\" AND NOT v1 STREQUAL v0" "${what}: a pointer drag moves knob ${kn} (${v0} -> ${v1})")
    check("pos1 EQUAL ${want}" "${what}: the drag is one undo step (undo ${pos0} -> ${pos1})")
    plugv(106 ${kn})
    check("val STREQUAL v0" "${what}: Ctrl+Z takes the drag back (${val})")
    if(out MATCHES "plug frame 80:[^\n]*\n  param ${kn} [^\n]*\n  param ${sw} ([-0-9.e]+)")
      set(s0 ${CMAKE_MATCH_1})
    else()
      set(s0 "none")
    endif()
    if(out MATCHES "plug frame 118:[^\n]*\n  param ${kn} [^\n]*\n  param ${sw} ([-0-9.e]+)")
      set(s1 ${CMAKE_MATCH_1})
    else()
      set(s1 "none")
    endif()
    if(flip)
      check("NOT s0 STREQUAL \"none\" AND NOT s1 STREQUAL s0" "${what}: a click flips switch ${sw} (${s0} -> ${s1})")
    endif()
    string(REGEX MATCH "idsweep done [^\n]*" done "${out}")
    check("done MATCHES \" conflicts 0 \"" "${what}: the sweep over the plugin window finds no conflicting ID (${done})")
    string(REGEX MATCH "idsweep window \"[^\"\n]*\" items [0-9]+" swept "${out}")
    check("swept MATCHES \"items [1-9][0-9]+\"" "${what}: the sweep went over the editor's items (${swept})")
    check("out MATCHES \"idconflicts frame [0-9]+ conflicts 0 ids 0\"" "${what}: Dear ImGui reported no conflicting ID on any frame")
  endforeach()
endforeach()

message(STATUS "${passes} passed, ${failures} failed")
if(failures GREATER 0)
  message(FATAL_ERROR "${failures} check(s) failed")
endif()
