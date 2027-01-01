# Gridline: K-84 phase 6, the Scribe note canvas in the running app, in Studio and the
# Tracker, driven by a real pointer. Runs the app hidden (isolated config and HOME, SDL's dummy
# audio driver, off-screen 1440x900) on the test song with a sampler channel playing a synthetic sung
# phrase (written by the unit test binary) as an audio clip (id 70), the clip's menu pinned open. In each
# of the three runs the script:
#   1. opens the clip's notes ("Note edits" > "Edit notes"); the notes are found and drawn;
#   2. drags note 2 up 2 semitones with the pointer (snap off): one undo step, and the clip plays the take;
#   3. undo: note 2 is back at its sung pitch;
#   4. the split tool, a click on note 3: one note more, the two halves meet;
#   5. a click on note 1 and Delete: it is silenced (kept); "Show deleted" and the card's "Restore note"
#      bring it back;
#   5b. snap Semitone, a double-click on note 4: it is centred on its semitone (one undo step);
#   5c. with note 3 selected the note card covers none of the selected notes;
#   5d. the Vibrato tool's double-click takes note 2's vibrato out; with note 2 selected (the canvas has the
#       focus) Ctrl+C and Ctrl+V are the canvas's: they copy its edits onto note 5 (one undo step). With no
#       note selected they are the app's own Copy and Paste again (the canvas does not take them);
#   5e. "Correct..." previews (one undo step); an undo from outside the panel takes the preview back
#       cleanly: the panel closes and the notes are as before it opened;
#   6. "Correct..." again (snap Scale, centre 100 %, nothing selected) and Apply: every note lands on the
#      scale, at the singer's own tuning.
# A third run sings 30 cents sharp: Scribe reads the singer's A4 (about 447.7 Hz), and every check of a
# note on its semitone or scale is made at that offset.
# Each edit is checked to be one undo step. "scribe <tag>" prints the clip's link state and its notes.
#   cmake -DAPP=<gridline-app> -DTESTBIN=<gridline_test_scribe_link> -DDEMO=<test_song.gridline.json> -DOUT=<dir> -P k84_scribe_canvas_app.cmake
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
# "62.312" -> 62312 (the dev lines print three decimals)
function(milli out v)
  string(REPLACE "." "" m "${v}")
  # (leading zeros off: "0.300" -> "0300" -> 300; REGEX REPLACE would re-anchor ^ after each match)
  string(REGEX MATCH "^(-?)0*([0-9]+)$" _m "${m}")
  set(${out} "${CMAKE_MATCH_1}${CMAKE_MATCH_2}" PARENT_SCOPE)
endfunction()
# The state block after "scribe state <tag>" (up to its "scribe undo N" line), and N.
function(stateblock out undo tag text)
  # (a regex over the whole output would run on to the last block: cut at the first undo line after it)
  string(FIND "${text}" "scribe state ${tag}\n" at)
  if(at LESS 0)
    set(${out} "" PARENT_SCOPE)
    set(${undo} "" PARENT_SCOPE)
    return()
  endif()
  string(SUBSTRING "${text}" ${at} -1 rest)
  string(FIND "${rest}" "scribe undo " u)
  if(u LESS 0)
    set(${out} "" PARENT_SCOPE)
    set(${undo} "" PARENT_SCOPE)
    return()
  endif()
  string(SUBSTRING "${rest}" ${u} 40 tail)
  string(REGEX MATCH "^scribe undo ([0-9]+)" _u "${tail}")
  string(SUBSTRING "${rest}" 0 ${u} blk)
  set(${out} "${blk}scribe undo ${CMAKE_MATCH_1}" PARENT_SCOPE)
  set(${undo} "${CMAKE_MATCH_1}" PARENT_SCOPE)
