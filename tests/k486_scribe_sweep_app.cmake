# Gridline: the Scribe visual sweep (K-486 T0, tier 1 of the 0.8.0 campaign; PLAN.md 2.4 and 2.5). Generates one
# hidden run per combination of layout (Studio, Tracker), theme (Dark, Light), interface scale (1, 2),
# window size and host (the clip window, the Scribe instrument's editor), drives the note canvas through the same
# steps in each, and checks the frames the steps must change or keep:
#   rest       the canvas after opening (and 40 frames to settle: the mixer behind Studio's plugin window shows
#              the demo song's level falling at first); two frames later the picture is the same (calm at rest: no flicker);
#   select     a click on note 2: the picture changes (selection and card);
#   drag       note 2 dragged up: the picture changes;
#   undo       the app's undo: the picture changes back (no stale frame after undo);
#   theme      the other theme mid-run, then back: each switch redraws everything;
#   zoom       Ctrl + wheel over the canvas: the picture changes;
#   view menu  the View menu open; Correct panel open.
# Every run is isolated (config and HOME in the run's folder, dummy audio, no plugin scan, crash sentinel); a run
# that crashes, never seeds its notes or misses a picture fails. One contact sheet per run (sheet.ppm, made by the
# bench binary) for the reviewer: the visual checklist of PLAN.md 2.4 is read from these sheets.
# Default matrix (13 runs): 2 layouts x 2 themes x 2 scales on the clip window at 1440x900 (2560x1600 at scale 2),
# Studio Dark at 760x480, 1100x720 and 2560x1440, and the instrument editor in the 2 layouts. -DFULL=1: every
# layout x theme x scale x size (760x480, 1100x720, 1440x900, 2560x1440) x host (64 runs).
#   cmake -DAPP=<gridline-app> -DTESTBIN=<gridline_test_scribe_link> -DBENCH=<gridline_test_scribe_bench>
#         -DDEMO=<test_song.gridline.json> -DOUT=<dir> [-DFULL=1] [-DONLY=<regex on run names>] -P k486_scribe_sweep_app.cmake
cmake_minimum_required(VERSION 3.19)
set(ENV{GRIDLINE_DEV_SCRIBE} "1")  # Scribe is public in 0.8.0; kept so these runs still offer it if it is held again (src/core/HeldFeatures.h)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(failures 0)
set(runs 0)
function(fail msg)
  message(SEND_ERROR "FAIL: ${msg}")
  math(EXPR f "${failures} + 1")
  set(failures ${f} PARENT_SCOPE)
endfunction()

# The matrix: "<layout>|<theme>|<scale>|<size>|<host>" per run.
set(kLayouts studio tracker)
set(matrix "")
if(FULL)
  foreach(lay ${kLayouts})
    foreach(th dark light)
      foreach(sc 1 2)
        foreach(sz 760x480 1100x720 1440x900 2560x1440)
          foreach(host clip plugin)
            list(APPEND matrix "${lay}|${th}|${sc}|${sz}|${host}")
          endforeach()
        endforeach()
      endforeach()
    endforeach()
  endforeach()
else()
  foreach(lay ${kLayouts})
    foreach(th dark light)
      list(APPEND matrix "${lay}|${th}|1|1440x900|clip" "${lay}|${th}|2|2560x1600|clip")
    endforeach()
  endforeach()
  list(APPEND matrix "studio|dark|1|760x480|clip" "studio|dark|1|1100x720|clip" "studio|dark|1|2560x1440|clip")
  foreach(lay ${kLayouts})
    list(APPEND matrix "${lay}|dark|1|1440x900|plugin")
  endforeach()
endif()

execute_process(COMMAND "${TESTBIN}" --write-voice "${OUT}/Voice.wav" 4 0 RESULT_VARIABLE vrc)
if(NOT vrc EQUAL 0)
  message(FATAL_ERROR "could not write the test voice")
endif()
file(READ "${DEMO}" demo0)  # a copy: never the fixture itself

