# Gridline: K-84 phase 5, the Scribe clip link in the running app, in every layout (Studio, Clips,
# Smooth, Tracker), driven by a real pointer. Runs the app hidden (isolated config and HOME, SDL's
# dummy audio driver, off-screen 1440x900) on the test song with a sampler channel playing a
# synthetic sung phrase (written by the unit test binary) as an audio clip (id 70), the clip's whole
# menu pinned open (--menu arrclip). In each layout the script:
#   1. takes a picture of the clip menu, points at "Note edits" (its submenu opens) and takes another;
#   2. clicks "Edit notes": the link is made (one undo step) and the Scribe window opens; the service
#      analyses the audio, writes the shared analysis into the project's Audio folder and seeds the notes;
#   3. clicks note 1 on the note canvas and presses Up (one undo step): the take renders and the clip plays it;
#   4. clicks "Original" (the original plays), then "Edited" (the take plays again);
#   5. clicks "Bounce": the clip plays the take as a new channel's file in the project's Rendered
#      folder and has no link any more; undo brings the link back.
# "scribe <tag>" prints each clip's link state and the file the clip plays.
#   cmake -DAPP=<gridline-app> -DTESTBIN=<gridline_test_scribe_link> -DDEMO=<test_song.gridline.json> -DOUT=<dir> -P k84_scribe_link_app.cmake
cmake_minimum_required(VERSION 3.19)
set(ENV{GRIDLINE_DEV_SCRIBE} "1")  # Scribe is held for 0.8.0 (src/core/HeldFeatures.h): offered in this run only
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(failures 0)
function(fail msg)
  message(SEND_ERROR "FAIL: ${msg}")
  math(EXPR f "${failures} + 1")
  set(failures ${f} PARENT_SCOPE)
endfunction()

