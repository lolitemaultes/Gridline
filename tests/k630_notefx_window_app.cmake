# Gridline - K-630: a note effect's own window stays with its effect when an earlier effect of the same kind is
# removed (hidden app, own config and HOME, a real click and the Delete key). Three Note Sequencers, the second one's window
# open and pushed aside by its title: after the first is removed the window must show the new first one; it showed the third.
#   cmake -DAPP=<gridline-app> -DDEMO=<song> -DOUT=<dir> -P k630_notefx_window_app.cmake
cmake_minimum_required(VERSION 3.18)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/gridline" "${OUT}/home")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_PLUGIN_WINDOW_SIZE} "1")
set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}")
set(ENV{HOME} "${OUT}/home")
file(WRITE "${OUT}/gridline/settings.json" "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true, \"ui.layout\": \"studio\"}}\n")
file(READ "${DEMO}" song)
set(three "[{\"type\": \"gl.notesq\", \"params\": []}, {\"type\": \"gl.notesq\", \"params\": []}, {\"type\": \"gl.notesq\", \"params\": []}]")
string(JSON count LENGTH "${song}" channels)
math(EXPR last "${count} - 1")
foreach(i RANGE ${last})
  string(JSON id GET "${song}" channels ${i} id)
  if(id EQUAL 26)
    string(JSON song SET "${song}" channels ${i} noteFx "${three}")
  endif()
endforeach()
file(WRITE "${OUT}/song.gridline.json" "${song}")
file(WRITE "${OUT}/in.txt" "5 toasts clear
10 macros open 6
24 sdlmove 960 700
26 wheel -40
40 notefxpop settings 1
50 notefxpop list
51 sdlmove 350 73
52 sdldown 0
53 sdlmove 900 73
54 sdlmove 1500 73
55 sdlup 0
60 atpath channelSettings[#channel:26]/noteEffects/effect[#n:1]/block
64 sdldown 0
66 sdlup 0
70 key delete
80 notefxpop list
90 quit discard
")
execute_process(COMMAND "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --no-update-check --fixed-dt 16 --size 1920x1080 --frames 200 --dev-input "${OUT}/in.txt"
                RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE e TIMEOUT 200)
file(WRITE "${OUT}/run.log" "${o}\n---- stderr ----\n${e}")
string(REGEX MATCHALL "notefxpop window 26 [0-9]+ gl.notesq" seen "${o}")
if(NOT rc EQUAL 0 OR NOT seen STREQUAL "notefxpop window 26 1 gl.notesq;notefxpop window 26 0 gl.notesq")
  message(FATAL_ERROR "FAIL: the second effect's window (rc ${rc}): ${seen}, see ${OUT}")
endif()
message(STATUS "ok - the window stays with its effect")
