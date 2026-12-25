# Gridline: 0.8.0 Scribe hand-feel (c080-scribe-ux), the note canvas in the running app driven by a real pointer,
# in Studio and the Tracker, and Studio again in Light and at interface scale 2. Runs the
# app hidden (isolated config and HOME, SDL's dummy audio driver) on the test song with a synthetic sung phrase
# as audio clip 70 (as k84_scribe_canvas_app). In each run, "scribe probe" reads what the canvas showed:
#   1. right after opening, the canvas's own undo does not offer to take back the opening itself;
#   2. the cursor tells what a press does: move (Select), sideways (Time), up and down (Drift), a hand (Split),
#      and Split draws the cut line under the pointer;
#   3. a pitch drag shorter than half a row: the body stays on its semitone, an outline follows the pointer;
#   4. the Select tool moves a note in time when the drag goes sideways (one undo step, its pitch stays);
#   5. the Time tool into the next note: the note it ran into is named and the label says why it stopped;
#   6. a Drift drag shows the resulting amount beside the note;
#   7. a pitch drag held above the canvas scrolls the view up, and the note stays in view, under the pointer;
#      the canvas reads the clip's notes from their text at most once a frame (no re-read per edit);
#   8. Shift + wheel cannot scroll far before the clip's start;
#   9. a click on note 1, then Shift + click on note 4: notes 1 to 4 are selected;
#  10. the keys name every semitone at a comfortable row height;
#  11. playing from before the clip: the edge of the canvas shows where the song position is.
#   cmake -DAPP=<gridline-app> -DTESTBIN=<gridline_test_scribe_link> -DDEMO=<test_song.gridline.json> -DOUT=<dir> -P c080_scribe_ux_app.cmake
cmake_minimum_required(VERSION 3.19)
set(ENV{GRIDLINE_DEV_SCRIBE} "1")  # Scribe is public in 0.8.0; kept so these runs still offer it if it is held again (src/core/HeldFeatures.h)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(failures 0)
function(fail msg)
  message(SEND_ERROR "FAIL: ${msg}")
  math(EXPR f "${failures} + 1")
  set(failures ${f} PARENT_SCOPE)
endfunction()
# A probe's first line (tag) and its "more" line, joined.
function(probeof out tag text)
  set(r "")
  if(text MATCHES "scribe probe ${tag} pointer ([^\n]*)\n")
    set(r "${CMAKE_MATCH_1}")
  endif()
  if(text MATCHES "scribe probe ${tag} more ([^\n]*)\n")
    set(r "${r} ${CMAKE_MATCH_1}")
  endif()
  set(${out} "${r}" PARENT_SCOPE)
endfunction()
function(field out key line)
  set(v "")
  if(line MATCHES " ${key} ([^ ]+)")
    set(v "${CMAKE_MATCH_1}")
  endif()
  set(${out} "${v}" PARENT_SCOPE)
endfunction()
# Float text -> hundredths (integer).
function(cent out v)
  if(v MATCHES "^(-?)([0-9]+)\\.([0-9])([0-9]?)")
    set(d "${CMAKE_MATCH_4}")
    if(d STREQUAL "")
      set(d 0)
    endif()
    math(EXPR r "${CMAKE_MATCH_2} * 100 + ${CMAKE_MATCH_3} * 10 + ${d}")
    if(CMAKE_MATCH_1 STREQUAL "-")
      math(EXPR r "0 - ${r}")
    endif()
    set(${out} ${r} PARENT_SCOPE)
  else()
    set(${out} "" PARENT_SCOPE)
  endif()
