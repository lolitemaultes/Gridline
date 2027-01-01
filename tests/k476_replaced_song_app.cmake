# Gridline - K-476 (0.8.0): a choice in a menu that lists the song's channels, layers or LFOs edits the song while the
# menu's loop still runs. The edit replaced the list, and the rest of that frame read memory already given back (the
# address sanitizer's words: heap-use-after-free in cvInEditorB). Every such choice is made here with the mouse, in the
# real app with freed memory overwritten (MALLOC_PERTURB_), so a late read meets garbage in a Release build too; a
# sanitizer build names it.
#   1. Voltage In, Play into: a channel;
#   1b. a channel window's menu: Clone channel;
#   2. Tideline, the trigger's Source: a channel that gets its own mixer track;
#   3. Terrace, the sidechain's source: such a channel;
#   4. Pads (Studio and Tracker), a loop layer's menu: Remove this layer;
#   5. the LFO panel, one LFO's menu: Duplicate.
# Each makes its step in the history, and the app runs on.
#   cmake -DAPP=<gridline-app> -DDEMO=<test_song.gridline.json> -DOUT=<dir> -P k476_replaced_song_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/home")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")
set(ENV{GRIDLINE_QUIET_WINDOWS} "1")
unset(ENV{GRIDLINE_PLUGIN_WINDOW_SIZE})  # (the clicks are at the size the window opens at)
set(ENV{HOME} "${OUT}/home")
set(ENV{GRIDLINE_CACHE_DIR} "${OUT}/cache")
set(ENV{MALLOC_PERTURB_} "165")

set(fails 0)
macro(check msg)
  if(NOT (${ARGN}))
    message(STATUS "not ok - ${msg}")
    math(EXPR fails "${fails} + 1")
  else()
    message(STATUS "ok - ${msg}")
  endif()
endmacro()

