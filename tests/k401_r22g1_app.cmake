# Gridline - the redrawn round-22 editors (group one) in the real app (hidden, isolated config and HOME, SDL's dummy
# audio): Patch Player, Keyboard Mod, Voltage Out, Voltage In, Envelope Mod, Scribe, Turntable (both types) and
# Sidechain Ducker, in each layout (Studio, Clips, Smooth, Tracker):
#   1. a right-click on one of the editor's switches and on one of its knobs (or value bars) opens the parameter menu;
#   2. a real pointer drag on the knob changes its value as one undo step, and Ctrl+Z takes it back;
#   3. a click on the switch flips it;
#   4. a pointer sweep over every item of the plugin window finds no conflicting ImGui ID, nor does Dear
#      ImGui on any frame of the run.
# Then the two interactive graphs by real pointer (Studio and Tracker): the Turntable platter (drag up / down to
# scratch, Shift for fine, the wheel nudges, double-click back to the start, the readout, one undo step a gesture)
# and the Ducker's "over time" graph (drag left / right: Release, up / down: Threshold, the wheel: Attack,
# double-click resets, the hover readout, one undo step a gesture).
# "atparam <k> [dx dy]" puts the pointer on the last drawn control of parameter k (plus logical px),
# "plug <k...>" prints the undo position and the values, "instview" whether a popup is open, "hint" the hint line.
#   cmake -DAPP=<gridline-app> -DOUT=<dir> [-DONLY=<type>] -P k401_r22g1_app.cmake
cmake_minimum_required(VERSION 3.18)
set(ENV{GRIDLINE_DEV_SCRIBE} "1")  # Scribe is held for 0.8.0 (src/core/HeldFeatures.h): offered in this run only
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
    string(REGEX REPLACE "^0+" "" fp "${fp}")
    if(fp STREQUAL "")
      set(fp 0)
    endif()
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

