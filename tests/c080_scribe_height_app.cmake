# Gridline - 0.7.9 cleanup: Scribe's plugin window opens tall enough to edit notes in, in the real app (hidden,
# isolated config and HOME, SDL's dummy audio driver), in Studio and the Tracker, at 1440 x 900 and 1920 x 1080, at
# interface scale 1 and 2:
#   1. the note area (under the ruler, beside the keys) is at least two octaves tall (14 px a semitone);
#   2. at scale 1 the window takes the height it has room for: its bottom edge is within 40 px of the room's
#      bottom (the work area, the window's frame included; or the display's, when it is smaller) and it does
#      not scroll;
#   3. the window stays on the screen;
#   4. (round 2) the options row never runs under the View button, at every size and scale, and the editor is never
#      fitted below 85 % (the window scrolls instead: at 200 % on 1440 x 900 it was 60 %, its text tiny);
#   5. (round 2) the keys are a piano that reads: at least 48 px wide with the scale marks' gutter beside it, at a
#      row height that draws the piano (6 px a semitone or more).
#   cmake -DAPP=<gridline-app> -DOUT=<dir> -P c080_scribe_height_app.cmake
cmake_minimum_required(VERSION 3.16)
set(ENV{GRIDLINE_DEV_SCRIBE} "1")  # Scribe is public in 0.8.0; kept so these runs still offer it if it is held again (src/core/HeldFeatures.h)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")
unset(ENV{GRIDLINE_PLUGIN_WINDOW_SIZE})  # the real plugin window size
set(failures 0)
set(passes 0)
# check(<msg> <condition...>): the condition as if() takes it
macro(check msg)
  if(${ARGN})
    math(EXPR passes "${passes} + 1")
    message(STATUS "ok - ${msg}")
  else()
    math(EXPR failures "${failures} + 1")
    message(STATUS "FAIL - ${msg}")
  endif()
endmacro()

# Two octaves of 14 px rows.
set(minNote 336)

