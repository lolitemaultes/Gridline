# Gridline: View > Workspaces > Rename workspace... names the active workspace in a small box (a person
# found only the strip's double-click). It works with one workspace too, while the strip is hidden.
#   one     a single workspace: renamed through the box
#   two     the second of two: renamed; Escape leaves the first as it was
# Hidden runs, config and HOME in the test's folder.
#   cmake -DAPP=<gridline-app> -DDEMO=<song.gridline.json> -DOUT=<dir> -P k517_workspace_rename_app.cmake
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
configure_file("${DEMO}" "${OUT}/song.gridline.json" COPYONLY)

function(run tag script)
  set(c "${OUT}/cfg_${tag}")
  file(MAKE_DIRECTORY "${c}/gridline" "${c}/home")
  file(WRITE "${c}/gridline/settings.json" "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layout\": \"studio\"}}\n")
  set(ENV{GRIDLINE_CONFIG_HOME} "${c}")
  set(ENV{HOME} "${c}/home")
  file(WRITE "${OUT}/${tag}.txt" "${script}")
  execute_process(COMMAND "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --no-update-check --fixed-dt 16 --size 1440x900
                          --dev-input "${OUT}/${tag}.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 240)
  file(WRITE "${OUT}/${tag}.log" "rc ${rc}\n${out}\n---- stderr ----\n${err}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "FAIL: ${tag}: gridline-app ended with ${rc}")
  endif()
  set(out "${out}" PARENT_SCOPE)
endfunction()

function(must tag text what)
  if(NOT out MATCHES "${text}")
    fail("${tag}: ${what} (no \"${text}\")")
  else()
    message(STATUS "ok - ${tag}: ${what}")
  endif()
endfunction()

run(one "5 toasts clear\n10 workspace dump\n20 workspace renamebox\n24 text Beat sketch\n26 key kpenter\n30 workspace dump\n40 quit discard\n")
must(one "WORKSPACES studio active 0: \\[Beat sketch\\]" "the only workspace is renamed through the box")

run(two "5 toasts clear\n10 workspace add Second\n20 workspace renamebox\n24 text Mixing room\n26 key kpenter\n30 workspace select 0\n40 workspace renamebox\n44 text Lost name\n46 key escape\n50 workspace dump\n60 quit discard\n")
must(two "WORKSPACES studio active 0: \\[[^]]*\\] \\[Mixing room\\]" "the active (second) workspace is renamed")
if(out MATCHES "Lost name")
  fail("two: Escape keeps the name")
else()
  message(STATUS "ok - two: Escape keeps the name")
endif()

if(failures GREATER 0)
  message(FATAL_ERROR "${failures} failure(s)")
endif()
