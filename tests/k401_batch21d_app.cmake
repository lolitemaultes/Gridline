# Gridline - the redrawn effect editors of round 21, part four (Pinch, Reverb, Hit Repeater, Pocket FX, Band Splitter,
# Stereo Matrix, Mute) in the real app (hidden, isolated config and HOME, SDL's dummy audio):
#   in each layout (Studio, Clips, Smooth, Tracker):
#   1. a right-click on one of the editor's switches and on one of its knobs or faders opens the parameter menu;
#   2. a real pointer drag on that control changes its value as one undo step, and Ctrl+Z takes it back;
#   3. a click on the switch flips it;
#   4. a pointer sweep over every item of the plugin window finds no conflicting ImGui ID, nor does Dear
#      ImGui on any frame of the run;
#   in Studio:
#   5. Reverb's room picture: a drag up sets the size, a drag right the decay, the wheel the damping, each as one
#      undo step and nothing else; a double-click resets the three;
#   6. Band Splitter's graph: a drag on a split line moves it, the wheel on it steps its slope, a drag up on a band
#      raises its level, a click then the Up key raises it 1 dB more, a right-click on a line opens its menu, each
#      as one undo step; the band mute chip flips;
#   7. Hit Repeater's Clear loops is momentary: 1 while held, 0 after, one undo step.
# "atparam <k> [dx dy]" puts the pointer on the last drawn control of parameter k (plus logical px), "atitem" on
# the item so labelled, "plug <k...>" prints the undo position and the values, "instview" whether a popup is open.
#   cmake -DAPP=<gridline-app> -DOUT=<dir> -P k401_batch21d_app.cmake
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

# <type> <switch parameter> <x offset on it, logical px> <knob or fader parameter> (the effect editor window is "fxeditor").
# Reverb's model switch: its second segment (Plate); Band Splitter: Link (near the top, inside the Clips device chain).
set(editors
  "gl.squeeze 16 0 1"
  "gl.reverb 21 40 9"
  "gl.hitloop 25 0 9"
  "gl.pocketrack 1 0 2"
  "gl.splitter 33 0 2"
  "gl.stereomatrix 9 0 1"
  "gl.mute 0 0 2")
set(layouts studio live logic tracker)

foreach(e IN LISTS editors)
  separate_arguments(e)
  list(GET e 0 type)
  set(win fxeditor)
  list(GET e 1 sw)
  list(GET e 2 swdx)
  list(GET e 3 kn)
  string(REPLACE "." "_" tname "${type}")
  foreach(layout IN LISTS layouts)
    set(tag "${tname}_${layout}")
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
110 atparam ${sw} ${swdx} 0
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
    pval(80 ${sw})
    set(s0 ${val})
    pval(118 ${sw})
    set(s1 ${val})
    check("NOT s0 STREQUAL \"none\" AND NOT s1 STREQUAL s0" "${what}: a click flips switch ${sw} (${s0} -> ${s1})")
    string(REGEX MATCH "idsweep done [^\n]*" done "${out}")
    check("done MATCHES \" conflicts 0 \"" "${what}: the sweep over the plugin window finds no conflicting ID (${done})")
    string(REGEX MATCH "idsweep window \"[^\"\n]*\" items [0-9]+" swept "${out}")
    check("swept MATCHES \"items [1-9][0-9]+\"" "${what}: the sweep went over the editor's items (${swept})")
    check("out MATCHES \"idconflicts frame [0-9]+ conflicts 0 ids 0\"" "${what}: Dear ImGui reported no conflicting ID on any frame")
  endforeach()
endforeach()