# A picture's hash ("" when missing).
function(shothash out path)
  if(EXISTS "${path}")
    file(SHA256 "${path}" h)
    set(${out} "${h}" PARENT_SCOPE)
  else()
    set(${out} "" PARENT_SCOPE)
  endif()
endfunction()

set(kShots rest rest2 select drag undo theme themeback zoom viewmenu correct)
foreach(combo ${matrix})
  string(REPLACE "|" ";" parts "${combo}")
  list(GET parts 0 lay)
  list(GET parts 1 th)
  list(GET parts 2 sc)
  list(GET parts 3 size)
  list(GET parts 4 host)
  set(name "${lay}-${th}-s${sc}-${size}-${host}")
  if(ONLY AND NOT name MATCHES "${ONLY}")
    continue()
  endif()
  math(EXPR runs "${runs} + 1")
  set(f0 ${failures})
  set(dir "${OUT}/${name}")
  file(MAKE_DIRECTORY "${dir}/cfg/gridline" "${dir}/home")
  set(demo "${demo0}")
  string(JSON nch LENGTH "${demo}" channels)
  if(host STREQUAL "clip")
    string(JSON demo SET "${demo}" channels ${nch} "{\"color\": 5219296, \"id\": 60, \"mixerTrack\": 0, \"name\": \"Voice\", \"audioClip\": true, \"plugin\": {\"type\": \"gl.sampler\", \"data\": \"${OUT}/Voice.wav\", \"params\": []}}")
    string(JSON ncl LENGTH "${demo}" playlist)
    string(JSON demo SET "${demo}" playlist ${ncl} "{\"id\": 70, \"kind\": \"audio\", \"source\": 60, \"track\": 7, \"start\": 384, \"length\": 793, \"pattern\": 0, \"gain\": 1.0}")
    set(open "4 toasts clear\n6 atitem \"Note edits\"\n9 atitem \"Edit notes\"\n11 down 0\n13 up 0\n14 waitfor scribe-seeded:70 90\n")
    set(hostflags --menu arrclip)
  else()
    string(JSON demo SET "${demo}" channels ${nch} "{\"color\": 5219296, \"id\": 60, \"mixerTrack\": 0, \"name\": \"Lead vocal\", \"plugin\": {\"type\": \"gl.scribe\", \"data\": \"${OUT}/Voice.wav\", \"params\": []}}")
    set(open "8 toasts clear\n14 waitfor scribe-plugin-seeded:60 90\n")
    set(hostflags --chan ${nch})
  endif()
  string(REGEX REPLACE "\"nextId\": *[0-9]+" "\"nextId\": 100" demo "${demo}")
  file(WRITE "${dir}/song.gridline.json" "${demo}")
  file(WRITE "${dir}/cfg/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layout\": \"${lay}\", \"keys.profile\": \"${lay}\", \"ui.menuStyle\": \"${lay}\"}}\n")
  if(th STREQUAL "light")
    set(other dark)
    set(themeflags --light)
  else()
    set(other light)
    set(themeflags "")
  endif()
  if(NOT sc STREQUAL "1")
    list(APPEND themeflags --ui-scale ${sc})
  endif()
  # Studio's default scene shows the mixer, and with it engine profiling: its per-track CPU bars (MixerView.cpp) redraw
  # from live measurements by design, so two frames at rest differed there (on the base too, 2 runs in 6). The scene
  # has no mixer; the calm check itself is unchanged. (The clip host clears the opening toast as the plugin host does.)
  if(lay STREQUAL "studio")
    list(APPEND themeflags --hide mixer)
  endif()
  file(WRITE "${dir}/script.txt"
"${open}18 scribe seeded
19 scribe preview off
20 scribe fit
60 shot \"${dir}/rest.ppm\"
63 shot \"${dir}/rest2.ppm\"
64 atitem \"scribe note 2\"
66 down 0
68 up 0
72 shot \"${dir}/select.ppm\"
73 atitem \"scribe note 2\"
75 down 0
77 atitem \"scribe note 2\" 0 -40
79 up 0
83 shot \"${dir}/drag.ppm\"
84 undo
88 shot \"${dir}/undo.ppm\"
89 theme ${other}
93 shot \"${dir}/theme.ppm\"
94 theme ${th}
98 shot \"${dir}/themeback.ppm\"
99 atitem \"scribe note 3\"
100 mod ctrl 1
101 wheel 5
102 wheel 5
103 wheel 5
104 mod ctrl 0
108 shot \"${dir}/zoom.ppm\"
109 scribe fit
112 atitem \"View\"
114 down 0
116 up 0
120 shot \"${dir}/viewmenu.ppm\"
121 key escape
124 atitem \"Correct...\"
126 down 0
128 up 0
132 shot \"${dir}/correct.ppm\"
133 key escape
136 quit discard
")
  set(ENV{GRIDLINE_CONFIG_HOME} "${dir}/cfg")
  set(ENV{HOME} "${dir}/home")
  set(ENV{SDL_AUDIODRIVER} "dummy")
  set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
  set(ENV{GRIDLINE_HIDE_PLUGINS} "all")
  set(ENV{GRIDLINE_CRASH_TEST_SENTINEL} "${dir}/sentinel")
  execute_process(COMMAND "${APP}" "${dir}/song.gridline.json" --hidden --no-ui-sounds --no-update-check --fixed-dt 16 --size ${size} ${themeflags}
                          --dev-input "${dir}/script.txt" ${hostflags}
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 300)
  file(WRITE "${dir}/run.log" "${out}\n${err}")
  if(NOT rc EQUAL 0)
    fail("${name}: gridline-app failed (${rc})")
    continue()
  endif()
  if(EXISTS "${dir}/sentinel")
    fail("${name}: the crash sentinel was written")
  endif()
  if(NOT out MATCHES "scribe state seeded")
    fail("${name}: the notes were never drawn")
    continue()
  endif()
  set(have "")
  foreach(s ${kShots})
    shothash(h_${s} "${dir}/${s}.ppm")
    if(h_${s} STREQUAL "")
      fail("${name}: no picture '${s}'")
    else()
      list(APPEND have "${dir}/${s}.ppm")
    endif()
  endforeach()
  if(NOT h_rest STREQUAL "" AND NOT h_rest STREQUAL h_rest2)
    fail("${name}: the canvas is not calm at rest (two frames apart differ)")
  endif()
  if(NOT h_select STREQUAL "" AND h_select STREQUAL h_rest)
    fail("${name}: a click on a note changed nothing on screen")
  endif()
  if(NOT h_drag STREQUAL "" AND h_drag STREQUAL h_select)
    fail("${name}: a pitch drag changed nothing on screen")
  endif()
  if(NOT h_undo STREQUAL "" AND h_undo STREQUAL h_drag)
    fail("${name}: undo left the dragged picture on screen (stale frame)")
  endif()
  if(NOT h_theme STREQUAL "" AND (h_theme STREQUAL h_undo OR h_theme STREQUAL h_themeback))
    fail("${name}: a theme switch did not redraw the canvas")
  endif()
  if(NOT h_zoom STREQUAL "" AND h_zoom STREQUAL h_themeback)
    fail("${name}: Ctrl + wheel did not zoom")
  endif()
  if(BENCH AND have)
    execute_process(COMMAND "${BENCH}" --sheet "${dir}/sheet.ppm" 5 480 ${have} RESULT_VARIABLE src OUTPUT_QUIET ERROR_QUIET)
  endif()
  if(failures EQUAL f0)
    message(STATUS "ok - ${name}: calm at rest, select, drag, undo, theme switches, zoom, View menu, Correct panel")
  endif()
endforeach()
message(STATUS "${runs} runs, ${failures} failure(s); sheets in ${OUT}/<run>/sheet.ppm")
if(failures GREATER 0)
  message(FATAL_ERROR "${failures} failure(s)")
endif()
