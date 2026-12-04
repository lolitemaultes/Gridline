# Gridline - the redrawn EQ, filter and dynamics editors of round 21, batch 3 (Parametric EQ, Curve EQ, Morph EQ,
# Biquad Filter, Quick Lowpass, Bass Boost, Limiter, Transient Split) in the real app (hidden, isolated config and
# HOME, SDL's dummy audio), in each layout (Studio, Clips, Smooth, Tracker):
#   1. a right-click on one of the editor's switches and on one of its knobs opens the parameter menu;
#   2. a real pointer drag on the knob changes its value as one undo step, and Ctrl+Z takes it back;
#   3. a click on the switch flips it;
#   4. a pointer sweep over every item of the plugin window finds no conflicting ImGui ID, nor does Dear
#      ImGui on any frame of the run;
#   5. every graph that sets parameters, by the real pointer: a drag moves them as one undo step, Shift makes
#      the same drag finer, Ctrl+Z takes it back, the wheel steps a parameter, a double-click resets, the
#      hover readout shows in the hint line and (pads) a right-click opens the parameter menu;
#   6. the Limiter's compressor page shows the Knee knob, which a drag moves as one undo step.
# "atparam <k> [dx dy]" puts the pointer on the last drawn control of parameter k (plus logical px), "sdlpt <graph>
# <x> <v> [dx dy]" on a graph (x, v 0..1 of its plot) or "sdlpt <graph> pt <i>" on its point i, "plug <k...>"
# prints the undo position and the values, "instview" whether a popup is open, "hint" the hint line.
#   cmake -DAPP=<gridline-app> -DOUT=<dir> -P k401_b21c_app.cmake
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
  file(REMOVE_RECURSE "${cfg}")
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

# plugv(frame k): the undo position and parameter k's value printed at that frame ("plug" lists k first).
function(plugv frame k)
  if(out MATCHES "plug frame ${frame}: undo ([0-9]+)[^\n]*\n  param ${k} ([-0-9.e]+)")
    set(pos ${CMAKE_MATCH_1} PARENT_SCOPE)
    set(val ${CMAKE_MATCH_2} PARENT_SCOPE)
  else()
    set(pos -1 PARENT_SCOPE)
    set(val "none" PARENT_SCOPE)
  endif()
endfunction()
# plugn(frame i): the i-th (0-based) parameter value printed by "plug" at that frame, in millionths.
function(plugn frame i)
  set(v "none")
  string(REGEX MATCH "plug frame ${frame}:[^\n]*((\n  param [^\n]*)+)" blk "${out}")
  if(blk)
    string(REGEX MATCHALL "param [0-9]+ [-0-9.]+" items "${CMAKE_MATCH_1}")
    list(LENGTH items n)
    if(i LESS n)
      list(GET items ${i} it)
      string(REGEX REPLACE "param [0-9]+ " "" s "${it}")
      # (whole and fraction apart: a REGEX REPLACE anchored with ^ repeats along the string in CMake)
      if(s MATCHES "^(-?)([0-9]+)\\.([0-9][0-9][0-9][0-9][0-9][0-9])$")
        set(sg "${CMAKE_MATCH_1}")
        math(EXPR s "${CMAKE_MATCH_2} * 1000000 + 1${CMAKE_MATCH_3} - 1000000")
        if(sg STREQUAL "-")
          math(EXPR s "0 - ${s}")
        endif()
      endif()
      set(v "${s}")
    endif()
  endif()
  set(nv "${v}" PARENT_SCOPE)
endfunction()
function(absdiff a b)
  math(EXPR d "${a} - ${b}")
  if(d LESS 0)
    math(EXPR d "0 - ${d}")
  endif()
  set(ad ${d} PARENT_SCOPE)
endfunction()

# ------------------------------------------------------------------ 1-4: a switch and a knob per editor
# <type> <switch parameter> <switch dx (px to the segment that flips it)> <knob parameter> <drag direction: up,
# or down for a knob that starts at its maximum> (numbers checked by gridline_test_k401_b21c). The sweep covers
# the effect editor window ("fxeditor" is in its name in every layout).
set(editors
  "gl.eq 66 0 16 up"
  "gl.drawneq 98 100 95 up"
  "gl.bankeq 6 0 3 up"
  "gl.freefilter 4 0 1 up"
  "gl.fastlp 2 0 3 down"
  "gl.bassboost 2 0 1 up"
  "gl.limiter 18 0 0 up"
  "gl.transplit 21 0 9 up")
