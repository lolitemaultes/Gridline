# Gridline 0.8.0 (Scribe phase A): audio dropped on a Scribe loads into it, in the running app, in Studio
# and the Tracker. Runs the app hidden (isolated config and HOME, SDL's dummy audio
# driver, off-screen 1440x900, the dev pointer's drag and drop) on the test song plus a Scribe channel (id 60)
# holding A.wav and a note moved up a whole tone (a Scribe with note edits), its window open.
#   window: audio over its left half shows the two sides lit "Replace the audio"; dropped, the Scribe plays B.wav
#           (its notes found afresh), one undo step; undo brings A.wav and the edit back. Over its right half
#           ("New Scribe with this audio") a drop makes a new Scribe channel playing C.wav and leaves the first
#           as it was; undo removes it.
#   row (Studio's channel rack): the same two sides on the Scribe's row; and a drop on a Scribe without
#           edits just loads (never a Sampler in its place, never a new channel).
# "scribe <tag>" prints each Scribe's audio and notes and the undo position; "rack" the channels.
#   cmake -DAPP=<gridline-app> -DTESTBIN=<gridline_test_scribe_link> -DSONGBIN=<gridline_test_scribe_song>
#         -DDEMO=<test_song.gridline.json> -DOUT=<dir> -P c080_scribe_drop_app.cmake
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

foreach(f A B C D)
  execute_process(COMMAND "${TESTBIN}" --write-voice "${OUT}/${f}.wav" 2 RESULT_VARIABLE vrc)
  if(NOT vrc EQUAL 0)
    message(FATAL_ERROR "could not write the test voice ${f}")
  endif()
endforeach()
execute_process(COMMAND "${SONGBIN}" --write-edited-model "${OUT}/model.json" RESULT_VARIABLE mrc)
if(NOT mrc EQUAL 0)
  message(FATAL_ERROR "could not write the edited model")
endif()
file(READ "${OUT}/model.json" model)
file(READ "${DEMO}" demo)  # a copy: never the fixture itself
string(JSON nch LENGTH "${demo}" channels)
string(JSON demo SET "${demo}" channels ${nch} "{\"color\": 5219296, \"id\": 60, \"mixerTrack\": 0, \"name\": \"Lead vocal\", \"plugin\": {\"type\": \"gl.scribe\", \"data\": \"${OUT}/A.wav\", \"params\": [], \"model\": ${model}}}")
string(REGEX REPLACE "\"nextId\": *[0-9]+" "\"nextId\": 100" demo "${demo}")
file(WRITE "${OUT}/song.gridline.json" "${demo}")

# The plugin line of a Scribe in a state block: "scribe plugin <id> notes N phase P audio <path>"
function(plug var blk id)
  string(REGEX MATCH "scribe plugin ${id} notes ([0-9]+) phase [a-z]+ audio ([^\n]*)" _ "${blk}")
  set(${var}_notes "${CMAKE_MATCH_1}" PARENT_SCOPE)
  set(${var}_audio "${CMAKE_MATCH_2}" PARENT_SCOPE)
endfunction()
function(stateblock var out tag)
  string(REGEX MATCH "scribe state ${tag}\n(scribe (plugin|clip|plain) [^\n]*\n)*scribe undo [0-9]+" blk "${out}")  # (to its own undo line)
  set(${var} "${blk}" PARENT_SCOPE)
  string(REGEX MATCH "scribe undo ([0-9]+)" _ "${blk}")
  set(${var}_undo "${CMAKE_MATCH_1}" PARENT_SCOPE)
  string(REGEX MATCHALL "scribe plugin [0-9]+ " ps "${blk}")
  list(LENGTH ps n)
  set(${var}_count "${n}" PARENT_SCOPE)
endfunction()

