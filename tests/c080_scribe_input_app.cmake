# Gridline 0.8.0 (Scribe phase B, K-486 1.1): audio from every source dropped on a Scribe, in the running app, in
# Studio and the Tracker and in Studio Light and at interface scale 2. Runs the app hidden
# (isolated config and HOME, SDL's dummy audio driver, off-screen, the dev pointer's drag and drop) on the test song
# plus a Scribe channel (id 60) holding A.wav with a note moved up a whole tone (a Scribe with note edits), its
# window open, and an audio clip source channel (id 61, "Take", E.wav) with its clip on the playlist.
#   window: three files on its left side ("Replace the audio"): the Scribe plays B.wav and two new Scribes right
#           below it play C.wav and D.wav, in the drop's order, as one undo step; undo brings A.wav and the edit
#           back. Two files on its right side: two new Scribes, the first one kept. A MIDI file and a folder are
#           refused and the hint says why. A promised file (a download, a file another program writes on drop)
#           loads once it is here. The playlist picker's clip source loads (its file).
#   row (Studio's channel rack): three files on the Scribe row: new Scribes below it, never Samplers; the clip
#           source on the row's right side ("New Scribe") makes a new Scribe and keeps the first; a channel row
#           (Take) dragged onto the Scribe's window loads the file that channel plays.
# "scribe <tag>" prints each Scribe's audio and notes (in channel order) and the undo position; "hint" the hint.
#   cmake -DAPP=<gridline-app> -DTESTBIN=<gridline_test_scribe_link> -DSONGBIN=<gridline_test_scribe_song>
#         -DDEMO=<test_song.gridline.json> -DOUT=<dir> [-DSHOTS=<dir>] -P c080_scribe_input_app.cmake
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

foreach(f A B C D E)
  execute_process(COMMAND "${TESTBIN}" --write-voice "${OUT}/${f}.wav" 2 RESULT_VARIABLE vrc)
  if(NOT vrc EQUAL 0)
    message(FATAL_ERROR "could not write the test voice ${f}")
  endif()
endforeach()
file(MAKE_DIRECTORY "${OUT}/promised" "${OUT}/Vocals")
file(COPY "${OUT}/B.wav" DESTINATION "${OUT}/promised")
file(RENAME "${OUT}/promised/B.wav" "${OUT}/promised/Fetched.wav")
file(WRITE "${OUT}/tune.mid" "MThd")
execute_process(COMMAND "${SONGBIN}" --write-edited-model "${OUT}/model.json" RESULT_VARIABLE mrc)
if(NOT mrc EQUAL 0)
  message(FATAL_ERROR "could not write the edited model")
endif()
file(READ "${OUT}/model.json" model)
file(READ "${DEMO}" demo)  # a copy: never the fixture itself
string(JSON nch LENGTH "${demo}" channels)
math(EXPR takeIndex "${nch} + 1")
string(JSON demo SET "${demo}" channels ${nch} "{\"color\": 5219296, \"id\": 60, \"mixerTrack\": 0, \"name\": \"Lead vocal\", \"plugin\": {\"type\": \"gl.scribe\", \"data\": \"${OUT}/A.wav\", \"params\": [], \"model\": ${model}}}")
string(JSON demo SET "${demo}" channels ${takeIndex} "{\"color\": 4219296, \"id\": 61, \"mixerTrack\": 0, \"name\": \"Take\", \"audioClip\": true, \"plugin\": {\"type\": \"gl.sampler\", \"data\": \"${OUT}/E.wav\", \"params\": []}}")
string(JSON ncl LENGTH "${demo}" playlist)
string(JSON demo SET "${demo}" playlist ${ncl} "{\"id\": 70, \"kind\": \"audio\", \"source\": 61, \"track\": 7, \"start\": 384, \"length\": 384, \"pattern\": 0, \"gain\": 1.0}")
string(REGEX REPLACE "\"nextId\": *[0-9]+" "\"nextId\": 100" demo "${demo}")
file(WRITE "${OUT}/song.gridline.json" "${demo}")