set(layouts studio live logic tracker)

foreach(e IN LISTS editors)
  separate_arguments(e)
  list(GET e 0 type)
  list(GET e 1 sw)
  list(GET e 2 sdx)
  list(GET e 3 kn)
  list(GET e 4 dir)
  if(dir STREQUAL "down")
    set(d1 10)
    set(d2 30)
    set(d3 50)
  else()
    set(d1 -10)
    set(d2 -30)
    set(d3 -50)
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
86 atparam ${kn} 0 ${d1}
88 atparam ${kn} 0 ${d2}
90 atparam ${kn} 0 ${d3}
92 up 0
96 plug ${kn} ${sw}
100 sdlkey z down ${M}
101 sdlkey z up
106 plug ${kn} ${sw}
110 atparam ${sw} ${sdx} 0
112 down 0
113 up 0
118 plug ${kn} ${sw}
122 idsweep \"fxeditor\" 3000
123 waitfor idsweep-done 400
126 idconflicts
128 quit discard
")
    set(what "${type} (${layout})")
    # (Clips also shows an effect's parameters as plain knobs in the device band under the grid; "atparam"
    # prefers the control in the plugin's editor window, and scrolls a control out of its window's view into it.)
    set(swcheck 1)
    if(swcheck)
    check("NOT out MATCHES \"param ${sw} not shown\"" "${what}: switch ${sw} is drawn")
    check("out MATCHES \"instview frame 56:[^\\n]* popup 1\"" "${what}: right-click on switch ${sw} opens the parameter menu")
    endif()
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
    if(swcheck)
    check("NOT s0 STREQUAL \"none\" AND NOT s1 STREQUAL s0" "${what}: a click flips switch ${sw} (${s0} -> ${s1})")
    endif()
    string(REGEX MATCH "idsweep done [^\n]*" done "${out}")
    check("done MATCHES \" conflicts 0 \"" "${what}: the sweep over the plugin window finds no conflicting ID (${done})")
    string(REGEX MATCH "idsweep window \"[^\"\n]*\" items [0-9]+" swept "${out}")
    check("swept MATCHES \"items [1-9][0-9]+\"" "${what}: the sweep went over the editor's items (${swept})")
    check("out MATCHES \"idconflicts frame [0-9]+ conflicts 0 ids 0\"" "${what}: Dear ImGui reported no conflicting ID on any frame")
  endforeach()
endforeach()

# ------------------------------------------------------------------ 5: the graphs
# <type> <graph> <start> <step 1> <step 2> <Shift from> <Shift to> <first parameter> <second parameter> <wheel
# parameter> <menu: 1 a right-click opens the parameter menu>. Positions are "x_v" plot fractions or "pt_i[_dx_dy]"
# (point i, plus px). The plain drag goes start -> step 1 -> step 2; the Shift drag goes the same length or less,
# so the first parameter must move less with Shift than without.
set(graphs
  "gl.eq eq.graph pt_4 pt_4_20_-20 pt_4_40_-40 pt_4 pt_4_40_-40 22 21 60 1"
  "gl.drawneq ce.graph pt_11 pt_11_0_-20 pt_11_0_-40 pt_11 pt_11_0_-40 11 10 11 0"
  "gl.drawneq ce.morph 0.5_0.5 0.6_0.5 0.7_0.5 0.7_0.5 0.8_0.5 92 93 92 1"
  "gl.bankeq bq.bars 0.5_0.5 0.5_0.6 0.5_0.7 0.5_0.7 0.5_0.8 29 28 29 0"
  "gl.freefilter ff.graph 0.5_0.5 0.6_0.6 0.7_0.7 0.7_0.7 0.8_0.8 1 6 6 1"
  "gl.fastlp ql.graph 0.5_0.5 0.4_0.6 0.3_0.7 0.3_0.7 0.2_0.8 3 4 4 1"
  "gl.bassboost bb.graph 0.5_0.5 0.6_0.6 0.7_0.7 0.7_0.7 0.8_0.8 0 1 1 1")
