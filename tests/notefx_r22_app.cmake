# Gridline - the round 22 note processor editors (Arpeggiator, Chord Generator, Note Sequencer, Key Remap, Key
# Zones, Velocity Scale, Colour Router) in the real app (hidden, isolated config and HOME, SDL's dummy audio):
#   in each layout (Studio, Clips, Smooth, Tracker), for each editor on the channel window's Misc page:
#   1. a right-click on one of its switches and on one of its knobs or fields opens the parameter menu;
#   2. a real pointer drag on that control changes its value as one undo step, and Ctrl+Z takes it back;
#   3. a click on the switch changes it;
#   4. a pointer sweep over the channel window finds no conflicting ImGui ID, nor does Dear ImGui on any frame;
#   in Studio:
#   5. the Note Sequencer's lane: a stroke across four bars sets them as one undo step, the wheel steps one bar,
#      a double-click resets it; its pop-out window opens from the dev command and shows the same editor;
#   6. the Chord Generator's strum graph: a drag right sets Strum only, a drag up Vel spread only, the wheel the
#      order, each one undo step;
#   7. the Velocity Scale curve: a drag right sets Tension only, a drag up Offset only, the wheel Multiply;
#   8. Key Remap: the wheel on an input key steps that key's offset (one undo step);
#   9. Key Zones: a drag on the velocity range bar's low end moves it, a double-click resets both ends.
# A note processor's parameter k is "atparam <4900 + k>" (the channel window's plugin parameters start at 100,
# the first note processor's at 5000).
#   cmake -DAPP=<gridline-app> -DOUT=<dir> -P notefx_r22_app.cmake
cmake_minimum_required(VERSION 3.18)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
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
function(pval frame k)
  if(out MATCHES "plug frame ${frame}: [^\n]*\n(  param [^\n]*\n)*  param ${k} ([-0-9.e]+)")
    set(val ${CMAKE_MATCH_2} PARENT_SCOPE)
  else()
    set(val "none" PARENT_SCOPE)
  endif()
endfunction()

# <type> <switch> <x offset on it> <control> <drag: v up, h right, l left>
#   Arpeggiator: Latch, Gate knob; Chord Generator: Bass, Transpose knob; Note Sequencer: Pass held notes,
#   Transpose field; Key Remap: Snap (to Up), Shift field; Key Zones: Zone 3's switch, zone 1's Transpose field;
#   Velocity Scale: Humanize mode (to Add), Centre knob; Colour Router: Group by (to Velocity), the matrix row of
#   group 5 (a stroke up the column sets groups 5, 4 and 3).
set(editors
  "gl.arp 4908 0 4903 v"
  "gl.chord 4907 0 4906 v"
  "gl.notesq 5000 0 4999 h"
  "gl.keymap 4914 68 4915 h"
  "gl.split 4912 0 4903 h"
  "gl.velscale 4906 0 4901 v"
  "gl.colormap 4916 84 4904 v")
set(layouts studio live logic tracker)

foreach(e IN LISTS editors)
  separate_arguments(e)
  list(GET e 0 type)
  list(GET e 1 sw)
  list(GET e 2 swdx)
  list(GET e 3 kn)
  list(GET e 4 dir)
  if(dir STREQUAL "v")
    set(d1 "0 -10")
    set(d2 "0 -30")
    set(d3 "0 -50")
  elseif(dir STREQUAL "h")
    set(d1 "10 0")
    set(d2 "30 0")
    set(d3 "50 0")
  endif()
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
86 atparam ${kn} ${d1}
88 atparam ${kn} ${d2}
90 atparam ${kn} ${d3}
92 up 0
96 plug ${kn} ${sw}
100 sdlkey z down ${M}
101 sdlkey z up
106 plug ${kn} ${sw}
110 atparam ${sw} ${swdx} 0
112 down 0
113 up 0
118 plug ${kn} ${sw}
122 idsweep \"###channelsettings\" 3000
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
    check("NOT s0 STREQUAL \"none\" AND NOT s1 STREQUAL s0" "${what}: a click changes switch ${sw} (${s0} -> ${s1})")
    string(REGEX MATCH "idsweep done [^\n]*" done "${out}")
    check("done MATCHES \" conflicts 0 \"" "${what}: the sweep over the channel window finds no conflicting ID (${done})")
    string(REGEX MATCH "idsweep window \"[^\"\n]*\" items [0-9]+" swept "${out}")
    check("swept MATCHES \"items [1-9][0-9]+\"" "${what}: the sweep went over the editor's items (${swept})")
    check("out MATCHES \"idconflicts frame [0-9]+ conflicts 0 ids 0\"" "${what}: Dear ImGui reported no conflicting ID on any frame")
  endforeach()
