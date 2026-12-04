# Gridline: GitHub #92 (follow-up), a hosted effect that switches to a second of latency while the song
# plays (as a linear phase mode does) is compensated within a few frames, in every layout, with its own
# plugin window closed and open (the test effect has no interface of its own: Gridline's window for it), in the real app (hidden, isolated config and HOME, SDL's dummy audio driver:
# nothing reaches a speaker). The in-tree VST3 test effect sits on mixer insert 1; its "Linear"
# parameter is clicked as in its own interface (test hook id 14: the edit is reported, the change announced).
#   cmake -DAPP=<gridline-app> -DDEMO=<test_song.gridline.json> -DVST3=<GridlineTest.vst3> -DOUT=<dir> -P gh92_live_latency_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
set(gain "vst3:475249444C494E455453593100000003")

function(must lay regex what)
  if(NOT out MATCHES "${regex}")
    message(FATAL_ERROR "FAIL (${lay}): ${what}\n${out}")
  endif()
  message(STATUS "ok - ${lay}: ${what}")
endfunction()

foreach(lay studio live logic tracker)
  set(dir "${OUT}/${lay}")
  file(MAKE_DIRECTORY "${dir}/cfg/gridline" "${dir}/home")
  set(ENV{SDL_AUDIODRIVER} "dummy")
  set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
  set(ENV{GRIDLINE_PLUGIN_WINDOWS} "own")
  set(ENV{GRIDLINE_CONFIG_HOME} "${dir}/cfg")
  set(ENV{HOME} "${dir}/home")
  file(WRITE "${dir}/cfg/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true, \"ui.layout\": \"${lay}\"}}\n")
  configure_file("${DEMO}" "${dir}/song.gridline.json" COPYONLY)
  # Window closed: on at 40, measured at 46 (a few frames later); off at 60, measured at 66.
  # Window open (Gridline's window for the effect, as its slot opens it): on at 100, measured at 106; off at 120, measured at 126.
  file(WRITE "${dir}/input.txt" "5 toasts clear
8 plugwin scan vst3 ${VST3}
12 plugwin pick 1 0 ${gain}
16 plugwin close
20 playmode song
22 startsong
30 plugwin latency
40 plugwin hostset 1 0 14 1
46 plugwin latency
60 plugwin hostset 1 0 14 0
66 plugwin latency
80 plugwin fx 1 0
100 plugwin hostset 1 0 14 1
106 plugwin latency
120 plugwin hostset 1 0 14 0
126 plugwin latency
130 plugwin playing
134 quit discard
")
  execute_process(COMMAND "${APP}" "${dir}/song.gridline.json" --hidden --no-ui-sounds --no-update-check --size 1440x900 --layout ${lay}
                          --dev-input "${dir}/input.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 120)
  set(out "${out}\n${err}")
  file(WRITE "${dir}/out.txt" "${out}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "FAIL (${lay}): gridline-app ended with ${rc}\n${out}")
  endif()
  must(${lay} "plugwin frame 8: scan ok 1" "the test plugin is known")
  # The song's other plugins add their own compensation (the base); the gain adds 32, then 48032.
  string(REGEX MATCH "plugwin frame 30: latency out ([0-9]+) \\[[^]]* 32\\]" m "${out}")
  if(NOT m)
    message(FATAL_ERROR "FAIL (${lay}): no latency before the switch\n${out}")
  endif()
  math(EXPR on "${CMAKE_MATCH_1} + 48000")
  set(off "${CMAKE_MATCH_1}")
  must(${lay} "plugwin frame 40: hostset done" "the Linear mode is switched on as its own interface does")
  must(${lay} "plugwin frame 46: latency out ${on} \\[[^]]* 48032\\]" "window closed: a second of latency is compensated within 6 frames")
  must(${lay} "plugwin frame 66: latency out ${off} \\[[^]]* 32\\]" "window closed: switched back, compensated again")
  must(${lay} "plugwin frame 106: latency out ${on} \\[[^]]* 48032\\]" "window open: a second of latency is compensated within 6 frames")
  must(${lay} "plugwin frame 126: latency out ${off} \\[[^]]* 32\\]" "window open: switched back, compensated again")
  must(${lay} "plugwin frame 130: playing 1" "the song played throughout")
endforeach()
