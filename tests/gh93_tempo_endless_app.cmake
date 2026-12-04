# Gridline, GitHub #93: the tempo drag has no edge, in the real app (hidden, isolated config and HOME,
# SDL's dummy audio, a fixed 16 ms frame time). Hidden runs hold no real pointer: the endless drag talks
# to a stand-in system there, and "sdlrel" posts motions as the system does at the window's edge (the
# place stops at the edge, the travel goes on). In each layout (Studio, Smooth, Clips, Tracker):
#   1. the tempo is pressed 20 px or less under the window's top and dragged up 400 px: it keeps rising
#      past the edge (the old drag stopped with the pointer, a few BPM);
#   2. dragged on far past the limit it stops at the top of the range;
#   3. the release shows the pointer again where the press was and lets go of the relative mode;
#   4. the whole drag is one undo step, and that undo brings back the tempo it started from.
# Studio also: the decimals dragged down far past the bottom edge stop at 10 BPM; Escape and the window
# losing the keys let go of the pointer mid-drag; a system that refuses the relative mode leaves the
# drag as it was (it stops with the pointer).
#   cmake -DAPP=<gridline-app> -DDEMO=<demo.gridline.json> -DOUT=<dir> -P gh93_tempo_endless_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")
set(ENV{GRIDLINE_NO_UI_SOUNDS} "1")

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

