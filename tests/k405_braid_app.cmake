# Gridline - K-405: Braid, the Device chain's graph view, driven with the real pointer in Studio and
# the Tracker. Per layout, one quiet hidden app run:
#   1. The Device chain opens; a click on "Braid" switches it to the board;
#   2. devices are added (two by command, one through "+ Add", the picker's search and Enter);
#   3. a card is picked and Space opens it on the board (the board makes room), Space closes it;
#   4. a cable is drawn by dragging from a card's output port onto another card;
#   5. right-click a card, Split > Bands: 2 makes a band split (a Junction island);
#   6. undo takes the split back in one step;
#   7. Tidy lays the board out again (a click);
#   8. a knob on the open card: right-click, "Add to Front panel" puts it on the Front panel;
#   9. a click on "Row" shows Row view, a click on "Braid" the board again;
#  10. an open card's two buttons are never cut off: their names when they fit, else their icons (zoom 0.6, 1, 1.3);
#  11. (K-491) a card's right-click menu has "All settings" near its top, and it opens the effect editor.
#   cmake -DAPP=<gridline-app> -DDEMO=<song> -DOUT=<dir> [-DLAYOUTS="studio;tracker"] [-DSHOTS=1] -P k405_braid_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_QUIET_WINDOWS} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")

set(failures 0)
macro(fail msg)
  message(SEND_ERROR "FAIL: ${msg}")
  math(EXPR failures "${failures} + 1")
endmacro()
macro(check msg)
  if(NOT (${ARGN}))
    fail("${msg}")
  else()
    message(STATUS "ok - ${msg}")
  endif()
endmacro()

# The last "braid: state" line before a frame's mark.
function(stateAt tag mark var)
  string(REGEX MATCH "mark ${mark}\n(.*)" rest "${log}")
  set(rest "${CMAKE_MATCH_1}")
  string(REGEX MATCH "braid: state [^\n]*" line "${rest}")
  set(${var} "${line}" PARENT_SCOPE)
endfunction()
function(field line name var)
  string(REGEX MATCH " ${name}=([^ ]*)" _ "${line}")
  set(${var} "${CMAKE_MATCH_1}" PARENT_SCOPE)
endfunction()

if(NOT LAYOUTS)
  set(LAYOUTS studio tracker)
endif()

