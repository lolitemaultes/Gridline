# Gridline - K-688: the devices of a Junction share one copy of its data. Nothing may hold on to it when the device or the
# Junction goes: in the real app, hidden, with an installed plugin in a Junction and its own window open, its card open in Braid:
#   the plugin's own edit, undo, redo; undo until the device is gone, and redo; the Junction replaced by another
#   instrument under the open window, undo, redo; the channel's data read after each step.
# Worth most in a sanitizer build.
#   cmake -DAPP=<gridline-app> -DDEMO=<test_song.gridline.json> -DCLAP=<GridlineTest.clap> -DOUT=<dir> -P k688_junction_gone_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/gridline" "${OUT}/home")
file(WRITE "${OUT}/gridline/settings.json" "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true}}\n")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_QUIET_WINDOWS} "1")
set(ENV{GRIDLINE_TEST_PLAIN_GUI} "1")  # (the test plugin has an interface on any system; it draws nothing)

set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}")
set(ENV{HOME} "${OUT}/home")
configure_file("${DEMO}" "${OUT}/song.gridline.json" COPYONLY)
file(WRITE "${OUT}/input.txt" "5 toasts clear
8 plugwin scan clap ${CLAP}
10 plugwin inst 0 gl.patcher
20 junction add clap:org.gridline.test.synth
40 junction open last
44 plugwin info
46 layout open Device chain
47 parts chain resize 1300 600
48 parts chain select 0
50 parts braid on
56 parts braid open ch/19
60 parts braid state
62 junction value last 0
64 junction cc 20 127
80 junction value last 0
82 undo
92 junction value last 0
94 redo
104 junction value last 0
106 undo
108 undo
118 junction value last 0
119 parts braid state
119 plugwin info
120 redo
121 redo
135 junction value last 0
136 parts braid open ch/19
137 junction open last
146 plugwin info
150 plugwin inst 0 gl.sampler
165 junction value last 0
166 parts braid state
166 plugwin info
170 undo
185 junction value last 0
186 parts braid state
188 redo
200 junction value last 0
202 undo
215 junction value last 0
220 quit discard
")
execute_process(COMMAND "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --no-update-check --fixed-dt 16 --size 1440x900 --layout studio
                        --frames 240 --dev-input "${OUT}/input.txt"
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 400)
file(WRITE "${OUT}/run.log" "${out}\n---- stderr ----\n${err}")
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "FAIL: gridline-app exited with ${rc}:\n${err}")
endif()
string(REGEX MATCHALL "junction value last 0 = [-0-9.]+" got "${out}")
string(REPLACE "junction value last 0 = " "" got "${got}")
set(want "0.5000;1.0000;0.5000;1.0000;-1.0000;1.0000;-1.0000;1.0000;-1.0000;1.0000")
if(NOT got STREQUAL want)
  message(FATAL_ERROR "FAIL: the device's value after each step: ${got}\nexpected ${want}")
endif()
message(STATUS "ok - the device's value follows its own edit, undo and redo, and is gone with the device and with the Junction")
foreach(f 44 146)
  if(NOT out MATCHES "plugwin frame ${f}: 1 windows")
    message(FATAL_ERROR "FAIL: its own window is not open at frame ${f}")
  endif()
endforeach()
foreach(f 119 166)
  if(NOT out MATCHES "plugwin frame ${f}: 0 windows")
    message(FATAL_ERROR "FAIL: its own window is still there at frame ${f}")
  endif()
endforeach()
message(STATUS "ok - its own window closes when the device or the Junction goes")
