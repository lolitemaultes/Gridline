# Gridline - 0.7.8: the audio clip's and sampler's settings in Studio's Audio clip window. Runs the app
# hidden (isolated config, fixed frame time) on a copy of the test song with a sampler channel playing
# an audio clip (Take, clip 70) and a sampler channel no clip plays (Kick), and checks:
#   The tools row (Studio's Audio clip window), at 480 x 400, 1024 x 700 and 1440 x 900, also with the window
#     at its minimum size: nothing outside the row, nothing over anything else (Edit audio... included);
#     narrow, the view's options in the view menu.
#   cmake -DAPP=<gridline-app> -DDEMO=<test_song.gridline.json> -DOUT=<dir> -P k078_nativeclip_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
get_filename_component(src "${DEMO}" DIRECTORY)
configure_file("${src}/../../assets/sounds/classic/startup.wav" "${OUT}/Take.wav" COPYONLY)
configure_file("${src}/../../assets/sounds/classic/startup.wav" "${OUT}/Kick.wav" COPYONLY)
file(READ "${DEMO}" demo)
set(chanJson "{\"color\": 5219296, \"gain\": 0.8, \"id\": 60, \"mixerTrack\": 0, \"muted\": false, \"name\": \"Take\", \"pan\": 0, \"pitch\": 0, \"plugin\": {\"type\": \"gl.sampler\", \"data\": \"${OUT}/Take.wav\", \"params\": []}}, {\"color\": 14251600, \"gain\": 0.8, \"id\": 61, \"mixerTrack\": 0, \"muted\": false, \"name\": \"Kick\", \"pan\": 0, \"pitch\": 0, \"plugin\": {\"type\": \"gl.sampler\", \"data\": \"${OUT}/Kick.wav\", \"params\": []}}, ")
set(clipJson "{\"id\": 70, \"kind\": \"audio\", \"source\": 60, \"track\": 7, \"start\": 0, \"length\": 1536, \"pattern\": 0, \"gain\": 1.0}, ")
string(REPLACE "\"channels\": [" "\"channels\": [${chanJson}" demo "${demo}")
string(REPLACE "\"playlist\": [" "\"playlist\": [${clipJson}" demo "${demo}")
string(REGEX REPLACE "\"nextId\": *[0-9]+" "\"nextId\": 100" demo "${demo}")
file(WRITE "${OUT}/song.gridline.json" "${demo}")

function(run tag layout size frames script)
  set(cfg "${OUT}/cfg_${tag}")
  file(REMOVE_RECURSE "${cfg}")
  file(MAKE_DIRECTORY "${cfg}/gridline" "${cfg}/home")
  file(WRITE "${cfg}/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.clipWindowView\": \"advanced\", \"ui.layoutChosen\": true, \"ui.layoutDev\": true, \"ui.layout\": \"${layout}\", \"keys.profile\": \"${layout}\", \"ui.menuStyle\": \"${layout}\"}}\n")
  set(ENV{GRIDLINE_CONFIG_HOME} "${cfg}")
  set(ENV{HOME} "${cfg}/home")
  set(ENV{SDL_AUDIODRIVER} "dummy")
  set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
  set(ENV{GRIDLINE_HIDE_PLUGINS} "all")
  file(WRITE "${OUT}/${tag}.txt" "${script}")
  execute_process(COMMAND "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size ${size} --frames ${frames}
                          --dev-input "${OUT}/${tag}.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 180)
  file(WRITE "${OUT}/${tag}.log" "${out}\n${err}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${tag}: gridline-app failed (${rc}): ${err}")
  endif()
  set(run_out "${out}" PARENT_SCOPE)
endfunction()

function(check msg)
  if(NOT (${ARGN}))
    message(FATAL_ERROR "FAIL: ${msg}\nOutput:\n${run_out}")
  endif()
  message(STATUS "ok - ${msg}")
endfunction()

# ---- The tools row: nothing over anything else, nothing outside the row, at every size (the smallest
# window too); the Audio clip window at its minimum size puts the view's options in its menu.
foreach(size 480x400 1024x700 1440x900)
  run(tools_studio_${size} studio ${size} 34 "6 clipeditor dbl 70\n14 clipeditor toolrow\n16 clipeditor winsize 720 420\n24 clipeditor toolrow\n28 quit discard\n")
  string(REGEX MATCHALL "clipeditor toolrow [^\n]*" rows "${run_out}")
  list(LENGTH rows n)
  check("Studio ${size}: the window's tools row, twice" n EQUAL 2)
  list(GET rows 0 r0)
  list(GET rows 1 r1)
  check("Studio ${size}: the Audio clip window's tools row fits" "${r0}" MATCHES "items [1-9][0-9]* menu [01] outside 0 overlaps 0$")
  check("Studio ${size}: at its minimum size, the view's options in the menu, nothing over Edit audio..." "${r1}" MATCHES "width 720 items [1-9][0-9]* menu 1 outside 0 overlaps 0$")
endforeach()
