# Gridline - 0.7.9 cleanup: the mouse wheel over the pads of the X-Y Pad, the X-Y-Z Pad and the Control Deck,
# in the real app (hidden, isolated config and HOME, SDL's dummy audio), in each layout:
#   1. two wheel notches up over the X-Y Pad raise Y and leave X, as one undo step;
#   2. Shift + two notches raise X and leave Y, one undo step; a sideways wheel moves X too;
#   3. the X-Y-Z Pad's pad: the wheel raises Y, Shift + wheel raises X (Z unchanged);
#   4. the Control Deck's paired pad (controls 15 and 16): the wheel moves 16 (its Y), Shift + wheel 15 (its X);
#   and in a collaborative project (two hidden app windows over the app's real network path):
#   5. Alex's wheel over the X-Y Pad reaches Sam, and so does its undo.
#   cmake -DAPP=<gridline-app> -DOUT=<dir> -P c080_pad_wheel_app.cmake
cmake_minimum_required(VERSION 3.18)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")

function(settings dir layout)
  file(MAKE_DIRECTORY "${dir}/gridline" "${dir}/home")
  file(WRITE "${dir}/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true, \"ui.layout\": \"${layout}\", \"keys.profile\": \"${layout}\", \"ui.menuStyle\": \"${layout}\"}}\n")
endfunction()

function(run tag layout type script)
  set(cfg "${OUT}/cfg_${tag}")
  file(REMOVE_RECURSE "${cfg}")
  settings("${cfg}" ${layout})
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

# undo(frame): the undo position printed at that frame; pval(frame k): parameter k's value then.
function(undo frame)
  if(out MATCHES "plug frame ${frame}: undo ([0-9]+)")
    set(pos ${CMAKE_MATCH_1} PARENT_SCOPE)
  else()
    set(pos -1 PARENT_SCOPE)
  endif()
endfunction()
function(pval frame k)
  if(out MATCHES "plug frame ${frame}: [^\n]*\n(  param [^\n]*\n)*  param ${k} ([-0-9.e]+)")
    set(val ${CMAKE_MATCH_2} PARENT_SCOPE)
  else()
    set(val "none" PARENT_SCOPE)
  endif()
endfunction()