foreach(g IN LISTS graphs)
  separate_arguments(g)
  list(GET g 0 type)
  list(GET g 1 dev)
  foreach(i 2 3 4 5 6)
    list(GET g ${i} v)
    string(REPLACE "_" " " v "${v}")
    set(t${i} "${v}")
  endforeach()
  set(t0 "${t2}")
  set(t1 "${t3}")
  set(t2 "${t4}")
  set(shiftFrom "sdlpt ${dev} ${t5}")
  set(shiftTo "sdlpt ${dev} ${t6}")
  list(GET g 7 p1)
  list(GET g 8 p2)
  list(GET g 9 pw)
  list(GET g 10 menu)
  # the wheel parameter's place in the "plug" list
  if(pw EQUAL p1)
    set(wi 0)
  elseif(pw EQUAL p2)
    set(wi 1)
  else()
    set(wi 2)
  endif()
  string(REPLACE "." "_" tname "${type}")
  foreach(layout IN LISTS layouts)
    set(tag "${tname}_${dev}_${layout}")
    run(${tag} ${layout} ${type} "20 plug ${p1} ${p2} ${pw}
24 sdlpt ${dev} ${t0}
26 sdlpt ${dev} ${t0}
28 hint
30 sdldown 0
32 sdlpt ${dev} ${t1}
34 sdlpt ${dev} ${t2}
36 sdlup 0
40 plug ${p1} ${p2} ${pw}
42 ${shiftFrom}
43 ${shiftFrom}
44 mod shift 1
46 sdldown 0
48 ${shiftTo}
50 sdlup 0
52 mod shift 0
56 plug ${p1} ${p2} ${pw}
60 sdlkey z down ${M}
61 sdlkey z up
66 plug ${p1} ${p2} ${pw}
68 sdlpt ${dev} ${t0}
69 sdlpt ${dev} ${t0}
70 wheel 1
71 hint
72 wheel 1
80 plug ${p1} ${p2} ${pw}
82 sdlpt ${dev} ${t0}
83 sdlpt ${dev} ${t0}
84 sdldown 0
85 sdlup 0
86 sdldown 0
87 sdlup 0
92 plug ${p1} ${p2} ${pw}
96 sdlpt ${dev} ${t0}
97 sdlpt ${dev} ${t0}
98 down 1
99 up 1
102 instview
104 key escape
108 quit discard
")
    set(what "${type} ${dev} (${layout})")
    check("NOT out MATCHES \"${dev} not shown\"" "${what}: the graph is drawn")
    string(REGEX MATCH "hint frame 28: [^\n]*" h "${out}")
    check("h MATCHES \"(Hz|dB|%|X )\" AND h MATCHES \"drag\"" "${what}: the hover readout and its gestures show in the hint line (${h})")
    plugv(20 ${p1})
    set(posS ${pos})
    plugn(20 0)
    set(s0 ${nv})
    plugv(40 ${p1})
    set(posA ${pos})
    plugn(40 0)
    set(a0 ${nv})
    math(EXPR want "${posS} + 1")
    check("NOT a0 STREQUAL \"none\" AND NOT a0 EQUAL s0" "${what}: a drag moves parameter ${p1} (${s0} -> ${a0} millionths)")
    check("posA EQUAL ${want}" "${what}: the drag is one undo step (undo ${posS} -> ${posA})")
    plugv(56 ${p1})
    set(posB ${pos})
    plugn(56 0)
    set(b0 ${nv})
    absdiff(${a0} ${s0})
    set(dPlain ${ad})
    absdiff(${b0} ${a0})
    set(dShift ${ad})
    math(EXPR want "${posA} + 1")
    check("dShift GREATER 0 AND dShift LESS dPlain" "${what}: the same drag with Shift is finer (${dShift} < ${dPlain})")
    check("posB EQUAL ${want}" "${what}: the Shift drag is one undo step (undo ${posA} -> ${posB})")
    plugn(66 0)
    check("nv EQUAL a0" "${what}: Ctrl+Z takes the Shift drag back (${nv})")
    plugv(66 ${p1})
    set(posC ${pos})
    plugn(66 ${wi})
    set(w0 ${nv})
    plugv(80 ${p1})
    set(posD ${pos})
    plugn(80 ${wi})
    set(w1 ${nv})
    math(EXPR want "${posC} + 1")
    check("NOT w1 EQUAL w0" "${what}: the wheel steps parameter (${w0} -> ${w1})")
    check("posD EQUAL ${want}" "${what}: a run of wheel steps is one undo step (undo ${posC} -> ${posD})")
    plugv(92 ${p1})
    set(posE ${pos})
    plugn(92 0)
    set(e0 ${nv})
    plugn(92 1)
    set(e1 ${nv})
    plugn(20 1)
    set(s1 ${nv})
    math(EXPR want "${posD} + 1")
    if(dev STREQUAL "ce.graph")  # a point goes back to 0 dB
      check("e0 EQUAL 0" "${what}: a double-click sets the point back to 0 dB (${e0})")
    elseif(dev STREQUAL "bq.bars")  # a band goes back to unity
      check("e0 EQUAL 1000000" "${what}: a double-click sets the band back to unity (${e0})")
    else()
      check("e0 EQUAL s0 AND e1 EQUAL s1" "${what}: a double-click resets (${e0} ${e1} = ${s0} ${s1})")
    endif()
    check("posE EQUAL ${want}" "${what}: the reset is one undo step (undo ${posD} -> ${posE})")
    if(menu STREQUAL "1")
      check("out MATCHES \"instview frame 102:[^\\n]* popup 1\"" "${what}: a right-click opens the menu")
    endif()
  endforeach()
endforeach()

# ------------------------------------------------------------------ 6: the Limiter's Knee knob (compressor page)
foreach(layout IN LISTS layouts)
  set(tag "gl_limiter_knee_${layout}")
  run(${tag} ${layout} gl.limiter "20 atparam 19 84 0
22 down 0
23 up 0
30 plug 10 19
32 atparam 10
34 down 0
36 atparam 10 0 -10
38 atparam 10 0 -30
40 atparam 10 0 -50
42 up 0
46 plug 10 19
50 quit discard
")
  set(what "gl.limiter knee (${layout})")
  check("out MATCHES \"plug frame 30:[^\\n]*\\n  param 10 [^\\n]*\\n  param 19 1.0\"" "${what}: a click on Comp opens the compressor page")
  check("NOT out MATCHES \"param 10 not shown\"" "${what}: the Knee knob is drawn on the compressor page")
  plugv(30 10)
  set(pos0 ${pos})
  set(v0 ${val})
  plugv(46 10)
  math(EXPR want "${pos0} + 1")
  check("NOT val STREQUAL v0" "${what}: a pointer drag moves the knee (${v0} -> ${val})")
  check("pos EQUAL ${want}" "${what}: the drag is one undo step (undo ${pos0} -> ${pos})")
endforeach()

# ------------------------------------------------------------------ 7: Transient Split's Engine switch (on the B2 plugin
# header since header-b2: "atparam 27" is its first segment, Gridline; 60 px right of that segment's centre is the
# middle of Reference, whose header segments are about 70 px wide)
foreach(layout IN LISTS layouts)
  set(tag "gl_transplit_engine_${layout}")
  run(${tag} ${layout} gl.transplit "20 plug 27
22 atparam 27 60 0
24 down 0
25 up 0
30 plug 27
32 sdlkey z down ${M}
33 sdlkey z up
38 plug 27
40 atparam 27
42 down 1
43 up 1
46 instview
48 key escape
50 quit discard
")
  set(what "gl.transplit engine (${layout})")
  plugv(20 27)
  set(pos0 ${pos})
  check("val MATCHES \"^0(\\\\.0*)?$\"" "${what}: a new instance starts on the Gridline engine (${val})")
  plugv(30 27)
  math(EXPR want "${pos0} + 1")
  check("val MATCHES \"^1(\\\\.0*)?$\"" "${what}: a click on Reference picks the reference engine (${val})")
  check("pos EQUAL ${want}" "${what}: the switch is one undo step (undo ${pos0} -> ${pos})")
  plugv(38 27)
  check("val MATCHES \"^0(\\\\.0*)?$\"" "${what}: undo puts the Gridline engine back (${val})")
  check("out MATCHES \"instview frame 46:[^\\n]* popup 1\"" "${what}: a right-click opens the parameter menu")
endforeach()

message(STATUS "${passes} passed, ${failures} failed")
if(failures GREATER 0)
  message(FATAL_ERROR "${failures} check(s) failed")
endif()