function(run dir lay tag script)
  file(MAKE_DIRECTORY "${dir}/cfg/gridline" "${dir}/home")
  file(WRITE "${dir}/cfg/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layout\": \"${lay}\", \"keys.profile\": \"${lay}\", \"ui.menuStyle\": \"${lay}\"}}\n")
  set(ENV{GRIDLINE_CONFIG_HOME} "${dir}/cfg")
  set(ENV{HOME} "${dir}/home")
  set(ENV{GRIDLINE_CRASH_TEST_SENTINEL} "${dir}/sentinel")
  file(WRITE "${dir}/${tag}.txt" "${script}")
  execute_process(COMMAND "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --no-update-check --fixed-dt 16 --size 1440x900
                          ${ARGN} --dev-input "${dir}/${tag}.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE err TIMEOUT 300)
  file(WRITE "${dir}/${tag}.log" "${o}\n${err}")
  if(NOT rc EQUAL 0)
    message(STATUS "FAIL - ${tag}: gridline-app failed (${rc}): ${err}")
  endif()
  set(${tag}_out "${o}" PARENT_SCOPE)
endfunction()

# ---- the window, in Studio and the Tracker
set(kLayouts "studio;tracker")
set(kNames "Studio;Tracker")
foreach(li RANGE 1)
  list(GET kLayouts ${li} lay)
  list(GET kNames ${li} name)
  set(dir "${OUT}/${lay}")
  run("${dir}" ${lay} geo "8 toasts clear\n30 scribe canvas\n32 quit discard\n" --chan ${nch})
  string(REGEX MATCH "scribe canvas chan:60 [^\n]* rect ([-0-9.]+) ([-0-9.]+) ([-0-9.]+) ([-0-9.]+)" _m "${geo_out}")
  if(NOT _m)
    check("${name}: the Scribe window is open" FALSE)
    continue()
  endif()
  set(m1 "${CMAKE_MATCH_1}")  # (copies: each REGEX REPLACE below resets the matches)
  set(m2 "${CMAKE_MATCH_2}")
  set(m3 "${CMAKE_MATCH_3}")
  set(m4 "${CMAKE_MATCH_4}")
  foreach(k 1 2 3 4)
    string(REGEX REPLACE "\\..*" "" c${k} "${m${k}}")
  endforeach()
  math(EXPR y "(${c2} + ${c4}) / 2")
  math(EXPR xl "${c1} + 60")
  math(EXPR xl2 "${xl} + 4")
  math(EXPR xr "${c3} - 60")
  math(EXPR xr2 "${xr} - 4")
  run("${dir}" ${lay} drops
"8 toasts clear
20 scribe before
24 move ${xl} ${y}
26 dragenter ${xl} ${y} \"${OUT}/B.wav\"
28 dragmove ${xl2} ${y}
30 dragmove ${xl2} ${y}
31 shot \"${dir}/hover_replace.ppm\"
32 drop ${xl2} ${y}
40 scribe replaced
42 undo
46 scribe undone
50 move ${xr} ${y}
52 dragenter ${xr} ${y} \"${OUT}/C.wav\"
54 dragmove ${xr2} ${y}
56 dragmove ${xr2} ${y}
57 shot \"${dir}/hover_new.ppm\"
58 drop ${xr2} ${y}
70 scribe newone
72 undo
76 scribe undone2
80 quit discard
" --chan ${nch})
  set(o "${drops_out}")
  foreach(t before replaced undone newone undone2)
    stateblock(${t} "${o}" ${t})
  endforeach()
  plug(b "${before}" 60)
  plug(r "${replaced}" 60)
  plug(u "${undone}" 60)
  plug(n "${newone}" 60)
  plug(u2 "${undone2}" 60)
  check("${name}: before, the Scribe holds A.wav with its edited note" b_audio MATCHES "/A\\.wav$" AND b_notes EQUAL 1)
  check("${name}: a drop on the window's left side replaces its audio (B.wav), no other channel" r_audio MATCHES "/B\\.wav$" AND replaced_count EQUAL 1)
  math(EXPR want "${before_undo} + 1")
  check("${name}: the replace is one undo step (${before_undo} -> ${replaced_undo})" replaced_undo EQUAL want)
  check("${name}: undo brings A.wav and its edited note back" u_audio MATCHES "/A\\.wav$" AND u_notes EQUAL 1)
  check("${name}: a drop on the right side makes a new Scribe playing C.wav" newone_count EQUAL 2 AND newone MATCHES "audio [^\n]*/C\\.wav")
  check("${name}: ... and leaves the first as it was" n_audio MATCHES "/A\\.wav$" AND n_notes EQUAL 1)
  check("${name}: undo removes the new Scribe" undone2_count EQUAL 1 AND u2_audio MATCHES "/A\\.wav$")
  foreach(s hover_replace hover_new)
    check("${name}: picture ${s}" EXISTS "${dir}/${s}.ppm")
  endforeach()
endforeach()

# ---- the channel rack row (Studio)
set(dir "${OUT}/rack")
run("${dir}" studio rgeo "8 toasts clear\n10 rack\n12 quit discard\n" --rack steps16,w1300,h560)
string(REGEX MATCH "geom originX ([0-9.]+) row0Y ([0-9.]+) viewX0 [-0-9.]+ graphY [-0-9.]+ rowPitch ([0-9.]+)" _ "${rgeo_out}")
set(g1 "${CMAKE_MATCH_1}")
set(g2 "${CMAKE_MATCH_2}")
set(g3 "${CMAKE_MATCH_3}")
string(REGEX REPLACE "\\..*" "" ox "${g1}")
string(REGEX REPLACE "\\..*" "" oy "${g2}")
string(REGEX REPLACE "\\..*" "" pitch "${g3}")
if(ox STREQUAL "" OR pitch STREQUAL "")
  check("rack: geometry reported" FALSE)
else()
  math(EXPR y "${oy} + ${nch} * ${pitch}")   # the Scribe's row (the last)
  math(EXPR xl "${ox} + 160")
  math(EXPR xl2 "${xl} + 4")
  string(REGEX MATCH "rowRight ([0-9]+)" _ "${rgeo_out}")
  math(EXPR xr "${CMAKE_MATCH_1} - 40")  # the row's right half, inside the row
  math(EXPR xr2 "${xr} - 4")
  run("${dir}" studio rdrops
"8 toasts clear
20 scribe before
24 move ${xl} ${y}
26 dragenter ${xl} ${y} \"${OUT}/B.wav\"
28 dragmove ${xl2} ${y}
30 dragmove ${xl2} ${y}
31 shot \"${dir}/row_replace.ppm\"
32 drop ${xl2} ${y}
40 scribe replaced
42 undo
46 scribe undone
50 move ${xr} ${y}
52 dragenter ${xr} ${y} \"${OUT}/C.wav\"
54 dragmove ${xr2} ${y}
56 dragmove ${xr2} ${y}
57 shot \"${dir}/row_new.ppm\"
58 drop ${xr2} ${y}
70 scribe newone
72 undo
76 move ${xl} ${y}
78 dragenter ${xl} ${y} \"${OUT}/B.wav\"
80 dragmove ${xl2} ${y}
82 dragmove ${xl2} ${y}
84 drop ${xl2} ${y}
90 scribe plain
94 move ${xr} ${y}
96 dragenter ${xr} ${y} \"${OUT}/D.wav\"
98 dragmove ${xr2} ${y}
100 dragmove ${xr2} ${y}
101 shot \"${dir}/row_plain.ppm\"
102 drop ${xr2} ${y}
110 scribe plainloaded
114 quit discard
" --rack steps16,w1300,h560)
  set(o "${rdrops_out}")
  foreach(t before replaced undone newone plain plainloaded)
    stateblock(${t} "${o}" ${t})
  endforeach()
  plug(r "${replaced}" 60)
  plug(u "${undone}" 60)
  plug(n "${newone}" 60)
  plug(pl "${plainloaded}" 60)
  plug(p0 "${plain}" 60)
  check("rack: the row's left side replaces the Scribe's audio (it stays a Scribe)" r_audio MATCHES "/B\\.wav$" AND replaced_count EQUAL 1)
  math(EXPR want "${before_undo} + 1")
  check("rack: one undo step (${before_undo} -> ${replaced_undo})" replaced_undo EQUAL want)
  check("rack: undo brings A.wav and its edit back" u_audio MATCHES "/A\\.wav$" AND u_notes EQUAL 1)
  check("rack: the row's right side makes a new Scribe with C.wav, the first kept" newone_count EQUAL 2 AND n_audio MATCHES "/A\\.wav$" AND n_notes EQUAL 1)
  check("rack: after undo and a replace the Scribe holds B.wav without edits" p0_audio MATCHES "/B\\.wav$" AND plain_count EQUAL 1)
  check("rack: a drop on a Scribe without edits just loads, even on the row's right side" pl_audio MATCHES "/D\\.wav$" AND plainloaded_count EQUAL 1)
endif()

message(STATUS "${passes} passed, ${failures} failed")
if(failures GREATER 0)
  message(FATAL_ERROR "${failures} failure(s)")
endif()
