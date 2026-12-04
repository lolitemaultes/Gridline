# Gridline - Plasma's Stage editor (hidden, off-screen, isolated config, no preset library), at 1920x1080 with
# the editor at 100 % (one form unit = one pixel, so places are offsets from a control's centre):
#   PART=wheel: the mouse wheel over Layer 1's engine field (Wavetable, Multisample, ...) leaves the
#     engine alone (a scroll over the editor must never swap a layer's engine); the wheel over a dial still
#     turns it.
#   PART=filterdrag: one drag on Filter 1's graph (cutoff and resonance) is one undo step.
#   PART=page_<view> (-DVIEW -DK [-DPRESET]): a dial on that page drags, resets, opens its menu and undoes.
#   PART=collab: a dial turned in the editor reaches the other collaborator (two hidden apps).
#   cmake -DAPP=<gridline-app> -DOUT=<dir> -DPART=<part> -P c080_plasma_touchup_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/cfg" "${OUT}/home" "${OUT}/no-library")
set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/cfg")
set(ENV{HOME} "${OUT}/home")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")
set(ENV{GL_PLASMA_SERUM_ROOTS} "${OUT}/no-library")
set(ENV{SDL_AUDIODRIVER} "dummy")

function(run tag script frames)
  file(WRITE "${OUT}/${tag}.txt" "1 edzoomset gl.plasma 1\n${script}")
  execute_process(COMMAND "${APP}" --hidden --no-ui-sounds --no-update-check --fixed-dt 16 --plugin gl.plasma --size 1920x1080 --frames ${frames}
                          --dev-input "${OUT}/${tag}.txt" --screenshot "${OUT}/${tag}.ppm"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE e TIMEOUT 180)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "FAIL: ${tag}: gridline-app failed (${rc}):\n${o}\n${e}")
  endif()
  set(out "${o}" PARENT_SCOPE)
endfunction()

# the value of parameter k in the "plug" dump of frame f
function(valueAt f k var)
  if(NOT out MATCHES "plug frame ${f}: [^\n]*\n(  param [^\n]*\n)*  param ${k} ([-0-9.]+)")
    message(FATAL_ERROR "FAIL: no value of ${k} at frame ${f}:\n${out}")
  endif()
  set(${var} ${CMAKE_MATCH_2} PARENT_SCOPE)
endfunction()

