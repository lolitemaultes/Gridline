# Gridline - K-525 (found on the way): an LFO target's "Show the knob" on an effect's control opens that
# effect's window (it used to open only the mixer: the slot check could never be true). Slot 2 and slot
# 14 of insert 1 (past the old 10).
#   cmake -DAPP=<gridline-app> -DDEMO=<song.gridline.json> -DOUT=<dir> -P k525_lfo_showknob_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/home" "${OUT}/cfg/gridline")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")
set(ENV{HOME} "${OUT}/home")
set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/cfg")
set(ENV{GRIDLINE_CACHE_DIR} "${OUT}/cache")
file(WRITE "${OUT}/cfg/gridline/settings.json" "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true}}\n")
file(READ "${DEMO}" demo)
file(WRITE "${OUT}/fixture.gridline.json" "${demo}")
file(WRITE "${OUT}/in.txt" "5 lfo showknob 1 2 0\n8 lfo showknob 1 14 3\n")
execute_process(COMMAND "${APP}" "${OUT}/fixture.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size 1440x900
                        --frames 12 --dev-input "${OUT}/in.txt"
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 180)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "gridline-app failed (${rc}): ${err}\n${out}")
endif()
function(check msg)
  if(NOT (${ARGN}))
    message(FATAL_ERROR "FAIL: ${msg}\nOutput:\n${out}")
  endif()
  message(STATUS "ok - ${msg}")
endfunction()
check("the showknob command ran twice" out MATCHES "showknob frame 5:.*showknob frame 8:")
check("Show the knob on slot 2 opens the effect in slot 2" out MATCHES "showknob frame 5: fxEditor [1-9][0-9]* 1 ")
check("Show the knob on slot 14 opens the effect in slot 14" out MATCHES "showknob frame 8: fxEditor [1-9][0-9]* 13 ")