endfunction()
# Note `i` of clip 70 after "scribe state <tag>": pitch (text) and its time offsets o0 o1.
function(noteat prefix tag i text)
  set(${prefix}_ok 0 PARENT_SCOPE)
  string(FIND "${text}" "scribe state ${tag}\n" at)
  if(at LESS 0)
    return()
  endif()
  string(SUBSTRING "${text}" ${at} -1 rest)
  if(rest MATCHES "scribe clip 70 note ${i} [^ ]+ on [01] pitch ([-0-9.]+) orig [-0-9.]+ t [0-9]+ [0-9]+ o ([-0-9]+) ([-0-9]+)")
    set(${prefix}_ok 1 PARENT_SCOPE)
    set(${prefix}_pitch "${CMAKE_MATCH_1}" PARENT_SCOPE)
    set(${prefix}_o0 "${CMAKE_MATCH_2}" PARENT_SCOPE)
  endif()
  if(rest MATCHES "scribe undo ([0-9]+)")
    set(${prefix}_undo "${CMAKE_MATCH_1}" PARENT_SCOPE)
  endif()
endfunction()
# The drawn body of note `i` (1-based, as drawn) after a probe: top and bottom (screen px, text).
function(bodyof prefix tag i text)
  set(${prefix}_ok 0 PARENT_SCOPE)
  string(FIND "${text}" "scribe probe ${tag} pointer" at)
  if(at LESS 0)
    return()
  endif()
  string(SUBSTRING "${text}" ${at} -1 rest)
  string(REGEX MATCHALL "scribe drawn [^ ]+ [-0-9.]+ [-0-9.]+ [-0-9.]+ [-0-9.]+" lines "${rest}")
  list(LENGTH lines n)
  if(n LESS i)
    return()
  endif()
  math(EXPR k "${i} - 1")
  list(GET lines ${k} ln)
  string(REGEX MATCH "scribe drawn [^ ]+ ([-0-9.]+) ([-0-9.]+) ([-0-9.]+) ([-0-9.]+)" _m "${ln}")
  set(${prefix}_ok 1 PARENT_SCOPE)
  set(${prefix}_y0 "${CMAKE_MATCH_2}" PARENT_SCOPE)
  set(${prefix}_y1 "${CMAKE_MATCH_4}" PARENT_SCOPE)
endfunction()

