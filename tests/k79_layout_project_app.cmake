# Gridline: K-79, the window layout is the person's own setting and never part of the project.
# Opens the same project (a copy of the fixture) in Studio and saves it at exit, once at rest and once
# playing, and checks that the opened project file itself is never changed and that no saved project
# mentions the layout.
#   cmake -DAPP=<gridline-app> -DDEMO=<test_song.gridline.json> -DOUT=<dir> -P k79_layout_project_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")

set(failures 0)
# run(<tag> <ui.layout value> <extra args>...): opens a fresh copy of the project, saves it at exit.
function(run tag layout)
  set(cfg "${OUT}/cfg_${tag}")
  file(MAKE_DIRECTORY "${cfg}/gridline" "${cfg}/home")
  file(WRITE "${cfg}/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layout\": \"${layout}\", \"ui.layoutChosen\": true}}\n")
  set(ENV{GRIDLINE_CONFIG_HOME} "${cfg}")
  set(ENV{HOME} "${cfg}/home")
  configure_file("${DEMO}" "${OUT}/${tag}.open.gridline.json" COPYONLY)
  file(SHA256 "${OUT}/${tag}.open.gridline.json" before)
  execute_process(COMMAND "${APP}" "${OUT}/${tag}.open.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size 1440x900
                          ${ARGN} --screenshot "${OUT}/${tag}.ppm" --save-at-exit "${OUT}/${tag}.saved.gridline.json"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 120)
  file(WRITE "${OUT}/${tag}.log" "${out}\n${err}")
  if(NOT rc EQUAL 0)
    message(SEND_ERROR "FAIL: ${tag}: gridline-app failed (${rc}): ${err}")
    math(EXPR f "${failures} + 1")
    set(failures ${f} PARENT_SCOPE)
    return()
  endif()
  file(SHA256 "${OUT}/${tag}.open.gridline.json" after)
  if(NOT before STREQUAL after)
    message(SEND_ERROR "FAIL: ${tag}: the opened project file was changed")
    math(EXPR f "${failures} + 1")
    set(failures ${f} PARENT_SCOPE)
  endif()
  if(NOT EXISTS "${OUT}/${tag}.saved.gridline.json")
    message(SEND_ERROR "FAIL: ${tag}: no project saved at exit")
    math(EXPR f "${failures} + 1")
    set(failures ${f} PARENT_SCOPE)
    return()
  endif()
  file(READ "${OUT}/${tag}.saved.gridline.json" text)
  if(text MATCHES "ui\\.layout|layoutChosen|theme\\.palette|keys\\.profile")
    message(SEND_ERROR "FAIL: ${tag}: the saved project mentions the window layout")
    math(EXPR f "${failures} + 1")
    set(failures ${f} PARENT_SCOPE)
  endif()
endfunction()

run(studio studio --frames 40)

# During playback.
run(play studio --play --frames 120)

if(failures GREATER 0)
  message(FATAL_ERROR "k79_layout_project_app: ${failures} failure(s)")
endif()
message(STATUS "k79_layout_project_app: OK (opened files unchanged, no layout in the saved projects)")