set(kLayouts "studio;live;logic;tracker")
set(kNames "Studio;Clips;Smooth;Tracker")
foreach(li RANGE 3)
  list(GET kLayouts ${li} lay)
  list(GET kNames ${li} layName)
  set(dir "${OUT}/${lay}")
  file(MAKE_DIRECTORY "${dir}/cfg/gridline" "${dir}/home")
  execute_process(COMMAND "${TESTBIN}" --write-voice "${dir}/Voice.wav" 4 RESULT_VARIABLE vrc)
  if(NOT vrc EQUAL 0)
    fail("${layName}: could not write the test voice")
    continue()
  endif()
  file(READ "${DEMO}" demo)  # a copy: never the fixture itself
  string(JSON nch LENGTH "${demo}" channels)
  string(JSON demo SET "${demo}" channels ${nch} "{\"color\": 5219296, \"id\": 60, \"mixerTrack\": 0, \"name\": \"Voice\", \"audioClip\": true, \"plugin\": {\"type\": \"gl.sampler\", \"data\": \"${dir}/Voice.wav\", \"params\": []}}")
  string(JSON ncl LENGTH "${demo}" playlist)
  string(JSON demo SET "${demo}" playlist ${ncl} "{\"id\": 70, \"kind\": \"audio\", \"source\": 60, \"track\": 7, \"start\": 384, \"length\": 793, \"pattern\": 0, \"gain\": 1.0}")
  string(REGEX REPLACE "\"nextId\": *[0-9]+" "\"nextId\": 100" demo "${demo}")
  file(WRITE "${dir}/song.gridline.json" "${demo}")
  file(WRITE "${dir}/cfg/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layout\": \"${lay}\", \"keys.profile\": \"${lay}\", \"ui.menuStyle\": \"${lay}\"}}\n")
  file(WRITE "${dir}/script.txt"
"6 shot \"${dir}/menu.ppm\"
7 atitem \"Note edits\"
11 shot \"${dir}/menu_notes.ppm\"
12 atitem \"Edit notes\"
14 down 0
16 up 0
18 scribe linked
19 waitfor scribe-seeded:70 90
22 scribe seeded
23 atitem \"scribe note 1\"
25 down 0
27 up 0
28 key up
30 waitfor scribe-take:70 120
33 scribe take
34 shot \"${dir}/window.ppm\"
36 atitem \"Original\"
38 down 0
40 up 0
44 scribe bypass
46 atitem \"Edited\"
48 down 0
50 up 0
52 waitfor scribe-take:70 60
55 scribe unbypass
57 atitem \"Bounce\"
59 down 0
61 up 0
65 scribe bounced
67 undo
71 scribe undone
74 quit discard
")
  set(ENV{GRIDLINE_CONFIG_HOME} "${dir}/cfg")
  set(ENV{HOME} "${dir}/home")
  set(ENV{SDL_AUDIODRIVER} "dummy")
  set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
  set(ENV{GRIDLINE_HIDE_PLUGINS} "all")
  execute_process(COMMAND "${APP}" "${dir}/song.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size 1440x900 --menu arrclip
                          --dev-input "${dir}/script.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 400)
  file(WRITE "${dir}/run.log" "${out}\n${err}")
  if(NOT rc EQUAL 0)
    fail("${layName}: gridline-app failed (${rc}): ${err}")
    continue()
  endif()
  # the state lines after each "scribe <tag>"
  foreach(tag linked seeded take bypass unbypass bounced undone)
    string(REGEX MATCH "scribe state ${tag}\n([^\n]*\n)*scribe undo [0-9]+" blk "${out}")
    set(${tag} "${blk}")
    if(blk STREQUAL "")
      fail("${layName}: no state after '${tag}'")
    endif()
  endforeach()
  if(NOT linked MATCHES "scribe clip 70 linked 1 bypass 0 [^\n]* window 1" OR NOT linked MATCHES "scribe undo ([0-9]+)")
    fail("${layName}: 'Edit notes' did not link the clip and open its window:\n${linked}")
  endif()
  string(REGEX MATCH "scribe undo ([0-9]+)" _u "${linked}")
  set(undoLinked "${CMAKE_MATCH_1}")
  if(NOT seeded MATCHES "scribe clip 70 linked 1 bypass 0 notes ([0-9]+) " OR CMAKE_MATCH_1 LESS 2)
    fail("${layName}: the notes were not found and seeded:\n${seeded}")
  else()
    set(nNotes "${CMAKE_MATCH_1}")
  endif()
  file(GLOB shared "${dir}/Audio/*.glpitch")
  list(LENGTH shared nShared)
  if(NOT nShared EQUAL 1)
    fail("${layName}: the analysis is not one shared file in the project's Audio folder (${nShared})")
  endif()
  if(NOT take MATCHES "scribe clip 70 linked 1 bypass 0 notes [0-9]+ phase ready edited 1 take 1 plays [^\n]*/takes/[0-9a-f]+\\.wav")
    fail("${layName}: after the note moved up the clip does not play the edited take:\n${take}")
  endif()
  string(REGEX MATCH "scribe undo ([0-9]+)" _u "${take}")
  math(EXPR want "${undoLinked} + 1")
  if(NOT CMAKE_MATCH_1 EQUAL want)
    fail("${layName}: the edit is not one undo step (${undoLinked} -> ${CMAKE_MATCH_1})")
  endif()
  if(NOT bypass MATCHES "scribe clip 70 linked 1 bypass 1 [^\n]* plays [^\n]*/Voice\\.wav")
    fail("${layName}: 'Original' does not play the original:\n${bypass}")
  endif()
  if(NOT unbypass MATCHES "scribe clip 70 linked 1 bypass 0 [^\n]* plays [^\n]*/takes/[0-9a-f]+\\.wav")
    fail("${layName}: bypass off does not play the take again:\n${unbypass}")
  endif()
  if(NOT bounced MATCHES "scribe plain clip 70 plays [^\n]*/Rendered/Voice \\(notes\\)[^\n]*\\.wav")
    fail("${layName}: 'Bounce' does not make the clip play the bounced take:\n${bounced}")
  endif()
  if(NOT undone MATCHES "scribe clip 70 linked 1 bypass 0 [^\n]* plays [^\n]*/takes/")
    fail("${layName}: undo after the bounce does not bring the link back:\n${undone}")
  endif()
  foreach(shot menu menu_notes window)
    if(NOT EXISTS "${dir}/${shot}.ppm")
      fail("${layName}: no picture ${shot}")
    endif()
  endforeach()
  if(failures EQUAL 0)
    message(STATUS "ok - ${layName}: Edit notes, ${nNotes} notes seeded from the shared analysis, edit -> take, bypass, bounce, undo")
  endif()
endforeach()
if(failures GREATER 0)
  message(FATAL_ERROR "${failures} failure(s)")
endif()
