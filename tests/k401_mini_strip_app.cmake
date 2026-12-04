# Gridline - the Suite Mini editors (Strip layout) in the real app (hidden, isolated config and HOME, SDL's dummy
# audio):
#   in each layout (Studio, Clips, Smooth, Tracker), for Press, Echo, Sieve and Trim:
#   1. a right-click on one of the editor's options and on one of its knobs opens the parameter menu;
#   2. a real pointer drag on the knob changes its value as one undo step, and Ctrl+Z takes it back;
#   3. a click on the option (a switch, or a segment of a choice) changes it;
#   4. a pointer sweep over every item of the plugin window finds no conflicting ImGui ID, nor does Dear ImGui
#      on any frame of the run;
#   in each layout:
#   5. Vowel's pad: a press puts the dot under the pointer and a drag moves Open (x) and Front (y), one undo
#      step; a double-click resets both;
#   6. Weave's matrix: a drag up on a cell raises that gain only, one undo step; the wheel steps it back down;
#   7. Pulse's steps: a click switches a step, one undo step; a right-click opens its parameter menu.
# "atparam <k> [dx dy]" puts the pointer on the last drawn control of parameter k (plus logical px), "atitem" on
# the item so labelled, "plug <k...>" prints the undo position and the values, "instview" whether a popup is open.
#   cmake -DAPP=<gridline-app> -DOUT=<dir> -P k401_mini_strip_app.cmake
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

# <type> <option parameter> <x offset on it, logical px> <knob parameter>
# Press: Sidechain; Echo: Ping Pong; Sieve: Slope's third segment (two lattice columns right of the first);
# Trim: Flip Left.
set(editors
  "gl.minipress 7 0 0"
  "gl.miniecho 4 0 3"
  "gl.minisieve 4 137 1"
  "gl.minitrim 1 0 0")
set(layouts studio live logic tracker)

foreach(e IN LISTS editors)
  separate_arguments(e)
  list(GET e 0 type)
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
122 idsweep \"fxeditor\" 3000
123 waitfor idsweep-done 400
126 idconflicts
128 quit discard
")
    set(what "${type} (${layout})")
    check("NOT out MATCHES \"param ${sw} not shown\"" "${what}: option ${sw} is drawn")
    check("out MATCHES \"instview frame 56:[^\\n]* popup 1\"" "${what}: right-click on option ${sw} opens the parameter menu")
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
    pval(80 ${sw})
    set(s0 ${val})
    pval(118 ${sw})
    set(s1 ${val})
    check("NOT s0 STREQUAL \"none\" AND NOT s1 STREQUAL s0" "${what}: a click changes option ${sw} (${s0} -> ${s1})")
    string(REGEX MATCH "idsweep done [^\n]*" done "${out}")
    check("done MATCHES \" conflicts 0 \"" "${what}: the sweep over the plugin window finds no conflicting ID (${done})")
    string(REGEX MATCH "idsweep window \"[^\"\n]*\" items [0-9]+" swept "${out}")
    check("swept MATCHES \"items [1-9][0-9]+\"" "${what}: the sweep went over the editor's items (${swept})")
    check("out MATCHES \"idconflicts frame [0-9]+ conflicts 0 ids 0\"" "${what}: Dear ImGui reported no conflicting ID on any frame")
  endforeach()
endforeach()

foreach(layout IN LISTS layouts)
  # ---- 5. Vowel's pad (Open 0, Front 1). A press at the pad's centre then a drag right and up.
  run(vowel_${layout} ${layout} gl.minivowel "20 atitem \"vowel pad\"
24 plug 0 1
26 down 0
28 atitem \"vowel pad\" 30 -10
30 atitem \"vowel pad\" 60 -20
32 up 0
36 plug 0 1
70 atitem \"vowel pad\"
72 down 0
73 up 0
75 down 0
76 up 0
82 plug 0 1
86 quit discard
")
  set(what "Vowel pad (${layout})")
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
  pval(82 0)
  set(x2 ${val})
  pval(82 1)
  set(y2 ${val})
  math(EXPR want "${u0} + 1")
  check("NOT x0 STREQUAL \"none\" AND x1 GREATER x0 AND y1 GREATER y0" "${what}: a press and a drag right and up move Open and Front (${x0} ${y0} -> ${x1} ${y1})")
  check("u1 EQUAL ${want}" "${what}: the drag is one undo step (${u0} -> ${u1})")
  check("x2 EQUAL 0.5 AND y2 EQUAL 0.5" "${what}: a double-click resets both (${x2} ${y2})")

  # ---- 6. Weave's matrix: the R to L cell (1, default 0)
  run(weave_${layout} ${layout} gl.miniweave "20 atitem \"R to L cell\"
24 plug 1 0
26 down 0
28 atitem \"R to L cell\" 0 -10
30 atitem \"R to L cell\" 0 -20
32 up 0
36 plug 1 0
70 atitem \"R to L cell\"
72 wheel -1
74 wheel -1
82 plug 1 0
86 quit discard
")
  set(what "Weave matrix (${layout})")
  plugv(24 1)
  set(u0 ${pos})
  set(c0 ${val})
  pval(24 0)
  set(o0 ${val})
  plugv(36 1)
  set(u1 ${pos})
  set(c1 ${val})
  pval(36 0)
  set(o1 ${val})
  plugv(82 1)
  set(c2 ${val})
  math(EXPR want "${u0} + 1")
  check("NOT c0 STREQUAL \"none\" AND c1 GREATER c0 AND o1 STREQUAL o0" "${what}: a drag up on the R to L cell raises that gain only (${c0} -> ${c1})")
  check("u1 EQUAL ${want}" "${what}: the drag is one undo step (${u0} -> ${u1})")
  check("c2 LESS c1" "${what}: the wheel steps it (${c1} -> ${c2})")

  # ---- 7. Pulse's steps: step 3 (param 2)
  run(pulse_${layout} ${layout} gl.minipulse "20 atitem \"step 3\"
24 plug 2
26 down 0
27 up 0
32 plug 2
40 atitem \"step 3\"
42 down 1
43 up 1
46 instview
48 key escape
52 quit discard
")
  set(what "Pulse steps (${layout})")
  plugv(24 2)
  set(u0 ${pos})
  set(p0 ${val})
  plugv(32 2)
  set(u1 ${pos})
  set(p1 ${val})
  math(EXPR want "${u0} + 1")
  check("NOT p0 STREQUAL \"none\" AND NOT p1 STREQUAL p0" "${what}: a click switches step 3 (${p0} -> ${p1})")
  check("u1 EQUAL ${want}" "${what}: the click is one undo step (${u0} -> ${u1})")
  check("out MATCHES \"instview frame 46:[^\\n]* popup 1\"" "${what}: a right-click on a step opens its parameter menu")
endforeach()

message(STATUS "${passes} passed, ${failures} failed")
if(failures GREATER 0)
  message(FATAL_ERROR "${failures} check(s) failed")
endif()
