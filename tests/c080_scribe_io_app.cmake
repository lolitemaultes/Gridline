# Gridline 0.8.0 (Scribe phases C, D, E): a Scribe's ways in and out in the running app. Runs the app hidden (isolated
# config and HOME, SDL's dummy audio driver, off-screen frames, the dev pointer). The input is a generated voice played
# in by GRIDLINE_TEST_INPUT, never a microphone.
#   C  a placed audio clip (trimmed at both ends, a fade in, gain 0.5) dragged out of the playlist onto the Scribe's
#      window: the Scribe plays the clip's file from its trimmed start to its trimmed end, with its fade and gain,
#      the clip is muted, one undo step brings both back.
#   D  Record on the Scribe's card: its own mixer track (it played on the master) is armed; a recording loads the
#      take into the Scribe (its file, start, offset) and keeps the take on the playlist, muted; one undo takes the
#      recording and the load back. The record filter's "Audio, then edit notes": the take gets its notes and its
#      window opens.
#   E  render in place, place on the playlist, notes to a pattern: each one undo step, the Scribe muted.
#   cmake -DAPP=<gridline-app> -DTESTBIN=<gridline_test_scribe_link> -DSONGBIN=<gridline_test_scribe_song>
#         -DDEMO=<test_song.gridline.json> -DOUT=<dir> -P c080_scribe_io_app.cmake
cmake_minimum_required(VERSION 3.19)
set(ENV{GRIDLINE_DEV_SCRIBE} "1")  # Scribe is public in 0.8.0; kept so these runs still offer it if it is held again (src/core/HeldFeatures.h)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")
set(failures 0)
set(passes 0)
macro(check msg)
  if(${ARGN})
    math(EXPR passes "${passes} + 1")
    message(STATUS "ok - ${msg}")
  else()
    math(EXPR failures "${failures} + 1")
    message(STATUS "FAIL - ${msg}")
  endif()
endmacro()

foreach(f A E In)
  execute_process(COMMAND "${TESTBIN}" --write-voice "${OUT}/${f}.wav" 2 RESULT_VARIABLE vrc)
  if(NOT vrc EQUAL 0)
    message(FATAL_ERROR "could not write the test voice ${f}")
  endif()
endforeach()
execute_process(COMMAND "${SONGBIN}" --write-edited-model "${OUT}/model.json" RESULT_VARIABLE mrc)
if(NOT mrc EQUAL 0)
  message(FATAL_ERROR "could not write the model")
endif()
file(READ "${OUT}/model.json" model)

# The test song plus a Scribe (id 60, A.wav) and an audio clip (id 70) of E.wav on track 2 at bar 1: 0.25 s to
# 1.25 s of the file, a 50 ms fade in, gain 0.5. `armed` arms mixer track 3 (input 1) for the record filter run.
function(song path armed)
  file(READ "${DEMO}" demo)  # a copy: never the fixture itself
  string(JSON nch LENGTH "${demo}" channels)
  math(EXPR k "${nch} + 1")
  string(JSON demo SET "${demo}" channels ${nch} "{\"color\": 5219296, \"id\": 60, \"name\": \"Lead vocal\", \"plugin\": {\"type\": \"gl.scribe\", \"data\": \"${OUT}/A.wav\", \"params\": [], \"model\": ${model}}}")
  string(JSON demo SET "${demo}" channels ${k} "{\"color\": 4219296, \"id\": 61, \"mixerTrack\": 0, \"name\": \"Take\", \"audioClip\": true, \"plugin\": {\"type\": \"gl.sampler\", \"data\": \"${OUT}/E.wav\", \"params\": []}}")
  string(JSON ncl LENGTH "${demo}" playlist)
  string(JSON demo SET "${demo}" playlist ${ncl} "{\"id\": 70, \"kind\": \"audio\", \"source\": 61, \"track\": 1, \"start\": 0, \"length\": 384, \"pattern\": 0, \"gain\": 0.5, \"audioStart\": 0.25, \"audioEnd\": 1.25, \"fadeIn\": 0.05}")
  if(armed)
    string(JSON demo SET "${demo}" mixer 3 armed true)
    string(JSON demo SET "${demo}" mixer 3 input 0)
  endif()
  string(REGEX REPLACE "\"nextId\": *[0-9]+" "\"nextId\": 100" demo "${demo}")
  file(WRITE "${path}" "${demo}")
  set(nch ${nch} PARENT_SCOPE)
endfunction()

