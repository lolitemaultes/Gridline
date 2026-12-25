# Gridline: K-475 A1, reduced motion everywhere (hidden, isolated configs, 1440x900, a fixed 16 ms
# frame time). `--show motion-check` draws one of each shared decorative motion (a pulsing status
# dot, a spinner, moving loading stripes). Two frames 96 ms apart, compared over the check window:
#   1. animations on: the frames differ (the check window really moves);
#   2. Interface animations off: the frames are identical;
#   3. animations on but the system asks for reduced motion: identical.
#   cmake -DAPP=<gridline-app> -DDEMO=<song.gridline.json> -DOUT=<dir> -P k475_motion_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")
file(READ "${DEMO}" demo)  # a copy: the fixture is never opened (or saved over) in place
file(WRITE "${OUT}/fixture.gridline.json" "${demo}")

# shot(<tag> <frames> <reduced 0|1> <settings values json>)
function(shot tag frames reduced values)
  file(REMOVE_RECURSE "${OUT}/cfg_${tag}")
  file(MAKE_DIRECTORY "${OUT}/cfg_${tag}/gridline")
  file(WRITE "${OUT}/cfg_${tag}/gridline/settings.json" "{\"format\": \"gridline-settings\", \"values\": {${values}}}\n")
  set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/cfg_${tag}")
  set(ENV{HOME} "${OUT}/cfg_${tag}")
  set(ENV{GRIDLINE_REDUCED_MOTION} "${reduced}")
  execute_process(COMMAND "${APP}" "${OUT}/fixture.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size 1440x900
                          --show motion-check --frames ${frames} --screenshot "${OUT}/${tag}.ppm"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 120)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${tag}: gridline-app failed (${rc}): ${err}\n${out}")
  endif()
  if(NOT EXISTS "${OUT}/${tag}.ppm")
    message(FATAL_ERROR "${tag}: no screenshot")
  endif()
endfunction()

# The check window's pixels only (40,120 .. 360,260 in a 1440x900 frame): the rest of the frame
# holds information that keeps moving on purpose (a mixer strip's level settling after load).
function(region var tag)
  file(SIZE "${OUT}/${tag}.ppm" size)
  math(EXPR header "${size} - 1440 * 900 * 3")
  set(acc "")
  foreach(y RANGE 120 259)
    math(EXPR off "${header} + (${y} * 1440 + 40) * 3")
    file(READ "${OUT}/${tag}.ppm" row OFFSET ${off} LIMIT 960 HEX)
    string(APPEND acc "${row}")
  endforeach()
  string(SHA256 h "${acc}")
  set(${var} "${h}" PARENT_SCOPE)
endfunction()
function(same a b msg)
  region(ha ${a})
  region(hb ${b})
  if(NOT ha STREQUAL hb)
    message(FATAL_ERROR "FAIL: ${msg} (${a} and ${b} differ)")
  endif()
  message(STATUS "ok - ${msg}")
endfunction()
function(differ a b msg)
  region(ha ${a})
  region(hb ${b})
  if(ha STREQUAL hb)
    message(FATAL_ERROR "FAIL: ${msg} (${a} and ${b} are identical)")
  endif()
  message(STATUS "ok - ${msg}")
endfunction()

shot(on_a 30 0 "\"ui.animations\": true")
shot(on_b 36 0 "\"ui.animations\": true")
differ(on_a on_b "animations on: the motion check moves between frames")
shot(off_a 30 0 "\"ui.animations\": false")
shot(off_b 36 0 "\"ui.animations\": false")
same(off_a off_b "Interface animations off: two frames 96 ms apart are identical")
shot(sys_a 30 1 "\"ui.animations\": true")
shot(sys_b 36 1 "\"ui.animations\": true")
same(sys_a sys_b "system reduced motion: two frames 96 ms apart are identical")