# ---- 5. Reverb's room picture (Hall: size 1, decay time 10, high damping 20). Gestures sit far enough apart
# that no two presses make a double-click.
run(reverb_pad studio gl.reverb "20 atitem \"room\"
24 plug 1 10 20
26 down 0
28 atitem \"room\" 0 -20
30 atitem \"room\" 0 -40
32 up 0
36 plug 1 10 20
70 atitem \"room\"
72 down 0
74 atitem \"room\" 30 0
76 atitem \"room\" 60 0
78 up 0
82 plug 1 10 20
86 atitem \"room\"
88 wheel -1
90 wheel -1
96 plug 1 10 20
130 atitem \"room\"
132 down 0
133 up 0
135 down 0
136 up 0
142 plug 1 10 20
146 quit discard
")
set(rf 24 36 82 96 142)
foreach(f IN LISTS rf)
  plugv(${f} 1)
  set(u${f} ${pos})
  set(size${f} ${val})
  pval(${f} 10)
  set(dec${f} ${val})
  pval(${f} 20)
  set(damp${f} ${val})
endforeach()
math(EXPR w1 "${u24} + 1")
math(EXPR w2 "${u24} + 2")
math(EXPR w3 "${u24} + 3")
check("NOT size24 STREQUAL \"none\" AND NOT size36 STREQUAL size24 AND dec36 STREQUAL dec24 AND damp36 STREQUAL damp24"
      "Reverb pad: a drag up sets the size only (${size24} -> ${size36})")
check("u36 EQUAL ${w1}" "Reverb pad: the size drag is one undo step (${u24} -> ${u36})")
check("NOT dec82 STREQUAL dec36 AND size82 STREQUAL size36 AND damp82 STREQUAL damp36" "Reverb pad: a drag right sets the decay only (${dec36} -> ${dec82})")
check("u82 EQUAL ${w2}" "Reverb pad: the decay drag is one undo step (${u36} -> ${u82})")
check("NOT damp96 STREQUAL damp82 AND size96 STREQUAL size82 AND dec96 STREQUAL dec82" "Reverb pad: the wheel sets the damping only (${damp82} -> ${damp96})")
check("u96 EQUAL ${w3}" "Reverb pad: a run of wheel steps is one undo step (${u82} -> ${u96})")
check("size142 STREQUAL size24 AND dec142 STREQUAL dec24 AND damp142 STREQUAL damp24" "Reverb pad: a double-click resets the three (${size142} ${dec142} ${damp142})")

# ---- 6. Band Splitter's graph (split 1: 2, slope 1: 26, band 2 main level: 40, band 1 mute: 8)
run(splitter_graph studio gl.splitter "20 atitem \"split 1\"
22 plug 2 26 40 8
24 down 0
26 atitem \"split 1\" 20 0
28 atitem \"split 1\" 40 0
30 up 0
34 plug 2 26 40 8
38 atitem \"split 1\"
40 wheel 1
44 plug 2 26 40 8
80 atitem \"Mid\"
82 down 0
84 atitem \"Mid\" 0 -20
86 atitem \"Mid\" 0 -40
88 up 0
92 plug 2 26 40 8
130 atitem \"Mid\" 0 20
132 down 0
133 up 0
136 key down
140 plug 2 26 40 8
150 atitem \"split 1\"
152 down 1
153 up 1
156 instview
158 key escape
162 atparam 8
164 down 0
165 up 0
170 plug 2 26 40 8
174 quit discard
")
set(sf 22 34 44 92 140 170)
foreach(f IN LISTS sf)
  plugv(${f} 2)
  set(s${f} ${pos})
  set(fq${f} ${val})
  pval(${f} 26)
  set(sl${f} ${val})
  pval(${f} 40)
  set(lv${f} ${val})
  pval(${f} 8)
  set(mu${f} ${val})
endforeach()
foreach(n 1 2 3 4 5)
  math(EXPR want${n} "${s22} + ${n}")
endforeach()
check("NOT fq22 STREQUAL \"none\" AND NOT fq34 STREQUAL fq22" "Splitter graph: a drag on split line 1 moves it (${fq22} -> ${fq34})")
check("s34 EQUAL ${want1}" "Splitter graph: the line drag is one undo step (${s22} -> ${s34})")
check("NOT sl44 STREQUAL sl34 AND fq44 STREQUAL fq34" "Splitter graph: the wheel on the line steps its slope (${sl34} -> ${sl44})")
check("s44 EQUAL ${want2}" "Splitter graph: the wheel step is one undo step (${s34} -> ${s44})")
check("NOT lv92 STREQUAL lv44" "Splitter graph: a drag up on the Mid band raises its level (${lv44} -> ${lv92})")
check("s92 EQUAL ${want3}" "Splitter graph: the band drag is one undo step (${s44} -> ${s92})")
check("NOT lv140 STREQUAL lv92" "Splitter graph: a click then Down lowers the focused band level (${lv92} -> ${lv140})")
check("s140 EQUAL ${want4}" "Splitter graph: the key press is one undo step (${s92} -> ${s140})")
check("out MATCHES \"instview frame 156:[^\\n]* popup 1\"" "Splitter graph: a right-click on a split line opens its parameter menu")
check("NOT mu170 STREQUAL mu140 AND s170 EQUAL ${want5}" "Splitter: the band mute chip flips, one undo step (${mu140} -> ${mu170}, undo ${s170})")

# ---- 7. Hit Repeater's Clear loops (12) is momentary
run(hitloop_clear studio gl.hitloop "20 atparam 12
22 plug 12
24 down 0
27 plug 12
30 up 0
34 plug 12
38 quit discard
")
plugv(22 12)
set(cu0 ${pos})
set(cv0 ${val})
plugv(27 12)
set(cv1 ${val})
plugv(34 12)
set(cu2 ${pos})
set(cv2 ${val})
math(EXPR cw "${cu0} + 1")
check("cv0 EQUAL 0 AND cv1 EQUAL 1 AND cv2 EQUAL 0" "Hit Repeater: Clear loops is 1 while held, 0 after (${cv0} ${cv1} ${cv2})")
check("cu2 EQUAL ${cw}" "Hit Repeater: the press is one undo step (${cu0} -> ${cu2})")

message(STATUS "${passes} passed, ${failures} failed")
if(failures GREATER 0)
  message(FATAL_ERROR "${failures} check(s) failed")
endif()
