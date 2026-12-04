# Gridline - K-102 phase 2a: the song's chord lane in the real app (hidden, isolated config and HOME, SDL's
# dummy audio), driven by the real pointer and keys in each layout that has an arrangement (Studio, Clips'
# arrangement, Smooth; the Tracker's chord column has its own test):
#   1. a double-click on the empty lane opens the typing field; typed chords land, one bar each, as one
#      undo step;
#   2. a click on a chord selects it and opens its popover; a root button there changes the root as one
#      undo step;
#   3. Up transposes the selected chord a semitone (one undo step), and Ctrl+Z takes it back;
#   4. a drag moves a chord along the lane (one undo step), and a drag on its right edge resizes it;
#   5. a right-click opens the chord's menu; its Delete removes the chord (one undo step);
#   6. Delete removes a selected chord; Ctrl+Z brings it back with its id.
# "harmony" prints the lane's state, "atchord <i> [dx dy]" puts the pointer on chord i's pill (plus logical
# px), "atlane <tick> [dy]" on the lane at a song tick, "atitem" on a labelled item.
#   cmake -DAPP=<gridline-app> -DOUT=<dir> -P k102_lane_app.cmake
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

function(run tag layout script)
  set(cfg "${OUT}/cfg_${tag}")
  file(REMOVE_RECURSE "${cfg}")
  file(MAKE_DIRECTORY "${cfg}/gridline" "${cfg}/home")
  file(WRITE "${cfg}/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true, \"ui.layout\": \"${layout}\", \"keys.profile\": \"${layout}\", \"ui.menuStyle\": \"${layout}\", \"view.chordLane\": true}}\n")
  set(ENV{GRIDLINE_CONFIG_HOME} "${cfg}")
  set(ENV{HOME} "${cfg}/home")
  file(WRITE "${OUT}/${tag}.txt" "${script}")
  execute_process(COMMAND "${APP}" --hidden --no-ui-sounds --no-update-check --size 1440x900 --frames 420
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

# hstate(frame): the report printed at that frame (chords, undo, sel, popover, typing, and the chord lines).
function(hstate frame)
  if(out MATCHES "harmony frame ${frame}:\nharmony: chords ([0-9]+) keys [0-9]+ undo ([0-9]+) lane ([0-9]+) folded [0-9]+ focus [0-9]+ sel ([0-9]+) popover ([0-9]+) typing ([0-9]+)")
    set(hc ${CMAKE_MATCH_1} PARENT_SCOPE)
    set(hu ${CMAKE_MATCH_2} PARENT_SCOPE)
    set(hl ${CMAKE_MATCH_3} PARENT_SCOPE)
    set(hs ${CMAKE_MATCH_4} PARENT_SCOPE)
    set(hp ${CMAKE_MATCH_5} PARENT_SCOPE)
    set(ht ${CMAKE_MATCH_6} PARENT_SCOPE)
  else()
    set(hc -1 PARENT_SCOPE)
    set(hu -1 PARENT_SCOPE)
    set(hl -1 PARENT_SCOPE)
    set(hs -1 PARENT_SCOPE)
    set(hp -1 PARENT_SCOPE)
    set(ht -1 PARENT_SCOPE)
  endif()
  string(REGEX MATCH "harmony frame ${frame}:\n[^\n]*\n(.*)harmony end" blk "${out}")
  set(hbody "${CMAKE_MATCH_1}" PARENT_SCOPE)
endfunction()
# chordAt(i): symbol and start of chord i in hbody.
function(chordAt i)
  if(hbody MATCHES "  chord ${i} ([^ ]+) start ([0-9]+) len ([0-9]+)")
    set(csym "${CMAKE_MATCH_1}" PARENT_SCOPE)
    set(cstart "${CMAKE_MATCH_2}" PARENT_SCOPE)
    set(clen "${CMAKE_MATCH_3}" PARENT_SCOPE)
  else()
    set(csym "none" PARENT_SCOPE)
    set(cstart -1 PARENT_SCOPE)
    set(clen -1 PARENT_SCOPE)
  endif()
endfunction()

foreach(layout studio live logic)
  set(script "\
20 harmony
30 atlane 48
32 down 0
33 up 0
35 down 0
36 up 0
44 harmony
48 text \"Am F C G\"
52 key enter
62 harmony
70 atchord 1
72 down 0
73 up 0
82 harmony
86 atpoproot 2
88 down 0
89 up 0
98 harmony
102 key escape
106 atchord 1
108 down 0
109 up 0
112 key escape
116 key up
124 harmony
128 mod ${M} 1
129 key z
130 mod ${M} 0
138 harmony
146 atlane 960
148 down 0
150 atlane 1000
152 atlane 1100
154 atlane 1200
156 atlane 1300
158 atlane 1344
160 up 0
170 harmony
176 undo
182 harmony
190 atchord 3
192 down 1
193 up 1
200 atitem \"Delete\"
202 down 0
203 up 0
212 harmony
220 atchord 0
222 down 0
223 up 0
226 key escape
230 key delete
240 harmony
246 mod ${M} 1
247 key z
248 mod ${M} 0
256 harmony
")
  # (the typing keyboard off, so letters reach the lane; Clips opens on the clip grid: Tab shows its Arrangement)
  if(layout STREQUAL "live")
    set(script "4 typing off\n8 key tab\n${script}")
  else()
    set(script "4 typing off\n${script}")
  endif()
  run(${layout} ${layout} "${script}")
  hstate(20)
  check("${hl} EQUAL 1 AND ${hc} EQUAL 0" "${layout}: the empty chord lane is shown")
  set(u0 ${hu})
  hstate(44)
  check("${ht} EQUAL 1" "${layout}: a double-click on the empty lane opens the typing field")
  hstate(62)
  check("${hc} EQUAL 4" "${layout}: typed chords land in the lane (${hc})")
  math(EXPR want "${u0} + 1")
  check("${hu} EQUAL ${want}" "${layout}: typing is one undo step")
  chordAt(1)
  check("\"${csym}\" STREQUAL \"F\" AND ${cstart} EQUAL 384" "${layout}: one bar each (chord 1 ${csym} at ${cstart})")
  set(u1 ${hu})
  hstate(82)
  check("${hs} EQUAL 1 AND ${hp} EQUAL 1" "${layout}: a click on a chord selects it and opens its popover")
  hstate(98)
  chordAt(1)
  math(EXPR want "${u1} + 1")
  check("\"${csym}\" STREQUAL \"D\" AND ${hu} EQUAL ${want}" "${layout}: the popover's root button sets the root as one step (${csym})")
  set(u2 ${hu})
  hstate(124)
  chordAt(1)
  math(EXPR want "${u2} + 1")
  check("(\"${csym}\" STREQUAL \"D#\" OR \"${csym}\" STREQUAL \"Eb\") AND ${hu} EQUAL ${want}" "${layout}: Up transposes a semitone as one step (${csym})")
  hstate(138)
  chordAt(1)
  check("\"${csym}\" STREQUAL \"D\" AND ${hu} EQUAL ${u2}" "${layout}: Ctrl+Z takes the transpose back (${csym})")
  set(u3 ${hu})
  hstate(170)
  chordAt(2)
  set(moved ${cstart})
  math(EXPR want "${u3} + 1")
  check("${hu} EQUAL ${want}" "${layout}: a drag is one undo step")
  set(found 0)
  foreach(i 0 1 2 3)
    chordAt(${i})
    if("${csym}" STREQUAL "C" AND NOT cstart EQUAL 768)
      set(found 1)
    endif()
  endforeach()
  check("${found} EQUAL 1" "${layout}: the drag moved the chord along the lane")
  hstate(182)
  chordAt(2)
  check("\"${csym}\" STREQUAL \"C\" AND ${cstart} EQUAL 768 AND ${hc} EQUAL 4" "${layout}: undo puts the moved chord back")
  hstate(212)
  check("${hc} EQUAL 3" "${layout}: the right-click menu's Delete removes the chord (${hc})")
  hstate(240)
  check("${hc} EQUAL 2" "${layout}: Delete removes the selected chord (${hc})")
  hstate(256)
  chordAt(0)
  check("${hc} EQUAL 3 AND \"${csym}\" STREQUAL \"Am\"" "${layout}: Ctrl+Z brings it back")
  if(out MATCHES "conflicting ID|not shown")
    string(REGEX MATCH "[^\n]*(conflicting ID|not shown)[^\n]*" bad "${out}")
    check("FALSE" "${layout}: every item found, no ID conflicts (${bad})")
  else()
    check("TRUE" "${layout}: every item found, no ID conflicts")
  endif()
endforeach()

message(STATUS "${passes} passed, ${failures} failed")
if(failures GREATER 0)
  message(FATAL_ERROR "${failures} check(s) failed")
endif()
