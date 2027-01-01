# Gridline - K-321m (0.8.0): a song's timeline in the Track Receipt window, in the real app (the projects from
# gridline_track_receipt_fixture: a licensed stem in audio clips, the other inside a third-party plugin with
# parts typed for it):
#   1. the original's waveform under the timeline is drawn, and reads at 3:1 on the well in Dark and Light
#      (WCAG's rule for graphics);
#   2. a part's tooltip covers neither the part nor its row in the list under the timeline;
#   3. going to a part (the click's handler, called directly) selects its clip and zooms the Playlist to it;
#      for a part played by a channel, selects the channel and a pattern that plays it, and brings the
#      Channel rack forward;
#   4. the rows name the plugin as the computer's scan names it ("Sample Box"), not by its id.
#   cmake -DAPP=<gridline-app> -DFIXTURE=<gridline_track_receipt_fixture> -DOUT=<dir> -P k321_receipt_timeline_app.cmake
cmake_minimum_required(VERSION 3.18)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_NO_NETWORK} "1")
set(ENV{GRIDLINE_TRACK_RECEIPT_DEMO} "results")
set(cfg "${OUT}/cfg")
file(MAKE_DIRECTORY "${cfg}/gridline" "${cfg}/home")
file(WRITE "${cfg}/gridline/settings.json"
     "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layout\": \"studio\"}}\n")
set(ENV{GRIDLINE_CONFIG_HOME} "${cfg}")
set(ENV{HOME} "${cfg}/home")

execute_process(COMMAND "${FIXTURE}" "${OUT}/proj" entered "${cfg}/gridline" RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE err)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "fixture failed (${rc}): ${err}${o}")
endif()

function(run tag script)
  file(WRITE "${OUT}/${tag}.txt" "${script}")
  execute_process(COMMAND "${APP}" "${OUT}/proj/entered.json" --hidden --no-ui-sounds --no-update-check --size 1440x1200 --frames 120 ${ARGN}
                          --dev-input "${OUT}/${tag}.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE err TIMEOUT 300)
  file(WRITE "${OUT}/${tag}.log" "${o}\n${err}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${tag}: gridline-app failed (${rc}): ${err}\n${o}")
  endif()
  set(out "${o}" PARENT_SCOPE)
endfunction()

set(failures 0)
set(passes 0)
macro(check cond msg)
  cmake_language(EVAL CODE "if(${cond})\n set(_ok 1)\nelse()\n set(_ok 0)\nendif()")
  if(_ok)
    math(EXPR passes "${passes} + 1")
    message(STATUS "ok - ${msg}")
  else()
    math(EXPR failures "${failures} + 1")
    message(STATUS "FAIL - ${msg}")
  endif()
endmacro()

# The waveform and the tooltip, in a theme (the first part pointed at; the file decodes in the background).
macro(look theme)
  run(${theme} "20 receipt hover 0 400\n90 receipt geom\n" ${ARGN})
  set(cols 0)
  set(con 0)
  if(out MATCHES "receipt geom frame 90: wave cols ([0-9]+) contrast ([0-9.]+) tip ([01]) part ([-0-9]+) [^\n]* tip-over-part ([01]) tip-over-row ([01])")
    set(cols "${CMAKE_MATCH_1}")
    set(con "${CMAKE_MATCH_2}")
    set(tip "${CMAKE_MATCH_3}")
    set(overPart "${CMAKE_MATCH_5}")
    set(overRow "${CMAKE_MATCH_6}")
  endif()
  string(REGEX MATCH "receipt geom frame 90:[^\n]*" line "${out}")
  message(STATUS "${theme}: ${line}")
  check("${cols} GREATER 300" "${theme}: the waveform is drawn under the timeline (${cols} columns)")
  check("${con} GREATER_EQUAL 3.0" "${theme}: the waveform reads on the well (${con}:1, at least 3:1)")
  check("\"${tip}\" STREQUAL \"1\"" "${theme}: the part's tooltip shows")
  check("\"${overPart}\" STREQUAL \"0\"" "${theme}: the tooltip does not cover the part")
  check("\"${overRow}\" STREQUAL \"0\"" "${theme}: the tooltip does not cover the part's row")
endmacro()
look(dark)
look(light --light)

# Going to a part, as its click does.
run(jump "20 receipt parts\n30 receipt jump 0\n34 receipt state\n36 focusinfo\n40 receipt jump 1\n44 receipt state\n46 focusinfo\n")
set(clip "")
set(lead "")
if(out MATCHES "timeline 0 part 0 [0-9.-]+ owners ([0-9]+):clip")
  set(clip "${CMAKE_MATCH_1}")
endif()
if(out MATCHES "timeline 0 part 1 [0-9.-]+ owners ([0-9]+):channel")
  set(lead "${CMAKE_MATCH_1}")
endif()
check("NOT \"${clip}\" STREQUAL \"\"" "the first part comes from a clip (${clip})")
check("NOT \"${lead}\" STREQUAL \"\"" "the second part is played by a channel (${lead})")
# (the zoom request is taken up by the Playlist on the next frame: read on the jump's own line)
macro(has var re)
  if(out MATCHES "${re}")
    set(${var} 1)
  else()
    set(${var} 0)
  endif()
endmacro()
has(toClip "receipt jumped frame 30: clips ${clip} zoom 1 playlist 1 ")
has(clipKept "receipt state frame 34: clips ${clip} ")
has(clipKeys "focusinfo frame 36: focus .Playlist###")
has(toChan "receipt state frame 44: [^\n]* channel ${lead} pattern [1-9][0-9]* plays 1 rack 1 ")
has(chanKeys "focusinfo frame 46: focus .Channel rack###")
check("${toClip} AND ${clipKept}" "to the clip: it alone is selected and the Playlist zooms to it")
check("${clipKeys}" "to the clip: the Playlist has the keys")
check("${toChan}" "to the channel: it is selected, with a pattern that plays it, in the Channel rack")
check("${chanKeys}" "to the channel: the Channel rack has the keys")

# The plugin by name (the parts printed by the jump run).
has(named "Used inside Sample Box on 'Lead'")
has(byId "vst3:0000")
check("${named}" "the parts name the plugin as the scan does (Sample Box)")
check("NOT ${byId}" "the parts do not name the plugin by its id")

message(STATUS "k321_receipt_timeline_app: ${passes} passed, ${failures} failed")
if(failures GREATER 0)
  message(FATAL_ERROR "k321_receipt_timeline_app: ${failures} failed")
endif()
