# Gridline - the controller and routing editors of round 22 (Peak Follower, X-Y Pad, X-Y-Z Pad, Formula Mod,
# Control Deck, Mixer Send, Bus Send, Bus Return) in the real app (hidden, isolated config and HOME, SDL's dummy audio):
#   in each layout (Studio, Clips, Smooth, Tracker):
#   1. a right-click on the editor's switch (where it has one) and on one of its knobs opens the parameter menu;
#   2. a real pointer drag on that knob changes its value as one undo step, and Ctrl+Z takes it back;
#   3. a click on the switch flips it;
#      (Peak Follower in Clips: its Smooth toggle by click, see below);
#   4. a pointer sweep over every item of the plugin window finds no conflicting ImGui ID, nor does Dear ImGui
#      on any frame of the run;
#   in Studio:
#   5. the X-Y Pad: a drag on the pad moves X and Y as one undo step; a double-click resets both;
#   6. the X-Y-Z Pad's Z strip: a drag up raises Z (one undo step), the wheel steps it;
#   7. the Control Deck: a drag on its pad moves the pad's two controls (one undo step); the inspector's Slider
#      type and Add 8 are one undo step each;
#   8. the Mixer Send's target opens its picker; the Route numbering is one undo step.
#   cmake -DAPP=<gridline-app> -DOUT=<dir> -P k401_g2_app.cmake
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

# plugv(frame k): the undo position and parameter k's value printed at that frame (k must be the first printed).
function(plugv frame k)
  if(out MATCHES "plug frame ${frame}: undo ([0-9]+)[^\n]*\n  param ${k} ([-0-9.e]+)")
    set(pos ${CMAKE_MATCH_1} PARENT_SCOPE)
    set(val ${CMAKE_MATCH_2} PARENT_SCOPE)
  else()
    set(pos -1 PARENT_SCOPE)
    set(val "none" PARENT_SCOPE)
  endif()
endfunction()
# pval(frame k): parameter k's value printed at that frame (anywhere in the block).
function(pval frame k)
  if(out MATCHES "plug frame ${frame}: [^\n]*\n(  param [^\n]*\n)*  param ${k} ([-0-9.e]+)")
    set(val ${CMAKE_MATCH_2} PARENT_SCOPE)
  else()
    set(val "none" PARENT_SCOPE)
  endif()
endfunction()

# <type> <switch parameter or -> <x offset on it, logical px> <knob parameter> (the editor window is "fxeditor").
# The pointer goes to each control just before it is pressed: a floating window can still settle in the first frames.
# Peak Follower: the engine switch's Legacy half; Mixer Send: the Route numbering button; buses: bus 2.
set(editors
  "gl.peakctl 15 -40 17 clipsknobhidden"
  "gl.xyctl 9 0 8"
  "gl.xyzctl - 0 3"
  "gl.formulactl - 0 0"
  "gl.surface - 0 0"
  "gl.send 4 154 1"
  "gl.bussend 0 53 1"
  "gl.busreturn 0 53 1")
set(layouts studio live logic tracker)

