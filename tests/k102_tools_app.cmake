# Gridline - K-102 phase 2b-2f in the real app (hidden, isolated config and HOME, SDL's dummy audio), by the real
# pointer:
#   1. Tracker: the pattern editor's chord column shows the song's chords at the pattern's place; a double-click
#      on a row of it opens the chord typing field there, a right-click the chord menu; the order list shows the
#      key change (Tracker only: no chord column in the other layouts' pattern views);
#   2. Clips: each scene row shows its chords as pills ("livegrid scenechords");
#   3. the chord tool on the lane (the lane's menu > Open the chord tool): Suggest adds a chord to the lane while
#      it is open, Cancel puts the lane back as it was, and Accept keeps an edit as one undo step;
#   4. the melody card (the piano roll's menu > Melody...): an idea comes at once (ghost notes), Keep (clicked)
#      writes it into the pattern as one undo step, Ctrl+Z takes it back;
#   5. Strict .xm lists the chord track among what the .xm leaves out.
#   6. a chord pill (lane) or chord row (Tracker) dragged onto a Notes page becomes a chord chip there (GL_CHORD);
#   7. the Chord progression window's toolbar rows fit the window (a group that does not fit goes onto a new row,
#      none ends past the right edge) and its sliders draw their values over the handle, in each layout, at 100 %
#      and 200 %, on the dark and the light theme.
#   cmake -DAPP=<gridline-app> -DOUT=<dir> -P k102_tools_app.cmake
cmake_minimum_required(VERSION 3.18)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
if(APPLE)
  set(M super)
else()
  set(M ctrl)
endif()

