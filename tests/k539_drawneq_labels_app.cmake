# Gridline - K-539: Draw EQ's scale labels in the real app (hidden, isolated config and HOME, SDL's dummy audio).
# A stroke along the top of the plot at its low end raises the curve past +12 dB there: the curve, its fill and its
# points were drawn after the "+12" / "+6" labels and covered them. The check compares the labels' glyph pixels
# with the flat curve's picture: they must not change. And (user 12-16) the first and last points show whole: the
# points' span sits at least a point's radius inside the well (the 20 Hz point sat on its left edge, cut in half).
#   cmake -DAPP=<gridline-app> -DPY=<python3> -DSRC=<tests dir> -DOUT=<dir> -P k539_drawneq_labels_app.cmake
cmake_minimum_required(VERSION 3.18)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/cfg/gridline" "${OUT}/cfg/home")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/cfg")
set(ENV{HOME} "${OUT}/cfg/home")
file(WRITE "${OUT}/cfg/gridline/settings.json"
     "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true, \"ui.layout\": \"studio\", \"keys.profile\": \"studio\", \"ui.menuStyle\": \"studio\"}}\n")
set(G "fxEditor[#mixer:3/slot:10]/curveGraph")
file(WRITE "${OUT}/keys.txt" "24 paths
26 move 10 10
27 pts ce.graph
28 shot \"${OUT}/flat.ppm\"
30 atpath ${G} -272 -146
32 down 0
34 atpath ${G} -240 -146
36 atpath ${G} -200 -146
38 atpath ${G} -170 -146
40 up 0
42 move 10 10
50 shot \"${OUT}/raised.ppm\"
56 quit discard
")
execute_process(COMMAND "${APP}" --hidden --no-ui-sounds --no-update-check --size 1440x900 --plugin gl.drawneq --frames 80
                        --dev-input "${OUT}/keys.txt"
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 300)
file(WRITE "${OUT}/app.log" "${out}\n${err}")
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "gridline-app failed (${rc}): ${err}\n${out}")
endif()
if(NOT out MATCHES "path fxEditor\\[#mixer:3/slot:10\\]/curveGraph at ([0-9]+),([0-9]+) ([0-9]+)x([0-9]+)")
  message(FATAL_ERROR "the Draw EQ graph's path was not listed:\n${out}")
endif()
set(gx ${CMAKE_MATCH_1})
set(gy ${CMAKE_MATCH_2})
set(gw ${CMAKE_MATCH_3})
set(gh ${CMAKE_MATCH_4})
if(NOT EXISTS "${OUT}/flat.ppm" OR NOT EXISTS "${OUT}/raised.ppm")
  message(FATAL_ERROR "the pictures were not saved")
endif()
execute_process(COMMAND "${PY}" "${SRC}/k539_drawneq_labels_check.py" "${OUT}/flat.ppm" "${OUT}/raised.ppm" ${gx} ${gy} ${gw} ${gh}
                RESULT_VARIABLE crc OUTPUT_VARIABLE cout ERROR_VARIABLE cerr)
message(STATUS "${cout}${cerr}")
if(NOT crc EQUAL 0)
  message(FATAL_ERROR "FAIL - Draw EQ: the raised curve covers the scale labels (${cout})")
endif()
message(STATUS "ok - Draw EQ's scale labels stay over the curve")
if(NOT out MATCHES "pts frame 27: ce.graph n 23[^\n]*\n(  pt [^\n]*\n)*  area ([0-9.]+) ([0-9.]+) ([0-9.]+) ([0-9.]+)")
  message(FATAL_ERROR "the Draw EQ points were not listed:\n${out}")
endif()
set(ax0 ${CMAKE_MATCH_2})
set(ay0 ${CMAKE_MATCH_3})
set(ax1 ${CMAKE_MATCH_4})
set(ay1 ${CMAKE_MATCH_5})
math(EXPR wl "${gx} + 4")
math(EXPR wr "${gx} + ${gw} - 4")
math(EXPR wt "${gy} + 4")
math(EXPR wb "${gy} + ${gh} - 4")
if(ax0 LESS wl OR ax1 GREATER wr)
  message(FATAL_ERROR "FAIL - Draw EQ: the end points sit on the well's edge, cut by it (points ${ax0}..${ax1}, well ${gx}..+${gw})")
endif()
message(STATUS "ok - Draw EQ's end points sit inside the well (points ${ax0}..${ax1}, well ${gx}..+${gw})")
if(ay0 LESS wt OR ay1 GREATER wb)
  message(FATAL_ERROR "FAIL - Draw EQ: a point at +-18 dB sits on the well's top or bottom edge (points ${ay0}..${ay1}, well ${gy}..+${gh})")
endif()
message(STATUS "ok - Draw EQ's +-18 dB points sit inside the well (points ${ay0}..${ay1}, well ${gy}..+${gh})")
