# Note Script editor in the real app (hidden, isolated config and HOME, SDL's dummy audio), in Studio and Tracker:
#   1. completion: typing "sn" offers snap(), Tab inserts it with the caret between the brackets;
#   2. Apply live: a valid script is written to the processor after the typing pause, one undo step;
#   3. an invalid line: an error mark on its line (squiggle and gutter dot), not applied, the last valid script runs;
#   4. a template: "repeat" + Tab expands to a repeat block;
#   5. the pop-out window opens on the same script;
#   6. a right-click on a knob opens its parameter menu; no conflicting ImGui IDs;
#   7. shots of the editor (and its window) for the record;
#   8. a knob line's default: applying "knob a 2..5 = 3" starts knob a at 3;
#   9. K-563: Ctrl+click puts that knob back at 3 (it went to the middle).
cmake_minimum_required(VERSION 3.16)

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
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true, \"ui.layout\": \"${layout}\", \"keys.profile\": \"${layout}\", \"ui.menuStyle\": \"${layout}\"}}\n")
  set(ENV{GRIDLINE_CONFIG_HOME} "${cfg}")
  set(ENV{HOME} "${cfg}/home")
  file(WRITE "${OUT}/${tag}.txt" "${script}")
  execute_process(COMMAND "${APP}" --hidden --no-ui-sounds --no-update-check --size 1440x1000 --plugin gl.notescript --frames 900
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

file(MAKE_DIRECTORY "${OUT}")
# Literal checks (the script text holds brackets and backslashes): a function, so the text is read once.
function(found var text)
  string(FIND "${out}" "${text}" _at)
  if(_at GREATER -1)
    set(${var} 1 PARENT_SCOPE)
  else()
    set(${var} 0 PARENT_SCOPE)
  endif()
endfunction()

foreach(layout studio tracker)
  set(N "nscript settings 0")
  run(${layout} ${layout} "28 plug 4900
30 ${N} set on\\snote\\n\\s\\spitch\\s=\\s
32 ${N} type sn
34 ${N} tab
36 ${N} type pitch
38 ${N} end
40 plug 4900
140 ${N} show
142 plug 4900
150 ${N} type \\nvelocty\\s=\\svel
240 ${N} show
250 ${N} set on\\snote\\n\\s\\s
252 ${N} type repeat
254 ${N} tab
258 ${N} show
300 atparam 4900
302 down 1
303 up 1
306 instview
308 key escape
320 shot \"${OUT}/${layout}_inline.ppm\"
330 notefxpop settings 0
380 notefxpop list
382 ${N} show
390 shot \"${OUT}/${layout}_window.ppm\"
400 idsweep \"###channelsettings\" 3000
401 waitfor idsweep-done 400
410 idconflicts
412 ${N} set knob\\sa\\s2..5\\s=\\s3\\non\\snote\\n\\s\\spitch\\s=\\spitch
520 plug 4900
522 atparam 4900
524 down 0
526 atparam 4900 0 -20
528 up 0
532 plug 4900
570 atparam 4900
572 mod ${M} 1
574 down 0
576 up 0
578 mod ${M} 0
582 plug 4900
590 quit discard
")
  # 1. completion
  found(_f "nscript comp 1 3 snap($)")
  check("_f" "${layout}: typing sn offers snap(), snapup() and snapdown()")
  found(_f "nscript src on note\\n  pitch = snap(pitch)\n")
  check("_f" "${layout}: Tab inserts snap( and the typing lands inside the brackets")
  # 2. Apply live
  # (Counted before the typing starts: Apply live waits for a pause in the typing, which a slow
  # machine may already have reached by frame 40.)
  string(REGEX MATCH "plug frame 28: undo ([0-9]+)" _m "${out}")
  set(u40 "${CMAKE_MATCH_1}")
  string(REGEX MATCH "plug frame 142: undo ([0-9]+)" _m "${out}")
  set(u142 "${CMAKE_MATCH_1}")
  found(_f "nscript state applied 1 errors 0 marks 0 firstline 0\nnscript src on note\\n  pitch = snap(pitch)\nnscript body on note\\n  pitch = snap(pitch)\n")
  check("_f" "${layout}: Apply live writes the valid script to the processor")
  math(EXPR u1 "${u40} + 1")
  check("u142 EQUAL ${u1}" "${layout}: the typed script is one undo step (${u40} -> ${u142})")
  # 3. an invalid line
  found(_f "nscript state applied 0 errors 1 marks 1 firstline 3\nnscript src on note\\n  pitch = snap(pitch)\\n  velocty = vel\nnscript body on note\\n  pitch = snap(pitch)\n")
  check("_f" "${layout}: an invalid line is marked on its line, not applied, and the last valid script keeps running")
  # 4. a template
  found(_f "nscript src on note\\n  repeat 3 as i\\n    \n")
  check("_f" "${layout}: repeat + Tab expands to a repeat block")
  # 5. the pop-out
  check("out MATCHES \"notefxpop window [0-9]+ 0 gl.notescript\"" "${layout}: the pop-out window opens")
  # 6. menus, IDs
  check("out MATCHES \"instview frame 306:[^\\n]* popup 1\"" "${layout}: a right-click on knob a opens its parameter menu")
  string(REGEX MATCH "idsweep done [^\n]*" done "${out}")
  check("done MATCHES \" conflicts 0 \"" "${layout}: the sweep over the channel window finds no conflicting ID (${done})")
  check("out MATCHES \"idconflicts frame [0-9]+ conflicts 0 ids 0\"" "${layout}: Dear ImGui reported no conflicting ID on any frame")
  # 8. a knob line's default: "knob a 2..5 = 3" starts knob a at 3 (a third of its travel), not the middle
  string(REGEX MATCH "plug frame 520:[^\n]*\n  param 4900 ([0-9.]+)" _m "${out}")
  check("\"${CMAKE_MATCH_1}\" STREQUAL \"0.333333\"" "${layout}: a knob line's default sets the knob (a at ${CMAKE_MATCH_1}, 3 of 2..5 is 0.333333)")
  # 9. K-563: Ctrl+click puts it back on the script's default, not on the middle
  string(REGEX MATCH "plug frame 532:[^\n]*\n  param 4900 ([0-9.]+)" _m "${out}")
  set(_moved "${CMAKE_MATCH_1}")
  string(REGEX MATCH "plug frame 582:[^\n]*\n  param 4900 ([0-9.]+)" _m "${out}")
  check("_moved GREATER 0.4 AND \"${CMAKE_MATCH_1}\" STREQUAL \"0.333333\"" "${layout}: dragged to ${_moved}, ${M}+click puts the knob back on the script's default (${CMAKE_MATCH_1})")
  check("EXISTS \"${OUT}/${layout}_inline.ppm\" AND EXISTS \"${OUT}/${layout}_window.ppm\"" "${layout}: shots of the editor and its window")
endforeach()

message(STATUS "${passes} passed, ${failures} failed")
if(failures GREATER 0)
  message(FATAL_ERROR "${failures} check(s) failed")
endif()