# The plugin lines of a state block, in channel order: "<id>:<notes>:<audio file name>|..."
function(stateblock var out tag)
  string(REGEX MATCH "scribe state ${tag}\n(scribe (plugin|clip|plain) [^\n]*\n)*scribe undo [0-9]+" blk "${out}")
  string(REGEX MATCH "scribe undo ([0-9]+)" _ "${blk}")
  set(${var}_undo "${CMAKE_MATCH_1}" PARENT_SCOPE)
  string(REGEX MATCHALL "scribe plugin [0-9]+ notes [0-9]+ phase [a-z]+ audio [^\n]*" ps "${blk}")
  set(list "")
  foreach(p ${ps})
    string(REGEX MATCH "scribe plugin ([0-9]+) notes ([0-9]+) phase [a-z]+ audio ([^\n]*)" _ "${p}")
    get_filename_component(fn "${CMAKE_MATCH_3}" NAME)
    string(APPEND list "${CMAKE_MATCH_1}:${CMAKE_MATCH_2}:${fn}|")
  endforeach()
  set(${var} "${list}" PARENT_SCOPE)
endfunction()
# The files of the Scribes in channel order (no ids, no notes): "A.wav|C.wav|"
function(files var blk)
  string(REGEX REPLACE "[0-9]+:[0-9]+:" "" f "${blk}")
  set(${var} "${f}" PARENT_SCOPE)
endfunction()

function(run dir lay tag script)
  file(MAKE_DIRECTORY "${dir}/cfg/gridline" "${dir}/home")
  file(WRITE "${dir}/cfg/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layout\": \"${lay}\", \"keys.profile\": \"${lay}\", \"ui.menuStyle\": \"${lay}\"}}\n")
  set(ENV{GRIDLINE_CONFIG_HOME} "${dir}/cfg")
  set(ENV{HOME} "${dir}/home")
  set(ENV{GRIDLINE_CRASH_TEST_SENTINEL} "${dir}/sentinel")
  file(WRITE "${dir}/${tag}.txt" "${script}")
  execute_process(COMMAND "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --no-update-check --fixed-dt 16 ${ARGN} --dev-input "${dir}/${tag}.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE err TIMEOUT 300)
  file(WRITE "${dir}/${tag}.log" "${o}\n${err}")
  if(NOT rc EQUAL 0)
    message(STATUS "FAIL - ${tag}: gridline-app failed (${rc}): ${err}")
  endif()
  set(${tag}_out "${o}" PARENT_SCOPE)
endfunction()

# A hover over (x, y) of `files` (a list), a picture, a drop: dev-input lines from frame `f`.
# (drag commands are multiplied by the interface scale: at scale 2 they take half the window's pixels, `kDragDiv`)
function(dropat var f x y files shot)
  set(q "")
  foreach(p ${files})
    string(APPEND q " \"${p}\"")
  endforeach()
  math(EXPR f1 "${f} + 2")
  math(EXPR f2 "${f} + 4")
  math(EXPR f3 "${f} + 6")
  math(EXPR f4 "${f} + 7")
  math(EXPR f5 "${f} + 8")
  math(EXPR dx "${x} / ${kDragDiv}")
  math(EXPR dy "${y} / ${kDragDiv}")
  math(EXPR x2 "${dx} + 3")
  set(s "${f} move ${x} ${y}\n${f1} dragenter ${dx} ${dy}${q}\n${f2} dragmove ${x2} ${dy}\n${f3} dragmove ${x2} ${dy}\n${f4} hint\n")
  if(shot)
    string(APPEND s "${f4} shot \"${shot}\"\n")
  endif()
  string(APPEND s "${f5} drop ${x2} ${dy}\n")
  set(${var} "${s}" PARENT_SCOPE)
endfunction()