function(run tag layout script)
  set(cfg "${OUT}/cfg_${tag}")
  file(MAKE_DIRECTORY "${cfg}/gridline" "${cfg}/home")
  file(WRITE "${cfg}/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true, \"ui.layout\": \"${layout}\", \"keys.profile\": \"${layout}\", \"ui.menuStyle\": \"${layout}\"}}\n")
  set(ENV{GRIDLINE_CONFIG_HOME} "${cfg}")
  set(ENV{HOME} "${cfg}/home")
  set(ENV{GRIDLINE_CRASH_TEST_SENTINEL} "${cfg}/sentinel")
  configure_file("${DEMO}" "${OUT}/${tag}.gridline.json" COPYONLY)  # a copy: never the fixture itself
  file(WRITE "${OUT}/${tag}.txt" "${script}")
  execute_process(COMMAND "${APP}" "${OUT}/${tag}.gridline.json" --hidden --no-ui-sounds --no-update-check --fixed-dt 16 --size 1440x900
                          --dev-input "${OUT}/${tag}.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE err TIMEOUT 240)
  file(WRITE "${OUT}/${tag}.log" "${o}\n${err}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${tag}: gridline-app failed (${rc}): ${err}\n${o}")
  endif()
  set(out "${o}" PARENT_SCOPE)
endfunction()

# tempo(frame): bpm and undo position then; endless(frame): the session's state then.
function(tempo frame)
  if(out MATCHES "tempo frame ${frame}: ([0-9.]+) undo ([0-9]+)")
    set(bpm ${CMAKE_MATCH_1} PARENT_SCOPE)
    set(undo ${CMAKE_MATCH_2} PARENT_SCOPE)
  else()
    set(bpm -1 PARENT_SCOPE)
    set(undo -1 PARENT_SCOPE)
  endif()
endfunction()
function(endless frame)
  if(out MATCHES "endless frame ${frame}: active ([01]) begins ([0-9]+) ends ([0-9]+) refused ([0-9]+) relative ([01]) warps ([0-9]+) warp (-?[0-9]+) (-?[0-9]+)")
    set(e_active ${CMAKE_MATCH_1} PARENT_SCOPE)
    set(e_begins ${CMAKE_MATCH_2} PARENT_SCOPE)
    set(e_refused ${CMAKE_MATCH_4} PARENT_SCOPE)
    set(e_rel ${CMAKE_MATCH_5} PARENT_SCOPE)
    set(e_x ${CMAKE_MATCH_7} PARENT_SCOPE)
    set(e_y ${CMAKE_MATCH_8} PARENT_SCOPE)
  else()
    set(e_active -1 PARENT_SCOPE)
    set(e_begins -1 PARENT_SCOPE)
    set(e_refused -1 PARENT_SCOPE)
    set(e_rel -1 PARENT_SCOPE)
    set(e_x -1 PARENT_SCOPE)
    set(e_y -1 PARENT_SCOPE)
  endif()
endfunction()
function(at name)
  if(out MATCHES "sdlat frame [0-9]+: ${name} at ([0-9]+),([0-9]+)")
    set(${name}_x ${CMAKE_MATCH_1} PARENT_SCOPE)
    set(${name}_y ${CMAKE_MATCH_2} PARENT_SCOPE)
  else()
    set(${name}_x -1 PARENT_SCOPE)
    set(${name}_y -1 PARENT_SCOPE)
  endif()
endfunction()

# n motions of (0, dy), one every two frames from frame f; sets `lines` and `next` (the frame after).
function(rels f n dy)
  set(s "")
  foreach(i RANGE 1 ${n})
    string(APPEND s "${f} sdlrel 0 ${dy}\n")
    math(EXPR f "${f} + 2")
  endforeach()
  set(lines "${s}" PARENT_SCOPE)
  set(next ${f} PARENT_SCOPE)
endfunction()

foreach(layout studio logic live tracker)
  run(geo_${layout} ${layout} "4 tempo 96.25\n10 sdlat tempoint\n11 sdlat tempofrac\n12 sdlat tempoval\n14 quit discard\n")
  at(tempoint)
  at(tempofrac)
  at(tempoval)
  if(tempoval_y GREATER_EQUAL 0)  # the Tracker's stepper: its value field (the row's centre may be an arrow)
    set(tempoint_x ${tempoval_x})
    set(tempoint_y ${tempoval_y})
  endif()
  check("tempoint_y GREATER_EQUAL 0" "${layout}: the tempo is on screen (${tempoint_x},${tempoint_y})")
  if(tempoint_y LESS 0)
    continue()
  endif()
  # Press, one small move (the drag starts), 10 motions of 40 px up (past the top: the field is 40 px
  # or less under it), a reading, then 40 motions of 400 px up (far past the limit), the release.
  math(EXPR y1 "${tempoint_y} - 2")
  rels(30 10 -40)
  set(up1 "${lines}")
  math(EXPR r1 "${next} + 2")
  rels(${r1} 40 -400)
  set(up2 "${lines}")
  math(EXPR r2 "${next} + 2")
  math(EXPR rel "${r2} + 2")
  math(EXPR r3 "${rel} + 4")
  math(EXPR u "${r3} + 2")
  math(EXPR r4 "${u} + 2")
  run(drag_${layout} ${layout} "4 tempo 96.25
14 tempo
16 sdlmove ${tempoint_x} ${tempoint_y}
20 sdldown 0
24 sdlmove ${tempoint_x} ${y1}
28 endless
${up1}${r1} tempo
${r1} endless
${up2}${r2} tempo
${rel} sdlup 0
${r3} endless
${r3} tempo
${u} undo
${r4} tempo
${r4} quit discard
")
  tempo(14)
  set(b0 ${bpm})
  set(u0 ${undo})
  endless(28)
  check("e_active EQUAL 1 AND e_rel EQUAL 1" "${layout}: the drag's first move hides and holds the pointer (active ${e_active}, relative ${e_rel})")
  tempo(${r1})
  check("bpm GREATER 136" "${layout}: 400 px up from ${tempoint_y} px under the top: the tempo went on past the edge (${b0} -> ${bpm})")
  endless(${r1})
  check("e_active EQUAL 1" "${layout}: still held past the edge")
  tempo(${r2})
  check("bpm GREATER_EQUAL 521 AND bpm LESS_EQUAL 522" "${layout}: far past the limit it stops at the top of the range (${bpm})")
  endless(${r3})
  check("e_active EQUAL 0 AND e_rel EQUAL 0" "${layout}: the release lets go of the pointer (active ${e_active}, relative ${e_rel})")
  check("e_x EQUAL tempoint_x AND e_y EQUAL tempoint_y" "${layout}: the pointer shows again where the press was (${e_x},${e_y} for ${tempoint_x},${tempoint_y})")
  tempo(${r3})
  set(u1 ${undo})
  math(EXPR steps "${u1} - ${u0}")
  check("steps EQUAL 1" "${layout}: the whole drag is one undo step (${u0} -> ${u1})")
  tempo(${r4})
  check("bpm STREQUAL \"96.250\"" "${layout}: its undo brings back ${b0} (${bpm})")

  if(layout STREQUAL "studio")
    # The decimals dragged down far past the bottom edge: 10 BPM.
    math(EXPR fy "${tempofrac_y} + 2")
    rels(30 40 400)
    run(frac_${layout} ${layout} "4 tempo 96.25
16 sdlmove ${tempofrac_x} ${tempofrac_y}
20 sdldown 0
24 sdlmove ${tempofrac_x} ${fy}
${lines}${next} tempo
${next} sdlup 0
${next} quit discard
")
    tempo(${next})
    check("bpm STREQUAL \"10.000\"" "${layout}: the decimals dragged down past the bottom edge stop at 10 BPM (${bpm})")

    # Escape mid-drag, then the window losing the keys mid-drag: the pointer let go each time.
    run(esc_${layout} ${layout} "4 tempo 96.25
16 sdlmove ${tempoint_x} ${tempoint_y}
20 sdldown 0
24 sdlmove ${tempoint_x} ${y1}
28 sdlrel 0 -40
30 sdlrel 0 -40
32 endless
34 sdlkey escape down
38 endless
40 sdlup 0
44 sdlmove ${tempoint_x} ${tempoint_y}
48 sdldown 0
52 sdlmove ${tempoint_x} ${y1}
56 sdlrel 0 -40
58 endless
60 focuslost
64 endless
66 sdlup 0
70 quit discard
")
    endless(32)
    check("e_active EQUAL 1" "${layout}: held before Escape")
    endless(38)
    check("e_active EQUAL 0 AND e_rel EQUAL 0 AND e_x EQUAL tempoint_x AND e_y EQUAL tempoint_y" "${layout}: Escape lets go of the pointer, shown where the press was")
    endless(58)
    check("e_active EQUAL 1" "${layout}: held again on the next drag")
    endless(64)
    check("e_active EQUAL 0 AND e_rel EQUAL 0" "${layout}: the window losing the keys lets go of the pointer")

    # A system that refuses the relative mode: the drag as before, it stops with the pointer at the edge.
    rels(30 10 -40)
    run(refuse_${layout} ${layout} "2 endless refuse 1
4 tempo 96.25
16 sdlmove ${tempoint_x} ${tempoint_y}
20 sdldown 0
24 sdlmove ${tempoint_x} ${y1}
${lines}${next} tempo
${next} endless
${next} sdlup 0
${next} quit discard
")
    tempo(${next})
    endless(${next})
    math(EXPR most "${tempoint_y} / 4 + 97")
    check("e_begins EQUAL 0 AND e_refused GREATER 0 AND e_rel EQUAL 0" "${layout}: refused, the pointer is never held (begins ${e_begins}, refused ${e_refused})")
    check("bpm GREATER 96.25 AND bpm LESS_EQUAL ${most}" "${layout}: refused, the drag works as before and stops at the edge (${bpm})")
  endif()
endforeach()

message(STATUS "${passes} passed, ${failures} failed")
if(failures GREATER 0)
  message(FATAL_ERROR "gh93_tempo_endless_app: ${failures} check(s) failed")
endif()