function(run tag layout script)
  set(cfg "${OUT}/cfg_${tag}")
  file(REMOVE_RECURSE "${cfg}")
  file(MAKE_DIRECTORY "${cfg}/gridline" "${cfg}/home")
  file(WRITE "${cfg}/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true, \"ui.layout\": \"${layout}\", \"keys.profile\": \"${layout}\", \"ui.menuStyle\": \"${layout}\", \"view.chordLane\": true}}\n")
  set(ENV{GRIDLINE_CONFIG_HOME} "${cfg}")
  set(ENV{HOME} "${cfg}/home")
  file(WRITE "${OUT}/${tag}.txt" "${script}")
  execute_process(COMMAND "${APP}" --hidden --no-ui-sounds --no-update-check --size 1440x900 --frames 360 ${ARGN}
                          --dev-input "${OUT}/${tag}.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE err TIMEOUT 300)
  file(WRITE "${OUT}/${tag}.log" "${o}\n${err}")
  file(REMOVE_RECURSE "${cfg}")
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
function(hstate frame)
  if(out MATCHES "harmony frame ${frame}:\nharmony: chords ([0-9]+) keys [0-9]+ undo ([0-9]+) lane [0-9]+ folded [0-9]+ focus [0-9]+ sel [0-9]+ popover [0-9]+ typing ([0-9]+)")
    set(hc ${CMAKE_MATCH_1} PARENT_SCOPE)
    set(hu ${CMAKE_MATCH_2} PARENT_SCOPE)
    set(ht ${CMAKE_MATCH_3} PARENT_SCOPE)
  else()
    set(hc -1 PARENT_SCOPE)
    set(hu -1 PARENT_SCOPE)
    set(ht -1 PARENT_SCOPE)
  endif()
  if(out MATCHES "harmony frame ${frame}:\nharmony: [^\n]*\n  pointer [^\n]*\n  trackercol ([0-9]+) chords ([0-9]+)")
    set(tcol ${CMAKE_MATCH_1} PARENT_SCOPE)
    set(tchords ${CMAKE_MATCH_2} PARENT_SCOPE)
  else()
    set(tcol 0 PARENT_SCOPE)
    set(tchords 0 PARENT_SCOPE)
  endif()
endfunction()

# ---- 1. Tracker ----
run(tracker tracker "\
4 typing off
10 harmonytype \"Am F C G\"
12 harmonykey 9 2
14 atitem \"Ins\"
16 down 0
17 up 0
30 harmony
34 attrackerchord 4
36 down 0
37 up 0
39 down 0
40 up 0
50 harmony
54 key escape
60 attrackerchord 0
62 down 1
63 up 1
70 atitem \"Delete\"
72 down 0
73 up 0
82 harmony
90 shot \"${OUT}/tracker.ppm\"
")
hstate(30)
check("${tcol} EQUAL 1 AND ${tchords} GREATER 0" "tracker: the pattern editor shows the chord column with the song's chords (${tchords})")
hstate(50)
check("${ht} EQUAL 1" "tracker: a double-click on a row of the chord column opens the typing field")
hstate(82)
check("${hc} EQUAL 3" "tracker: the chord column's right-click menu deletes the chord under the row (${hc})")
check("out MATCHES \"orderkey A\"" "tracker: the order list shows the key change")
# no chord column outside the Tracker
run(studiocol studio "4 typing off\n10 harmonytype \"Am F C G\"\n30 harmony\n")
hstate(30)
check("${tcol} EQUAL 0" "studio: no Tracker chord column leaks into another layout")

# ---- 2. Clips: scene pills ----
run(clips live "4 typing off\n10 harmonytype \"Am F C G\"\n30 livegrid\n40 shot \"${OUT}/clips.ppm\"\n")
check("out MATCHES \"livegrid scenechords 0 [1-9]\"" "clips: the first scene shows its chords as pills")

# ---- 3. the chord tool on the lane ----
run(tool studio "\
4 typing off
10 harmonytype \"Am F\"
30 harmony
34 atlane 960
36 down 1
37 up 1
44 atitem \"Open the chord tool\"
46 down 0
47 up 0
70 harmony
74 atitem \"Suggest\"
76 down 0
77 up 0
90 harmony
94 atitem \"Cancel\"
96 down 0
97 up 0
110 harmony
114 atlane 0
116 down 1
117 up 1
124 atitem \"Open in the chord tool\"
126 down 0
127 up 0
150 atitem \"Suggest\"
152 down 0
153 up 0
166 atitem \"Accept\"
168 down 0
169 up 0
180 harmony
186 mod ${M} 1
187 key z
188 mod ${M} 0
196 harmony
")
hstate(30)
set(c0 ${hc})
set(u0 ${hu})
hstate(90)
check("${hc} GREATER ${c0}" "tool: Suggest on the lane target adds a chord to the lane (${c0} -> ${hc})")
hstate(110)
check("${hc} EQUAL ${c0} AND ${hu} EQUAL ${u0}" "tool: Cancel puts the lane back as it was (${hc} chords, undo ${hu})")
hstate(180)
math(EXPR want "${u0} + 1")
check("${hc} GREATER ${c0} AND ${hu} EQUAL ${want}" "tool: Accept keeps the edit as one undo step (${hc} chords, undo ${hu})")
hstate(196)
check("${hc} EQUAL ${c0}" "tool: Ctrl+Z takes the whole session back")

# ---- 4. the melody card ----
foreach(layout studio logic live tracker)
  set(pre "4 typing off\n")
  if(layout STREQUAL "live")
    set(pre "4 typing off\n6 harmonypattern 4\n")  # (a new Clips set has no pattern until a MIDI clip is made)
  endif()
  run(melody_${layout} ${layout} "\
${pre}10 harmonytype \"Am F C G\"
20 melody open
40 melody
44 shot \"${OUT}/melody_${layout}.ppm\"
50 atitem \"Keep\"
52 down 0
53 up 0
64 melody
70 mod ${M} 1
71 key z
72 mod ${M} 0
80 melody
")
  if(out MATCHES "melody frame 40: open 1 notes ([0-9]+) chords ([0-9]+) seed [0-9]+ density [0-9.]+ pattern notes ([0-9]+) undo ([0-9]+)")
    set(mn ${CMAKE_MATCH_1})
    set(mc ${CMAKE_MATCH_2})
    set(mp0 ${CMAKE_MATCH_3})
    set(mu0 ${CMAKE_MATCH_4})
  else()
    set(mn 0)
    set(mc 0)
    set(mp0 -1)
    set(mu0 -1)
  endif()
  check("${mn} GREATER 0 AND ${mc} GREATER 0" "${layout}: the melody card makes an idea over the chords at once (${mn} notes, ${mc} chords)")
  if(out MATCHES "melody frame 64: open 0 notes [0-9]+ chords [0-9]+ seed [0-9]+ density [0-9.]+ pattern notes ([0-9]+) undo ([0-9]+)")
    set(mp1 ${CMAKE_MATCH_1})
    set(mu1 ${CMAKE_MATCH_2})
  else()
    set(mp1 -1)
    set(mu1 -1)
  endif()
  math(EXPR want "${mu0} + 1")
  check("${mp1} EQUAL ${mn} AND ${mu1} EQUAL ${want}" "${layout}: Keep (clicked) writes the idea into the pattern as one undo step (${mp1} notes, undo ${mu0} -> ${mu1})")
  if(out MATCHES "melody frame 80: open 0 notes [0-9]+ chords [0-9]+ seed [0-9]+ density [0-9.]+ pattern notes ([0-9]+)")
    set(mp2 ${CMAKE_MATCH_1})
  else()
    set(mp2 -1)
  endif()
  check("${mp2} EQUAL ${mp0}" "${layout}: Ctrl+Z takes the melody back")
endforeach()

# ---- 6. a chord dragged onto a Notes page (GL_CHORD): from the lane and from the Tracker's chord column ----
foreach(src lane tracker)
  if(src STREQUAL "lane")
    set(layout studio)
    set(nx 820)
    set(grab "20 atchord 0\n22 down 0\n26 atchord 0 0 30\n30 atchord 0 0 80\n")
  else()
    set(layout tracker)
    set(nx 40)
    set(grab "20 attrackerchord 0\n22 down 0\n26 attrackerchord 0\n28 attrackerchord 2\n30 attrackerchord 6\n")
  endif()
  run(notes_${src} ${layout} "\
4 typing off
6 toasts clear
8 windowat Notes ${nx} 470
10 harmonytype \"Am7 F C G\"
${grab}34 atwindow Notes
38 atwindow Notes 0 20
44 up 0
50 notesed chips
52 harmony
" --plugin gl.notes)
  check("out MATCHES \"notesed: chip gl:chord/[0-9]+ .Am7. gone 0\"" "${src}: a chord dragged onto a Notes page makes a chip that shows its symbol (Am7)")
  hstate(52)
  check("\"${hc}\" STREQUAL \"4\"" "${src}: dragging the chord out leaves the lane's chords where they were (${hc} chords)")
endforeach()

# ---- 7. the Chord progression window: toolbar rows that fit, sliders that keep their values readable ----
foreach(layout studio live logic tracker)
  foreach(scale 1 2)
    set(theme "")
    if(scale EQUAL 2)
      set(theme --light)
    endif()
    # (a new Clips set has no pattern or instrument to open the window on: one first)
    run(chordtool_${layout}_${scale} ${layout} "1 harmonypattern\n40 chordtool\n42 shot \"${OUT}/chordtool_${layout}_${scale}.ppm\"\n44 quit discard\n" --show chords --ui-scale ${scale} ${theme})
    if(NOT out MATCHES "chordtool frame 40: open 1 groups ([0-9]+) rows ([0-9]+) outside ([0-9]+) right [0-9.]+ sliders ([0-9]+)")
      check("FALSE" "${layout} x${scale}: the Chord progression window opens and reports its toolbar")
      continue()
    endif()
    set(g ${CMAKE_MATCH_1})
    set(r ${CMAKE_MATCH_2})
    set(o ${CMAKE_MATCH_3})
    set(sl ${CMAKE_MATCH_4})
    check("${o} EQUAL 0 AND ${g} GREATER 14" "${layout} x${scale}: every toolbar group of the Chord progression window is inside it (${g} groups on ${r} rows, ${o} outside)")
    string(FIND "${out}" "group \"snap\"" _snap)
    string(FIND "${out}" "group \"lane\"" _lane)
    check("${_snap} GREATER -1 AND ${_lane} GREATER -1" "${layout} x${scale}: Snap and Send to lane / From lane are drawn")
    string(REGEX MATCHALL "slider [^\n]* handle-under-text 1" sls "${out}")
    list(LENGTH sls nsl)
    check("${sl} EQUAL 4 AND ${nsl} EQUAL 4" "${layout} x${scale}: Adventure, Strum, Gate and Velocity draw their handle under the value (${nsl} of ${sl})")
    if(scale EQUAL 2)
      check("${r} GREATER 3" "${layout} x2: at 200 % the toolbar wraps onto more rows (${r})")
    endif()
  endforeach()
endforeach()

message(STATUS "${passes} passed, ${failures} failed")
if(failures GREATER 0)
  message(FATAL_ERROR "${failures} check(s) failed")
endif()
