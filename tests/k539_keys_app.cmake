# Gridline - K-539: Spline Scratch's patch keyboard in the real app (hidden, isolated config and HOME, SDL's dummy
# audio). The black keys lie over the white ones; the keyboard is one control that finds the black key first:
#   1. the pointer on the upper part of C#4 names C#4 (it named C4, the white key laid out under it);
#   2. a click there picks C#4 as one undo step (it hit C4, the patch already shown: nothing changed);
#   3. the lower part of C4 still names C4, and a click on the gap between two black keys' white key names it.
# Positions are logical px from the centre of the octave down button: x 22..50, y 306..370 of the 840 px
# editor; the keys run 58 .. 782 (14 white keys, 51.7 px), C3 .. B4, black keys 0.65 .. 1.35 of a white key over
# the top 60 %.
#   cmake -DAPP=<gridline-app> -DOUT=<dir> -P k539_keys_app.cmake
cmake_minimum_required(VERSION 3.18)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/cfg/gridline" "${OUT}/cfg/home")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/cfg")
set(ENV{HOME} "${OUT}/cfg/home")
file(WRITE "${OUT}/cfg/gridline/settings.json"
     "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true, \"ui.layout\": \"studio\", \"keys.profile\": \"studio\", \"ui.menuStyle\": \"studio\"}}\n")
# C#4 top: x 58 + 7.8 * 51.71 = 461 (dx 425), y 320 (dy -18); C4 bottom: x 58 + 7.3 * 51.71 = 436 (dx 400), y 362 (dy 24);
# D4 between C#4 and D#4: x 58 + 8.5 * 51.71 = 498 (dx 462), y 320.
file(WRITE "${OUT}/keys.txt" "30 atpath channelSettings[#channel:25]/octaveDown 400 24
32 hint
34 atpath channelSettings[#channel:25]/octaveDown 425 -18
36 hint
38 plug
40 down 0
41 up 0
46 plug
50 atpath channelSettings[#channel:25]/octaveDown 462 -18
52 hint
56 quit discard
")
execute_process(COMMAND "${APP}" --hidden --no-ui-sounds --no-update-check --size 1440x900 --plugin gl.splinescratch --frames 400
                        --dev-input "${OUT}/keys.txt"
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 300)
file(WRITE "${OUT}/keys.log" "${out}\n${err}")
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "gridline-app failed (${rc}): ${err}\n${out}")
endif()
set(failures 0)
macro(check cond msg)
  cmake_language(EVAL CODE "if(${cond})\n set(_ok 1)\nelse()\n set(_ok 0)\nendif()")
  if(_ok)
    message(STATUS "ok - ${msg}")
  else()
    math(EXPR failures "${failures} + 1")
    message(STATUS "FAIL - ${msg}")
  endif()
endmacro()
string(REGEX MATCH "hint frame 32: [^\n]*" h32 "${out}")
string(REGEX MATCH "hint frame 36: [^\n]*" h36 "${out}")
string(REGEX MATCH "hint frame 52: [^\n]*" h52 "${out}")
check("h32 MATCHES \"Patch C4 \"" "the lower part of C4 names C4 (${h32})")
check("h36 MATCHES \"Patch C#4 \"" "the upper part of C#4 names C#4, not the white key under it (${h36})")
check("h52 MATCHES \"Patch D4 \"" "the top of D4 between two black keys names D4 (${h52})")
set(u38 -1)
set(u46 -1)
if(out MATCHES "plug frame 38: undo ([0-9]+)")
  set(u38 ${CMAKE_MATCH_1})
endif()
if(out MATCHES "plug frame 46: undo ([0-9]+)")
  set(u46 ${CMAKE_MATCH_1})
endif()
math(EXPR want "${u38} + 1")
check("u38 GREATER -1 AND u46 EQUAL want" "a click on C#4 picks it as one undo step (undo ${u38} -> ${u46})")
if(failures GREATER 0)
  message(FATAL_ERROR "${failures} check(s) failed")
endif()