endforeach()

# ---- 5. Note Sequencer: the lane (Velocity; bar k of step s is "atparam <4900 + 6 s + 3>"; bars are 31 px apart)
run(notesq_lane studio gl.notesq "20 atparam 4921 0 30
22 plug 4921 4927 4933 4939
24 down 0
26 atparam 4921 31 30
28 atparam 4921 62 30
30 atparam 4921 93 30
32 up 0
36 plug 4921 4927 4933 4939
68 plug 4945
70 atparam 4945
72 wheel 1
76 plug 4945
120 atparam 4921
122 down 0
123 up 0
125 down 0
126 up 0
130 plug 4921
140 notefxpop settings 0
150 notefxpop list
160 quit discard
")
plugv(22 4921)
set(lu0 ${pos})
set(lv0 ${val})
plugv(36 4921)
set(lu1 ${pos})
set(lv1 ${val})
pval(22 4939)
set(lw0 ${val})
pval(36 4939)
set(lw1 ${val})
math(EXPR lwant "${lu0} + 1")
check("NOT lv0 STREQUAL \"none\" AND NOT lv1 STREQUAL lv0 AND NOT lw1 STREQUAL lw0" "Note Sequencer lane: a stroke across sets the bars it passes (${lv0} -> ${lv1}, ${lw0} -> ${lw1})")
check("lu1 EQUAL ${lwant}" "Note Sequencer lane: the stroke is one undo step (${lu0} -> ${lu1})")
plugv(76 4945)
check("NOT val STREQUAL \"none\"" "Note Sequencer lane: step 8 is drawn (${val})")
set(wv1 ${val})
plugv(68 4945)
check("NOT val STREQUAL \"none\" AND NOT wv1 STREQUAL val" "Note Sequencer lane: the wheel steps the bar under the pointer (${val} -> ${wv1})")
plugv(130 4921)
check("val STREQUAL lv0" "Note Sequencer lane: a double-click resets the bar (${val})")
check("out MATCHES \"notefxpop window [0-9]+ 0 gl.notesq\"" "Note Sequencer: the pop-out window opens")

# ---- 6. Chord Generator's strum graph (Strum 3, Vel spread 5, order 4)
run(chord_pad studio gl.chord "20 atparam 4903
22 plug 4903 4905 4904
24 down 0
26 atparam 4903 20 0
28 atparam 4903 40 0
30 up 0
34 plug 4903 4905 4904
70 atparam 4903
72 down 0
74 atparam 4903 0 -15
76 atparam 4903 0 -30
78 up 0
82 plug 4903 4905 4904
120 atparam 4903
122 wheel 1
126 plug 4903 4905 4904
130 quit discard
")
foreach(f 22 34 82 126)
  plugv(${f} 4903)
  set(cu${f} ${pos})
  set(st${f} ${val})
  pval(${f} 4905)
  set(vs${f} ${val})
  pval(${f} 4904)
  set(od${f} ${val})
endforeach()
math(EXPR c1 "${cu22} + 1")
math(EXPR c2 "${cu22} + 2")
math(EXPR c3 "${cu22} + 3")
check("NOT st22 STREQUAL \"none\" AND NOT st34 STREQUAL st22 AND vs34 STREQUAL vs22" "Chord strum graph: a drag right sets Strum only (${st22} -> ${st34})")
check("cu34 EQUAL ${c1}" "Chord strum graph: one undo step (${cu22} -> ${cu34})")
check("NOT vs82 STREQUAL vs34 AND st82 STREQUAL st34" "Chord strum graph: a drag up sets Vel spread only (${vs34} -> ${vs82})")
check("cu82 EQUAL ${c2}" "Chord strum graph: one undo step (${cu34} -> ${cu82})")
check("NOT od126 STREQUAL od82 AND cu126 EQUAL ${c3}" "Chord strum graph: the wheel steps the order, one undo step (${od82} -> ${od126})")

# ---- 7. Velocity Scale's curve (Tension 4, Offset 3, Multiply 2)
run(vel_pad studio gl.velscale "20 atparam 4904
22 plug 4904 4903 4902
24 down 0
26 atparam 4904 20 0
28 atparam 4904 40 0
30 up 0
34 plug 4904 4903 4902
70 atparam 4904
72 down 0
74 atparam 4904 0 -15
76 atparam 4904 0 -30
78 up 0
82 plug 4904 4903 4902
120 atparam 4904
122 wheel -1
126 plug 4904 4903 4902
130 quit discard
")
foreach(f 22 34 82 126)
  plugv(${f} 4904)
  set(vu${f} ${pos})
  set(te${f} ${val})
  pval(${f} 4903)
  set(of${f} ${val})
  pval(${f} 4902)
  set(mu${f} ${val})
endforeach()
check("NOT te22 STREQUAL \"none\" AND NOT te34 STREQUAL te22 AND of34 STREQUAL of22" "Velocity curve: a drag right sets Tension only (${te22} -> ${te34})")
check("NOT of82 STREQUAL of34 AND te82 STREQUAL te34" "Velocity curve: a drag up sets Offset only (${of34} -> ${of82})")
check("NOT mu126 STREQUAL mu82" "Velocity curve: the wheel steps Multiply (${mu82} -> ${mu126})")
math(EXPR v3 "${vu22} + 3")
check("vu126 EQUAL ${v3}" "Velocity curve: three gestures, three undo steps (${vu22} -> ${vu126})")

# ---- 8. Key Remap: the wheel on F# of the input octave (offset 6)
run(keymap_wheel studio gl.keymap "20 atparam 4906
22 plug 4906
24 wheel 1
28 plug 4906
30 quit discard
")
plugv(22 4906)
set(ku0 ${pos})
set(kv0 ${val})
plugv(28 4906)
math(EXPR kw "${ku0} + 1")
check("NOT kv0 STREQUAL \"none\" AND NOT val STREQUAL kv0 AND pos EQUAL ${kw}" "Key Remap: the wheel on an input key steps its offset, one undo step (${kv0} -> ${val})")

# ---- 9. Key Zones: zone 2's velocity range (low 10, high 11)
run(split_range studio gl.split "20 atparam 4910
22 plug 4910 4911
24 down 0
26 atparam 4910 10 0
28 atparam 4910 20 0
30 up 0
34 plug 4910 4911
70 atparam 4910
72 down 0
73 up 0
75 down 0
76 up 0
80 plug 4910 4911
84 quit discard
")
plugv(22 4910)
set(ru0 ${pos})
set(rl0 ${val})
pval(22 4911)
set(rh0 ${val})
plugv(34 4910)
set(ru1 ${pos})
set(rl1 ${val})
pval(34 4911)
set(rh1 ${val})
math(EXPR rw "${ru0} + 1")
check("NOT rl0 STREQUAL \"none\" AND NOT rl1 STREQUAL rl0 AND rh1 STREQUAL rh0 AND ru1 EQUAL ${rw}" "Key Zones: a drag on the range's low end moves it only, one undo step (${rl0} -> ${rl1})")
plugv(80 4910)
set(rl2 ${val})
pval(80 4911)
check("rl2 STREQUAL rl0 AND val STREQUAL rh0" "Key Zones: a double-click resets both ends (${rl2} ${val})")

message(STATUS "${passes} passed, ${failures} failed")
if(failures GREATER 0)
  message(FATAL_ERROR "${failures} check(s) failed")
endif()