# <type> <window> <switch parameter> <switch dx (a segment switch: from the selected segment to the one clicked)>
# <knob parameter> <second switch for the menu, or -> <scroll: a parameter at the top of a tall editor, to scroll
# Clips' short window down, or -> <page: the Patch Player's Sound page, or -> [x: the "knob" is a value bar, dragged
# sideways].
set(editors
  "gl.patchplayer Patch 11 46 2 - - 1"
  "gl.keyctl Keyboard 2 0 0 - - -"
  "gl.cvctl Voltage 0 0 3 - 0 -"
  "gl.cvin Voltage 36 0 26 - 24 - x"
  "gl.envctl Envelope 112 0 202 - 113 -"
  "gl.scribe Scribe 0 0 2 - - -"
  "gl.turntable Turntable 6 0 2 - - -"
  "gl.turntablefx fxeditor 6 0 2 - - -"
  "gl.scduck fxeditor 6 0 0 - - -")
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
  list(GET e 7 page)
  # a value bar (Voltage In has no knobs) drags sideways, a knob up
  list(LENGTH e elen)
  set(d1 "0 -10")
  set(d2 "0 -30")
  set(d3 "0 -50")
  if(elen GREATER 8)
    list(GET e 8 axis)
    if(axis STREQUAL "x")
      set(d1 "10 0")
      set(d2 "30 0")
      set(d3 "50 0")
    endif()
  endif()
  if(DEFINED ONLY AND NOT type STREQUAL ONLY)
    continue()
  endif()
  set(drag "82 atparam ${kn}
84 down 0
86 atparam ${kn} ${d1}
88 atparam ${kn} ${d2}
90 atparam ${kn} ${d3}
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
    if(NOT page STREQUAL "-")
      set(pre "8 patchplayer tab ${page}
")
    endif()
    if(NOT scroll STREQUAL "-" AND layout STREQUAL "live")
      set(pre "${pre}10 atparam ${scroll} 0 -40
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
    # (the editor's own window: in Clips the items sit in its zoom child, listed after the window itself)
    string(REGEX MATCH "idsweep window \"[^\"\n]*\" items [1-9][0-9]+" swept "${out}")
    check("swept MATCHES \"items [1-9][0-9]+\"" "${what}: the sweep went over the editor's items (${swept})")
    check("out MATCHES \"idconflicts frame [0-9]+ conflicts 0 ids 0\"" "${what}: Dear ImGui reported no conflicting ID on any frame")
  endforeach()
endforeach()

# ---- the Turntable platter: Position 0, Hold 6 (the platter is the last control of parameter 0)
foreach(layout IN ITEMS studio tracker)
  set(tag "gl_turntablefx_platter_${layout}")
  run(${tag} ${layout} gl.turntablefx "20 plug 0 6
24 atparam 0 0 -20
26 down 0
27 plug 0 6
28 atparam 0 0 0
30 atparam 0 0 20
31 plug 0 6
32 up 0
36 plug 0 6
38 hint
40 sdlkey z down ${M}
41 sdlkey z up
46 plug 0 6
50 mod shift 1
52 atparam 0 0 -20
54 down 0
55 plug 0 6
56 atparam 0 0 0
58 atparam 0 0 20
59 plug 0 6
60 up 0
62 mod shift 0
64 plug 0 6
70 atparam 0 0 0
72 wheel -1
74 wheel -1
78 move 5 5
84 plug 0 6
90 atparam 0 30 30
92 down 0
93 up 0
94 down 0
95 up 0
100 plug 0 6
104 quit discard
")
  set(what "gl.turntablefx platter (${layout})")
  check("NOT out MATCHES \"param 0 not shown\"" "${what}: the platter is drawn")
  plugv(20 0)
  set(p0 ${pos})
  set(h0 ${val})
  plugv(27 0)
  set(g0 ${val})
  plugv(31 0)
  set(g1 ${val})
  plugv(36 0)
  set(p1 ${pos})
  absdiff(${g1} ${g0} dturn)
  check("dturn GREATER 20000" "${what}: a drag down of 40 px scratches the record forward (${g0} -> ${g1})")
  second(31)
  check("val2 STREQUAL \"1.000000\"" "${what}: the platter is held while it is dragged (${val2})")
  second(36)
  check("val2 STREQUAL \"0.000000\"" "${what}: and let go on release (${val2})")
  math(EXPR want "${p0} + 1")
  check("p1 EQUAL ${want}" "${what}: the scratch is one undo step (undo ${p0} -> ${p1})")
  check("out MATCHES \"hint frame 38: position [0-9.]+%\"" "${what}: the readout shows the platter position")
  plugv(46 0)
  check("val STREQUAL h0" "${what}: Ctrl+Z takes the scratch back (${val})")
  plugv(55 0)
  set(f0 ${val})
  plugv(59 0)
  set(f1 ${val})
  absdiff(${f1} ${f0} dfine)
  check("dfine GREATER 0 AND dfine LESS dturn" "${what}: a Shift scratch moves the platter a quarter as far (${f0} -> ${f1}, coarse ${dturn})")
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
  check("val STREQUAL \"0.000000\"" "${what}: a double-click brings the platter back to the start (${val})")
endforeach()

# ---- the Ducker's "over time" graph: Threshold 0, Attack 2, Release 3 (aimed at from the Threshold knob, which
# is drawn after it: the graph's centre is 195 px right of and 159 px above the knob's centre)
foreach(layout IN ITEMS studio tracker)
  set(tag "gl_scduck_graph_${layout}")
  run(${tag} ${layout} gl.scduck "20 plug 3 0 2
24 atparam 0 195 -159
26 down 0
28 atparam 0 215 -169
30 atparam 0 235 -179
32 up 0
36 plug 3 0 2
38 hint
40 sdlkey z down ${M}
41 sdlkey z up
46 plug 3 0 2
50 atparam 0 195 -159
52 wheel 1
54 wheel 1
58 plug 3 0 2
62 atparam 0 195 -159
64 down 0
65 up 0
66 down 0
67 up 0
72 plug 3 0 2
76 quit discard
")
  set(what "gl.scduck over-time graph (${layout})")
  plugv(20 3)
  set(p0 ${pos})
  set(r0 ${val})
  second(20)
  set(t0 ${val2})
  plugv(36 3)
  set(p1 ${pos})
  set(r1 ${val})
  second(36)
  set(t1 ${val2})
  check("NOT r1 STREQUAL r0 AND NOT r1 STREQUAL \"none\"" "${what}: a drag to the right sets Release (${r0} -> ${r1})")
  check("NOT t1 STREQUAL t0 AND NOT t1 STREQUAL \"none\"" "${what}: the drag up sets Threshold (${t0} -> ${t1})")
  math(EXPR want "${p0} + 1")
  check("p1 EQUAL ${want}" "${what}: the drag is one undo step (undo ${p0} -> ${p1})")
  check("out MATCHES \"hint frame 38: Threshold [-0-9.]+ dB\"" "${what}: the hover readout shows the values")
  plugv(46 3)
  check("val STREQUAL r0" "${what}: Ctrl+Z takes the drag back (${val})")
  third(46)
  set(a0 ${val3})
  third(58)
  check("NOT val3 STREQUAL a0 AND NOT val3 STREQUAL \"none\"" "${what}: the wheel sets Attack (${a0} -> ${val3})")
  plugv(72 3)
  second(72)
  check("val STREQUAL r0 AND val2 STREQUAL t0" "${what}: a double-click resets Release and Threshold (${val}, ${val2})")
endforeach()

message(STATUS "${passes} passed, ${failures} failed")
if(failures GREATER 0)
  message(FATAL_ERROR "${failures} check(s) failed")
endif()