# parameter indices (plasma.h): Layer 1 engine 69, Layer 1 level 71 (its dial: form 120, 292; the engine
# field's centre: form 186, 82, so 66 right of and 210 above the dial)
if(PART STREQUAL "wheel")
  run(wheel "70 plug 69 71
72 atparam 71 66 -210
74 wheel -1
76 wheel -1
78 wheel 1
82 plug 69 71
84 atparam 71
86 wheel 1
90 plug 69 71
" 94)
  valueAt(70 69 e0)
  valueAt(82 69 e1)
  valueAt(70 71 l0)
  valueAt(90 71 l1)
  if(NOT e1 STREQUAL e0)
    message(FATAL_ERROR "FAIL: the wheel over Layer 1's engine field changed the engine (${e0} -> ${e1})")
  endif()
  if(l1 STREQUAL l0)
    message(FATAL_ERROR "FAIL: the wheel over Layer 1's level dial did not turn it (${l0})")
  endif()
  message(STATUS "ok - the wheel leaves a layer's engine alone and still turns a dial")
elseif(PART STREQUAL "filterdrag")
  # Filter 1's graph (left of its cutoff dial): one drag moves cutoff (369) and resonance (370) together,
  # and one undo puts both back
  run(filterdrag "70 plug 369 370
72 atparam 369 -150 19
74 down 0
76 atparam 369 -140 10
78 atparam 369 -120 0
80 atparam 369 -100 -5
82 up 0
86 plug 369 370
88 sdlkey z down ctrl
89 sdlkey z up
94 plug 369 370
" 98)
  valueAt(70 369 f0)
  valueAt(70 370 r0)
  valueAt(86 369 f1)
  valueAt(86 370 r1)
  valueAt(94 369 f2)
  valueAt(94 370 r2)
  if(f1 STREQUAL f0 OR r1 STREQUAL r0)
    message(FATAL_ERROR "FAIL: the drag on the filter graph did not move both cutoff and resonance (${f0}->${f1}, ${r0}->${r1})")
  endif()
  if(NOT f2 STREQUAL f0 OR NOT r2 STREQUAL r0)
    message(FATAL_ERROR "FAIL: one undo did not put the whole filter-graph drag back (${f0}/${r0} -> ${f2}/${r2})")
  endif()
  message(STATUS "ok - a filter-graph drag is one undo step")
elseif(PART MATCHES "^page_")
  # One page of the editor (GL_PLASMA_VIEW), one dial K on it (PRESET: a factory sound first, for pages
  # whose dials only show with content, as Links): a drag turns it (one undo step), a double click (well
  # after the drag's press, which would otherwise pair with it as a double click) puts
  # it back to its default (one more step), a right click opens its menu, and two undos return it to the
  # drag's value and then to where it was.
  set(ENV{GL_PLASMA_VIEW} "${VIEW}")
  if(PRESET)
    set(ENV{GL_PLASMA_PRESET} "${PRESET}")
  endif()
  run(page "70 plug ${K}
72 atparam ${K}
74 down 0
76 atparam ${K} 30 -30
78 atparam ${K} 60 -60
80 up 0
84 plug ${K}
100 atparam ${K}
101 down 0
102 up 0
104 down 0
105 up 0
110 plug ${K}
112 atparam ${K}
113 down 1
114 up 1
117 popuplabels
119 key escape
121 sdlkey z down ctrl
122 sdlkey z up
125 plug ${K}
127 sdlkey z down ctrl
128 sdlkey z up
131 plug ${K}
" 135)
  if(out MATCHES "param ${K} not shown")
    message(FATAL_ERROR "FAIL: ${VIEW}: the dial of ${K} is not on the page")
  endif()
  valueAt(70 ${K} v0)
  valueAt(84 ${K} v1)
  valueAt(110 ${K} v2)
  valueAt(125 ${K} v3)
  valueAt(131 ${K} v4)
  string(REGEX MATCH "plug frame 70: undo ([0-9]+)" _ "${out}")
  set(u0 ${CMAKE_MATCH_1})
  string(REGEX MATCH "plug frame 84: undo ([0-9]+)" _ "${out}")
  set(u1 ${CMAKE_MATCH_1})
  string(REGEX MATCH "plug frame 110: undo ([0-9]+)" _ "${out}")
  set(u2 ${CMAKE_MATCH_1})
  math(EXPR u0p1 "${u0} + 1")
  math(EXPR u1p1 "${u1} + 1")
  if(v1 STREQUAL v0 OR NOT u1 EQUAL u0p1)
    message(FATAL_ERROR "FAIL: ${VIEW}: dragging ${K} did not turn it in one undo step (${v0} -> ${v1}, undo ${u0} -> ${u1})")
  endif()
  if(v2 STREQUAL v1 OR NOT u2 EQUAL u1p1)
    message(FATAL_ERROR "FAIL: ${VIEW}: a double click on ${K} did not reset it in one step (${v1} -> ${v2}, undo ${u1} -> ${u2})")
  endif()
  if(NOT PRESET AND NOT v2 STREQUAL v0)
    message(FATAL_ERROR "FAIL: ${VIEW}: a double click on ${K} did not go back to the default (${v0}, got ${v2})")
  endif()
  if(NOT out MATCHES "popuplabels frame 117 -: \"")
    message(FATAL_ERROR "FAIL: ${VIEW}: a right click on ${K} opened no menu:\n${out}")
  endif()
  if(NOT v3 STREQUAL v1 OR NOT v4 STREQUAL v0)
    message(FATAL_ERROR "FAIL: ${VIEW}: two undos did not step ${K} back (${v1} then ${v0}; got ${v3} then ${v4})")
  endif()
  message(STATUS "ok - ${VIEW}: drag, double-click reset, right-click menu and undo on ${K}")
elseif(PART STREQUAL "collab")
  # Two hidden apps on the app's real network path: Alex shares a project with Plasma open and turns a
  # dial in its editor; Sam's copy of the channel ends up with Alex's parameters and state.
  set(A "5 collab profile Alex
6 edzoomset gl.plasma 1
10 collab new \"${OUT}/Alex/Song\"
20 collab invite \"${OUT}/invite.txt\"
21 waitfor collab-invite-ready 30
30 waitfor collab-connected 120
31 waitfor never 4
32 collab report \"${OUT}/a1.json\"
40 atparam 71
41 down 0
43 atparam 71 0 -30
45 atparam 71 0 -60
47 up 0
48 waitfor collab-synced 60
49 waitfor never 4
50 collab report \"${OUT}/a2.json\"
51 waitfor \"file:${OUT}/b2.json\" 150
60 quit discard
")
  set(B "5 collab profile Sam
6 waitfor never 3
10 collab join \"${OUT}/invite.txt\" \"${OUT}/Sam/Song\"
11 waitfor collab-joined 120
20 waitfor \"file:${OUT}/a2.json\" 200
21 waitfor never 4
22 collab report \"${OUT}/b2.json\"
23 waitfor never 2
30 quit discard
")
  file(WRITE "${OUT}/a.txt" "${A}")
  file(WRITE "${OUT}/b.txt" "${B}")
  execute_process(
    COMMAND ${CMAKE_COMMAND} -E env GRIDLINE_CONFIG_HOME=${OUT}/cfgA HOME=${OUT}/homeA "${APP}" --hidden --no-ui-sounds --no-update-check --plugin gl.plasma --size 1920x1080 --dev-input "${OUT}/a.txt"
    COMMAND ${CMAKE_COMMAND} -E env GRIDLINE_CONFIG_HOME=${OUT}/cfgB HOME=${OUT}/homeB "${APP}" --hidden --no-ui-sounds --no-update-check --dev-input "${OUT}/b.txt"
    RESULTS_VARIABLE rcs OUTPUT_FILE "${OUT}/run.out" ERROR_FILE "${OUT}/run.err" TIMEOUT 600)
  foreach(n a1 a2 b2)
    if(NOT EXISTS "${OUT}/${n}.json")
      message(FATAL_ERROR "FAIL: no report ${n}.json (exit codes ${rcs})")
    endif()
    file(READ "${OUT}/${n}.json" ${n})
  endforeach()
  string(JSON a1p GET "${a1}" pluginStates Plasma params)
  string(JSON a2p GET "${a2}" pluginStates Plasma params)
  string(JSON a2d GET "${a2}" pluginStates Plasma data)
  string(JSON b2p GET "${b2}" pluginStates Plasma params)
  string(JSON b2d GET "${b2}" pluginStates Plasma data)
  if(a2p STREQUAL a1p)
    message(FATAL_ERROR "FAIL: Alex's drag in the Plasma editor changed nothing")
  endif()
  if(NOT b2p STREQUAL a2p OR NOT b2d STREQUAL a2d)
    message(FATAL_ERROR "FAIL: Sam's Plasma does not match Alex's after the drag (params ${b2p} vs ${a2p}, data ${b2d} vs ${a2d})")
  endif()
  if(NOT rcs STREQUAL "0;0")
    message(FATAL_ERROR "FAIL: exit codes ${rcs}")
  endif()
  message(STATUS "ok - a dial turned in Plasma's editor arrives in the other collaborator's project")
else()
  message(FATAL_ERROR "unknown PART ${PART}")
endif()
