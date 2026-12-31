# Gridline: the mouse after an installed plugin's interface took it.
#   stuck   a press on Gridline whose release goes elsewhere (to a plugin's own view or window) left
#           the button held in Gridline: every move after it dragged what it was pressed on. Gridline
#           lets go once the system holds no button; a button really held stays held.
#   slow    a plugin whose interface takes long to close (a heavy one, here 600 ms): a click made
#           meanwhile waited in the queue and landed afterwards on whatever was under it (closing a
#           plugin added a pattern). It is dropped. With a quick close the same click plays.
# Real app, hidden, isolated config, SDL's dummy audio driver; the in-tree test plugin's interface
# draws nothing (any system).
#   cmake -DAPP=<gridline-app> -DDEMO=<demo.gridline.json> -DCLAP=<bundle> -DOUT=<dir> -P k516_plugin_input_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/home")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_PLUGIN_WINDOWS} "own")
set(ENV{GRIDLINE_TEST_PLAIN_GUI} "1")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}")
set(ENV{HOME} "${OUT}/home")
file(READ "${DEMO}" demo)
file(WRITE "${OUT}/fixture.gridline.json" "${demo}")
set(failures 0)
macro(fail msg)
  message(SEND_ERROR "FAIL: ${msg}")
  math(EXPR failures "${failures} + 1")
endmacro()

function(run tag script)
  file(WRITE "${OUT}/${tag}.txt" "${script}")
  execute_process(COMMAND "${APP}" "${OUT}/fixture.gridline.json" --hidden --no-ui-sounds --no-update-check --size 1440x900 --frames 100
                          --dev-input "${OUT}/${tag}.txt" --plugin gl.patcher
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 100)
  file(WRITE "${OUT}/${tag}.out.txt" "${out}\n---- stderr ----\n${err}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "FAIL ${tag}: gridline-app ended with ${rc}\n${out}\n${err}")
  endif()
  set(out "${out}\n${err}" PARENT_SCOPE)
endfunction()

function(must tag text what)
  if(NOT out MATCHES "${text}")
    fail("${tag}: ${what} (no \"${text}\")")
  else()
    message(STATUS "ok - ${tag}: ${what}")
  endif()
endfunction()

# stuck: the pointer over the status bar (no control there acts on a press)
run(stuck "5 toasts clear
10 sdlmove 720 893
12 sdldown 0
20 mousestate
22 lostup 0
32 mousestate
40 sdldown 0
54 mousestate
55 sdlup 0
60 mousestate
")
must(stuck "mousestate frame 20: held 1 system 1" "the press is held")
must(stuck "mousestate frame 32: held 0 system 0" "its release went elsewhere: Gridline lets go")
must(stuck "mousestate frame 54: held 1 system 1" "a button really held stays held")
must(stuck "mousestate frame 60: held 0 system 0" "and goes at its release")

# slow / quick: a click on Play made while the interface closes
set(open "10 junction scan clap ${CLAP}
14 junction add clap:org.gridline.test.synth
30 junction open last
36 plugwin info
48 sdlat play
52 transport
56 sdldown 0
56 sdlup 0
56 plugwin close
70 transport
76 plugwin info
")
run(quick "${open}")
if(NOT out MATCHES "junction open last: 1 shown 1")
  if(out MATCHES "junction open last: 0")
    message(STATUS "SKIP: no plugin window on this machine\n${out}")
    return()
  endif()
  fail("quick: the interface did not open")
endif()
must(quick "transport frame 52: [^\n]*playing 0" "stopped before the click")
must(quick "plugwin frame 76: 0 windows" "the window closed")
must(quick "transport frame 70: [^\n]*playing 1" "a click while it closes quickly plays")

set(ENV{GRIDLINE_TEST_GUI_CLOSE_MS} "600")
run(slow "${open}")
must(slow "plugwin frame 76: 0 windows" "the window closed")
must(slow "took [0-9]+ ms; clicks made meanwhile are ignored" "the wait is reported")
must(slow "transport frame 70: [^\n]*playing 0" "a click made while it took 600 ms to close is dropped")
unset(ENV{GRIDLINE_TEST_GUI_CLOSE_MS})

if(failures GREATER 0)
  message(FATAL_ERROR "${failures} failure(s)")
endif()
