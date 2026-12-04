# Gridline - the redesigned plugin editors (review group A) in the real app (hidden, isolated config,
# SDL's dummy audio driver):
#   1. every editor: a right-click on one of its switches and on one of its knobs opens the parameter
#      menu (automation, MIDI link, macros), so no control is left without it;
#   2. Compressor: the Type switch (Hard / Medium / Vintage / Soft) is drawn in the top bar and sets
#      Knee and Character together, as one undo step.
# "atparam <k> [dx dy]" puts the pointer on the last drawn control of parameter k (plus logical px),
# "plug <k...>" prints the undo position and the values, "instview" whether a popup is open.
#   cmake -DAPP=<gridline-app> -DOUT=<dir> -P k401_review_a_app.cmake
cmake_minimum_required(VERSION 3.18)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")

function(run tag type script)
  file(REMOVE_RECURSE "${OUT}/cfg_${tag}")
  file(MAKE_DIRECTORY "${OUT}/cfg_${tag}")
  set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/cfg_${tag}")
  set(ENV{HOME} "${OUT}/cfg_${tag}")
  file(WRITE "${OUT}/${tag}.txt" "${script}")
  execute_process(COMMAND "${APP}" --hidden --no-ui-sounds --no-update-check --size 1440x900 --plugin ${type} --frames 120
                          --hide playlist --hide browser --hide piano --hide mixer --hide rack --dev-input "${OUT}/${tag}.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 180)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${tag}: gridline-app failed (${rc}): ${err}\n${out}")
  endif()
  set(out "${out}" PARENT_SCOPE)
endfunction()

set(failures 0)
set(passes 0)
# check("<if() condition>" "<what>"): the condition is evaluated as written.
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

# <type> <switch parameter> <knob parameter>. The Sampler opens in the Audio clip window, which has no dev hooks, so it is not listed.
set(editors
  "gl.synth 47 10" "gl.comp 7 0" "gl.dist 0 1" "gl.acid 0 9" "gl.flanger 8 11" "gl.phaser 6 14"
  "gl.bitcrush 4 0" "gl.gate 9 0" "gl.multiband 36 23" "gl.transient 3 0" "gl.waveshaper 26 24" "gl.filter 11 1"
  "gl.keys 17 2" "gl.pads 2 82" "gl.analog 41 42" "gl.sawswarm 14 15" "gl.fm 32 33" "gl.chorus 9 2")

foreach(e IN LISTS editors)
  separate_arguments(e)
  list(GET e 0 type)
  list(GET e 1 sw)
  list(GET e 2 kn)
  string(REPLACE "." "_" tag "${type}")
  run(menu_${tag} ${type} "10 atparam ${sw}
12 down 1
13 up 1
16 instview
18 key escape
22 atparam ${kn}
24 down 1
25 up 1
28 instview
30 key escape
40 quit discard
")
  check("NOT out MATCHES \"param ${sw} not shown\"" "${type}: switch ${sw} is drawn")
  check("out MATCHES \"instview frame 16:[^\\n]* popup 1\"" "${type}: right-click on switch ${sw} opens the parameter menu")
  check("NOT out MATCHES \"param ${kn} not shown\"" "${type}: knob ${kn} is drawn")
  check("out MATCHES \"instview frame 28:[^\\n]* popup 1\"" "${type}: right-click on knob ${kn} opens the parameter menu")
endforeach()

# Compressor Type: 4 = Knee, 7 = Character. The Type segments sit left of the Character switch
# (whose first segment centre is the reference): Hard -301.5, Vintage -189.5 logical px at 100 %.
run(comp_type gl.comp "10 plug 4 7
12 atparam 7 -189.5 0
14 down 0
15 up 0
20 plug 4 7
22 atparam 7 -301.5 0
24 down 0
25 up 0
30 plug 4 7
34 sdlkey z down ctrl
35 sdlkey z up
40 plug 4 7
44 atparam 7 -189.5 0
46 hint
50 quit discard
")
function(plugv frame)
  if(out MATCHES "plug frame ${frame}: undo ([0-9]+) [^\n]*\n  param 4 ([-0-9.]+)\n  param 7 ([-0-9.]+)")
    set(pos ${CMAKE_MATCH_1} PARENT_SCOPE)
    set(knee ${CMAKE_MATCH_2} PARENT_SCOPE)
    set(chr ${CMAKE_MATCH_3} PARENT_SCOPE)
  else()
    set(pos -1 PARENT_SCOPE)
    set(knee -1 PARENT_SCOPE)
    set(chr -1 PARENT_SCOPE)
  endif()
endfunction()
plugv(10)
set(pos0 ${pos})
check("knee STREQUAL \"0.000000\" AND chr STREQUAL \"0.000000\"" "Compressor Default preset starts at Hard (knee ${knee}, character ${chr})")
plugv(20)
check("knee STREQUAL \"7.000000\" AND chr STREQUAL \"1.000000\"" "Type Vintage sets knee 7 dB and the Vintage character (knee ${knee}, character ${chr})")
math(EXPR want "${pos0} + 1")
check("pos EQUAL ${want}" "Type Vintage is one undo step (undo ${pos0} -> ${pos})")
plugv(30)
check("knee STREQUAL \"0.000000\" AND chr STREQUAL \"0.000000\"" "Type Hard sets knee 0 dB and the Clean character (knee ${knee}, character ${chr})")
plugv(40)
check("knee STREQUAL \"7.000000\" AND chr STREQUAL \"1.000000\"" "Ctrl+Z takes back only Hard (knee ${knee}, character ${chr})")
check("out MATCHES \"hint frame 46:[^\\n]*Type: Vintage\"" "the Type switch names itself in the hint")

# The classic compressor had eight types: four knee/character types, each with or without fast release.
# The Type switch keeps Fast Release (parameter 12) as it is, so Type + the Fast Release pill give all eight.
run(comp_fast gl.comp "10 atparam 12
12 down 0
13 up 0
20 plug 4 7 12
22 atparam 7 -133.5 0
24 down 0
25 up 0
30 plug 4 7 12
32 atparam 7 -133.5 0
34 hint
40 quit discard
")
if(out MATCHES "plug frame 20:[^\n]*\n  param 4 [-0-9.]+\n  param 7 [-0-9.]+\n  param 12 ([-0-9.]+)")
  set(fr0 ${CMAKE_MATCH_1})
else()
  set(fr0 -1)
endif()
check("fr0 STREQUAL \"1.000000\"" "the Fast Release pill turns fast release on (${fr0})")
if(out MATCHES "plug frame 30:[^\n]*\n  param 4 ([-0-9.]+)\n  param 7 ([-0-9.]+)\n  param 12 ([-0-9.]+)")
  set(knee ${CMAKE_MATCH_1})
  set(chr ${CMAKE_MATCH_2})
  set(fr ${CMAKE_MATCH_3})
else()
  set(knee -1)
  set(chr -1)
  set(fr -1)
endif()
check("knee STREQUAL \"15.000000\" AND chr STREQUAL \"0.000000\" AND fr STREQUAL \"1.000000\"" "Type Soft keeps fast release: the classic Soft fast type (knee ${knee}, character ${chr}, fast ${fr})")
check("out MATCHES \"hint frame 34:[^\\n]*Type: Soft, fast release\"" "the hint names the full classic type")

message(STATUS "k401_review_a_app: ${passes} passed, ${failures} failed")
if(failures GREATER 0)
  message(FATAL_ERROR "k401_review_a_app: ${failures} checks failed")
endif()