# ---- the window: Studio, the Tracker, Light, scale 2
set(kLayouts "studio;tracker;studio;studio")
set(kNames "Studio;Tracker;Studio Light;Studio at scale 2")
set(kDirs "studio;tracker;light;scale2")
set(kFlags ";;--light;--ui-scale 2")
set(kSizes "1440x900;1440x900;1440x900;2560x1600")
foreach(li RANGE 3)
  list(GET kLayouts ${li} lay)
  list(GET kNames ${li} name)
  list(GET kDirs ${li} dname)
  list(GET kFlags ${li} flags)
  list(GET kSizes ${li} size)
  separate_arguments(flags)
  set(kDragDiv 1)
  if(dname STREQUAL "scale2")
    set(kDragDiv 2)
  endif()
  set(dir "${OUT}/${dname}")
  run("${dir}" ${lay} geo "8 toasts clear\n30 scribe canvas\n32 quit discard\n" --size ${size} ${flags} --chan ${nch})
  string(REGEX MATCH "scribe canvas chan:60 [^\n]* rect ([-0-9.]+) ([-0-9.]+) ([-0-9.]+) ([-0-9.]+)" _m "${geo_out}")
  if(NOT _m)
    check("${name}: the Scribe window is open" FALSE)
    continue()
  endif()
  set(m1 "${CMAKE_MATCH_1}")
  set(m2 "${CMAKE_MATCH_2}")
  set(m3 "${CMAKE_MATCH_3}")
  set(m4 "${CMAKE_MATCH_4}")
  foreach(k 1 2 3 4)
    string(REGEX REPLACE "\\..*" "" c${k} "${m${k}}")
  endforeach()
  math(EXPR y "(${c2} + ${c4}) / 2")
  math(EXPR xl "${c1} + 60")
  math(EXPR xr "(${c1} + ${c3}) / 2 + 150")  # (the right half, inside the window: a docked canvas may reach past it)
  if(kDragDiv EQUAL 2)  # (at scale 2 the canvas reports interface units: a quarter and three quarters across the 2560 px window)
    math(EXPR y "(${c2} + ${c4}) / 2")
    set(xl 640)
    set(xr 1700)
  endif()
  set(shots "${dir}")
  dropat(d1 20 ${xl} ${y} "${OUT}/B.wav;${OUT}/C.wav;${OUT}/D.wav" "${shots}/multi_replace.ppm")
  dropat(d2 60 ${xr} ${y} "${OUT}/C.wav;${OUT}/D.wav" "${shots}/multi_new.ppm")
  dropat(d3 100 ${xl} ${y} "${OUT}/tune.mid" "${shots}/refused_midi.ppm")
  dropat(d4 120 ${xl} ${y} "${OUT}/Vocals" "")
  dropat(d5 140 ${xl} ${y} "promise:${OUT}/promised/Fetched.wav" "")
  dropat(d6 200 ${xr} ${y} "clipsrc:${takeIndex}" "${shots}/clipsrc_new.ppm")
  run("${dir}" ${lay} drops
"8 toasts clear
16 scribe before
${d1}40 scribe multi
42 undo
46 scribe undone
${d2}80 scribe multinew
82 undo
86 scribe undone2
${d3}110 scribe midi
${d4}130 scribe folder
${d5}190 scribe promised
192 undo
196 scribe undone3
${d6}220 scribe clipsrc
230 quit discard
" --size ${size} ${flags} --chan ${nch})
  set(o "${drops_out}")
  foreach(t before multi undone multinew undone2 midi folder promised undone3 clipsrc)
    stateblock(${t} "${o}" ${t})
  endforeach()
  # (each hint by its frame: a hint may hold a ";", which a CMake list would split)
  string(REGEX MATCH "hint frame 27: [^\n]*" h1 "${o}")
  string(REGEX MATCH "hint frame 107: [^\n]*" h3 "${o}")
  string(REGEX MATCH "hint frame 127: [^\n]*" h4 "${o}")
  check("${name}: before, one Scribe with A.wav and its edited note" before STREQUAL "60:1:A.wav|")
  files(mf "${multi}")
  check("${name}: three files on the left side: B.wav replaces A.wav, C.wav and D.wav become new Scribes right below (${multi})"
        mf STREQUAL "B.wav|C.wav|D.wav|" AND multi MATCHES "^60:")
  math(EXPR want "${before_undo} + 1")
  check("${name}: ... as one undo step (${before_undo} -> ${multi_undo})" multi_undo EQUAL want)
  check("${name}: ... the hint says so (${h1})" h1 MATCHES "replace the audio of Lead vocal with B[.]wav .*undo brings them back.*2 new Scribes below it")
  check("${name}: undo brings A.wav and its edit back, the new Scribes go" undone STREQUAL "60:1:A.wav|")
  files(nf "${multinew}")
  check("${name}: two files on the right side: two new Scribes below, the first kept (${multinew})" nf STREQUAL "A.wav|C.wav|D.wav|" AND multinew MATCHES "^60:1:A[.]wav[|]")
  check("${name}: undo removes both" undone2 STREQUAL "60:1:A.wav|")
  check("${name}: a MIDI file is refused (${h3})" midi STREQUAL "60:1:A.wav|" AND h3 MATCHES "Scribe finds notes in audio files: tune[.]mid is not one")
  check("${name}: a folder is refused (${h4})" folder STREQUAL "60:1:A.wav|" AND h4 MATCHES "Scribe takes audio files, not folders")
  check("${name}: a promised file loads once it is here (${promised})" promised MATCHES "^60:[0-9]+:Fetched[^|]*[.]wav[|]$")
  check("${name}: undo of the promised file" undone3 STREQUAL "60:1:A.wav|")
  check("${name}: the playlist picker's clip source on the right side: a new Scribe with its file (${clipsrc})" clipsrc MATCHES "^60:1:A[.]wav[|][0-9]+:[0-9]+:E[.]wav[|]$")
  foreach(s multi_replace multi_new refused_midi clipsrc_new)
    check("${name}: picture ${s}" EXISTS "${shots}/${s}.ppm")
  endforeach()
endforeach()

# ---- the channel rack row and a row dragged onto the window (Studio)
set(kDragDiv 1)
set(dir "${OUT}/rack")
run("${dir}" studio rgeo "8 toasts clear\n10 rack\n14 quit discard\n" --size 1440x900 --rack steps16,w1300,h560)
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
  math(EXPR y "${oy} + ${nch} * ${pitch}")   # the Scribe's row
  math(EXPR ytake "${oy} + ${takeIndex} * ${pitch}")   # the Take row
  math(EXPR xl "${ox} + 160")
  string(REGEX MATCH "rowRight ([0-9]+)" _ "${rgeo_out}")
  math(EXPR xr "${CMAKE_MATCH_1} - 44")
  dropat(r1 20 ${xl} ${y} "${OUT}/B.wav;${OUT}/C.wav;${OUT}/D.wav" "${dir}/row_multi.ppm")
  dropat(r2 60 ${xr} ${y} "clipsrc:${takeIndex}" "${dir}/row_clipsrc_new.ppm")
  run("${dir}" studio rdrops
"8 toasts clear
16 scribe before
${r1}40 scribe multi
42 undo
46 scribe undone
${r2}80 scribe clipsrc
82 undo
86 scribe undone2
88 quit discard
" --size 1440x900 --rack steps16,w1300,h560)
  # a channel row (Take, which plays E.wav) dragged by its name onto the Scribe's window (its canvas, below the
  # floating rack (in front, after the window query), on its left half)
  math(EXPR namex "${ox} + 172")
  run("${dir}" studio chdrag
"8 toasts clear
10 windowat Lead 860 60
14 scribe before
20 move ${namex} ${ytake}
22 down 0
24 move ${namex} ${y}
26 move 600 ${y}
28 move 560 700
30 move 600 760
32 move 600 760
34 move 600 760
35 hint
35 shot \"${dir}/channel_row.ppm\"
36 up 0
46 scribe chanrow
48 undo
52 scribe undone
54 quit discard
" --size 1440x900 --rack steps16,w1300,h560 --chan ${nch})
  set(o "${chdrag_out}")
  foreach(t before chanrow undone)
    stateblock(c_${t} "${o}" ${t})
  endforeach()
  string(REGEX MATCH "hint frame 35: [^\n]*" hc "${o}")
  check("window: a channel row dragged onto the Scribe's window loads the file it plays (${c_chanrow}; ${hc})" c_chanrow MATCHES "^60:[0-9]+:E[.]wav[|]$")
  check("window: ... one undo step" c_undone STREQUAL "60:1:A.wav|")
  set(o "${rdrops_out}")
  foreach(t before multi undone clipsrc undone2)
    stateblock(${t} "${o}" ${t})
  endforeach()
  files(mf "${multi}")
  check("rack: three files on the Scribe row: B.wav loads, C.wav and D.wav become new Scribes below, never Samplers (${multi})"
        mf STREQUAL "B.wav|C.wav|D.wav|")
  math(EXPR want "${before_undo} + 1")
  check("rack: one undo step (${before_undo} -> ${multi_undo})" multi_undo EQUAL want)
  check("rack: undo brings A.wav and its edit back" undone STREQUAL "60:1:A.wav|")
  check("rack: the clip source on the row's New side makes a new Scribe and keeps the first (${clipsrc})" clipsrc MATCHES "^60:1:A[.]wav[|][0-9]+:[0-9]+:E[.]wav[|]$")
  check("rack: undo" undone2 STREQUAL "60:1:A.wav|")
endif()

message(STATUS "${passes} passed, ${failures} failed")
if(failures GREATER 0)
  message(FATAL_ERROR "${failures} failure(s)")
endif()
