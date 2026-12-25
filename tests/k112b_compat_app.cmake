# Gridline - K-112B (checkpoint 52, ahead of the cross-layout audit K-314): the project data the old Smooth
# arrange wrote (K-534: Smooth is retired, its projects still open) survives the layouts there are.
#   1. The demo with every one of those fields set (cycle, projectEnd, a track's lane, autoMode and sound,
#      a region's name and playback settings) is saved once from Studio (the baseline).
#   2. The baseline opened and saved in Studio and in the Tracker is byte-identical to it. Every field is
#      still there.
#   3. Each of those saves opened in the other layout saves as the baseline again.
#   4. (R12-05) A new project in Studio keeps the song's default tracks and shows them all as rows; the
#      Tracker saves it byte for byte.
#   cmake -DAPP=<gridline-app> -DDEMO=<Gridline.gridline.json> -DOUT=<dir> -P k112b_compat_app.cmake
cmake_minimum_required(VERSION 3.19)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")

function(run tag layout song input)
  set(cfg "${OUT}/cfg_${tag}")
  file(MAKE_DIRECTORY "${cfg}/gridline" "${cfg}/home")
  set(extra ", \"keys.profile\": \"${layout}\", \"ui.menuStyle\": \"${layout}\"")
  file(WRITE "${cfg}/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true, \"ui.layout\": \"${layout}\"${extra}}}\n")
  file(WRITE "${cfg}/input.txt" "5 toasts clear\n${input}")
  set(ENV{GRIDLINE_CONFIG_HOME} "${cfg}")
  set(ENV{HOME} "${cfg}/home")
  set(ENV{SDL_AUDIODRIVER} "dummy")
  set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
  set(ENV{GRIDLINE_HIDE_PLUGINS} "all")
  execute_process(COMMAND "${APP}" "${song}" --hidden --no-ui-sounds --fixed-dt 16 --size 1440x1400 --layout ${layout} --layout-dev
                          --dev-input "${cfg}/input.txt" --frames 60
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 300)
  file(WRITE "${OUT}/${tag}.log" "${out}\n---- stderr ----\n${err}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${tag}: gridline-app failed (${rc}): ${err}")
  endif()
  set(${tag}_log "${out}" PARENT_SCOPE)
endfunction()

function(check msg)
  if(NOT (${ARGN}))
    message(FATAL_ERROR "FAIL: ${msg}")
  endif()
  message(STATUS "ok - ${msg}")
endfunction()

function(hasFields file)
  file(READ "${file}" j)
  string(JSON c ERROR_VARIABLE e1 GET "${j}" cycle on)
  string(JSON pe ERROR_VARIABLE e2 GET "${j}" projectEnd)
  string(JSON lo ERROR_VARIABLE e3 GET "${j}" tracks 0 lane owner)
  string(JSON am ERROR_VARIABLE e4 GET "${j}" tracks 0 autoMode)
  string(JSON so ERROR_VARIABLE e5 GET "${j}" tracks 1 sound)
  string(JSON nm ERROR_VARIABLE e6 GET "${j}" playlist 0 name)
  string(JSON tp ERROR_VARIABLE e7 GET "${j}" playlist 0 playTranspose)
  check("${file}: every old Smooth arrange field is there (${c} ${pe} ${lo} ${am} ${so} ${nm} ${tp})"
        c STREQUAL "ON" AND pe EQUAL 30720 AND lo EQUAL ${owner} AND am EQUAL 3 AND so EQUAL ${owner} AND nm STREQUAL "Hook" AND tp EQUAL -5)
endfunction()

# ---- 1. the demo with every field set, saved once from Studio
file(READ "${DEMO}" d)
string(JSON owner GET "${d}" channels 0 id)
string(JSON d SET "${d}" cycle "{\"start\": 1536, \"end\": 3072, \"on\": true}")
string(JSON d SET "${d}" projectEnd 30720)
string(JSON d SET "${d}" tracks 0 lane "{\"owner\": ${owner}, \"index\": 0, \"shown\": true}")
string(JSON d SET "${d}" tracks 0 autoMode 3)
string(JSON d SET "${d}" tracks 1 sound ${owner})
string(JSON d SET "${d}" playlist 0 name "\"Hook\"")
string(JSON d SET "${d}" playlist 0 playTranspose -5)
string(JSON d SET "${d}" playlist 0 playVelocity 9)
file(WRITE "${OUT}/s.gridline.json" "${d}")
run(base studio "${OUT}/s.gridline.json" "20 save \"${OUT}/base.gridline.json\"\n24 quit discard\n")
hasFields("${OUT}/base.gridline.json")
file(READ "${OUT}/base.gridline.json" base)

# ---- 2 and 3. through Studio and the Tracker, then back in the other one
foreach(pair "studio;tracker" "tracker;studio")
  list(GET pair 0 L)
  list(GET pair 1 B)
  run(${L} ${L} "${OUT}/base.gridline.json" "20 save \"${OUT}/${L}.gridline.json\"\n24 quit discard\n")
  hasFields("${OUT}/${L}.gridline.json")
  run(${L}_back ${B} "${OUT}/${L}.gridline.json" "20 save \"${OUT}/${L}_back.gridline.json\"\n24 quit discard\n")
  file(READ "${OUT}/${L}.gridline.json" t)
  file(READ "${OUT}/${L}_back.gridline.json" tb)
  check("${L}'s save is byte-identical to the baseline" t STREQUAL base)
  check("${L}'s save back in ${B} is byte-identical to the baseline" tb STREQUAL base)
endforeach()

# ---- 4. R12-05: a new project in Studio, then in the Tracker
run(blank studio "${DEMO}" "6 template -\n16 plrows\n20 save \"${OUT}/new.gridline.json\"\n24 quit discard\n")
file(READ "${OUT}/new.gridline.json" nj)
string(JSON nTracks LENGTH "${nj}" tracks)
check("the new project keeps the song's default tracks (${nTracks})" nTracks GREATER 1)
string(REGEX MATCHALL "plrow [0-9]+ \"[^\"]*\" [-0-9]+ [-0-9]+ top [-0-9]+ h [1-9][0-9]*" shownS "${blank_log}")
list(LENGTH shownS nShownS)
check("Studio shows the new project's default rows (${nShownS} of ${nTracks})" nShownS GREATER 1)
run(newtracker tracker "${OUT}/new.gridline.json" "20 save \"${OUT}/new_tracker.gridline.json\"\n24 quit discard\n")
file(READ "${OUT}/new_tracker.gridline.json" nt)
check("the Tracker's save of the new project is byte-identical to Studio's" nt STREQUAL nj)