# wheelcase(tag layout type x y [z]): before (frame 24), the wheel (40), Shift + wheel (80), sideways (120)
function(wheelcase tag layout type px py)
  run(${tag} ${layout} ${type} "20 atparam ${px}
24 plug ${px} ${py}
26 atparam ${px}
28 wheel 1
30 wheel 1
40 plug ${px} ${py}
60 atparam ${px}
62 mod shift 1
64 wheel 1
66 wheel 1
68 mod shift 0
80 plug ${px} ${py}
100 atparam ${px}
102 scroll -1 0
120 plug ${px} ${py}
126 quit discard
")
  foreach(f 24 40 80 120)
    undo(${f})
    set(u${f} ${pos})
    pval(${f} ${px})
    set(x${f} ${val})
    pval(${f} ${py})
    set(y${f} ${val})
  endforeach()
  math(EXPR w1 "${u24} + 1")
  math(EXPR w2 "${u24} + 2")
  math(EXPR w3 "${u24} + 3")
  check("NOT y24 STREQUAL \"none\" AND y40 GREATER y24 AND x40 STREQUAL x24" "${tag}: the wheel raises Y and leaves X (${x24} ${y24} -> ${x40} ${y40})")
  check("u40 EQUAL ${w1}" "${tag}: two wheel notches are one undo step (${u24} -> ${u40})")
  check("x80 GREATER x40 AND y80 STREQUAL y40" "${tag}: Shift + wheel raises X and leaves Y (${x40} ${y40} -> ${x80} ${y80})")
  check("u80 EQUAL ${w2}" "${tag}: the Shift + wheel run is one undo step (${u40} -> ${u80})")
  check("x120 GREATER x80 AND y120 STREQUAL y80 AND u120 EQUAL ${w3}" "${tag}: a sideways wheel moves X, one undo step (${x80} -> ${x120}, undo ${u120})")
  set(passes ${passes} PARENT_SCOPE)
  set(failures ${failures} PARENT_SCOPE)
endfunction()

foreach(layout studio live logic tracker)
  wheelcase(xy_${layout} ${layout} gl.xyctl 0 1)
  wheelcase(xyz_${layout} ${layout} gl.xyzctl 0 1)
  wheelcase(deck_${layout} ${layout} gl.surface 14 15)
endforeach()

# ---- 5. collaboration: Alex's wheel over the X-Y Pad reaches Sam, and its undo too
foreach(who A B)
  settings("${OUT}/cfg${who}" studio)
endforeach()
set(A "5 collab profile Alex
10 collab new \"${OUT}/Alex/Song\"
20 collab invite \"${OUT}/invite.txt\"
21 waitfor collab-invite-ready 30
30 waitfor collab-connected 120
31 waitfor collab-synced 60
32 waitfor never 3
33 collab report \"${OUT}/a0.json\"
40 atparam 0
42 wheel 1
44 wheel 1
46 waitfor never 30
47 waitfor collab-synced 60
48 waitfor never 3
49 collab report \"${OUT}/a1.json\"
50 waitfor \"file:${OUT}/b1.json\" 150
55 undo
56 waitfor collab-synced 60
57 waitfor never 3
58 collab report \"${OUT}/a2.json\"
59 waitfor \"file:${OUT}/b2.json\" 150
65 quit discard
")
set(B "5 collab profile Sam
6 waitfor never 3
10 collab join \"${OUT}/invite.txt\" \"${OUT}/Sam/Song\"
11 waitfor collab-joined 120
20 waitfor \"file:${OUT}/a1.json\" 300
21 waitfor never 3
22 collab report \"${OUT}/b1.json\"
30 waitfor \"file:${OUT}/a2.json\" 150
31 waitfor never 3
32 collab report \"${OUT}/b2.json\"
40 quit discard
")
file(WRITE "${OUT}/a.txt" "${A}")
file(WRITE "${OUT}/b.txt" "${B}")
execute_process(
  COMMAND ${CMAKE_COMMAND} -E env GRIDLINE_CONFIG_HOME=${OUT}/cfgB HOME=${OUT}/cfgB/home "${APP}" --hidden --no-ui-sounds --no-update-check --dev-input "${OUT}/b.txt"
  COMMAND ${CMAKE_COMMAND} -E env GRIDLINE_CONFIG_HOME=${OUT}/cfgA HOME=${OUT}/cfgA/home "${APP}" --plugin gl.xyctl --hidden --no-ui-sounds --no-update-check --dev-input "${OUT}/a.txt"
  RESULTS_VARIABLE rcs OUTPUT_FILE "${OUT}/collab.out" ERROR_FILE "${OUT}/collab.err" TIMEOUT 600)
function(digest name outv)
  if(NOT EXISTS "${OUT}/${name}.json")
    set(${outv} "missing ${name}" PARENT_SCOPE)
    return()
  endif()
  file(READ "${OUT}/${name}.json" j)
  string(JSON d GET "${j}" song)
  set(${outv} "${d}" PARENT_SCOPE)
endfunction()
digest(a0 A0)
digest(a1 A1)
digest(b1 B1)
digest(a2 A2)
digest(b2 B2)
check("NOT A0 MATCHES \"^missing\" AND NOT A1 STREQUAL A0" "collab: the wheel over the pad changed Alex's song")
check("B1 STREQUAL A1" "collab: Sam has Alex's song after the wheel")
check("A2 STREQUAL A0" "collab: one undo takes the whole wheel run back")
check("B2 STREQUAL A2" "collab: Sam has Alex's song after the undo")
check("rcs STREQUAL \"0;0\"" "collab: both apps quit cleanly (${rcs})")

message(STATUS "${passes} checks passed, ${failures} failed")
if(failures GREATER 0)
  message(FATAL_ERROR "FAIL: ${failures} checks failed")
endif()
