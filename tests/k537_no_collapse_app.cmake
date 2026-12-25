# Gridline - K-537 (Reddit report 2026-12-13): "you can't open the channel settings for your instruments, it just
# opens them as this bar that cannot be resized". A double-click on a window's title bar folded it to its title bar
# (ImGui's collapse; Gridline shows no collapse control), the folded state was saved in layout.ini, and every
# channel's settings (one shared window) opened as that bar from then on. In the real app, by the real pointer:
#   1. a double-click on the channel settings' title bar, and on the floating Channel rack's, leaves them whole;
#   2. a layout.ini saved by an older build with the channel settings folded (Collapsed=1) opens them whole.
#   cmake -DAPP=<gridline-app> -DOUT=<dir> -P k537_no_collapse_app.cmake
cmake_minimum_required(VERSION 3.18)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_SAVE_LAYOUT} "1")  # this test is about the saved layout (its own config folder)

set(cfg "${OUT}/cfg")
file(MAKE_DIRECTORY "${cfg}/gridline" "${cfg}/home")
file(WRITE "${cfg}/gridline/settings.json"
     "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layout\": \"studio\"}}\n")
set(ENV{GRIDLINE_CONFIG_HOME} "${cfg}")
set(ENV{HOME} "${cfg}/home")

function(run tag frames script)
  file(WRITE "${OUT}/${tag}.txt" "${script}")
  execute_process(COMMAND "${APP}" --hidden --no-ui-sounds --no-update-check --size 1440x900 --frames ${frames} --chan 0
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
# height of window <name> in the "windows" dump of <frame> (-1 when not listed)
function(winh frame name var)
  set(h -1)
  if(out MATCHES "windows frame ${frame}:[^\n]*\n(([ ]+window [^\n]*\n)*)")
    set(block "${CMAKE_MATCH_1}")
    if(block MATCHES "window \"${name}\" pos [-0-9.]+,[-0-9.]+ size [0-9.]+x([0-9]+)")
      set(h "${CMAKE_MATCH_1}")
    endif()
  endif()
  set(${var} "${h}" PARENT_SCOPE)
endfunction()

# 1. Double-clicks on the title bars (the windows moved to known places first; title bars are 24 px).
run(dclick 70 "20 windowat Kick 20 60
21 windowat Channel 740 60
24 windows 1
26 move 200 70
27 down 0
28 up 0
29 down 0
30 up 0
36 move 1100 70
37 down 0
38 up 0
39 down 0
40 up 0
48 windows 1
")
winh(25 channelsettings before)
winh(49 channelsettings after)
winh(25 "Channel rack" rackBefore)
winh(49 "Channel rack" rackAfter)
message(STATUS "channel settings ${before} -> ${after}, channel rack ${rackBefore} -> ${rackAfter}")
check("${before} GREATER 100" "the channel settings open whole (${before} px tall)")
check("${after} EQUAL ${before}" "a double-click on their title bar leaves them whole (${before} -> ${after} px)")
check("${rackBefore} GREATER 100" "the Channel rack floats whole (${rackBefore} px tall)")
check("${rackAfter} EQUAL ${rackBefore}" "a double-click on its title bar leaves it whole (${rackBefore} -> ${rackAfter} px)")

# 2. A layout saved folded (older builds) opens the channel settings whole.
set(ini "${cfg}/gridline/layout.ini")
check("EXISTS \"${ini}\"" "the layout was saved")
file(READ "${ini}" saved)
string(REGEX REPLACE "(\\[Window\\]\\[channelsettings\\][^[]*)Collapsed=0" "\\1Collapsed=1" folded "${saved}")
if(NOT folded MATCHES "\\[Window\\]\\[channelsettings\\][^[]*Collapsed=1")
  string(APPEND folded "\n[Window][channelsettings]\nPos=300,120\nSize=816,679\nCollapsed=1\n")
endif()
file(WRITE "${ini}" "${folded}")
run(reopen 40 "20 windows 1
")
winh(21 channelsettings reopened)
check("${reopened} GREATER 100" "a layout saved with them folded opens the channel settings whole (${reopened} px tall)")

file(REMOVE_RECURSE "${cfg}")
message(STATUS "k537_no_collapse_app: ${passes} passed, ${failures} failed")
if(failures GREATER 0)
  message(FATAL_ERROR "k537_no_collapse_app: ${failures} failed")
endif()
