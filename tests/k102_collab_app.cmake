# Gridline - K-102: collaborators' pointers on the chord lane (hidden window, simulated collaborator,
# in-process network, isolated config and HOME, SDL's dummy audio).
#   1. in Studio, Smooth and Clips' Arrangement: this computer's pointer on the lane (by the real pointer)
#      is described as a chord-lane spot at the lane's tick;
#   2. in Studio: Sam's pointer on a chord-lane spot (bar 2.5) shows; where no lane is shown it fades out.
#   cmake -DAPP=<gridline-app> -DOUT=<dir> -P k102_collab_app.cmake
cmake_minimum_required(VERSION 3.18)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")

set(failures 0)
macro(check cond msg)
  cmake_language(EVAL CODE "if(${cond})\n set(_ok 1)\nelse()\n set(_ok 0)\nendif()")
  if(_ok)
    message(STATUS "ok - ${msg}")
  else()
    math(EXPR failures "${failures} + 1")
    message(STATUS "FAIL - ${msg}")
  endif()
endmacro()

function(run tag layout lane script)
  set(cfg "${OUT}/cfg_${tag}")
  file(REMOVE_RECURSE "${cfg}")
  file(MAKE_DIRECTORY "${cfg}/gridline" "${cfg}/home")
  file(WRITE "${cfg}/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true, \"ui.layout\": \"${layout}\", \"keys.profile\": \"${layout}\", \"ui.menuStyle\": \"${layout}\", \"view.chordLane\": ${lane}}}\n")
  set(ENV{GRIDLINE_CONFIG_HOME} "${cfg}")
  set(ENV{HOME} "${cfg}/home")
  file(WRITE "${OUT}/${tag}.txt" "${script}")
  execute_process(COMMAND "${APP}" --hidden --no-ui-sounds --no-update-check --show collab-cursors --size 1440x900 --frames 200
                          --dev-input "${OUT}/${tag}.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE err TIMEOUT 300)
  file(WRITE "${OUT}/${tag}.log" "${o}\n${err}")
  file(REMOVE_RECURSE "${cfg}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${tag}: gridline-app failed (${rc}): ${err}\n${o}")
  endif()
endfunction()

function(jget out file)
  if(NOT EXISTS "${file}")
    set(${out} "" PARENT_SCOPE)
    return()
  endif()
  file(READ "${file}" j)
  string(JSON v ERROR_VARIABLE e GET "${j}" ${ARGN})
  if(e)
    set(v "")
  endif()
  set(${out} "${v}" PARENT_SCOPE)
endfunction()

# ---- 1. this computer's pointer on the lane, every layout with a lane ----
foreach(layout studio logic live)
  set(pre "")
  if(layout STREQUAL "live")
    set(pre "8 key tab\n")
  endif()
  run(me_${layout} ${layout} true "4 typing off
6 toasts clear
${pre}10 harmonytype \"Am F C G\"
20 atlane 960
30 collab cursors \"${OUT}/me_${layout}.json\"
")
  jget(kind "${OUT}/me_${layout}.json" me kind)
  jget(cx "${OUT}/me_${layout}.json" me cx)
  if(cx STREQUAL "")
    set(cx -1)
  endif()
  string(REGEX REPLACE "\\..*" "" cxi "${cx}")
  check("\"${kind}\" STREQUAL \"chord-lane\" AND ${cxi} GREATER 900 AND ${cxi} LESS 1020"
        "${layout}: the pointer on the chord lane is shared as a chord-lane spot at its tick (${kind}, ${cx})")
endforeach()

# ---- 2. Sam's pointer on the lane: shown; with no lane here (no chords, the lane off) it fades out ----
# (Sam's pointer first lands on a playlist spot, proving the session is up, so "hidden" is never just offline.)
foreach(lane true false)
  if(lane)
    set(chords "8 harmonytype \"Am F C G\"\n")
    set(want shown)
  else()
    set(chords "")
    set(want hidden)
  endif()
  run(sam_${lane} studio ${lane} "4 typing off
6 toasts clear
${chords}10 collab demo-cursor Playlist playlist 1 0 2.5bar 0.5
12 waitfor collab-cursor:playlist:shown 30
14 collab demo-cursor Playlist chord-lane 0 0 2.5bar 0.5
16 waitfor collab-cursor:chord-lane:${want} 30
18 waitfor never 0.3
20 collab cursors \"${OUT}/sam_${lane}.json\"
")
  jget(kind "${OUT}/sam_${lane}.json" peers 0 kind)
  jget(state "${OUT}/sam_${lane}.json" peers 0 state)
  jget(why "${OUT}/sam_${lane}.json" peers 0 why)
  if(lane)
    check("\"${kind}\" STREQUAL \"chord-lane\" AND \"${state}\" STREQUAL \"shown\"" "Sam's pointer on the chord lane shows here (${kind} ${state})")
  else()
    check("\"${kind}\" STREQUAL \"chord-lane\" AND \"${state}\" STREQUAL \"hidden\" AND NOT \"${why}\" STREQUAL \"offline\""
          "Sam's pointer on the chord lane fades out where no lane is shown (${kind} ${state}: ${why})")
  endif()
endforeach()

if(failures GREATER 0)
  message(FATAL_ERROR "${failures} check(s) failed")
endif()