endfunction()
# Note `i` of clip 70 in a block: on, pitch and orig (milli), t0, t1, vibrato (in hundredths).
function(noteof prefix blk i)
  if(blk MATCHES "scribe clip 70 note ${i} [^ ]+ on ([01]) pitch ([-0-9.]+) orig ([-0-9.]+) t ([0-9]+) ([0-9]+) o [-0-9]+ [-0-9]+ gain [-0-9.]+ drift [-0-9.]+ vib ([0-9.]+)")
    set(${prefix}_on ${CMAKE_MATCH_1} PARENT_SCOPE)
    set(t0 ${CMAKE_MATCH_4})
    set(t1 ${CMAKE_MATCH_5})
    set(vb ${CMAKE_MATCH_6})
    set(pm "${CMAKE_MATCH_2}")
    set(om "${CMAKE_MATCH_3}")
    milli(p "${pm}")
    milli(o "${om}")
    milli(vb "${vb}")
    set(${prefix}_pitch ${p} PARENT_SCOPE)
    set(${prefix}_orig ${o} PARENT_SCOPE)
    set(${prefix}_t0 ${t0} PARENT_SCOPE)
    set(${prefix}_t1 ${t1} PARENT_SCOPE)
    set(${prefix}_vib ${vb} PARENT_SCOPE)
    set(${prefix}_ok 1 PARENT_SCOPE)
  else()
    set(${prefix}_ok 0 PARENT_SCOPE)
  endif()
endfunction()
# Note `i` (1-based, in time order, as drawn) after "scribe probe <tag>": ok and its body's top and bottom (tenths of a px).
function(drawnof okOut y0Out y1Out text tag i)
  set(${okOut} 0 PARENT_SCOPE)
  string(FIND "${text}" "scribe probe ${tag} " at)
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
  string(REGEX MATCH "scribe drawn [^ ]+ [-0-9.]+ ([-0-9]+)\\.([0-9]) [-0-9.]+ ([-0-9]+)\\.([0-9])" _m "${ln}")
  set(${okOut} 1 PARENT_SCOPE)
  set(${y0Out} "${CMAKE_MATCH_1}${CMAKE_MATCH_2}" PARENT_SCOPE)
  set(${y1Out} "${CMAKE_MATCH_3}${CMAKE_MATCH_4}" PARENT_SCOPE)
endfunction()
function(countnotes out blk)
  string(REGEX MATCHALL "scribe clip 70 note [0-9]+ " all "${blk}")
  list(LENGTH all n)
  set(${out} ${n} PARENT_SCOPE)
endfunction()
# The tuning offset of a block (milli semitones from A4 = 440): "scribe clip 70 key K mask M ref R off O".
function(offsetof out blk)
  if(blk MATCHES "scribe clip 70 key [0-9]+ mask [0-9]+ ref [0-9.]+ off ([-0-9.]+)")
    milli(o "${CMAKE_MATCH_1}")
    set(${out} ${o} PARENT_SCOPE)
  else()
    set(${out} "" PARENT_SCOPE)
  endif()
endfunction()
# A pitch (milli) on a semitone of the tuning `off` (milli; within the dev line's rounding): ok 1|0 and the semitone.
function(ongrid okOut semiOut pitch off)
  math(EXPR adj "${pitch} - ${off}")
  math(EXPR frac "${adj} % 1000")
  math(EXPR semi "${adj} / 1000")
  if(frac GREATER_EQUAL 998)
    math(EXPR semi "${semi} + 1")
    set(frac 0)
  endif()
  if(frac LESS_EQUAL 2)
    set(${okOut} 1 PARENT_SCOPE)
  else()
    set(${okOut} 0 PARENT_SCOPE)
  endif()
  set(${semiOut} ${semi} PARENT_SCOPE)
endfunction()