foreach(layout studio tracker)
  foreach(case "1440x900;1" "1920x1080;1" "1440x900;2" "1920x1080;2")
    list(GET case 0 size)
    list(GET case 1 scale)
    set(tag "${layout}_${size}_${scale}")
    set(cfg "${OUT}/cfg_${tag}")
    file(MAKE_DIRECTORY "${cfg}/gridline" "${cfg}/home")
    file(WRITE "${cfg}/gridline/settings.json"
         "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true, \"ui.layout\": \"${layout}\", \"keys.profile\": \"${layout}\", \"ui.menuStyle\": \"${layout}\"}}\n")
    set(ENV{GRIDLINE_CONFIG_HOME} "${cfg}")
    set(ENV{HOME} "${cfg}/home")
    file(WRITE "${OUT}/${tag}.txt" "5 toasts clear\n40 scribe canvas\n40 edzoom channelsettings\n44 quit discard\n")
    execute_process(COMMAND "${APP}" --hidden --no-ui-sounds --no-update-check --size ${size} --ui-scale ${scale} --plugin gl.scribe --frames 60
                            --dev-input "${OUT}/${tag}.txt"
                    RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE err TIMEOUT 180)
    file(WRITE "${OUT}/${tag}.log" "${o}\n${err}")
    check("${tag}: the app ran (${rc})" rc EQUAL 0)
    # scribe canvas chan:<id> ... rect x0 y0 x1 y1 (design px)
    string(REGEX MATCH "scribe canvas chan:[0-9]+ [^\n]* rect ([-0-9.]+) ([-0-9.]+) ([-0-9.]+) ([-0-9.]+)" _m "${o}")
    if(NOT _m)
      check("${tag}: the note canvas was drawn" FALSE)
      continue()
    endif()
    math(EXPR noteH "${CMAKE_MATCH_4} - ${CMAKE_MATCH_2}")
    string(REGEX REPLACE ".*scribe canvas chan:[0-9]+ [^\n]* row ([0-9.]+) rect.*" "\\1" rowH "${o}")
    # scribe toolbar chan:<id> end E view V folds F keys K gutter G (screen px)
    string(REGEX MATCH "scribe toolbar chan:[0-9]+ end ([-0-9.]+) view ([-0-9.]+) folds ([0-9]+) keys ([0-9]+) gutter ([0-9]+)" _t "${o}")
    if(NOT _t)
      check("${tag}: the options row was reported" FALSE)
    else()
      set(tbEnd "${CMAKE_MATCH_1}")
      set(tbView "${CMAKE_MATCH_2}")
      set(folds "${CMAKE_MATCH_3}")
      set(keysW "${CMAKE_MATCH_4}")
      set(gutter "${CMAKE_MATCH_5}")
      string(REGEX REPLACE "\\..*" "" tbEnd "${tbEnd}")
      string(REGEX REPLACE "\\..*" "" tbView "${tbView}")
      math(EXPR tbGap "${tbView} - ${tbEnd}")
      check("${tag}: the options row ends ${tbGap} px before View (${folds} folded)" tbGap GREATER_EQUAL 4)
      check("${tag}: the keys are ${keysW} px wide with a ${gutter} px gutter" keysW GREATER_EQUAL 48 AND gutter GREATER_EQUAL 6)
      string(REGEX REPLACE "\\..*" "" rowI "${rowH}")
      check("${tag}: a semitone is ${rowH} px (the piano draws from 6)" rowI GREATER_EQUAL 6)
    endif()
    check("${tag}: the note area is ${noteH} px tall (two octaves: ${minNote})" noteH GREATER_EQUAL ${minNote})
    # edzoom channelsettings: ... zoom Z design WxH ... window X,Y WxH ... scroll S area AWxAH ...
    string(REGEX MATCH "edzoom channelsettings: type gl.scribe zoom ([0-9.]+) [^\n]* window ([-0-9.]+),([-0-9.]+) ([0-9.]+)x([0-9.]+) [^\n]* area ([0-9]+)x([0-9]+) overband [01] scrollmax ([0-9.]+),([0-9.]+)" _m "${o}")
    if(NOT _m)
      check("${tag}: the window's size was reported" FALSE)
      continue()
    endif()
    set(zoom "${CMAKE_MATCH_1}")
    set(wy "${CMAKE_MATCH_3}")
    set(wh "${CMAKE_MATCH_5}")
    set(areaH "${CMAKE_MATCH_7}")
    set(scrollY "${CMAKE_MATCH_9}")
    string(REGEX REPLACE ".*edzoom channelsettings: type gl.scribe [^\n]* fitcap ([0-9]+).*" "\\1" fitcap "${o}")  # (CMake keeps nine groups)
    string(REGEX REPLACE "\\..*" "" wy "${wy}")
    string(REGEX REPLACE "\\..*" "" wh "${wh}")
    string(REGEX REPLACE "\\..*" "" scrollY "${scrollY}")
    math(EXPR bottom "${wy} + ${wh}")
    check("${tag}: the window's top is on the screen (${wy})" wy GREATER_EQUAL 0)
    string(REPLACE "." "" zoomPct "${zoom}")
    math(EXPR zoomPct "${zoomPct}")
    check("${tag}: the editor is drawn at ${zoom} (85 % at least: it scrolls instead)" zoomPct GREATER_EQUAL 85)
    if(scale EQUAL 1)
      # the room's height is the cap the window may take (or the display's, when it is smaller than the room
      # asked for): the window fills it (40 px of slack)
      if(fitcap LESS areaH)
        set(areaH ${fitcap})
      endif()
      math(EXPR spare "${areaH} - ${wh}")
      check("${tag}: the window is ${wh} px tall of ${areaH} px of room (zoom ${zoom})" spare LESS 40)
      check("${tag}: the window does not scroll (${scrollY})" scrollY LESS 2)
    endif()
  endforeach()
endforeach()

message(STATUS "${passes} checks passed, ${failures} failed")
if(failures GREATER 0)
  message(FATAL_ERROR "${failures} checks failed (logs in ${OUT})")
endif()
