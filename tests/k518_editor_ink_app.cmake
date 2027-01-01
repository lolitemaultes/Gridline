# Gridline - K-518 phase 2: text of single editors that read under 4.5:1 (the ink audit, K-492), in the real app
# (hidden, isolated config and HOME, SDL's dummy audio driver, nothing played), Dark and Light, 1440 x 900, 100 %:
#   1. the audition keyboard's octave labels ("C2", "C3", ...) read at 4.5:1 on their keys. With dark-slate white keys
#      (Lattice, and every synth on duskx::auditionKeys in Dark) the label was a darker grey on the slate, 1.97:1.
#   cmake -DAPP=<gridline-app> -DSONG=<song> -DOUT=<dir> -P k518_editor_ink_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")
set(ENV{GRIDLINE_QUIET_WINDOWS} "1")
set(failures 0)
set(passes 0)
macro(check msg)
  if(${ARGN})
    math(EXPR passes "${passes} + 1")
    message(STATUS "ok - ${msg}")
  else()
    math(EXPR failures "${failures} + 1")
    message(STATUS "FAIL - ${msg}")
  endif()
endmacro()

# ink(<type> <window> <theme dark|light>): the ink audit's lines of that window in `o`
macro(ink type win th)
  set(tag "${type}_${th}")
  set(cfg "${OUT}/cfg_${tag}")
  file(MAKE_DIRECTORY "${cfg}/gridline" "${cfg}/home")
  file(WRITE "${cfg}/gridline/settings.json" "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true}}\n")
  set(ENV{GRIDLINE_CONFIG_HOME} "${cfg}")
  set(ENV{HOME} "${cfg}/home")
  set(ENV{GRIDLINE_CRASH_TEST_SENTINEL} "${cfg}/sentinel")
  file(WRITE "${OUT}/${tag}.txt" "5 toasts clear\n40 inkaudit ${win} k518\n")
  set(extra)
  if("${th}" STREQUAL "light")
    set(extra --light)
  endif()
  execute_process(COMMAND "${APP}" "${SONG}" --hidden --no-ui-sounds --no-update-check --size 1440x900 --fixed-dt 16 ${extra}
                          --plugin ${type} --frames 45 --dev-input "${OUT}/${tag}.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE err TIMEOUT 240)
  string(APPEND o "\n${err}")
  file(WRITE "${OUT}/${tag}.log" "${o}")
  check("${tag}: the app ran (${rc})" rc EQUAL 0)
  string(REGEX MATCH "inkaudit k518: lists ([0-9]+) runs ([0-9]+)" _ "${o}")
  check("${tag}: the ink audit read the window (${CMAKE_MATCH_2} runs)" CMAKE_MATCH_2 GREATER 20)
endmacro()

# keys(<type> <theme>): no octave label under 4.5:1
macro(keys type th)
  ink(${type} channelsettings ${th})
  string(REGEX MATCHALL "inkaudit k518: low [^\n]* ratio [0-9.]+ raw #[0-9A-F]+ \"C[0-9]\"" lows "${o}")
  list(LENGTH lows n)
  set(first "")
  if(n GREATER 0)
    list(GET lows 0 first)
  endif()
  check("${type}_${th}: every octave label reads at 4.5:1 (${n} under: ${first})" n EQUAL 0)
endmacro()

foreach(th dark light)
  keys(gl.matrixfm ${th})   # Lattice
  keys(gl.warmsynth ${th})  # Warm Trio (the same audition keyboard)
endforeach()

message(STATUS "${passes} passed, ${failures} failed")
if(failures GREATER 0)
  message(FATAL_ERROR "k518_editor_ink: ${failures} failed")
endif()
