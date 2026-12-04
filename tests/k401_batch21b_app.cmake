# Gridline - the redrawn Image Synth, Spectra Morph, Grain Scanner, Spline Scratch, Turntable FX (old), Level Meter,
# Spectrogram and Clock editors in the real app (hidden, isolated config and HOME, SDL's dummy audio), in each layout
# (Studio, Clips, Smooth, Tracker):
#   1. a right-click on one of the editor's switches and on one of its knobs opens the parameter menu;
#   2. a real pointer drag on the knob changes its value as one undo step, and Ctrl+Z takes it back;
#   3. a click on the switch flips it;
#   4. a pointer sweep over every item of the plugin window finds no conflicting ImGui ID, nor does Dear
#      ImGui on any frame of the run.
# Then the two interactive graphs by real pointer (Studio): the Spectra Morph square (drag left / right for X, up /
# down for Y, Shift for fine, the wheel for the motion rate, double-click to reset, the hover readout, one undo
# step a gesture) and the Turntable platter (drag round it to scratch, as before; Shift for a fine scratch, the
# wheel nudges it, double-click back to the live position, the hover readout, one undo step a gesture).
# "atparam <k> [dx dy]" puts the pointer on the last drawn control of parameter k (plus logical px),
# "plug <k...>" prints the undo position and the values, "instview" whether a popup is open, "hint" the hint line.
#   cmake -DAPP=<gridline-app> -DOUT=<dir> [-DONLY=<type>] -P k401_batch21b_app.cmake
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

# plugv(frame k): the undo position and parameter k's value printed at that frame (k first in the plug line).
function(plugv frame k)
  if(out MATCHES "plug frame ${frame}: undo ([0-9]+)[^\n]*\n  param ${k} ([-0-9.e]+)")
    set(pos ${CMAKE_MATCH_1} PARENT_SCOPE)
    set(val ${CMAKE_MATCH_2} PARENT_SCOPE)
  else()
    set(pos -1 PARENT_SCOPE)
    set(val "none" PARENT_SCOPE)
  endif()
endfunction()
# second(frame k): the value of the second parameter of the plug line at that frame.
function(second frame)
  if(out MATCHES "plug frame ${frame}:[^\n]*\n  param [0-9]+ [^\n]*\n  param [0-9]+ ([-0-9.e]+)")
    set(val2 ${CMAKE_MATCH_1} PARENT_SCOPE)
  else()
    set(val2 "none" PARENT_SCOPE)
  endif()
endfunction()
function(third frame)
  if(out MATCHES "plug frame ${frame}:[^\n]*\n  param [0-9]+ [^\n]*\n  param [0-9]+ [^\n]*\n  param [0-9]+ ([-0-9.e]+)")
    set(val3 ${CMAKE_MATCH_1} PARENT_SCOPE)
  else()
    set(val3 "none" PARENT_SCOPE)
  endif()
endfunction()
# |a - b| in millionths (CMake has no floats: the values are compared as scaled integers).
function(absdiff a b outv)
  foreach(v a b)
    set(x "${${v}}")
    set(neg 0)
    if(x MATCHES "^-")
      set(neg 1)
      string(SUBSTRING "${x}" 1 -1 x)
    endif()
    string(REGEX MATCH "^([0-9]+)\\.?([0-9]*)" _ "${x}")
    set(ip "${CMAKE_MATCH_1}")
    set(fp "${CMAKE_MATCH_2}000000")
    string(SUBSTRING "${fp}" 0 6 fp)
    string(REGEX REPLACE "^0+([0-9])" "\\1" fp "${fp}")
    math(EXPR s "${ip} * 1000000 + ${fp}")
    if(neg)
      math(EXPR s "0 - ${s}")
    endif()
    set(s_${v} ${s})
  endforeach()
  math(EXPR d "${s_a} - ${s_b}")
  if(d LESS 0)
    math(EXPR d "0 - ${d}")
  endif()
  set(${outv} ${d} PARENT_SCOPE)
endfunction()

# <type> <window> <switch parameter> <switch dx: logical px from its pointer spot (a segment switch: the selected segment) to the one clicked> <knob parameter, or - for none> <second switch for the menu, or ->
# <scroll: a parameter whose control is at the top of the editor, to scroll a short window (Clips shows a tall
# instrument in a scrolling window) down to the controls at the bottom, or ->. Every control is aimed at again just
# before it is pressed (a busy machine may lay the window out a few frames late, or still be scrolling). The Clock has no knob: its second
# switch gets the menu, and the drag and Ctrl+Z steps are left out (there is nothing to drag).
# (numbers checked by gridline_test_k401_batch21b and test_k401_collab_params). Effects open in the effect editor
# window ("fxeditor" is in its name in every layout); instruments in the channel window named after the plugin.
set(editors
  "gl.imagesynth Image 0 74 2 - -"
  "gl.spectramorph Spectra 17 0 18 - 0"
  "gl.grainscan Grain 8 0 0 - -"
  "gl.splinescratch Spline 7 0 0 - -"
  "gl.scratcher fxeditor 2 0 3 - -"
  "gl.meter fxeditor 4 0 2 - -"
  "gl.spectro fxeditor 5 0 2 - -"
  "gl.clock fxeditor 0 87 - 1 -")