set(kLayouts "studio;tracker;studio;studio")
set(kNames "Studio;Tracker;Studio Light;Studio at scale 2")
set(kDirs "studio;tracker;light;scale2")
set(kFlags ";;--light;--ui-scale 2")
set(kSizes "1440x900;1440x900;1440x900;2560x1600")
foreach(li RANGE 3)
  list(GET kLayouts ${li} lay)
  list(GET kNames ${li} layName)
  list(GET kDirs ${li} dname)
  list(GET kFlags ${li} flags)
  list(GET kSizes ${li} size)
  separate_arguments(flags)
  set(f0 ${failures})
  set(dir "${OUT}/${dname}")
  file(MAKE_DIRECTORY "${dir}/cfg/gridline" "${dir}/home")
  execute_process(COMMAND "${TESTBIN}" --write-voice "${dir}/Voice.wav" 4 0 RESULT_VARIABLE vrc)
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
"6 atitem \"Note edits\"
9 atitem \"Edit notes\"
11 down 0
13 up 0
14 waitfor scribe-seeded:70 90
18 scribe seeded
19 scribe snap semitone
20 scribe preview off
21 scribe probe open
22 shot \"${dir}/open.ppm\"
23 atitem \"scribe note 2\"
25 scribe probe cur-select
26 scribe tool time
28 scribe probe cur-time
29 scribe tool drift
31 scribe probe cur-drift
32 scribe tool split
34 scribe probe cur-split
35 shot \"${dir}/split-hover.ppm\"
36 scribe tool select
37 atitem \"scribe note 4\"
39 down 0
41 atitem \"scribe note 4\" 0 -8
43 scribe probe ghost
44 shot \"${dir}/ghost.ppm\"
45 up 0
47 scribe before-time
48 atitem \"scribe note 1\"
50 down 0
52 atitem \"scribe note 1\" -40 0
54 up 0
57 scribe seltime
60 scribe tool time
61 atitem \"scribe note 1\"
63 down 0
65 atitem \"scribe note 1\" 700 0
67 scribe probe block
68 shot \"${dir}/block.ppm\"
69 up 0
72 scribe after-block
75 scribe tool drift
76 atitem \"scribe note 3\"
78 down 0
80 atitem \"scribe note 3\" 0 -40
82 scribe probe field
83 shot \"${dir}/field.ppm\"
84 up 0
88 scribe tool select
89 scribe canvas
90 atitem \"scribe note 4\"
92 down 0
94 atitem \"scribe note 4\" 0 -2000
95 scribe probe scroll0
110 scribe probe scroll1
111 shot \"${dir}/scroll.ppm\"
112 up 0
117 scribe fit
120 atitem \"scribe note 1\"
121 mod shift 1
122 wheel 5
123 wheel 5
124 wheel 5
125 wheel 5
126 wheel 5
127 wheel 5
128 wheel 5
129 mod shift 0
131 scribe probe clamp
133 scribe fit
136 atitem \"scribe note 1\"
138 down 0
139 up 0
142 mod shift 1
143 atitem \"scribe note 4\"
145 down 0
146 up 0
147 mod shift 0
150 scribe probe range
151 shot \"${dir}/range.ppm\"
152 scribe select
154 key space
157 scribe probe play
158 shot \"${dir}/play.ppm\"
172 key space
175 quit discard
")
  set(ENV{GRIDLINE_CONFIG_HOME} "${dir}/cfg")
  set(ENV{HOME} "${dir}/home")
  set(ENV{SDL_AUDIODRIVER} "dummy")
  set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
  set(ENV{GRIDLINE_HIDE_PLUGINS} "all")
  set(ENV{GRIDLINE_CRASH_TEST_SENTINEL} "${dir}/sentinel")
  execute_process(COMMAND "${APP}" "${dir}/song.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size ${size} ${flags} --menu arrclip
                          --dev-input "${dir}/script.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 400)
  file(WRITE "${dir}/run.log" "${out}\n${err}")
  if(NOT rc EQUAL 0)
    fail("${layName}: gridline-app failed (${rc}): ${err}")
    continue()
  endif()
  if(NOT out MATCHES "scribe state seeded")
    fail("${layName}: the notes were never drawn")
    continue()
  endif()
  # 1. the canvas's own undo right after opening: nothing of the notes to undo yet
  probeof(p "open" "${out}")
  field(u undo "${p}")
  if(NOT u STREQUAL "0")
    fail("${layName}: right after opening, the canvas's undo offers to take back the opening itself (undo ${u})")
  endif()
  # 2. cursors (ImGuiMouseCursor: 2 move, 3 up/down, 4 sideways, 7 hand)
  foreach(pair "cur-select;2" "cur-time;4" "cur-drift;3" "cur-split;7")
    list(GET pair 0 tag)
    list(GET pair 1 want)
    probeof(p "${tag}" "${out}")
    field(cu cursor "${p}")
    if(NOT cu STREQUAL want)
      fail("${layName}: ${tag}: the cursor is ${cu} (want ${want})")
    endif()
  endforeach()
  probeof(p "cur-split" "${out}")
  field(cx cutx "${p}")
  if(cx STREQUAL "" OR cx MATCHES "^-")
    fail("${layName}: Split draws no cut line under the pointer (${cx})")
  endif()
  # 3. the outline follows the pointer while the body stays on its semitone (8 px up: under half a row)
  probeof(p "ghost" "${out}")
  field(g ghost "${p}")
  cent(gc "${g}")
  if("${gc}" STREQUAL "" OR gc GREATER -500 OR gc LESS -1100)
    fail("${layName}: a pitch drag of 8 px shows its outline ${g} px from the body (want about -8)")
  endif()
  # 4. Select, sideways: a move in time, one undo step, the pitch stays
  noteat(b0 before-time 1 "${out}")
  noteat(b1 seltime 1 "${out}")
  math(EXPR want "${b0_undo} + 1")
  if(NOT b1_ok OR b1_o0 EQUAL 0 OR NOT b1_pitch STREQUAL b0_pitch OR NOT b1_undo EQUAL want)
    fail("${layName}: a sideways Select drag did not move note 1 in time (o0 ${b1_o0}, pitch ${b0_pitch} -> ${b1_pitch}, undo ${b0_undo} -> ${b1_undo})")
  endif()
  # 5. the Time tool into the next note: named, and said
  probeof(p "block" "${out}")
  field(bl blocker "${p}")
  if(bl STREQUAL "-" OR bl STREQUAL "")
    fail("${layName}: the Time tool ran into the next note without showing which")
  endif()
  if(NOT out MATCHES "scribe probe block pointer [^\n]* label \"[^\"]*next note[^\"]*\"")
    fail("${layName}: the label beside the note does not say the next note stopped it")
  endif()
  # 6. the Drift drag's amount beside the note
  if(NOT out MATCHES "scribe probe field pointer [^\n]* label \"[^\"]*[0-9]+ %\"")
    fail("${layName}: a Drift drag shows no amount beside the note")
  endif()
  # 7. held above the canvas: the view scrolls up and the note stays in view
  probeof(p0 "scroll0" "${out}")
  probeof(p1 "scroll1" "${out}")
  field(t0 top "${p0}")
  field(t1 top "${p1}")
  cent(t0c "${t0}")
  cent(t1c "${t1}")
  field(r0 parses "${p0}")
  field(r1 parses "${p1}")
  if("${t0c}" STREQUAL "" OR "${t1c}" STREQUAL "" OR NOT t1c GREATER t0c)
    fail("${layName}: a pitch drag held above the canvas did not scroll the view (top ${t0} -> ${t1})")
  endif()
  if(out MATCHES "scribe canvas clip:70 [^\n]* rect [-0-9]+ ([-0-9]+) [-0-9]+ ([-0-9]+)")
    set(cy0 "${CMAKE_MATCH_1}")
    set(cy1 "${CMAKE_MATCH_2}")
    bodyof(n4 scroll1 4 "${out}")
    if(NOT n4_ok)
      fail("${layName}: note 4 is not drawn while the view scrolls after it")
    else()
      cent(a "${n4_y1}")
      math(EXPR lim "${cy0} * 100 + 200")
      if(a LESS lim)
        fail("${layName}: the dragged note left the canvas (its bottom at ${n4_y1}, the canvas from ${cy0})")
      endif()
    endif()
  endif()
  if(NOT "${r0}" STREQUAL "" AND NOT "${r1}" STREQUAL "")
    math(EXPR dr "${r1} - ${r0}")
    if(dr GREATER 18)
      fail("${layName}: the canvas read the clip's notes from text ${dr} times in 15 frames of a drag (want at most one a frame)")
    endif()
  endif()
  # 8. the view stays near the clip
  probeof(p "clamp" "${out}")
  field(x0 x0 "${p}")
  cent(x0c "${x0}")
  if("${x0c}" STREQUAL "" OR x0c LESS -200)
    fail("${layName}: Shift + wheel scrolled ${x0} s before the clip's start")
  endif()
  # 9. range selection
  probeof(p "range" "${out}")
  field(sn sel "${p}")
  if(NOT sn STREQUAL "4")
    fail("${layName}: a click on note 1 then Shift + click on note 4 selected ${sn} notes (want 4)")
  endif()
  # 10. names on the keys: more than the C rows
  probeof(p "open" "${out}")
  field(kl keylabels "${p}")
  if("${kl}" STREQUAL "" OR kl LESS 6)
    fail("${layName}: the keys name ${kl} rows (want every semitone at this row height)")
  endif()
  # 11. the song position before the clip: the canvas's left edge marks it
  probeof(p "play" "${out}")
  field(pm playmark "${p}")
  if(NOT pm STREQUAL "-1")
    fail("${layName}: playing from before the clip shows no mark at the canvas's left edge (playmark ${pm})")
  endif()
  foreach(shot open split-hover ghost block field scroll range play)
    if(NOT EXISTS "${dir}/${shot}.ppm")
      fail("${layName}: no picture ${shot}")
    endif()
  endforeach()
  if(failures EQUAL f0)
    message(STATUS "ok - ${layName}: undo scope, cursors, cut line, drag outline, Select moves in time, blocked time move, "
                   "drift readout, scroll while dragging, view kept near the clip, range select, key names, playhead mark")
  endif()
endforeach()
if(failures GREATER 0)
  message(FATAL_ERROR "${failures} failure(s)")
endif()