foreach(e IN LISTS editors)
  separate_arguments(e)
  list(GET e 0 type)
  set(win fxeditor)
  list(GET e 1 sw)
  list(GET e 2 swdx)
  list(GET e 3 kn)
  string(REPLACE "." "_" tname "${type}")
  if(sw STREQUAL "-")
    set(swa "")
    set(swb "")
    set(swp "")
  else()
    set(swa "48 atparam ${sw}
52 down 1
53 up 1
56 instview
58 key escape
")
    set(swb "110 atparam ${sw} ${swdx} 0
112 down 0
113 up 0
")
    set(swp " ${sw}")
  endif()
  # Peak Follower in Clips: the floating window at full size is cut short by the device chain under it, so its
  # knob rows sit behind the chain (the window scrolls); there the knob checks use the Link targets' Smooth toggle
  # by click instead of a knob drag.
  list(LENGTH e en)
  set(kn0 ${kn})
  foreach(layout IN LISTS layouts)
    set(kn ${kn0})
    set(clickknob 0)
    if(en GREATER 4 AND layout STREQUAL "live")
      set(kn 13)
      set(clickknob 1)
    endif()
    set(tag "${tname}_${layout}")
    if(clickknob)
      set(drag "82 atparam ${kn}
84 down 0
85 up 0
")
    else()
      set(drag "82 atparam ${kn}
84 down 0
86 atparam ${kn} 0 -10
88 atparam ${kn} 0 -30
90 atparam ${kn} 0 -50
92 up 0
")
    endif()
    run(${tag} ${layout} ${type} "${swa}62 atparam ${kn}
64 down 1
65 up 1
68 instview
70 key escape
80 plug ${kn}${swp}
${drag}
96 plug ${kn}${swp}
100 sdlkey z down ${M}
101 sdlkey z up
106 plug ${kn}${swp}
${swb}118 plug ${kn}${swp}
122 idsweep \"${win}\" 3000
123 waitfor idsweep-done 400
126 idconflicts
128 quit discard
")
    set(what "${type} (${layout})")
    if(NOT sw STREQUAL "-")
      check("NOT out MATCHES \"param ${sw} not shown\"" "${what}: switch ${sw} is drawn")
      check("out MATCHES \"instview frame 56:[^\\n]* popup 1\"" "${what}: right-click on switch ${sw} opens the parameter menu")
    endif()
    check("NOT out MATCHES \"param ${kn} not shown\"" "${what}: control ${kn} is drawn")
    check("out MATCHES \"instview frame 68:[^\\n]* popup 1\"" "${what}: right-click on control ${kn} opens the parameter menu")
    plugv(80 ${kn})
    set(pos0 ${pos})
    set(v0 ${val})
    plugv(96 ${kn})
    set(pos1 ${pos})
    set(v1 ${val})
    math(EXPR want "${pos0} + 1")
    check("NOT v0 STREQUAL \"none\" AND NOT v1 STREQUAL v0" "${what}: a pointer drag moves control ${kn} (${v0} -> ${v1})")
    check("pos1 EQUAL ${want}" "${what}: the drag is one undo step (undo ${pos0} -> ${pos1})")
    plugv(106 ${kn})
    check("val STREQUAL v0" "${what}: Ctrl+Z takes the drag back (${val})")
    if(NOT sw STREQUAL "-")
      pval(80 ${sw})
      set(s0 ${val})
      pval(118 ${sw})
      set(s1 ${val})
      check("NOT s0 STREQUAL \"none\" AND NOT s1 STREQUAL s0" "${what}: a click flips switch ${sw} (${s0} -> ${s1})")
    endif()
    string(REGEX MATCH "idsweep done [^\n]*" done "${out}")
    check("done MATCHES \" conflicts 0 \"" "${what}: the sweep over the plugin window finds no conflicting ID (${done})")
    string(REGEX MATCH "idsweep window \"[^\"\n]*\" items [0-9]+" swept "${out}")
    check("swept MATCHES \"items [1-9][0-9]+\"" "${what}: the sweep went over the editor's items (${swept})")
    check("out MATCHES \"idconflicts frame [0-9]+ conflicts 0 ids 0\"" "${what}: Dear ImGui reported no conflicting ID on any frame")
  endforeach()
endforeach()

# ---- 5. X-Y Pad (X 0, Y 1)
run(xy_pad studio gl.xyctl "20 atparam 0
24 plug 0 1
26 down 0
28 atparam 0 20 -20
30 atparam 0 40 -40
32 up 0
36 plug 0 1
80 atparam 0 40 -40
82 down 0
83 up 0
85 down 0
86 up 0
92 plug 0 1
96 quit discard
")
plugv(24 0)
set(u0 ${pos})
set(x0 ${val})
pval(24 1)
set(y0 ${val})
plugv(36 0)
set(u1 ${pos})
set(x1 ${val})
pval(36 1)
set(y1 ${val})
plugv(92 0)
set(x2 ${val})
pval(92 1)
set(y2 ${val})
math(EXPR w1 "${u0} + 1")
check("NOT x0 STREQUAL \"none\" AND x1 GREATER x0 AND y1 GREATER y0" "X-Y Pad: a drag up and right moves X and Y (${x0} ${y0} -> ${x1} ${y1})")
check("u1 EQUAL ${w1}" "X-Y Pad: the drag is one undo step (${u0} -> ${u1})")
check("x2 STREQUAL x0 AND y2 STREQUAL y0" "X-Y Pad: a double-click resets X and Y (${x2} ${y2})")

# ---- 6. X-Y-Z Pad's Z strip (Z 2)
run(xyz_z studio gl.xyzctl "20 atparam 2
24 plug 2
26 down 0
28 atparam 2 0 -20
30 atparam 2 0 -40
32 up 0
36 plug 2
80 atparam 2
82 wheel 1
84 wheel 1
90 plug 2
96 quit discard
")
plugv(24 2)
set(u0 ${pos})
set(z0 ${val})
plugv(36 2)
set(u1 ${pos})
set(z1 ${val})
plugv(90 2)
set(u2 ${pos})
set(z2 ${val})
math(EXPR w1 "${u0} + 1")
math(EXPR w2 "${u0} + 2")
check("NOT z0 STREQUAL \"none\" AND z1 GREATER z0" "X-Y-Z Pad: a drag up on the Z strip raises Z (${z0} -> ${z1})")
check("u1 EQUAL ${w1}" "X-Y-Z Pad: the Z drag is one undo step (${u0} -> ${u1})")
check("NOT z2 STREQUAL z1 AND u2 EQUAL ${w2}" "X-Y-Z Pad: the wheel on the Z strip steps Z, one undo step (${z1} -> ${z2}, undo ${u2})")

# ---- 7. Control Deck: the pad (controls 15 and 16 = parameters 14, 15), the inspector
run(deck studio gl.surface "20 atparam 14
24 plug 14 15
26 down 0
28 atparam 14 10 -6
30 atparam 14 20 -12
32 up 0
36 plug 14 15
70 atitem \"Slider\"
72 down 0
73 up 0
78 plug 14
110 atitem \"Add 8\"
112 down 0
113 up 0
118 plug 14
122 quit discard
")
plugv(24 14)
set(u0 ${pos})
set(px0 ${val})
pval(24 15)
set(py0 ${val})
plugv(36 14)
set(u1 ${pos})
set(px1 ${val})
pval(36 15)
set(py1 ${val})
plugv(78 14)
set(u2 ${pos})
plugv(118 14)
set(u3 ${pos})
math(EXPR w1 "${u0} + 1")
math(EXPR w2 "${u0} + 2")
math(EXPR w3 "${u0} + 3")
check("NOT px0 STREQUAL \"none\" AND NOT px1 STREQUAL px0 AND NOT py1 STREQUAL py0" "Control Deck: a drag on the pad moves both its controls (${px0} ${py0} -> ${px1} ${py1})")
check("u1 EQUAL ${w1}" "Control Deck: the pad drag is one undo step (${u0} -> ${u1})")
check("u2 EQUAL ${w2}" "Control Deck: the inspector's Slider type is one undo step (${u1} -> ${u2})")
check("u3 EQUAL ${w3}" "Control Deck: Add 8 is one undo step (${u2} -> ${u3})")

# ---- 8. Mixer Send: the target picker, the numbering switch
run(send_path studio gl.send "20 atitem \"target\"
22 down 0
23 up 0
26 instview
28 key escape
30 plug 4 0
40 atitem \"Route of this track\"
42 down 0
43 up 0
48 plug 4 0
52 quit discard
")
check("out MATCHES \"instview frame 26:[^\\n]* popup 1\"" "Mixer Send: a click on the target opens the picker")
plugv(30 4)
set(u0 ${pos})
set(r0 ${val})
plugv(48 4)
set(u1 ${pos})
set(r1 ${val})
pval(48 0)
set(t1 ${val})
math(EXPR w1 "${u0} + 1")
check("r0 EQUAL 0 AND r1 EQUAL 1 AND u1 EQUAL ${w1}" "Mixer Send: Route numbering is one undo step (${r0} -> ${r1}, undo ${u0} -> ${u1})")
check("t1 EQUAL -1" "Mixer Send: a new send targets none, and still does after the switch (${t1})")

message(STATUS "${passes} passed, ${failures} failed")
if(failures GREATER 0)
  message(FATAL_ERROR "${failures} check(s) failed")
endif()