set(layouts studio live logic tracker)

foreach(e IN LISTS editors)
  separate_arguments(e)
  list(GET e 0 type)
  list(GET e 1 win)
  list(GET e 2 sw)
  list(GET e 3 swdx)
  list(GET e 4 kn)
  list(GET e 5 sw2)
  list(GET e 6 scroll)
  if(DEFINED ONLY AND NOT type STREQUAL ONLY)
    continue()
  endif()
  set(drag "82 atparam ${kn}
84 down 0
86 atparam ${kn} 0 -10
88 atparam ${kn} 0 -30
90 atparam ${kn} 0 -50
92 up 0
96 plug ${kn} ${sw}
100 sdlkey z down ${M}
101 sdlkey z up
106 plug ${kn} ${sw}
")
  set(menu2 ${kn})
  if(kn STREQUAL "-")
    set(menu2 ${sw2})
    set(kn ${sw2})
    set(nodrag 1)
  else()
    set(nodrag 0)
  endif()
  string(REPLACE "." "_" tname "${type}")
  foreach(layout IN LISTS layouts)
    # (Clips also shows an effect's parameters as plain knobs in the device band under the grid; "atparam"
    # prefers the control in the plugin's editor window, and scrolls a control out of its window's view into it.)
    set(tag "${tname}_${layout}")
    if(nodrag)
      set(drag "")
    endif()
    set(pre "")
    if(NOT scroll STREQUAL "-" AND layout STREQUAL "live")
      set(pre "10 atparam ${scroll} 0 -40
12 wheel -30
")
    endif()
    run(${tag} ${layout} ${type} "${pre}20 atparam ${sw} ${swdx} 0
48 atparam ${sw} ${swdx} 0
52 down 1
53 up 1
56 instview
58 key escape
62 atparam ${menu2}
64 down 1
65 up 1
68 instview
70 key escape
80 plug ${kn} ${sw}
${drag}110 atparam ${sw} ${swdx} 0
112 down 0
113 up 0
118 plug ${kn} ${sw}
122 idsweep \"${win}\" 3000
123 waitfor idsweep-done 400
126 idconflicts
128 quit discard
")
    set(what "${type} (${layout})")
    check("NOT out MATCHES \"param ${sw} not shown\"" "${what}: switch ${sw} is drawn")
    check("out MATCHES \"instview frame 56:[^\\n]* popup 1\"" "${what}: right-click on switch ${sw} opens the parameter menu")
    check("NOT out MATCHES \"param ${menu2} not shown\"" "${what}: control ${menu2} is drawn")
    check("out MATCHES \"instview frame 68:[^\\n]* popup 1\"" "${what}: right-click on control ${menu2} opens the parameter menu")
    if(NOT nodrag)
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
    endif()
    second(80)
    set(s0 ${val2})
    second(118)
    set(s1 ${val2})
    check("NOT s0 STREQUAL \"none\" AND NOT s1 STREQUAL s0" "${what}: a click flips switch ${sw} (${s0} -> ${s1})")
    string(REGEX MATCH "idsweep done [^\n]*" done "${out}")
    check("done MATCHES \" conflicts 0 \"" "${what}: the sweep over the plugin window finds no conflicting ID (${done})")
    string(REGEX MATCH "idsweep window \"[^\"\n]*\" items [0-9]+" swept "${out}")
    check("swept MATCHES \"items [1-9][0-9]+\"" "${what}: the sweep went over the editor's items (${swept})")
    check("out MATCHES \"idconflicts frame [0-9]+ conflicts 0 ids 0\"" "${what}: Dear ImGui reported no conflicting ID on any frame")
  endforeach()
endforeach()

# ---- the Spectra Morph square: X 5, Y 6, motion rate 7 (defaults 0, 0, 0; the square is the last control of X)
foreach(layout IN ITEMS studio tracker)
  set(tag "gl_spectramorph_pad_${layout}")
  run(${tag} ${layout} gl.spectramorph "20 plug 5 6 7
24 atparam 5 0 0
26 down 0
28 atparam 5 40 0
30 atparam 5 40 -30
32 up 0
36 plug 5 6 7
38 hint
40 sdlkey z down ${M}
41 sdlkey z up
46 plug 5 6 7
50 mod shift 1
52 atparam 5 0 0
54 down 0
56 atparam 5 40 0
58 up 0
60 mod shift 0
64 plug 5 6 7
70 atparam 5 0 0
72 wheel 1
74 wheel 1
78 move 5 5
84 plug 5 6 7
90 atparam 5 30 30
92 down 0
93 up 0
94 down 0
95 up 0
100 plug 5 6 7
104 quit discard
")
  set(what "gl.spectramorph square (${layout})")
  check("NOT out MATCHES \"param 5 not shown\"" "${what}: the square is drawn")
  plugv(20 5)
  set(p0 ${pos})
  set(x0 ${val})
  plugv(36 5)
  set(p1 ${pos})
  set(x1 ${val})
  second(36)
  set(y1 ${val2})
  math(EXPR want "${p0} + 1")
  check("NOT x1 STREQUAL x0 AND NOT x1 STREQUAL \"none\"" "${what}: a press and a drag left to right set X (${x0} -> ${x1})")
  check("NOT y1 STREQUAL \"0.000000\" AND NOT y1 STREQUAL \"none\"" "${what}: the drag up sets Y (${y1})")
  check("p1 EQUAL ${want}" "${what}: the press and drag are one undo step (undo ${p0} -> ${p1})")
  check("out MATCHES \"hint frame 38: X [0-9]+%  Y [0-9]+%\"" "${what}: the hover readout shows X and Y")
  plugv(46 5)
  check("val STREQUAL x0" "${what}: Ctrl+Z takes the gesture back (${val})")
  plugv(46 5)
  set(xa ${val})
  plugv(64 5)
  set(xb ${val})
  absdiff(${xa} ${xb} dfine)
  check("dfine GREATER 1000 AND dfine LESS 80000" "${what}: a Shift drag of 40 px moves X finely (${xa} -> ${xb})")
  third(64)
  set(r0 ${val3})
  third(84)
  set(r1 ${val3})
  plugv(64 5)
  set(q0 ${pos})
  plugv(84 5)
  set(q1 ${pos})
  math(EXPR want "${q0} + 1")
  check("NOT r1 STREQUAL r0 AND NOT r1 STREQUAL \"none\"" "${what}: the wheel sets the motion rate (${r0} -> ${r1})")
  check("q1 EQUAL ${want}" "${what}: a run of wheel steps is one undo step (undo ${q0} -> ${q1})")
  plugv(100 5)
  set(xr ${val})
  second(100)
  check("xr STREQUAL \"0.000000\" AND val2 STREQUAL \"0.000000\"" "${what}: a double-click resets X and Y (${xr}, ${val2})")
endforeach()

# ---- the Turntable platter: Platter 0, Hold platter 1 (the platter is the last control of parameter 0)
foreach(layout IN ITEMS studio tracker)
  set(tag "gl_scratcher_platter_${layout}")
  run(${tag} ${layout} gl.scratcher "20 plug 0 1
24 atparam 0 60 -4
26 down 0
28 atparam 0 42 -46
30 atparam 0 0 -64
31 plug 0 1
32 up 0
36 plug 0 1
38 hint
40 sdlkey z down ${M}
41 sdlkey z up
46 plug 0 1
50 mod shift 1
52 atparam 0 60 -4
54 down 0
56 atparam 0 42 -46
58 atparam 0 0 -64
60 up 0
62 mod shift 0
64 plug 0 1
70 atparam 0 0 0
72 wheel -1
74 wheel -1
78 move 5 5
84 plug 0 1
90 atparam 0 30 30
92 down 0
93 up 0
94 down 0
95 up 0
100 plug 0 1
104 quit discard
")
  set(what "gl.scratcher platter (${layout})")
  check("NOT out MATCHES \"param 0 not shown\"" "${what}: the platter is drawn")
  plugv(20 0)
  set(p0 ${pos})
  set(h0 ${val})
  plugv(36 0)
  set(p1 ${pos})
  set(h1 ${val})
  absdiff(${h1} ${h0} dturn)
  check("dturn GREATER 600000" "${what}: a quarter turn anticlockwise pulls the record back (${h0} -> ${h1})")
  second(31)
  check("val2 STREQUAL \"1.000000\"" "${what}: the platter is held while it is dragged (${val2})")
  second(36)
  check("val2 STREQUAL \"0.000000\"" "${what}: and let go on release (${val2})")
  math(EXPR want "${p0} + 1")
  check("p1 EQUAL ${want}" "${what}: the scratch is one undo step (undo ${p0} -> ${p1})")
  check("out MATCHES \"hint frame 38: platter [0-9]+%\"" "${what}: the readout shows the platter position")
  plugv(46 0)
  check("val STREQUAL h0" "${what}: Ctrl+Z takes the scratch back (${val})")
  plugv(64 0)
  set(hf ${val})
  absdiff(${hf} ${h0} dfine)
  check("dfine GREATER 20000 AND dfine LESS 250000" "${what}: a Shift scratch moves the platter finely (${h0} -> ${hf})")
  plugv(64 0)
  set(q0 ${pos})
  set(w0 ${val})
  plugv(84 0)
  set(q1 ${pos})
  set(w1 ${val})
  math(EXPR want "${q0} + 1")
  check("NOT w1 STREQUAL w0" "${what}: the wheel nudges the platter (${w0} -> ${w1})")
  check("q1 EQUAL ${want}" "${what}: a run of wheel steps is one undo step (undo ${q0} -> ${q1})")
  plugv(100 0)
  check("val STREQUAL \"0.000000\"" "${what}: a double-click brings the platter back to the live position (${val})")
endforeach()

message(STATUS "${passes} passed, ${failures} failed")
if(failures GREATER 0)
  message(FATAL_ERROR "${failures} check(s) failed")
endif()
