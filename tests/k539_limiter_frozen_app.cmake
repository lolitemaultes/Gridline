# Gridline - K-539: the Limiter's display, frozen with a click, in the real app (hidden, isolated config and HOME,
# SDL's dummy audio). The level markers are on (the default) and the ceiling sits at its 0 dB default: the
# FROZEN tag was drawn over the CEILING label (and that label ran into the display's top edge). The check reads
# the picture: the tag's white text and the label's green text must not share any space.
#   cmake -DAPP=<gridline-app> -DPY=<python3> -DSRC=<tests dir> -DOUT=<dir> -P k539_limiter_frozen_app.cmake
cmake_minimum_required(VERSION 3.18)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/cfg/gridline" "${OUT}/cfg/home")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/cfg")
set(ENV{HOME} "${OUT}/cfg/home")
file(WRITE "${OUT}/cfg/gridline/settings.json"
     "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true, \"ui.layout\": \"studio\", \"keys.profile\": \"studio\", \"ui.menuStyle\": \"studio\"}}\n")
file(WRITE "${OUT}/keys.txt" "30 paths
32 atpath fxEditor[#mixer:3/slot:10]/display
33 down 0
34 up 0
40 move 10 10
50 shot \"${OUT}/frozen.ppm\"
56 quit discard
")
execute_process(COMMAND "${APP}" --hidden --no-ui-sounds --no-update-check --size 1440x900 --plugin gl.limiter --frames 80
                        --dev-input "${OUT}/keys.txt"
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 300)
file(WRITE "${OUT}/app.log" "${out}\n${err}")
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "gridline-app failed (${rc}): ${err}\n${out}")
endif()
if(NOT out MATCHES "path fxEditor\\[#mixer:3/slot:10\\]/display at ([0-9]+),([0-9]+) ([0-9]+)x([0-9]+)")
  message(FATAL_ERROR "the Limiter display's path was not listed:\n${out}")
endif()
set(dx ${CMAKE_MATCH_1})
set(dy ${CMAKE_MATCH_2})
set(dw ${CMAKE_MATCH_3})
set(dh ${CMAKE_MATCH_4})
if(NOT EXISTS "${OUT}/frozen.ppm")
  message(FATAL_ERROR "no picture was saved")
endif()
execute_process(COMMAND "${PY}" "${SRC}/k539_limiter_frozen_check.py" "${OUT}/frozen.ppm" ${dx} ${dy} ${dw} ${dh}
                RESULT_VARIABLE crc OUTPUT_VARIABLE cout ERROR_VARIABLE cerr)
message(STATUS "${cout}${cerr}")
if(NOT crc EQUAL 0)
  message(FATAL_ERROR "FAIL - the frozen Limiter display: the FROZEN tag and the CEILING label overlap (${cout})")
endif()
message(STATUS "ok - the FROZEN tag and the CEILING label are apart")