set(kLayouts "studio;tracker;studio")
set(kNames "Studio;Tracker;Studio, the singer 30 cents sharp")
set(kDirs "studio;tracker;studio-sharp")
set(kDetune "0;0;0.3")
foreach(li RANGE 2)
  list(GET kLayouts ${li} lay)
  list(GET kNames ${li} layName)
  list(GET kDirs ${li} dname)
  list(GET kDetune ${li} detune)
  set(f0 ${failures})
  set(dir "${OUT}/${dname}")
  file(MAKE_DIRECTORY "${dir}/cfg/gridline" "${dir}/home")
  execute_process(COMMAND "${TESTBIN}" --write-voice "${dir}/Voice.wav" 4 ${detune} RESULT_VARIABLE vrc)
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
19 scribe snap off
20 scribe aim 2 2
21 scribe probe rest
22 shot \"${dir}/canvas.ppm\"
23 atitem \"scribe note 2\"
25 down 0
27 atitem \"scribe note 2\" 0 -6
28 scribe probe lag
29 atitem \"scribe aim\"
31 atitem \"scribe aim\"
33 up 0
34 waitfor scribe-take:70 120
38 scribe moved
39 shot \"${dir}/moved.ppm\"
41 undo
44 scribe undone
45 scribe select
46 scribe tool split
47 atitem \"scribe note 3\"
49 down 0
51 up 0
54 scribe split
55 scribe tool select
57 atitem \"scribe note 1\"
59 down 0
61 up 0
63 key delete
66 scribe deleted
67 scribe view deleted on
70 shot \"${dir}/deleted.ppm\"
71 atitem \"Restore note\"
73 down 0
75 up 0
78 scribe restored
79 scribe snap semitone
80 atitem \"scribe note 4\"
82 down 0
83 up 0
84 down 0
85 up 0
88 scribe centred
88 scribe probe tuned
89 scribe select 3
92 scribe overlays
93 shot \"${dir}/card.ppm\"
94 scribe select
95 scribe tool vibrato
96 atitem \"scribe note 2\"
98 down 0
99 up 0
100 down 0
101 up 0
104 scribe vibless
105 scribe tool select
106 atitem \"scribe note 2\"
108 down 0
110 up 0
113 scribe keys
114 mod ctrl 1
115 key c
117 mod ctrl 0
119 atitem \"scribe note 5\"
121 down 0
123 up 0
125 mod ctrl 1
126 key v
128 mod ctrl 0
131 scribe pasted
132 scribe select
135 scribe keys
136 scribe snap scale
138 atitem \"Correct...\"
140 down 0
142 up 0
145 scribe previewing
146 scribe overlays
147 undo
150 scribe correct page 0
151 scribe uncorrected
153 atitem \"Correct...\"
155 down 0
157 up 0
160 scribe correct page 0
161 shot \"${dir}/correctpanel.ppm\"
162 atitem \"Apply\"
164 down 0
166 up 0
169 scribe corrected
170 shot \"${dir}/corrected.ppm\"
173 scribe snap off
174 scribe select
176 scribe escbefore
177 atitem \"scribe note 5\"
179 down 0
181 atitem \"scribe note 5\" 0 -20
183 key escape
185 atitem \"scribe note 5\" 0 -40
187 up 0
190 scribe escafter
191 scribe probe escsel
223 atitem \"scribe note 5\"
225 mod shift 1
226 down 0
228 atitem \"scribe note 5\" 0 -20
230 up 0
231 mod shift 0
234 scribe fine
235 scribe probe finesel
236 scribe ref 440
239 scribe probe ref440
241 quit discard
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
  set(tags seeded moved undone split deleted restored centred vibless pasted previewing uncorrected corrected)
  foreach(tag ${tags})
    stateblock(${tag} u_${tag} ${tag} "${out}")
    if("${${tag}}" STREQUAL "")
      fail("${layName}: no state after '${tag}'")
    endif()
  endforeach()
  if(NOT failures EQUAL f0)
    continue()
  endif()
  set(uSeeded ${u_seeded})
  set(uMoved ${u_moved})
  set(uUndone ${u_undone})
  set(uSplit ${u_split})
  set(uDeleted ${u_deleted})
  set(uRestored ${u_restored})
  set(uCentred ${u_centred})
  set(uCorrected ${u_corrected})
  countnotes(nSeeded "${seeded}")
  if(nSeeded LESS 3 OR NOT seeded MATCHES "window 1")
    fail("${layName}: the notes were not found (${nSeeded}) or the window is not open:\n${seeded}")
    continue()
  endif()
  # the singer's tuning: 440 Hz, or (the sharp run) about 30 cents sharp
  offsetof(offm "${seeded}")
  if("${offm}" STREQUAL "")
    fail("${layName}: no tuning line:\n${seeded}")
    continue()
  endif()
  if(detune STREQUAL "0")
    if(NOT offm EQUAL 0)
      fail("${layName}: the singer sings at 440 Hz but the tuning is ${offm} millisemitones off")
    endif()
  elseif(offm LESS 280 OR offm GREATER 320)
    fail("${layName}: the singer sings 300 millisemitones sharp, Scribe reads ${offm}")
  endif()
  # 2. the drag: note 2 two semitones up, one undo step, the take plays
  noteof(a "${seeded}" 2)
  noteof(b "${moved}" 2)
  math(EXPR d "${b_pitch} - ${a_pitch}")
  if(NOT b_ok OR d LESS 1950 OR d GREATER 2050)
    fail("${layName}: dragging note 2 up 2 semitones moved it by ${d} millisemitones:\n${moved}")
  endif()
  # 2a. (c080-scribe-ux) no frame of lag: the frame the pointer moves 6 px up draws note 2 there already (the
  # edit is drawn the frame it is made, not the frame after, so the note never trails the pointer and its
  # pitch label never stands beside the old place)
  drawnof(r_ok r_y0 r_y1 "${out}" rest 2)
  drawnof(l_ok l_y0 l_y1 "${out}" lag 2)
  if(NOT r_ok OR NOT l_ok)
    fail("${layName}: no probe of note 2 before or inside the drag")
  else()
    math(EXPR dy "(${r_y0} + ${r_y1}) - (${l_y0} + ${l_y1})")  # twice the rise of its centre, in tenths of a px
    if(dy LESS 100 OR dy GREATER 140)
      fail("${layName}: the frame the pointer moved 6 px up drew note 2 ${dy}/20 px higher (a frame late when 0)")
    endif()
  endif()
  noteof(c "${moved}" 1)
  noteof(c0 "${seeded}" 1)
  if(NOT c_pitch EQUAL c0_pitch)
    fail("${layName}: the drag moved note 1 too")
  endif()
  math(EXPR want "${uSeeded} + 1")
  if(NOT uMoved EQUAL want)
    fail("${layName}: the drag is not one undo step (${uSeeded} -> ${uMoved})")
  endif()
  if(NOT moved MATCHES "scribe clip 70 linked 1 bypass 0 [^\n]* edited 1 take 1 plays [^\n]*/takes/[0-9a-f]+\\.wav")
    fail("${layName}: after the drag the clip does not play the edited take:\n${moved}")
  endif()
  # 3. undo
  noteof(u "${undone}" 2)
  if(NOT u_pitch EQUAL a_pitch OR NOT uUndone EQUAL uSeeded)
    fail("${layName}: undo did not bring note 2 back (${u_pitch} vs ${a_pitch}, undo ${uUndone})")
  endif()
  # 4. split
  countnotes(nSplit "${split}")
  math(EXPR want "${nSeeded} + 1")
  noteof(s3 "${split}" 3)
  noteof(s4 "${split}" 4)
  noteof(o3 "${undone}" 3)
  if(NOT nSplit EQUAL want OR NOT s3_t1 EQUAL s4_t0 OR NOT s3_t0 EQUAL o3_t0 OR NOT s4_t1 EQUAL o3_t1)
    fail("${layName}: the split did not cut note 3 in two (${nSeeded} -> ${nSplit} notes):\n${split}")
  endif()
  math(EXPR want "${uUndone} + 1")
  if(NOT uSplit EQUAL want)
    fail("${layName}: the split is not one undo step (${uUndone} -> ${uSplit})")
  endif()
  # 5. delete and restore
  noteof(d1 "${deleted}" 1)
  countnotes(nDel "${deleted}")
  math(EXPR want "${uSplit} + 1")
  if(NOT d1_on EQUAL 0 OR NOT nDel EQUAL nSplit OR NOT uDeleted EQUAL want)
    fail("${layName}: Delete did not silence note 1 as one undo step (on ${d1_on}, ${nDel} notes, undo ${uSplit} -> ${uDeleted}):\n${deleted}")
  endif()
  noteof(r1 "${restored}" 1)
  math(EXPR want "${uDeleted} + 1")
  if(NOT r1_on EQUAL 1 OR NOT uRestored EQUAL want)
    fail("${layName}: Restore note did not bring note 1 back (on ${r1_on}, undo ${uDeleted} -> ${uRestored}):\n${restored}")
  endif()
  # 5b. a double-click centres note 4 on its semitone at the singer's tuning (one undo step, the others stay)
  noteof(c4 "${centred}" 4)
  noteof(r4 "${restored}" 4)
  noteof(c5 "${centred}" 5)
  noteof(r5 "${restored}" 5)
  ongrid(g4 s4semi ${c4_pitch} ${offm})
  math(EXPR want "${uRestored} + 1")
  if(NOT g4 EQUAL 1 OR r4_pitch EQUAL c4_pitch OR NOT c5_pitch EQUAL r5_pitch OR NOT uCentred EQUAL want)
    fail("${layName}: the double-click did not centre note 4 at offset ${offm} (${r4_pitch} -> ${c4_pitch}, undo ${uRestored} -> ${uCentred}):\n${centred}")
  endif()
  # 5d. (c080-scribe-ux) the centred note reads +0 ct and sits in the middle of its row: names, cents and rows
  # follow the tuning the snap uses (the singer's own A4); the status line shows that A4 and can set 440 Hz
  string(REGEX MATCH "scribe probe tuned [^\n]* status \"Note [A-G]#?-?[0-9] ([-+][0-9]+) ct" _m "${out}")
  set(tct "${CMAKE_MATCH_1}")
  if(NOT tct STREQUAL "+0")
    fail("${layName}: the note a double-click centred reads ${tct} ct (want +0: the readout follows the tuning the snap uses)")
  endif()
  string(FIND "${out}" "scribe probe tuned " tat)
  if(tat GREATER -1)
    string(SUBSTRING "${out}" ${tat} -1 trest)
    string(REGEX MATCHALL "scribe drawn [^\n]*" tl "${trest}")
    list(LENGTH tl tn)
    if(tn GREATER 3)
      list(GET tl 3 t4)
      string(REGEX MATCH "rowdy (-?[0-9]+)\\.([0-9])" _m "${t4}")
      set(rd "${CMAKE_MATCH_1}${CMAKE_MATCH_2}")
      if("${rd}" STREQUAL "" OR rd LESS -10 OR rd GREATER 10)
        fail("${layName}: the centred note 4 is drawn '${rd}' tenths of a px off the middle of its row (want within 1 px): ${t4}")
      endif()
    endif()
  endif()
  if(NOT out MATCHES "scribe probe ref440 [^\n]* ref 440\\.0")
    fail("${layName}: the tuning did not go to 440 Hz from the status line's control")
  endif()
  # 5c. the card leaves the selected note uncovered
  string(REGEX MATCHALL "scribe overlays card [^\n]*" ov "${out}")
  list(LENGTH ov nov)
  if(nov LESS 2)
    fail("${layName}: no overlays lines")
  else()
    list(GET ov 0 ov0)
    if(NOT ov0 MATCHES "^scribe overlays card 1 at [-0-9]+ [-0-9]+ [0-9]+ [0-9]+ covers-selected 0 ")
      fail("${layName}: the note card covers the selected note (or is not shown): ${ov0}")
    endif()
    list(GET ov 1 ov1)
    if(NOT ov1 MATCHES " panel 1 at [-0-9]+ [-0-9]+ [0-9]+ [0-9]+ covers-selected 0 ")
      fail("${layName}: the Correct panel is not shown where expected: ${ov1}")
    endif()
  endif()
  # 5d. vibrato out on note 2 (double-click), then Ctrl+C on note 2 and Ctrl+V on note 5: the canvas's
  # keys while notes are selected and it has the focus, the app's again with nothing selected
  set(uVib ${u_vibless})
  set(uPasted ${u_pasted})
  noteof(v2 "${vibless}" 2)
  math(EXPR want "${uCentred} + 1")
  if(NOT v2_vib EQUAL 0 OR NOT uVib EQUAL want)
    fail("${layName}: the Vibrato tool's double-click did not take note 2's vibrato out (vib ${v2_vib}, undo ${uCentred} -> ${uVib}):\n${vibless}")
  endif()
  string(REGEX MATCHALL "scribe keys canvas [01] copy-taken [01] paste-taken [01] edits [01]" kl "${out}")
  list(LENGTH kl nkl)
  if(NOT nkl EQUAL 2)
    fail("${layName}: expected two key lines, got ${nkl}")
  else()
    list(GET kl 0 k0)
    list(GET kl 1 k1)
    if(NOT k0 STREQUAL "scribe keys canvas 1 copy-taken 1 paste-taken 1 edits 0")
      fail("${layName}: with note 2 selected and the canvas focused, Ctrl+C / V should be the canvas's: ${k0}")
    endif()
    if(NOT k1 STREQUAL "scribe keys canvas 0 copy-taken 0 paste-taken 0 edits 1")
      fail("${layName}: with nothing selected, Ctrl+C / V must stay the app's Copy and Paste (and the edits were copied): ${k1}")
    endif()
  endif()
  noteof(p5 "${pasted}" 5)
  noteof(v5 "${vibless}" 5)
  math(EXPR want "${uVib} + 1")
  if(NOT p5_vib EQUAL 0 OR v5_vib EQUAL 0 OR NOT uPasted EQUAL want)
    fail("${layName}: Ctrl+V did not paste note 2's edits onto note 5 as one undo step (vib ${v5_vib} -> ${p5_vib}, undo ${uVib} -> ${uPasted}):\n${pasted}")
  endif()
  # 5e. Correct... previews as one step; an undo from outside takes it back and closes the panel
  set(uPrev ${u_previewing})
  set(uUnc ${u_uncorrected})
  math(EXPR want "${uPasted} + 1")
  if(NOT uPrev EQUAL want)
    fail("${layName}: opening Correct... did not preview as one undo step (${uPasted} -> ${uPrev})")
  endif()
  string(REGEX MATCHALL "scribe correct open [01]" co "${out}")
  list(LENGTH co nco)
  set(same 1)
  countnotes(nP "${pasted}")
  foreach(i RANGE 1 ${nP})
    noteof(x "${pasted}" ${i})
    noteof(y "${uncorrected}" ${i})
    if(NOT x_pitch EQUAL y_pitch OR NOT x_t0 EQUAL y_t0 OR NOT x_t1 EQUAL y_t1)
      set(same 0)
    endif()
  endforeach()
  if(nco LESS 2)
    fail("${layName}: no Correct panel lines")
  else()
    list(GET co 0 co0)
    list(GET co 1 co1)
    if(NOT co0 STREQUAL "scribe correct open 0" OR NOT co1 STREQUAL "scribe correct open 1")
      fail("${layName}: after an undo from outside the Correct panel should be closed (${co0}), and open again after Correct... (${co1})")
    endif()
  endif()
  if(NOT same EQUAL 1 OR NOT uUnc EQUAL uPasted)
    fail("${layName}: the undo did not take the Correct preview back cleanly (undo ${uPrev} -> ${uUnc}, want ${uPasted}):\n${uncorrected}")
  endif()
  # 6. Correct... and Apply: on the scale at the singer's tuning
  if(NOT corrected MATCHES "scribe clip 70 key ([0-9]+) mask ([0-9]+)")
    fail("${layName}: no scale line")
  else()
    set(key ${CMAKE_MATCH_1})
    set(mask ${CMAKE_MATCH_2})
    offsetof(offc "${corrected}")
    countnotes(nC "${corrected}")
    set(off 0)
    foreach(i RANGE 1 ${nC})
      noteof(k "${corrected}" ${i})
      if(k_on EQUAL 1)
        ongrid(gk semi ${k_pitch} ${offc})
        math(EXPR pc "((${semi} - ${key}) % 12 + 12) % 12")
        math(EXPR inScale "(${mask} >> ${pc}) & 1")
        if(NOT gk EQUAL 1 OR NOT inScale EQUAL 1)
          math(EXPR off "${off} + 1")
        endif()
      endif()
    endforeach()
    math(EXPR want "${uPasted} + 1")
    if(NOT off EQUAL 0 OR NOT uCorrected EQUAL want OR NOT offc EQUAL offm)
      fail("${layName}: Correct... left ${off} notes off the scale at offset ${offc} (singer ${offm}; undo ${uPasted} -> ${uCorrected}):\n${corrected}")
    endif()
  endif()
  # 7. (c080-scribe-ux) Escape inside a pitch drag calls it off: note 5 is back where it was (the drag leaves
  # no step), the selection stays, and moving on before the release changes nothing
  stateblock(escbefore u_escbefore escbefore "${out}")
  stateblock(escafter u_escafter escafter "${out}")
  stateblock(fine u_fine fine "${out}")
  noteof(e0 "${escbefore}" 5)
  noteof(e1 "${escafter}" 5)
  if(NOT e0_ok OR NOT e1_ok OR NOT e0_pitch EQUAL e1_pitch OR NOT u_escafter EQUAL u_escbefore)
    fail("${layName}: Escape inside a drag kept the drag (note 5 ${e0_pitch} -> ${e1_pitch}, undo ${u_escbefore} -> ${u_escafter})")
  endif()
  if(NOT out MATCHES "scribe probe escsel [^\n]* sel 1 ")
    fail("${layName}: Escape inside a drag dropped the selection")
  endif()
  # 8. (c080-scribe-ux) Shift held at the press: a fine pitch drag (a tenth of the pointer's travel), one undo step,
  # not a selection toggle (the hint promises "Shift: fine")
  noteof(f1 "${fine}" 5)
  if(NOT f1_ok)
    fail("${layName}: no state after the Shift drag")
  else()
    math(EXPR fd "${f1_pitch} - ${e1_pitch}")
    math(EXPR want "${u_escafter} + 1")
    if(fd LESS 20 OR fd GREATER 300 OR NOT u_fine EQUAL want)
      fail("${layName}: a Shift drag of 20 px moved note 5 by ${fd} millisemitones (want a fine move, 20..300), undo ${u_escafter} -> ${u_fine}")
    endif()
  endif()
  if(NOT out MATCHES "scribe probe finesel [^\n]* sel 1 ")
    fail("${layName}: the Shift drag toggled the selection")
  endif()
  foreach(shot canvas moved deleted card correctpanel corrected)
    if(NOT EXISTS "${dir}/${shot}.ppm")
      fail("${layName}: no picture ${shot}")
    endif()
  endforeach()
  if(failures EQUAL f0)
    message(STATUS "ok - ${layName}: ${nSeeded} notes drawn, tuning ${offm} millisemitones; drag +2 st -> take, undo, split, delete, restore, "
                   "double-click centre, card clear of the selection, copy and paste edits (app keys without a selection), "
                   "undo cancels the Correct preview, correct and apply")
  endif()
endforeach()
if(failures GREATER 0)
  message(FATAL_ERROR "${failures} failure(s)")
endif()