function(run dir tag songfile script)
  file(MAKE_DIRECTORY "${dir}/cfg/gridline" "${dir}/home")
  file(WRITE "${dir}/cfg/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layout\": \"studio\", \"keys.profile\": \"studio\", \"ui.menuStyle\": \"studio\"}}\n")
  set(ENV{GRIDLINE_CONFIG_HOME} "${dir}/cfg")
  set(ENV{HOME} "${dir}/home")
  set(ENV{GRIDLINE_CRASH_TEST_SENTINEL} "${dir}/sentinel")
  file(WRITE "${dir}/${tag}.txt" "${script}")
  execute_process(COMMAND "${APP}" "${songfile}" --hidden --no-ui-sounds --no-update-check --fixed-dt 16 ${ARGN} --dev-input "${dir}/${tag}.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE err TIMEOUT 400)
  file(WRITE "${dir}/${tag}.log" "${o}\n${err}")
  if(NOT rc EQUAL 0)
    message(STATUS "FAIL - ${tag}: gridline-app failed (${rc}): ${err}")
  endif()
  if(EXISTS "${dir}/sentinel")
    message(STATUS "FAIL - ${tag}: the crash sentinel was written")
  endif()
  set(${tag}_out "${o}" PARENT_SCOPE)
endfunction()

# The block of "scribe state <tag>" (to its undo line).
function(stblock var out tag)
  string(REGEX MATCH "scribe state ${tag}\n([^\n]*\n)*scribe undo [0-9]+" b "${out}")
  set(${var} "${b}" PARENT_SCOPE)
endfunction()

# ---------------------------------------------------------------- C: a clip dragged out of the playlist
set(dir "${OUT}/drag")
file(MAKE_DIRECTORY "${dir}")
song("${dir}/song.gridline.json" FALSE)
# (2560 x 1440: the Scribe window moved right leaves the playlist's first bars in view; the clip on track 2, bar 1)
run("${dir}" drag "${dir}/song.gridline.json" "8 toasts clear
12 windowat Lead 1300 250
14 plgeom
16 scribe before
20 move 650 225
22 down 0
24 move 680 230
26 move 900 400
28 move 1500 800
30 move 1600 900
32 move 1600 900
33 hint
33 shot \"${dir}/drag.ppm\"
34 up 0
44 scribe after
46 undo
50 scribe undone
52 quit discard
" --size 2560x1440 --chan ${nch})
set(o "${drag_out}")
string(REGEX MATCH "track 1 top ([0-9.]+) h ([0-9.]+)" _ "${o}")
check("drag: the playlist's track 2 is where the drag starts (${CMAKE_MATCH_1})" CMAKE_MATCH_1 STREQUAL "202.0")
stblock(b "${o}" before)
stblock(a "${o}" after)
stblock(u "${o}" undone)
string(REGEX MATCH "hint frame 33: [^\n]*" h "${o}")
check("drag: over the Scribe's window the hint says what the drop does (${h})" h MATCHES "Drop to (load|replace)")
check("drag: the Scribe plays the clip's file" a MATCHES "scribe plugin 60 notes [0-9]+ phase [a-z]+ audio [^\n]*E[.]wav")
check("drag: from the clip's trimmed start to its trimmed end, with its fade and gain (${a})"
      a MATCHES "scribe plugin more 60 muted 0 start 0[.]0000 offset 0[.]2500 end 1[.]2500 fadein 50[.]0 fadeout 0[.]0 level -6[.]02")
check("drag: the clip is muted" a MATCHES "scribe clip more 70 muted 1")
string(REGEX MATCH "scribe undo ([0-9]+)" _ "${b}")
set(u0 "${CMAKE_MATCH_1}")
string(REGEX MATCH "scribe undo ([0-9]+)" _ "${a}")
math(EXPR want "${u0} + 1")
check("drag: one undo step (${u0} -> ${CMAKE_MATCH_1})" CMAKE_MATCH_1 EQUAL want)
check("drag: undo brings the Scribe's audio and the clip back" u MATCHES "audio [^\n]*A[.]wav" AND u MATCHES "scribe clip more 70 muted 0" AND
      u MATCHES "offset 0[.]0000 end 0[.]0000")
check("drag: picture" EXISTS "${dir}/drag.ppm")

# ---------------------------------------------------------------- D: recording into the Scribe
set(ENV{GRIDLINE_TEST_INPUT} "${OUT}/In.wav")
set(dir "${OUT}/record")
file(MAKE_DIRECTORY "${dir}")
song("${dir}/song.gridline.json" FALSE)
run("${dir}" rec "${dir}/song.gridline.json" "8 toasts clear
14 scribe before
16 scribe record 60 on
18 scribe armed
18 shot \"${dir}/armed.ppm\"
20 recopt arm 1
22 recopt play
90 shot \"${dir}/recording.ppm\"
100 recopt stop
101 recopt arm 0
160 scribe after
161 shot \"${dir}/recorded.ppm\"
164 undo
170 scribe undone
172 quit discard
" --size 1440x900 --chan ${nch})
set(o "${rec_out}")
stblock(b "${o}" before)
stblock(m "${o}" armed)
stblock(a "${o}" after)
stblock(u "${o}" undone)
check("record: before, the Scribe plays A.wav on the master" b MATCHES "audio [^\n]*A[.]wav" AND b MATCHES "scribe plugin more 60 muted 0 [^\n]* mixer 0 armed 0 record 0")
check("record: Record moves the Scribe onto a mixer track of its own and arms it (${m})" m MATCHES "scribe plugin more 60 [^\n]* mixer [1-9][0-9]* armed 1 record 1")
check("record: the take loads into the Scribe (${a})" a MATCHES "scribe plugin 60 notes [0-9]+ phase [a-z]+ audio [^\n]*Recorded[^\n]*[.]wav")
string(REGEX MATCH "scribe clip more ([0-9]+) muted 1 start ([0-9]+) [^\n]*" takeLine "${a}")
set(hasTake FALSE)
if(takeLine)
  set(hasTake TRUE)
endif()
check("record: the take stays on the playlist, muted (${takeLine})" hasTake)
check("record: the Scribe starts where the take starts" a MATCHES "scribe plugin more 60 muted 0 start [0-9.]+ offset [0-9.]+ end [0-9.]+")
check("record: undo takes the take and its load back in one step" u MATCHES "audio [^\n]*A[.]wav" AND NOT u MATCHES "Recorded")
check("record: pictures" EXISTS "${dir}/armed.ppm" AND EXISTS "${dir}/recorded.ppm")

# the record filter: Audio, then edit notes (an armed track, no Scribe armed)
set(dir "${OUT}/filter")
file(MAKE_DIRECTORY "${dir}")
song("${dir}/song.gridline.json" TRUE)
run("${dir}" filt "${dir}/song.gridline.json" "8 toasts clear
14 scribe before
16 scribe recfilter on
20 recopt arm 1
22 recopt play
90 recopt stop
91 recopt arm 0
150 scribe after
151 shot \"${dir}/filter.ppm\"
154 scribe recfilter off
156 quit discard
" --size 1440x900)
set(o "${filt_out}")
stblock(a "${o}" after)
check("filter: the recorded take gets its notes and its window opens (${a})" a MATCHES "scribe clip [0-9]+ linked 1 bypass 0 notes [0-9]+ phase [a-z]+ edited [01] take [01] plays [^\n]* window 1")
unset(ENV{GRIDLINE_TEST_INPUT})

# ---------------------------------------------------------------- E: what the take becomes
set(dir "${OUT}/take")
file(MAKE_DIRECTORY "${dir}")
song("${dir}/song.gridline.json" FALSE)
run("${dir}" take "${dir}/song.gridline.json" "8 toasts clear
14 scribe before
16 scribe render 60
20 scribe rendered
22 undo
26 scribe place 60
30 scribe placed
32 undo
36 scribe topattern 60
40 scribe patterned
42 undo
46 scribe export 60 \"${dir}/take.wav\"
50 scribe undone
52 quit discard
" --size 1440x900 --chan ${nch})
set(o "${take_out}")
stblock(b "${o}" before)
stblock(r "${o}" rendered)
stblock(p "${o}" placed)
stblock(t "${o}" patterned)
stblock(u "${o}" undone)
string(REGEX MATCH "scribe undo ([0-9]+)" _ "${b}")
set(u0 "${CMAKE_MATCH_1}")
math(EXPR want "${u0} + 1")
foreach(k r p t)
  string(REGEX MATCH "scribe undo ([0-9]+)" _ "${${k}}")
  check("take ${k}: one undo step (${u0} -> ${CMAKE_MATCH_1})" CMAKE_MATCH_1 EQUAL want)
endforeach()
check("render in place: a new clip of the rendered take, the Scribe muted" o MATCHES "scribe render 60: ok" AND r MATCHES "scribe plugin more 60 muted 1" AND
      r MATCHES "scribe plain clip [0-9]+ plays [^\n]*Rendered[^\n]*render[^\n]*[.]wav")
check("place on the playlist: a clip of A.wav that keeps the notes, the Scribe muted" o MATCHES "scribe place 60: ok" AND p MATCHES "scribe plugin more 60 muted 1" AND
      p MATCHES "scribe clip [0-9]+ linked 1 bypass 0 notes [1-9]")
check("notes to a pattern: done" o MATCHES "scribe topattern 60: ok")
check("export: the take as a file" o MATCHES "scribe export 60: ok" AND EXISTS "${dir}/take.wav")
check("undo: back to the start" u MATCHES "scribe plugin more 60 muted 0")

message(STATUS "${passes} passed, ${failures} failed")
if(failures GREATER 0)
  message(FATAL_ERROR "${failures} failure(s)")
endif()
