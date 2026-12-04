# Gridline - K-112B (checkpoint 52, ahead of the cross-layout audit K-314): the project data only the
# Smooth arrange writes survives the other layouts, and Smooth's hidden spare rows stay a view matter.
#   1. The demo with every Smooth arrange field set (cycle, projectEnd, a track's lane, autoMode and
#      sound, a region's name and playback settings) is saved once from Smooth (the baseline).
#   2. The baseline opened and saved in Studio, Tracker and Clips is byte-identical to it (checkpoint
#      59: Clips keeps its view in the person's settings, not the song; also after Tab swapped it).
#      Every field is still there.
#   3. Each of those saves opened in Smooth again saves as the baseline.
#   4. (R12-05) A new project in Smooth shows one track row; saved, it keeps the song's default tracks,
#      and Studio shows them all as rows.
#   cmake -DAPP=<gridline-app> -DDEMO=<Gridline.gridline.json> -DOUT=<dir> -P k112b_compat_app.cmake
cmake_minimum_required(VERSION 3.19)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")

function(run tag layout song input)
  set(cfg "${OUT}/cfg_${tag}")
  file(MAKE_DIRECTORY "${cfg}/gridline" "${cfg}/home")
  if(layout STREQUAL "logic")
    set(extra ", \"keys.profile\": \"logic\", \"ui.menuStyle\": \"logic\"")
  else()
    set(extra "")
  endif()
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
  check("${file}: every Smooth arrange field is there (${c} ${pe} ${lo} ${am} ${so} ${nm} ${tp})"
        c STREQUAL "ON" AND pe EQUAL 30720 AND lo EQUAL ${owner} AND am EQUAL 3 AND so EQUAL ${owner} AND nm STREQUAL "Hook" AND tp EQUAL -5)
endfunction()

# ---- 1. the demo with every field set, saved once from Smooth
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
run(base logic "${OUT}/s.gridline.json" "20 save \"${OUT}/base.gridline.json\"\n24 quit discard\n")
hasFields("${OUT}/base.gridline.json")
file(READ "${OUT}/base.gridline.json" base)

# ---- 2 and 3. through Studio, Tracker and Clips, then back in Smooth
foreach(L studio tracker live)
  run(${L} ${L} "${OUT}/base.gridline.json" "20 save \"${OUT}/${L}.gridline.json\"\n24 quit discard\n")
  hasFields("${OUT}/${L}.gridline.json")
  run(${L}_back logic "${OUT}/${L}.gridline.json" "20 save \"${OUT}/${L}_back.gridline.json\"\n24 quit discard\n")
  file(READ "${OUT}/${L}.gridline.json" t)
  file(READ "${OUT}/${L}_back.gridline.json" tb)
  check("${L}'s save is byte-identical to Smooth's" t STREQUAL base)
  check("${L}'s save back in Smooth is byte-identical to the baseline" tb STREQUAL base)
  if(L STREQUAL "live")  # checkpoint 59: no "live": {"view": ...} key
    string(FIND "${t}" "\"view\"" vk)
    check("Clips' save has no view key" vk EQUAL -1)
  endif()
endforeach()

# ---- checkpoint 59: Tab swaps Clips' view (to the Arrangement and back to the grid, and once more);
#      the save is still the baseline, byte for byte, and Studio opens it the same.
run(livetab live "${OUT}/base.gridline.json" "16 key tab\n18 key tab\n20 key tab\n24 save \"${OUT}/livetab.gridline.json\"\n28 quit discard\n")
file(READ "${OUT}/livetab.gridline.json" lt)
check("Clips' save after Tab is byte-identical to the baseline" lt STREQUAL base)

# ---- 4. R12-05: a new project in Smooth, then in Studio
run(blank logic "${DEMO}" "6 template -\n16 plrows\n20 save \"${OUT}/new.gridline.json\"\n24 quit discard\n")
string(REGEX MATCHALL "plrow [0-9]+ \"[^\"]*\" [-0-9]+ [-0-9]+ top [-0-9]+ h [1-9][0-9]*" shown "${blank_log}")
list(LENGTH shown nShown)
check("a new project in Smooth shows one track row (${nShown})" nShown EQUAL 1)
file(READ "${OUT}/new.gridline.json" nj)
string(JSON nTracks LENGTH "${nj}" tracks)
check("the new project keeps the song's default tracks (${nTracks})" nTracks GREATER 1)
run(newstudio studio "${OUT}/new.gridline.json" "16 plrows\n20 save \"${OUT}/new_studio.gridline.json\"\n24 quit discard\n")
string(REGEX MATCHALL "plrow [0-9]+ \"[^\"]*\" [-0-9]+ [-0-9]+ top [-0-9]+ h [1-9][0-9]*" shownS "${newstudio_log}")
list(LENGTH shownS nShownS)
check("Studio shows the new project's default rows (${nShownS} of ${nTracks})" nShownS GREATER 1)
file(READ "${OUT}/new_studio.gridline.json" ns)
check("Studio's save of the new project is byte-identical to Smooth's" ns STREQUAL nj)

# ---- 5. R13-08 (checkpoint 53): a click with no movement on a header's volume slider (the two-line
#      header at 1440: on its knob, and a few px above it) or on its pan knob writes nothing: no undo
#      step, the project stays unmodified. A drag still writes.
#      (cp54: the rows stand 8 px higher, Smooth's ruler being one 26 px tier: Drums at y 178, was 186.)
#      (Studio's look for Smooth: the bar 16 px lower and Studio's margins and gaps: Drums at y 166, the
#      header 9 px further right.)
run(click logic "${OUT}/base.gridline.json"
    "16 plrows\n20 move 694 193\n22 down 0\n24 up 0\n28 move 694 187\n30 down 0\n32 up 0\n36 move 751 193\n38 down 0\n40 up 0\n44 docstate\n46 quit discard\n")
string(REGEX MATCH "plrow 0 \"Drums\" [0-9]+ [0-9]+ top 166 h" drumsRow "${click_log}")
check("the Drums header is where the clicks aim (${drumsRow})" drumsRow MATCHES "Drums")
check("a plain click on a header slider or pan knob leaves the project unmodified" click_log MATCHES "docstate modified 0")
run(drag logic "${OUT}/base.gridline.json" "20 move 694 193\n22 down 0\n24 move 669 193\n26 up 0\n30 docstate\n32 quit discard\n")
check("a drag on the slider still changes the volume" drag_log MATCHES "docstate modified 1")