foreach(lay ${LAYOUTS})
  set(cfg "${OUT}/${lay}/cfg")
  file(MAKE_DIRECTORY "${cfg}/gridline" "${cfg}/home")
  file(WRITE "${cfg}/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true}}\n")
  set(ENV{GRIDLINE_CONFIG_HOME} "${cfg}")
  set(ENV{HOME} "${cfg}/home")
  configure_file("${DEMO}" "${OUT}/${lay}/song.gridline.json" COPYONLY)
  set(script "5 toasts clear
10 layout open Device chain
12 parts chain resize 1300 480
16 atitem \"Braid\"
17 down 0
18 up 0
22 parts braid mark a
22 parts braid state
24 parts braid add gl.eq
25 parts braid mark a1
25 parts braid state
26 parts braid add gl.comp
30 atitem \"Add effect\"
31 down 0
32 up 0
36 text Reverb
38 key enter
44 parts braid zoom 0.6
46 parts braid mark b
46 parts braid state
46 parts braid bars
50 atitem \"Parametric EQ\"
51 down 0
52 up 0
54 key space
58 parts braid mark c
58 parts braid state
58 parts braid cardbuttons
60 atpid @slot0 1
61 down 1
62 up 1
64 popuplabels knob
65 atitem \"Add to Front panel\"
66 down 0
67 up 0
70 key space
72 parts braid zoom 0.6
74 parts braid mark d
74 parts braid state
76 atitem \"Parametric EQ\"
77 down 0
78 up 0
80 atitem \"Parametric EQ\" 44 7
81 down 0
84 atitem \"Reverb\"
86 atitem \"Reverb\" 2 0
88 up 0
92 parts braid mark e
92 parts braid state
94 atitem \"Compressor\"
95 down 1
96 up 1
98 popuplabels card
99 atitem \"Split\"
103 atitem \"Bands: 2\"
104 down 0
105 up 0
110 parts braid mark f
110 parts braid state
112 undo
116 parts braid mark g
116 parts braid state
117 atitem \"Braid menu\"
118 down 0
119 up 0
121 atitem \"Arrange the cards\"
122 down 0
123 up 0
125 parts braid mark h
125 parts braid state
126 atitem \"Row\"
127 down 0
128 up 0
132 parts braid mark i
132 parts braid state
134 atitem \"Braid\"
135 down 0
136 up 0
140 parts braid mark j
140 parts braid state
141 parts braid zoom 1.0
142 parts braid open s0
146 parts braid mark k
146 parts braid cardbuttons
147 parts braid zoom 1.3
150 parts braid mark l
150 parts braid cardbuttons
151 parts braid zoom 0.6
151 parts braid open x
154 atitem \"Parametric EQ\"
155 down 1
156 up 1
158 popuplabels card2
159 atitem \"All settings\"
160 down 0
161 up 0
164 parts braid mark m
164 parts braid state
")
  # The Tracker's Device chain shows only its own screens in Row view (K-391: with none asked for it
  # closes, and its Row | Braid switch shows over those screens), so there Braid is switched on by
  # its command, and again after Row.
  if(lay STREQUAL "tracker")
    string(REPLACE "16 atitem \"Braid\"\n17 down 0\n18 up 0\n" "16 parts braid on\n17 layout open Device chain\n" script "${script}")
    string(REPLACE "134 atitem \"Braid\"\n135 down 0\n136 up 0\n" "134 parts braid on\n135 layout open Device chain\n" script "${script}")
  endif()
  # atpid needs the mixer track's id: the selected channel's track, found by the first state line.
  set(swl)
  # K-491: the Tracker run is in Light, so the bar label contrast check covers a lit face in both themes.
  set(light)
  if(lay STREQUAL "tracker")
    set(light --light)
  endif()
  if(NOT lay STREQUAL "studio")
    set(swl --switch-layout ${lay}@3)
  endif()
  # A first short run finds the track (the state line names it), the second does the gestures.
  file(WRITE "${cfg}/probe.txt" "5 toasts clear\n10 parts braid on\n12 layout open Device chain\n18 parts braid state\n")
  execute_process(COMMAND "${APP}" "${OUT}/${lay}/song.gridline.json" --hidden --no-ui-sounds --size 1440x900 --fixed-dt 16
                          --dev-input "${cfg}/probe.txt" ${swl} --frames 22
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 300)
  string(REGEX MATCH "braid: state [^\n]* track=([0-9]+)" _ "${out}")
  set(track "${CMAKE_MATCH_1}")
  if(track STREQUAL "")
    fail("${lay}: the probe run shows no Braid state (${rc})\n${out}\n${err}")
    continue()
  endif()
  math(EXPR pidIndex "1000 + 1")  # slotParam(track, 0, 1)
  string(REPLACE "@slot0 1" "${track} ${pidIndex}" script "${script}")
  # The probe switched Braid on in this config: switch it back off so the real click does it.
  file(WRITE "${cfg}/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true}}\n")
  file(WRITE "${cfg}/input.txt" "${script}")
  set(shot)
  if(SHOTS)
    set(shot --screenshot "${OUT}/${lay}/braid.ppm")
  endif()
  execute_process(COMMAND "${APP}" "${OUT}/${lay}/song.gridline.json" --hidden --no-ui-sounds --size 1440x900 --fixed-dt 16
                          --dev-input "${cfg}/input.txt" ${swl} ${light} --frames 168 ${shot}
                  RESULT_VARIABLE rc OUTPUT_VARIABLE log ERROR_VARIABLE err TIMEOUT 300)
  file(WRITE "${OUT}/${lay}/run.log" "${log}\n---- stderr ----\n${err}")
  check("${lay}: gridline-app exited cleanly (${rc})" rc EQUAL 0)

  stateAt(${lay} a sa)
  field("${sa}" view va)
  check("${lay}: a click on Braid shows the board (${va})" va STREQUAL "braid")
  stateAt(${lay} b sb)
  field("${sb}" devices db)
  field("${sa}" devices da)
  math(EXPR want "${da} + 3")
  check("${lay}: two devices by command and one through Add effect and the picker (${da} -> ${db})" db EQUAL want)
  check("${lay}: the picker added the Reverb" log MATCHES "braid: dev s2 Reverb")
  # (K-545) the bar counts the effects in the right form: "no effects", "1 effect", "3 effects"
  stateAt(${lay} a1 sa1)
  string(REGEX MATCH "status=\"[^\n]*" t1 "${sa1}")
  string(REGEX MATCH "status=\"[^\n]*" ta "${sa}")
  string(REGEX MATCH "status=\"[^\n]*" tb "${sb}")
  check("${lay}: the bar says no effects (${ta})" ta MATCHES "no effects\"")
  check("${lay}: the bar says 1 effect (${t1})" t1 MATCHES "[^0-9]1 effect\"")
  check("${lay}: the bar says 3 effects (${tb})" tb MATCHES "[^0-9]3 effects\"")
  stateAt(${lay} c sc)
  field("${sc}" open oc)
  check("${lay}: Space opens the picked device on the board (${oc})" oc STREQUAL "s0")
  stateAt(${lay} d sd)
  field("${sd}" front fd)
  field("${sd}" open od)
  check("${lay}: right-click a knob, Add to Front panel (${fd} knobs)" fd EQUAL 1)
  check("${lay}: Space closes it again (${od})" "x${od}" STREQUAL "x")
  stateAt(${lay} e se)
  field("${se}" cables ce)
  field("${sd}" cables cd)
  check("${lay}: a cable dragged from a port adds a cable (${cd} -> ${ce})" ce GREATER cd)
  stateAt(${lay} f sf)
  field("${sf}" devices df)
  field("${se}" devices de)
  check("${lay}: Split > Bands: 2 makes the band split (${de} -> ${df} devices)" df GREATER de)
  check("${lay}: the undo steps are named for what they did (Add device, Wire, Split device)"
        sb MATCHES "last=\"Add device\"" AND se MATCHES "last=\"Wire\"" AND sf MATCHES "last=\"Split device\"")
  stateAt(${lay} g sg)
  field("${sg}" devices dg)
  field("${sg}" hist hg)
  field("${se}" hist he)
  field("${sg}" cables cg)
  check("${lay}: one undo takes the split back (${dg} devices, ${cg} cables, step ${hg})" dg EQUAL de AND cg EQUAL ce AND hg EQUAL he)
  stateAt(${lay} h sh)
  check("${lay}: Arrange the cards (in the menu) keeps every device (${sh})" sh MATCHES "devices=${dg} ")
  stateAt(${lay} i si)
  field("${si}" view vi)
  check("${lay}: a click on Row shows Row view (${vi})" vi STREQUAL "row")
  # Each card draws its own device's preview in every state (picked, open on the board, inside a Junction).
  string(REGEX MATCHALL "braid: dev [^ ]+ Reverb [^\n]* preview=[a-z-]+" rv "${log}")
  string(REGEX MATCHALL "braid: dev [^ ]+ Reverb [^\n]* preview=(view|decay)" rvOk "${log}")
  list(LENGTH rv nrv)
  list(LENGTH rvOk nrvOk)
  check("${lay}: the Reverb card always shows a reverb's preview (${nrvOk} of ${nrv} states)" nrv GREATER 2 AND nrv EQUAL nrvOk)
  string(REGEX MATCHALL "braid: dev [^ ]+ Compressor [^\n]* preview=(view|transfer)" cpOk "${log}")
  string(REGEX MATCHALL "braid: dev [^ ]+ Compressor [^\n]* preview=[a-z-]+" cp "${log}")
  list(LENGTH cp ncp)
  list(LENGTH cpOk ncpOk)
  check("${lay}: the Compressor card always shows a compressor's preview (${ncpOk} of ${ncp} states)" ncp GREATER 2 AND ncp EQUAL ncpOk)
  stateAt(${lay} j sj)
  field("${sj}" view vj)
  check("${lay}: a click on Braid shows the board again (${vj})" vj STREQUAL "braid")
  # 10. the open card's buttons at zoom 0.6 (c), 1 (k) and 1.3 (l): all three drawn, none cut off
  # (K-631: Collapse and the button to every control are icons with their words as hint, and the card's menu is beside them)
  foreach(m c k l)
    string(REGEX MATCH "mark ${m}\n(.*)" _ "${log}")
    string(REGEX MATCH "braid: cardbuttons ([0-9]+)\n(braid: cardbutton [^\n]*\n)*" cb "${CMAKE_MATCH_1}")
    string(REGEX MATCH "braid: cardbuttons ([0-9]+)" _ "${cb}")
    set(ncb "${CMAKE_MATCH_1}")
    string(REPLACE "\n" " | " cbLine "${cb}")
    check("${lay}: the open card's buttons at mark ${m} are all drawn, none cut off (${cbLine})" ncb EQUAL 3 AND NOT cb MATCHES " cut")
    check("${lay}: at mark ${m} they say what they do" cb MATCHES "\"Close this card\"" AND cb MATCHES "\"Device menu\"" AND cb MATCHES "\"Every control of the device, in its window\"")
  endforeach()
  # 12. (K-491) the bars' buttons: actions (Add effect, Fit) are never drawn lit like an ON toggle,
  # and every label reads at WCAG AA (4.5:1) on its face. (K-631: + Add is now Add effect; Tidy went into the menu.)
  string(REGEX MATCH "braid: bar \"Add effect\" lit=([01])" _ "${log}")
  check("${lay}: Add effect (an action) is not drawn in the on state (lit=${CMAKE_MATCH_1})" CMAKE_MATCH_1 STREQUAL "0")
  string(REGEX MATCH "braid: bar \"Fit\" lit=([01])" _ "${log}")
  check("${lay}: Fit (an action) is not drawn in the on state (lit=${CMAKE_MATCH_1})" CMAKE_MATCH_1 STREQUAL "0")
  string(REGEX MATCHALL "braid: bar \"[^\"]+\" lit=[01] contrast=[0-9.]+" bars "${log}")
  string(REGEX MATCHALL "braid: bar \"[^\"]+\" lit=[01] contrast=([0-3]\\.[0-9]+|4\\.[0-4][0-9])" low "${log}")
  list(LENGTH bars nbars)
  list(LENGTH low nlow)
  string(REPLACE ";" " | " lowText "${low}")
  set(labels "")
  foreach(b ${bars})
    string(REGEX MATCH "\"([^\"]+)\"" _ "${b}")
    list(APPEND labels "${CMAKE_MATCH_1}")
  endforeach()
  list(SORT labels)
  string(REPLACE ";" ", " labels "${labels}")
  check("${lay}: the bars show exactly Add effect, Front panel and Fit (${labels})" labels STREQUAL "Add effect, Fit, Front panel")
  check("${lay}: every toolbar label reads at 4.5:1 or more (${nbars} buttons; below: ${lowText})" nbars EQUAL 3 AND nlow EQUAL 0)
  # K-631: no button shows a "?" in place of a character its font does not have
  string(REGEX MATCHALL "braid: bar \"[^\"]+\" lit=[01] contrast=[0-9.]+ noglyph" noglyph "${log}")
  list(LENGTH noglyph nnoglyph)
  check("${lay}: every toolbar label is drawn with characters its font has (${nnoglyph} are not)" nnoglyph EQUAL 0)
  # 11. (K-491) a card's menu offers "All settings" right under Open on the board; a click opens the
  # device's every control (the effect editor of its slot), in one step.
  string(REGEX MATCH "popuplabels frame [0-9]+ card2:[^\n]*" pl "${log}")
  check("${lay}: the card menu lists All settings second (${pl})" pl MATCHES "\"Open on the board\" \"All settings\" \"Bypass\"")
  stateAt(${lay} m sm)
  field("${sm}" fx fxm)
  check("${lay}: All settings in the card menu opens the Parametric EQ's effect editor (${fxm})" fxm STREQUAL "1:0")
endforeach()

if(failures GREATER 0)
  message(FATAL_ERROR "${failures} check(s) failed")
endif()