function(run name script)  # <name> <script> <the app's options...>: rc, out and err of the run
  set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/cfg_${name}")  # (its own: a crash in one run asks its question in the next)
  file(WRITE "${OUT}/cfg_${name}/gridline/settings.json" "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true}}\n")
  file(WRITE "${OUT}/${name}.txt" "${script}")
  execute_process(COMMAND "${APP}" ${ARGN} --hidden --no-ui-sounds --no-update-check --fixed-dt 16 --size 1440x900
                          --dev-input "${OUT}/${name}.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 300)
  file(WRITE "${OUT}/${name}.log" "rc ${rc}\n${out}\n---- stderr ----\n${err}")
  set(rc "${rc}" PARENT_SCOPE)
  set(out "${out}" PARENT_SCOPE)
  set(err "${err}" PARENT_SCOPE)
endfunction()

macro(chosen what frame step)  # the run went to its end, no late read was reported, and the choice made its step
  string(REGEX MATCH "history frame ${frame}: [^\n]*" hist "${out}")
  string(REGEX MATCH "ERROR: AddressSanitizer: [a-z-]+" late "${err}")
  check("${what}: the app runs on (rc ${rc}) ${late}" rc EQUAL 0 AND NOT late)
  check("${what}: the choice is made (${hist})" hist MATCHES "[|[]${step}]")
endmacro()

# 1. (the default song: Kick, Clap, Hat, Snare, Synth)
run(cvin "10 move 421 214\n12 down 0\n14 up 0\n24 atitem \"Kick\"\n26 down 0\n28 up 0\n40 history\n44 quit discard\n" --plugin gl.cvin)
chosen("Voltage In plays into Kick" 40 "play Voltage In into a channel")

# 2, 3. the same song with every channel straight on the Master: a channel picked as the source gets a track of its own
run(save "4 save \"${OUT}/plain.gridline.json\"\n10 quit discard\n")
# 1b. the channel window's own menu: a new channel moves the list the window is drawn from (0.8.0: done at once, now after the
# frame; a song opened with two channels has no room for a third in the list)
run(clone "20 move 351 136\n22 down 0\n24 up 0\n34 atitem \"Clone channel\"\n38 down 0\n40 up 0\n50 history\n54 quit discard\n" "${CMAKE_CURRENT_LIST_DIR}/fixtures/k476_mod_baseline.gridline.json" --chan 0)
chosen("A channel is cloned from its window's menu" 50 "clone channel")

file(READ "${OUT}/plain.gridline.json" song)
string(REGEX REPLACE "\"mixerTrack\": *[0-9]+" "\"mixerTrack\": 2" song "${song}")
file(WRITE "${OUT}/master.gridline.json" "${song}")
run(tideline "10 pts tideline.source\n12 sdlpt tideline.source 0.5 0.5\n14 sdldown 0\n16 sdlup 0\n18 move 940 740\n20 wheel -20\n30 atitem \"Clap   gets its own mixer track\"\n32 down 0\n34 up 0\n46 history\n50 quit discard\n"
    "${OUT}/master.gridline.json" --plugin gl.tideline --param 3 1)
chosen("Tideline listens to Clap, on a track of its own" 46 "Tideline trigger from [^|]*")
run(terrace "10 move 1163 676\n16 down 0\n17 up 0\n28 atitem \"Kick\"\n30 down 0\n32 up 0\n44 history\n48 quit discard\n" "${OUT}/master.gridline.json" --plugin gl.terrace)
chosen("Terrace listens to Kick, on a track of its own" 44 "Terrace sidechain from [^|]*")

# 4. a clip grid whose first pad has three loop layers
file(READ "${DEMO}" demo)
string(REPLACE "\"playlist\": [" "\"live\": {\"areaEnd\": 3072, \"view\": \"grid\"}, \"playlist\": [" demo "${demo}")
string(REGEX REPLACE "\"version\": *[0-9]+" "\"version\": 10" demo "${demo}")
string(REPLACE "\"id\": 31," "\"id\": 31, \"layers\": [{\"pass\": 1, \"source\": 29}, {\"pass\": 2, \"source\": 30}, {\"pass\": 3, \"source\": 28}]," demo "${demo}")
file(WRITE "${OUT}/layers.gridline.json" "${demo}")
foreach(layout studio tracker)
  if(layout STREQUAL "studio")
    set(open "4 typing off\n12 openwin Live pads\n30 move 320 192\n")
    set(opt --hide rack)
  else()
    set(open "4 typing off\n8 tracker editors menu at Page Pads\n10 sdldown 0\n11 sdlup 0\n30 move 130 347\n")
    set(opt "")
  endif()
  string(APPEND open "31 down 0\n32 up 0\n40 pads\n")
  run(pads_${layout}_where "${open}44 quit discard\n" "${OUT}/layers.gridline.json" --layout-dev --layout ${layout} ${opt})
  if(out MATCHES "\n  at pads\\.layer(mute|gain)\\.1 (-?[0-9]+) (-?[0-9]+) (-?[0-9]+) (-?[0-9]+)")
    math(EXPR x "(${CMAKE_MATCH_2} + ${CMAKE_MATCH_4}) / 2")
    math(EXPR y "(${CMAKE_MATCH_3} + ${CMAKE_MATCH_5}) / 2")
    run(pads_${layout} "${open}50 move ${x} ${y}\n52 down 1\n54 up 1\n62 atitem \"Remove this layer\"\n64 down 0\n66 up 0\n78 history\n79 pads\n84 quit discard\n"
        "${OUT}/layers.gridline.json" --layout-dev --layout ${layout} ${opt})
    chosen("Pads (${layout}): Remove this layer" 78 "remove layer")
    string(REGEX MATCH "\npads frame 79:.*" at79 "\n${out}")
    check("Pads (${layout}): two of the three layers are left" at79 MATCHES "layers clip 31 count 2 ")
  else()
    check("Pads (${layout}): the pad's layers are shown" FALSE)
  endif()
endforeach()

# 5.
run(lfo "6 lfo new\n8 lfo new\n10 lfo open\n18 move 1407 144\n20 down 0\n22 up 0\n28 atitem \"Duplicate\"\n30 down 0\n32 up 0\n42 history\n46 quit discard\n")
chosen("LFO 1 duplicated from its menu" 42 "duplicate LFO")

if(fails GREATER 0)
  message(FATAL_ERROR "${fails} check(s) failed (logs in ${OUT})")
endif()
