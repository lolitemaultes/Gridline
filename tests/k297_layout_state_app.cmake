# Gridline - K-297 (round 9): Studio keeps its window state, in the real app
# (hidden, isolated config folder and HOME, SDL's dummy audio driver, the development layouts):
#   1. plugin windows across a restart (Studio): the instrument and effect windows open
#      at save are written in the project (pluginWindows) and open again when it is opened in a new
#      run; a project saved with none open writes nothing new (an older project reads as before).
#   2. Settings (a dialog) is not reopened by a restart in Studio; Settings' minimum size.
#   cmake -DAPP=<gridline-app> -DDEMO=<song.gridline.json> -DOUT=<dir> -P k297_layout_state_app.cmake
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

# run(<tag> <cfg> <layout> <song> <script> [args...]): config ${OUT}/cfg_<cfg> (kept between runs of one cfg).
function(run tag cfg layout song script)
  set(c "${OUT}/cfg_${cfg}")
  if(NOT EXISTS "${c}/gridline/settings.json")
    file(MAKE_DIRECTORY "${c}/gridline" "${c}/home")
    file(WRITE "${c}/gridline/settings.json"
         "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true, \"ui.layout\": \"${layout}\"}}\n")
  endif()
  set(ENV{GRIDLINE_CONFIG_HOME} "${c}")
  set(ENV{HOME} "${c}/home")
  file(WRITE "${OUT}/${tag}.txt" "${script}")
  execute_process(COMMAND "${APP}" "${song}" --hidden --layout-dev --no-ui-sounds --no-update-check --fixed-dt 16 --size 1440x900
                          --dev-input "${OUT}/${tag}.txt" --screenshot "${OUT}/${tag}.ppm" ${ARGN}
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 240)
  file(WRITE "${OUT}/${tag}.log" "${out}\n---- stderr ----\n${err}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "FAIL: ${tag}: gridline-app failed (${rc}):\n${err}")
  endif()
  set(out "${out}" PARENT_SCOPE)
endfunction()

set(song "${OUT}/song.gridline.json")
configure_file("${DEMO}" "${song}" COPYONLY)

# ---- 1. plugin windows across a restart ----
foreach(lay studio)
  set(p "${OUT}/plug_${lay}.gridline.json")
  configure_file("${DEMO}" "${p}" COPYONLY)
  # The second channel's instrument and the master's first effect (the demo song has a compressor there).
  run(plug_${lay}_1 pw_${lay} ${lay} "${p}" "20 instview\n30 save \"${p}\"\n" --chan 1 --fx 0 0 --frames 40)
  file(READ "${p}" saved)
  if(NOT saved MATCHES "\"pluginWindows\"")
    fail("${lay}: the open plugin windows were not saved in the project")
  endif()
  run(plug_${lay}_2 pw_${lay} ${lay} "${p}" "30 instview\n" --frames 40)
  if(NOT out MATCHES "instview frame 30: open \"[^\"]+\" type [^ ]+ [^\n]* fx 0")
    fail("${lay}: after a restart the instrument and effect windows did not open again:\n${out}")
  endif()
  # Closed and saved: nothing is written, and the next run opens none.
  run(plug_${lay}_3 pw_${lay} ${lay} "${p}" "10 closeplugins\n20 save \"${p}\"\n" --frames 30)
  file(READ "${p}" saved)
  if(saved MATCHES "\"pluginWindows\"")
    fail("${lay}: a project saved with no plugin window open still lists some")
  endif()
  run(plug_${lay}_4 pw_${lay} ${lay} "${p}" "30 instview\n" --frames 40)
  if(NOT out MATCHES "instview frame 30: open \"-\" [^\n]* fx -1")
    fail("${lay}: a project saved with none open opened plugin windows:\n${out}")
  endif()
endforeach()

# ---- 2. dialogs after a restart; Settings' minimum size ----
set(ENV{GRIDLINE_SAVE_LAYOUT} "1")  # these runs keep their layout (their own config folder)
foreach(lay studio)
  run(dlg_${lay}_1 dlg_${lay} ${lay} "${song}" "5 toasts clear\n10 layout open Settings\n20 layout state\n" --frames 30)
  if(NOT out MATCHES "open \\[[^]]*Settings")
    fail("${lay}: Settings did not open")
  endif()
  run(dlg_${lay}_2 dlg_${lay} ${lay} "${song}" "30 layout state\n" --frames 40)
  if(out MATCHES "open \\[[^]]*Settings")
    fail("${lay}: a restart opened Settings again")
  endif()
endforeach()
unset(ENV{GRIDLINE_SAVE_LAYOUT})
foreach(lay studio)
  run(min_${lay} min_${lay} ${lay} "${song}" "10 layout open Settings\n30 windows\n" --frames 40 --settings-size 100x100)
  if(NOT out MATCHES "window \"Settings\" pos [-0-9.,]+ size 660\\.0x360\\.0")
    fail("${lay}: Settings' smallest size is not 660 x 360:\n${out}")
  endif()
endforeach()

if(failures GREATER 0)
  message(FATAL_ERROR "${failures} failure(s)")
endif()
message(STATUS "k297_layout_state: ok")
