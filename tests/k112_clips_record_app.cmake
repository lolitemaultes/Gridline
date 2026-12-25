# Gridline - K-112c checkpoint 60 (N59-01): the hand override of an automated control in the Studio layout, in
# the real app (hidden, isolated config, fixed frame time). A project whose mixer track 1 has its pan automated
# (a take's automation clip, as an F9 recording writes it: four points) is played back; a move of that pan
# (no recording) overrides it (the control is held), and Studio ends the override when the transport stops.
#   cmake -DAPP=<gridline-app> -DOUT=<dir> -P k112_clips_record_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")

function(runl tag layout input frames)
  set(cfg "${OUT}/cfg_${tag}")
  file(MAKE_DIRECTORY "${cfg}/gridline" "${cfg}/home")
  file(WRITE "${cfg}/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true, \"ui.layout\": \"${layout}\", \"keys.profile\": \"${layout}\", \"ui.menuStyle\": \"${layout}\"}}\n")
  file(WRITE "${cfg}/input.txt" "5 toasts clear\n${input}")
  set(ENV{GRIDLINE_CONFIG_HOME} "${cfg}")
  set(ENV{HOME} "${cfg}/home")
  execute_process(COMMAND "${APP}" --hidden --no-ui-sounds --fixed-dt 16 --size 1440x900 --layout ${layout} --layout-dev
                          --dev-input "${cfg}/input.txt" --frames ${frames}
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 300)
  file(WRITE "${OUT}/${tag}.log" "${out}\n---- stderr ----\n${err}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${tag}: gridline-app failed (${rc})")
  endif()
  set(${tag}_log "${out}" PARENT_SCOPE)
endfunction()

# The "autooverride" report of a frame: count, overridden, held, live, stored, undo, playing.
function(ovr_line log frame out)
  string(REGEX MATCH "autooverride frame ${frame}: count ([0-9]+) overridden ([0-9]) held ([0-9]) live ([-0-9.a-z]+) stored ([-0-9.]+) undo ([0-9]+) playing ([0-9])" m "${log}")
  if(NOT m)
    message(FATAL_ERROR "FAIL: no override report at frame ${frame}\n${log}")
  endif()
  set(${out} "${CMAKE_MATCH_1};${CMAKE_MATCH_2};${CMAKE_MATCH_3};${CMAKE_MATCH_4};${CMAKE_MATCH_5};${CMAKE_MATCH_6};${CMAKE_MATCH_7}" PARENT_SCOPE)
endfunction()

# The project: a new Studio project, with mixer track 1's pan automated by one automation clip (the points a
# take of four pan moves writes: -0.5, -0.2, 0.3, 0.6 as normalised values), on playlist track 3.
runl(fresh studio "20 save \"${OUT}/fresh.gridline\"\n24 quit discard\n" 30)
file(READ "${OUT}/fresh.gridline" song)
string(JSON nmix LENGTH "${song}" mixer)
if(nmix LESS 2)
  message(FATAL_ERROR "FAIL: the new project has no mixer track 1\n${song}")
endif()
string(JSON owner GET "${song}" mixer 1 id)
string(JSON next GET "${song}" nextId)
math(EXPR aid "${next}")
math(EXPR cid "${next} + 1")
math(EXPR next2 "${next} + 2")
string(JSON song SET "${song}" automations
       "[{\"id\": ${aid}, \"index\": 1, \"name\": \"Pan\", \"owner\": ${owner}, \"points\": [[64, 0.25, 0, 0], [105, 0.4, 0, 0], [142, 0.65, 0, 0], [187, 0.8, 0, 0]]}]")
string(JSON np LENGTH "${song}" playlist)
string(JSON song SET "${song}" playlist ${np} "{\"id\": ${cid}, \"kind\": \"automation\", \"length\": 192, \"source\": ${aid}, \"start\": 3360, \"track\": 3}")
string(JSON song SET "${song}" nextId ${next2})
file(WRITE "${OUT}/autoarr.gridline" "${song}")

set(ovfile "${OUT}/autoarr.gridline")
set(ovmove "40 mcp call edit_mixer_track {'mixer': 1, 'pan': 0.9}\n")
runl(ovstudio studio "10 open \"${ovfile}\"\n20 key space\n${ovmove}50 autooverride show pan 1\n60 key space\n66 autooverride show pan 1\n70 quit discard\n" 80)
ovr_line("${ovstudio_log}" 50 g)
ovr_line("${ovstudio_log}" 66 h)
list(GET g 2 g_held)
list(GET h 0 h_count)
if(NOT g_held EQUAL 1 OR NOT h_count EQUAL 0)
  message(FATAL_ERROR "FAIL: Studio: a move overrides during playback (${g}) and the stop ends it (${h})\n${ovstudio_log}")
endif()
message(STATUS "ok - Studio: the override lasts until the transport stops")

