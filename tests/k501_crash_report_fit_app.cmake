# Gridline: the crash report from the last session stays whole inside the main window and answers its keys.
# A pending report is a modal: when its buttons end up outside the window (the window made smaller after the
# report appeared, as a tiling window manager does, or a small screen), nothing in the window can be clicked.
#   fit      the window shrinks from 1600x1000 to 960x600 after the report appears: the report is re-placed
#            inside the window, whole (its buttons too)
#   small    the window starts at its smallest (960x600): the report fits
#   escape   Escape closes the report (marked seen, as its Close button does)
#   enter    Enter takes its only button (Close)
# Hidden runs, config and HOME in the test's folder, a written report (no crash needed).
#   cmake -DAPP=<gridline-app> -DOUT=<dir> -P k501_crash_report_fit_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{TZ} "UTC")  # (the incident time is shown in local time)
set(failures 0)

macro(fail what)
  message(SEND_ERROR "FAIL: ${what}")
  math(EXPR failures "${failures} + 1")
endmacro()

set(REPORT "GRIDLINE CRASH CODE 1
id: GL-5011AB0C
kind: crash
cause: SIGSEGV (11) code 1 address 0x8
thread: ui
time: 2026-12-08T07:00:00Z
uptime: 12 s
version: 0.8.0
build: test
arch: x86_64
os: test
gpu: test
unsaved work: no
stack:
  0 gridline-app +0x1000
recent actions:
  open project
END GRIDLINE CRASH CODE
")

# run(<tag> <size> <script> [more app options])
function(run tag size script)
  set(cfg "${OUT}/cfg_${tag}")
  file(MAKE_DIRECTORY "${cfg}/gridline/crash-reports")
  file(WRITE "${cfg}/gridline/crash-reports/crash-20261208-070000-1.txt" "${REPORT}")
  file(WRITE "${OUT}/${tag}.txt" "${script}")
  set(ENV{GRIDLINE_CONFIG_HOME} "${cfg}")
  set(ENV{HOME} "${cfg}")
  execute_process(COMMAND "${APP}" --hidden --no-ui-sounds --no-update-check --fixed-dt 16 --size ${size} ${ARGN} --dev-input "${OUT}/${tag}.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 180)
  file(WRITE "${OUT}/${tag}.log" "rc ${rc}\n${out}\n---\n${err}")
  if(NOT rc EQUAL 0)
    fail("${tag}: gridline-app ended with ${rc}")
  endif()
  if(NOT err MATCHES "crash report shown: crash GL-5011AB0C")
    fail("${tag}: the pending report was not shown")
  endif()
  set(OUT_${tag} "${out}" PARENT_SCOPE)
  set(err_${tag} "${err}" PARENT_SCOPE)
endfunction()

# The report's place in a "windows" dump of frame <frame>: "x y w h" of the report and "W H" of the window.
function(report_rect out frame rectVar viewVar)
  string(REGEX MATCH "windows frame ${frame}: main [0-9]+x[0-9]+ viewport ([0-9]+)x([0-9]+)\n([^w][^\n]*\n)*" dump "${out}")
  set(vw "${CMAKE_MATCH_1}")
  set(vh "${CMAKE_MATCH_2}")
  set(${viewVar} "${vw} ${vh}" PARENT_SCOPE)
  if(dump MATCHES "window \"##crashreport\" pos (-?[0-9]+)\\.[0-9],(-?[0-9]+)\\.[0-9] size ([0-9]+)\\.[0-9]x([0-9]+)\\.[0-9]")
    set(${rectVar} "${CMAKE_MATCH_1} ${CMAKE_MATCH_2} ${CMAKE_MATCH_3} ${CMAKE_MATCH_4}" PARENT_SCOPE)
  else()
    set(${rectVar} "" PARENT_SCOPE)
  endif()
endfunction()

function(expect_inside tag frame)
  report_rect("${OUT_${tag}}" ${frame} rect view)
  if(rect STREQUAL "")
    fail("${tag}: the report is not drawn on frame ${frame}")
    return()
  endif()
  separate_arguments(r UNIX_COMMAND "${rect}")
  separate_arguments(v UNIX_COMMAND "${view}")
  list(GET r 0 x)
  list(GET r 1 y)
  list(GET r 2 w)
  list(GET r 3 h)
  list(GET v 0 vw)
  list(GET v 1 vh)
  math(EXPR right "${x} + ${w}")
  math(EXPR bottom "${y} + ${h}")
  if(x LESS 0 OR y LESS 0 OR right GREATER vw OR bottom GREATER vh)
    fail("${tag}: the report (${x},${y} ${w}x${h}) is whole inside the ${vw}x${vh} window on frame ${frame}")
  else()
    message(STATUS "ok - ${tag}: the report (${x},${y} ${w}x${h}) is whole inside the ${vw}x${vh} window on frame ${frame}")
  endif()
endfunction()

function(expect_closed tag frame what)
  report_rect("${OUT_${tag}}" ${frame} rect view)
  file(GLOB seen "${OUT}/cfg_${tag}/gridline/crash-reports/*.seen")
  if(NOT rect STREQUAL "" OR NOT seen)
    fail("${tag}: ${what} closes the report and marks it seen (drawn: '${rect}', seen: '${seen}')")
  else()
    message(STATUS "ok - ${tag}: ${what} closes the report and marks it seen")
  endif()
endfunction()

run(fit 1600x1000 "20 windows 1\n30 sdlwin size 960 600\n45 windows 1\n50 shot \"${OUT}/fit.ppm\"\n60 quit discard\n")
expect_inside(fit 21)
expect_inside(fit 46)

# The id is shown with when the incident happened (the report's time line), so separate incidents of one bug
# (one id) are told apart.
if(err_fit MATCHES "crash report shown: crash GL-5011AB0C · 12-08 07:00")
  message(STATUS "ok - fit: the id is shown with its incident time (GL-5011AB0C · 12-08 07:00)")
else()
  fail("fit: the id is shown with its incident time (GL-5011AB0C · 12-08 07:00)")
endif()

run(small 960x600 "30 windows 1\n35 shot \"${OUT}/small.ppm\"\n45 quit discard\n")
expect_inside(small 31)

run(escape 1280x800 "20 windows 1\n25 key escape\n35 windows 1\n45 quit discard\n")
expect_inside(escape 21)
expect_closed(escape 36 "Escape")

run(enter 1280x800 "20 windows 1\n25 key enter\n35 windows 1\n45 quit discard\n")
expect_closed(enter 36 "Enter")

if(failures GREATER 0)
  message(FATAL_ERROR "${failures} failure(s)")
endif()
