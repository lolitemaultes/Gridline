# Gridline: an installed plugin inside a Junction opens its own interface with the default setting
# (installed plugins' interfaces inside Gridline). It opened nothing there: "inside" showed the pane
# of the Junction's channel, which holds the Junction, never the plugin's interface. A plugin inside a
# Junction opens in a window of its own. The test plugin's interface draws nothing (any system).
# Real app, hidden, isolated config, SDL's dummy audio driver.
#   cmake -DAPP=<gridline-app> -DDEMO=<demo.gridline.json> -DCLAP=<bundle> -DOUT=<dir> -P k510_junction_interface_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/home")
set(ENV{SDL_AUDIODRIVER} "dummy")
unset(ENV{GRIDLINE_PLUGIN_WINDOWS})  # the person's default: inside Gridline
set(ENV{GRIDLINE_TEST_PLAIN_GUI} "1")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}")
set(ENV{HOME} "${OUT}/home")
file(READ "${DEMO}" demo)
file(WRITE "${OUT}/fixture.gridline.json" "${demo}")
set(type "clap:org.gridline.test.synth")
file(WRITE "${OUT}/script.txt" "10 junction scan clap ${CLAP}
14 junction add ${type}
30 junction open last
36 plugwin info
50 junction open last
56 plugwin info
")
execute_process(COMMAND "${APP}" "${OUT}/fixture.gridline.json" --hidden --no-ui-sounds --size 1440x900 --frames 80
                        --dev-input "${OUT}/script.txt" --plugin gl.patcher
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 100)
file(WRITE "${OUT}/out.txt" "${out}\n${err}")
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "gridline-app failed (${rc}): ${err}\n${out}")
endif()
if(NOT out MATCHES "junction scan ok 1")
  message(FATAL_ERROR "FAIL: the test plugin was not registered\n${out}")
endif()
if(NOT out MATCHES "junction added ([0-9]+)" OR CMAKE_MATCH_1 EQUAL 0)
  message(FATAL_ERROR "FAIL: the module was not added\n${out}")
endif()
string(REGEX MATCHALL "junction open last: [01] shown [01] instance [01]" opens "${out}")
list(LENGTH opens n)
if(NOT n EQUAL 2)
  message(FATAL_ERROR "FAIL: ${n} results of opening\n${out}")
endif()
list(GET opens 0 first)
list(GET opens 1 second)
if(NOT first STREQUAL "junction open last: 1 shown 1 instance 1")
  message(FATAL_ERROR "FAIL: its own interface did not open (${first})\n${out}")
endif()
if(NOT out MATCHES "plugwin frame 36: 1 windows")
  message(FATAL_ERROR "FAIL: no window of its own listed\n${out}")
endif()
message(STATUS "ok - the plugin inside the Junction opens its own interface, in a window of its own")
if(NOT second STREQUAL "junction open last: 1 shown 1 instance 1" OR NOT out MATCHES "plugwin frame 56: 1 windows")
  message(FATAL_ERROR "FAIL: opening it again (${second}) made another window or lost it\n${out}")
endif()
message(STATUS "ok - opening it again brings the same window forward")
