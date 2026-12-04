# Gridline — K-397: Plasma user preset folder in the app (hidden, off-screen, isolated config).
# Pre-populates <GRIDLINE_CONFIG_HOME>/presets/gl.plasma with top-level and subfolder bank presets,
# opens Plasma's Library (Sounds), verifies the user bank tree is scanned and shown under "Saved sounds",
# selects "Saved sounds" and a bank subfolder, and opens a saved preset with a double-click.
#   cmake -DAPP=<gridline-app> -DOUT=<dir> -P k397_plasma_user_folder_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/cfg/gridline/presets/gl.plasma/MyBank" "${OUT}/home" "${OUT}/empty_serum")
set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/cfg")
set(ENV{HOME} "${OUT}/home")
set(ENV{GRIDLINE_QUIET_WINDOWS} "1")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")
set(ENV{GL_PLASMA_VIEW} "browser")
set(ENV{GL_PLASMA_SERUM_ROOTS} "${OUT}/empty_serum")

file(WRITE "${OUT}/cfg/gridline/presets/gl.plasma/RootPad.json"
  "{\"type\":\"gl.plasma\",\"params\":[],\"data\":\"{\\\"presetName\\\":\\\"RootPad\\\"}\"}\n")
file(WRITE "${OUT}/cfg/gridline/presets/gl.plasma/MyBank/BankLead.plasmapreset"
  "{\"type\":\"gl.plasma\",\"params\":[],\"data\":\"{\\\"presetName\\\":\\\"BankLead\\\"}\"}\n")
file(WRITE "${OUT}/cfg/gridline/presets/gl.plasma/MyBank/BankBass.json"
  "{\"type\":\"gl.plasma\",\"params\":[],\"data\":\"{\\\"presetName\\\":\\\"BankBass\\\"}\"}\n")

# Folder rows: 0 Factory (-2), 1 Saved sounds (-1), 2 MyBank (-100)
set(script "3 waitfor plasma-user-ready 60
5 toasts clear
6 pts plasma.folders
8 sdlpt plasma.folders pt 1
10 sdldown 0
12 sdlup 0
16 pts plasma.browser
18 sdlpt plasma.folders pt 2
20 sdldown 0
22 sdlup 0
26 pts plasma.browser
28 sdlpt plasma.presets pt 0
30 sdldown 0
32 sdlup 0
36 sdldown 0
38 sdlup 0
44 pts plasma.browser
")
file(WRITE "${OUT}/script.txt" "${script}")
execute_process(COMMAND "${APP}" --hidden --no-ui-sounds --fixed-dt 16 --plugin gl.plasma --size 1600x1000 --frames 50
                        --screenshot "${OUT}/user_browser.ppm" --dev-input "${OUT}/script.txt"
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "gridline-app failed (${rc}): ${err}")
endif()
if(NOT out MATCHES "waitfor plasma-user-ready: reached")
  message(FATAL_ERROR "FAIL: Plasma user preset folder was not scanned. Output:\n${out}")
endif()

function(state_at fr)
  string(REGEX MATCH "pts frame ${fr}: plasma\\.browser [^\n]*\n  pt 0 x ([-0-9.]+) v ([-0-9.]+) k ([-0-9.]+)\n  pt 1 x ([-0-9.]+)" m "${out}")
  if(NOT m)
    message(FATAL_ERROR "FAIL: no browser report at frame ${fr}. Output:\n${out}")
  endif()
  set(count "${CMAKE_MATCH_1}" PARENT_SCOPE)
  set(row "${CMAKE_MATCH_2}" PARENT_SCOPE)
  set(folder "${CMAKE_MATCH_3}" PARENT_SCOPE)
  set(opened "${CMAKE_MATCH_4}" PARENT_SCOPE)
endfunction()

state_at(16)
if(NOT count STREQUAL "3.0000" OR NOT folder STREQUAL "-1.0000")
  message(FATAL_ERROR "FAIL: Saved sounds expected 3 presets in folder -1, got ${count} in ${folder}. Output:\n${out}")
endif()
message(STATUS "ok - Saved sounds lists all 3 user presets (including .plasmapreset)")

state_at(26)
if(NOT count STREQUAL "2.0000" OR NOT folder STREQUAL "-100.0000")
  message(FATAL_ERROR "FAIL: MyBank expected 2 presets in folder -100, got ${count} in ${folder}. Output:\n${out}")
endif()
message(STATUS "ok - MyBank subfolder bank lists its 2 presets")

state_at(44)
if(NOT opened STREQUAL "1.0000")
  message(FATAL_ERROR "FAIL: double-clicking user bank preset did not load it (opened=${opened}). Output:\n${out}")
endif()
message(STATUS "ok - double-clicking a user bank preset opens it in Plasma")
