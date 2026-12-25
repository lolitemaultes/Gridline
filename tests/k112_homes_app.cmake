# Gridline - K-112: panels open where the layout homes them.
#   * Tracker: the Info box has no window and shows in the status bar.
#   cmake -DAPP=<gridline-app> -DDEMO=<song> -DOUT=<dir> -P k112_homes_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(failures 0)
macro(fail msg)
  message(SEND_ERROR "FAIL: ${msg}")
  math(EXPR failures "${failures} + 1")
endmacro()

function(run tag layout script)
  set(cfg "${OUT}/cfg_${tag}")
  file(MAKE_DIRECTORY "${cfg}/gridline" "${cfg}/home")
  file(WRITE "${cfg}/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true}}\n")
  file(WRITE "${cfg}/input.txt" "${script}")
  set(ENV{GRIDLINE_CONFIG_HOME} "${cfg}")
  set(ENV{HOME} "${cfg}/home")
  configure_file("${DEMO}" "${OUT}/${tag}.gridline.json" COPYONLY)
  execute_process(COMMAND "${APP}" "${OUT}/${tag}.gridline.json" --hidden --no-ui-sounds --size 1440x900 --fixed-dt 16
                          --dev-input "${cfg}/input.txt" --switch-layout ${layout}@3 --frames 60 --screenshot "${OUT}/${tag}.ppm"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 300)
  file(WRITE "${OUT}/${tag}.log" "${out}\n---- stderr ----\n${err}")
  if(NOT rc EQUAL 0)
    message(SEND_ERROR "FAIL: ${tag}: gridline-app failed (${rc})")
  endif()
  set(log "${out}" PARENT_SCOPE)
endfunction()

function(inbar tag)
  if(NOT log MATCHES "frame [0-9]+ where Info box layout [a-z]+ drawn ([01]) ")
    fail("${tag}: no where line for the Info box")
  elseif(NOT CMAKE_MATCH_1 EQUAL 0)
    fail("${tag}: the Info box opened a window (its home is the status bar)")
  elseif(NOT log MATCHES "whereextra Info box centre [^\n]* inbar 1")
    fail("${tag}: the Info box is not in the status bar")
  else()
    message(STATUS "ok - ${tag}: the Info box shows in the status bar")
  endif()
  set(failures ${failures} PARENT_SCOPE)
endfunction()

run(tracker tracker "10 layout open Info box\n31 layout where Info box\n")
inbar(tracker)

if(failures GREATER 0)
  message(FATAL_ERROR "${failures} failure(s)")
endif()
message(STATUS "ok - the Bar home is met")
