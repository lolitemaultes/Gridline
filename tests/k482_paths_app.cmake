# Gridline - K-482 H1 (GSF step 0): elements found by their GSF path in the real app (hidden, isolated config
# and HOME, SDL's dummy audio), the demo song in Studio with the Mixer shown:
#   1. the Mixer's strips name their controls in the one grammar (mixer/strips/strip[#mixer:<id>]/pan, …),
#      no path breaks the grammar, and every full strip names mute, pan, separation and volume (solo: all
#      but the Master);
#   2. "atpath" puts the pointer on an element by its path alone; the app then reports that same path as
#      hovered, and its hint is that control's (the pan's, the volume's): tests address elements by path,
#      never by label or pixel;
#   3. nothing is edited by naming or pointing (the project stays unmodified).
# In three parts that share nothing but the song (each starts the app about a dozen times), so each keeps well inside its limit.
#   cmake -DAPP=<gridline-app> -DSONG=<Gridline.gridline.json> -DOUT=<dir> -DPART=<1|2|3> -P k482_paths_app.cmake
cmake_minimum_required(VERSION 3.16)
if(NOT "${PART}" MATCHES "^[123]$")
  message(FATAL_ERROR "k482_paths_app: PART is 1, 2 or 3 (got \"${PART}\")")
endif()
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/home" "${OUT}/cfg/gridline")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")
set(ENV{GRIDLINE_QUIET_WINDOWS} "1")
set(ENV{HOME} "${OUT}/home")
set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/cfg")
set(ENV{GRIDLINE_CACHE_DIR} "${OUT}/cache")
file(WRITE "${OUT}/cfg/gridline/settings.json" "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true}}\n")

set(fails 0)
macro(check msg)
  if(NOT (${ARGN}))
    message(STATUS "not ok - ${msg}")
    math(EXPR fails "${fails} + 1")
  else()
    message(STATUS "ok - ${msg}")
  endif()
endmacro()

# has(<var> <literal>): TRUE when the run's output holds the literal text (paths are full of regex characters)
function(has var lit)
  string(FIND "${out}" "${lit}" at)
  if(at LESS 0)
    set(${var} FALSE PARENT_SCOPE)
  else()
    set(${var} TRUE PARENT_SCOPE)
  endif()
endfunction()

# poText(<out> <po file> <msgctxt or ""> <msgid>): the msgstr a shipped catalogue gives one text (empty when the
# entry is missing or appears more than once), so a check follows the current translation (user 12-18).
function(poText outVar poFile ctxt id)
  file(READ "${poFile}" po)
  if(ctxt STREQUAL "")
    set(needle "\nmsgid \"${id}\"\nmsgstr \"")
  else()
    set(needle "msgctxt \"${ctxt}\"\nmsgid \"${id}\"\nmsgstr \"")
  endif()
  string(FIND "${po}" "${needle}" first)
  string(FIND "${po}" "${needle}" last REVERSE)
  set(text "")
  if(first GREATER_EQUAL 0 AND first EQUAL last)
    string(LENGTH "${needle}" nlen)
    math(EXPR from "${first} + ${nlen}")
    string(SUBSTRING "${po}" ${from} -1 rest)
    string(FIND "${rest}" "\"\n" end)
    if(end GREATER 0)
      string(SUBSTRING "${rest}" 0 ${end} text)
    endif()
  endif()
  set(${outVar} "${text}" PARENT_SCOPE)
endfunction()

configure_file("${SONG}" "${OUT}/song.gridline.json" COPYONLY)

if(PART EQUAL 1)  # ---- sections 1 to 11
# Strip 7 is the demo's Snare; frames: list the paths, point at the pan, then at the volume, by path only.
file(WRITE "${OUT}/in.txt" "3 move 3 895
5 pathcoverage on
20 pathcoverage Mixer
20 paths mixer/
21 atpath mixer/strips/strip[#mixer:7]/pan
24 hoverpath
24 hint
25 atpath mixer/strips/strip[#mixer:7]/volume
28 hoverpath
28 hint
29 atpath mixer/strips/strip[#mixer:99999]/pan
30 docstate
")
execute_process(COMMAND "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size 1440x900
                        --layout studio --show mixer --frames 32 --dev-input "${OUT}/in.txt"
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 180)
file(WRITE "${OUT}/run.log" "${out}\n---- stderr ----\n${err}")
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "gridline-app failed (${rc}): ${err}")
endif()

# 1. The strips' paths.
check("paths: the frame names elements and none breaks the grammar" out MATCHES "paths frame 20: [1-9][0-9]* named, 0 invalid")
check("paths: no grammar error on stderr" NOT err MATCHES "gsf: invalid path")
string(REGEX MATCHALL "path mixer/strips/strip\\[#mixer:[0-9]+\\]/[a-z]+" named "${out}")
set(strips "")
foreach(x ${named})
  string(REGEX MATCH "#mixer:([0-9]+)" _ "${x}")
  list(APPEND strips "${CMAKE_MATCH_1}")
endforeach()
list(REMOVE_DUPLICATES strips)
list(LENGTH strips nstrips)
check("paths: several strips are named (${nstrips})" nstrips GREATER 4)
set(missing "")
foreach(id ${strips})
  foreach(c mute pan separation volume)
    string(FIND "${out}" "path mixer/strips/strip[#mixer:${id}]/${c} at" at)
    if(at LESS 0)
      list(APPEND missing "${id}/${c}")
    endif()
  endforeach()
endforeach()
string(REPLACE ";" "," missing "${missing}")
set(allNamed TRUE)
if(missing)
  set(allNamed FALSE)
endif()
check("paths: every strip names mute, pan, separation and volume (missing: ${missing})" allNamed)
string(REGEX MATCHALL "path mixer/strips/strip\\[#mixer:[0-9]+\\]/solo" solos "${out}")
list(LENGTH solos nsolo)
math(EXPR expectSolo "${nstrips} - 1")
check("paths: every strip but the Master names solo (${nsolo} of ${nstrips})" nsolo EQUAL expectSolo)
string(REGEX MATCH "path mixer/strips/strip.#mixer:7./pan at [^\n]*" panLine "${out}")
check("paths: the bound parameter is reported with the pan (${panLine})" panLine MATCHES " param$")

# 1b. Coverage: every visible item of the Mixer (strips, toolbar, inspector, its tab and title) has a path. A new
# Mixer control drawn without one fails here (the help checker then needs a topic for it).
string(REGEX MATCH "pathcov window \"Mixer\" path mixer items ([0-9]+) named ([0-9]+)" _ "${out}")
set(mixItems "${CMAKE_MATCH_1}")
set(mixNamed "${CMAKE_MATCH_2}")
string(REGEX MATCHALL "pathcov unnamed \"Mixer\"[^\n]*" mixUnnamed "${out}")
string(REPLACE ";" " | " mixUnnamed "${mixUnnamed}")
check("coverage: the Mixer has items (${mixItems})" mixItems GREATER 150)
check("coverage: every Mixer item has a path (${mixNamed} of ${mixItems}; ${mixUnnamed})" mixNamed EQUAL mixItems)

# 2. Pointing by path.
has(h "hoverpath frame 24: mixer/strips/strip[#mixer:7]/pan\n")
check("atpath: the pan is hovered by its path" h)
check("atpath: the hint is the pan's" out MATCHES "hint frame 24: Pan:")
has(h "hoverpath frame 28: mixer/strips/strip[#mixer:7]/volume\n")
check("atpath: the volume is hovered by its path" h)
check("atpath: the hint is the volume's" out MATCHES "hint frame 28: Volume:")
has(h "atpath frame 29: mixer/strips/strip[#mixer:99999]/pan not shown")
check("atpath: an id that is not on screen says so" h)

# 4. Studio's default screen (top bar, menu bar, Browser, Playlist, Channel rack, Mixer, the dock area's own
# chrome): every visible item has a path.
file(WRITE "${OUT}/studio.txt" "3 move 700 895
5 pathcoverage on
20 pathcoverage all
")
execute_process(COMMAND "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size 1440x900
                        --layout studio --frames 22 --dev-input "${OUT}/studio.txt"
                RESULT_VARIABLE rc2 OUTPUT_VARIABLE out2 ERROR_VARIABLE err2 TIMEOUT 180)
file(WRITE "${OUT}/studio.log" "${out2}\n---- stderr ----\n${err2}")
string(REGEX MATCH "pathcoverage frame [0-9]+: items ([0-9]+) named ([0-9]+)" _ "${out2}")
set(stItems "${CMAKE_MATCH_1}")
set(stNamed "${CMAKE_MATCH_2}")
string(REGEX MATCHALL "pathcov unnamed [^\n]*" stUnnamed "${out2}")
string(REPLACE ";" " | " stUnnamed "${stUnnamed}")
foreach(w "##topbar" Browser Playlist "Channel rack" Mixer)
  string(FIND "${out2}" "pathcov window \"${w}\"" at)
  check("studio: the ${w} window is on screen" NOT at LESS 0)
endforeach()
check("studio: the default screen has items (${stItems})" stItems GREATER 500)
check("studio: every visible item has a path (${stNamed} of ${stItems}; ${stUnnamed})" stNamed EQUAL stItems)
check("studio: no grammar error" NOT err2 MATCHES "gsf: invalid path")

# 5. The ratchet (tests/k482_baseline.tsv): 16 views (main windows, Settings, dialogs, channel settings, an
# effect, one editor per family); each view's named share may not fall, its implicit (placeholder) count and
# its duplicate paths (two items, one path) may not rise. The baseline only ever gets better.
file(STRINGS "${CMAKE_CURRENT_LIST_DIR}/k482_baseline.tsv" baseLines)
file(WRITE "${OUT}/cov.txt" "3 move 700 895\n5 pathcoverage on\n20 pathcoverage\n")
foreach(line ${baseLines})
  if(line MATCHES "^#" OR line STREQUAL "")
    continue()
  endif()
  string(REPLACE "\t" ";" f "${line}")
  list(GET f 0 view)
  list(GET f 1 flags)
  list(GET f 2 minPm)
  list(GET f 3 maxImp)
  list(GET f 4 maxDup)
  separate_arguments(flagList UNIX_COMMAND "${flags}")
  execute_process(COMMAND "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size 1440x900
                          --layout studio ${flagList} --frames 22 --dev-input "${OUT}/cov.txt"
                  RESULT_VARIABLE rcv OUTPUT_VARIABLE outv ERROR_VARIABLE errv TIMEOUT 180)
  file(WRITE "${OUT}/ratchet_${view}.log" "${outv}\n---- stderr ----\n${errv}")
  if(NOT outv MATCHES "pathcoverage frame [0-9]+: items ([0-9]+) named ([0-9]+) implicit ([0-9]+) duplicates ([0-9]+)")
    check("ratchet ${view}: coverage reported" FALSE)
    continue()
  endif()
  set(vi "${CMAKE_MATCH_1}")
  set(vn "${CMAKE_MATCH_2}")
  set(vimp "${CMAKE_MATCH_3}")
  set(vdup "${CMAKE_MATCH_4}")
  math(EXPR pm "${vn} * 1000 / ${vi}")
  math(EXPR pmSlack "${pm} + 2")  # (a view's item total moves by a few between runs: 2 per mille of slack)
  check("ratchet ${view}: named ${vn}/${vi} (${pm} per mille, baseline ${minPm})" NOT pmSlack LESS minPm)
  check("ratchet ${view}: implicit ${vimp} (baseline ${maxImp})" NOT vimp GREATER maxImp)
  check("ratchet ${view}: duplicate paths ${vdup} (baseline ${maxDup})" NOT vdup GREATER maxDup)
  check("ratchet ${view}: no invalid path" NOT errv MATCHES "gsf: invalid path")
endforeach()

# 6. Menu rows: opening the File menu by its path names its rows menuBar/file/<row> from their English text
# (the same in every language), with no invalid path.
file(WRITE "${OUT}/menu.txt" "3 move 700 895\n10 atpath menuBar/file\n11 down\n12 up\n20 paths menuBar/file\n")
execute_process(COMMAND "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size 1440x900
                        --layout studio --frames 22 --dev-input "${OUT}/menu.txt"
                RESULT_VARIABLE rcm OUTPUT_VARIABLE outm ERROR_VARIABLE errm TIMEOUT 180)
file(WRITE "${OUT}/menu.log" "${outm}\n---- stderr ----\n${errm}")
foreach(row new open save saveAs export quit)
  string(FIND "${outm}" "path menuBar/file/${row} at" at)
  check("menu: menuBar/file/${row} is named" NOT at LESS 0)
endforeach()
check("menu: no invalid path" NOT errm MATCHES "gsf: invalid path")

file(WRITE "${OUT}/option.txt" "5 pathcoverage on\n20 paths fxEditor\n")
# 7. A choice parameter whose name clashes (keyed [#param:n]) names its options as a child segment,
# never as a second key on the same segment (Effector's effect selector).
execute_process(COMMAND "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size 1440x900
                        --plugin gl.effector --frames 22 --dev-input "${OUT}/option.txt"
                RESULT_VARIABLE rco OUTPUT_VARIABLE outo ERROR_VARIABLE erro TIMEOUT 180)
file(WRITE "${OUT}/option.log" "${outo}\n---- stderr ----\n${erro}")
check("option: keyed parameter options stay valid paths" NOT erro MATCHES "gsf: invalid path")
# ... and the editor window's zoom grip (its corner, drawn without an ImGui item) is named in the window.
string(FIND "${outo}" "/zoomGrip at" grip)
check("option: the editor's zoom grip is named" NOT grip LESS 0)

# 8. Generated menu rows carry content keys: the swing presets (one code id per row) are keyed by preset and
# never share a path.
file(WRITE "${OUT}/swing.txt" "3 move 700 895\n5 pathcoverage on\n10 atpath menuBar/tools\n11 down\n12 up\n16 atpath menuBar/tools/swingPresets\n26 pathcoverage all\n26 paths menuBar/tools/swingPresets/\n")
execute_process(COMMAND "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size 1440x900
                        --layout studio --frames 30 --dev-input "${OUT}/swing.txt"
                RESULT_VARIABLE rcs OUTPUT_VARIABLE outs ERROR_VARIABLE errs TIMEOUT 180)
file(WRITE "${OUT}/swing.log" "${outs}\n---- stderr ----\n${errs}")
string(FIND "${outs}" "path menuBar/tools/swingPresets/preset[#preset:" keyed)
check("menu: swing presets keyed by preset" NOT keyed LESS 0)
check("menu: swing presets share no path" NOT outs MATCHES "pathcov duplicate menuBar/tools/swingPresets")
check("menu: swing presets no invalid path" NOT errs MATCHES "gsf: invalid path")

# 9. Context menus are named per menu: a popup opened by a string id is menu[<id>] under its owner (the rack's add
# menu: channelRack/menu[addch]/...), a reviewed popup has its own name (the channel row's menu: channelRack/rowMenu/...),
# and rows named explicitly sit under the menu like the rest. No code-id names in the row menu.
file(WRITE "${OUT}/ctx.txt" "3 move 700 895\n5 pathcoverage on\n8 atpath channelRack/add\n9 down\n10 up\n14 paths channelRack/menu\n15 key escape\n18 atpath channelRack/row[#channel:28]/name\n19 down 1\n20 up 1\n26 pathcoverage all\n26 paths channelRack/rowMenu/\n")
execute_process(COMMAND "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size 1440x900
                        --layout studio --frames 30 --dev-input "${OUT}/ctx.txt"
                RESULT_VARIABLE rcc OUTPUT_VARIABLE outc ERROR_VARIABLE errc TIMEOUT 180)
file(WRITE "${OUT}/ctx.log" "${outc}\n---- stderr ----\n${errc}")
string(FIND "${outc}" "path channelRack/menu[addch]/" addMenu)
check("context: the add menu is channelRack/menu[addch]" NOT addMenu LESS 0)
string(FIND "${outc}" "path channelRack/menu[addch] at" addSelf)
check("context: the menu itself is named by its segment (no window hash)" NOT addSelf LESS 0)
string(FIND "${outc}" "path channelRack/rowMenu/cut at" rowCut)
check("context: the channel row menu is channelRack/rowMenu" NOT rowCut LESS 0)
string(FIND "${outc}" "path channelRack/rowMenu/delete at" rowDel)
check("context: the row menu's delete row has its reviewed name" NOT rowDel LESS 0)
check("context: no code-id name in the row menu" NOT outc MATCHES "pathcov implicit [^\n]*rowMenu")
check("context: no invalid path" NOT errc MATCHES "gsf: invalid path")

# 10. A context menu's submenu: its rows sit under the menu's own segment (pianoRoll/menu[menubtnpop]/select/...),
# never under a bare menu/ (the submenu's own window has no name of its own).
file(WRITE "${OUT}/sub.txt" "3 move 700 895\n5 pathcoverage on\n10 atpath pianoRoll/menubtn\n11 down\n12 up\n16 atpath pianoRoll/menu[menubtnpop]/select\n26 pathcoverage all\n26 paths pianoRoll/\n")
execute_process(COMMAND "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size 1440x900
                        --layout studio --show piano --frames 30 --dev-input "${OUT}/sub.txt"
                RESULT_VARIABLE rcb OUTPUT_VARIABLE outb ERROR_VARIABLE errb TIMEOUT 180)
file(WRITE "${OUT}/sub.log" "${outb}\n---- stderr ----\n${errb}")
string(FIND "${outb}" "path pianoRoll/menu[menubtnpop]/select/selectAll at" subRow)
check("submenu: rows under the context menu's segment" NOT subRow LESS 0)
string(FIND "${outb}" "path pianoRoll/menu/" bareMenu)
check("submenu: no bare menu/ path" bareMenu LESS 0)
check("submenu: no duplicate path" NOT outb MATCHES "pathcov duplicate")
check("submenu: no invalid path" NOT errb MATCHES "gsf: invalid path")

# 11. H2: hint coverage by path. The dev test window has one hinted and one unhinted button: the report lists
# the unhinted one as a gap (helpTest/beta), never the hinted one, and counts the window 1 of 2 hinted.
file(WRITE "${OUT}/hcov.txt" "3 move 700 895\n4 helptestwindow\n5 helpcoverage on\n12 helpcoverage helpTest\n")
execute_process(COMMAND "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size 1440x900
                        --layout studio --frames 16 --dev-input "${OUT}/hcov.txt"
                RESULT_VARIABLE rch OUTPUT_VARIABLE outh ERROR_VARIABLE errh TIMEOUT 180)
file(WRITE "${OUT}/hcov.log" "${outh}\n---- stderr ----\n${errh}")
string(FIND "${outh}" "helpcov gap helpTest/beta" gapBeta)
check("help coverage: the unhinted button is a gap" NOT gapBeta LESS 0)
string(FIND "${outh}" "helpcov gap helpTest/alpha" gapAlpha)
check("help coverage: the hinted button is not a gap" gapAlpha LESS 0)
string(FIND "${outh}" "helpcov window helpTest items 4 hinted 2 containers 1" hwin)
check("help coverage: the window counts 2 of 4 hinted (a tooltip counts), its scroll area a container" NOT hwin LESS 0)
string(FIND "${outh}" "helpcov gap helpTest/area" gapArea)
check("help coverage: a container is never a gap" gapArea LESS 0)

# 3. Nothing edited.
check("naming and pointing edit nothing" out MATCHES "docstate modified 0")
endif()

if(PART EQUAL 2)  # ---- sections 12 to 21
# 12. H4: the status line's hint comes from the element's help topic. A help.json (GRIDLINE_HELP_FILE) gives
# helpTest/alpha a summary unlike its code text; pointed at, the status line shows the topic's. Naming runs only on
# the frames the hint asks for (GRIDLINE_DEV_GSF_IDLE: no always-on naming), the way a user's session runs.
file(WRITE "${OUT}/help.json" "{\"format\":1,\"index\":{},\"topics\":{\"helpTest/alpha\":{\"kind\":\"control\",\"title\":\"Alpha\",\"summary\":\"Alpha from its topic\"}}}\n")
file(WRITE "${OUT}/htopic.txt" "3 move 700 895\n4 helptestwindow\n5 gsfrequest 3\n7 atpath helpTest/alpha\n14 hint\n15 gsfrequest 3\n17 atpath helpTest/beta\n22 hint\n")
foreach(variant topic code)
  if(variant STREQUAL "topic")
    set(helpFile "${OUT}/help.json")
  else()
    set(helpFile "${OUT}/no-help.json")
  endif()
  execute_process(COMMAND ${CMAKE_COMMAND} -E env GRIDLINE_HELP_FILE=${helpFile} GRIDLINE_DEV_GSF_IDLE=1
                          "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size 1440x900
                          --layout studio --frames 24 --dev-input "${OUT}/htopic.txt"
                  RESULT_VARIABLE rct OUTPUT_VARIABLE outt ERROR_VARIABLE errt TIMEOUT 180)
  file(WRITE "${OUT}/htopic_${variant}.log" "${outt}\n---- stderr ----\n${errt}")
  string(REGEX MATCH "hint frame 14: [^\n]*" h14 "${outt}")
  string(REGEX MATCH "hint frame 22: [^\n]*" h22 "${outt}")
  if(variant STREQUAL "topic")
    check("hint from a topic: alpha shows its topic's summary (${h14})" h14 STREQUAL "hint frame 14: Alpha from its topic")
  else()
    check("no help file: alpha shows its code's hint (${h14})" h14 STREQUAL "hint frame 14: Does alpha")
  endif()
  check("hint from a topic: beta (no topic, no hint) shows none (${variant}: ${h22})" h22 STREQUAL "hint frame 22: ")
endforeach()

# 13. H4: tooltips. Gamma has only a tooltip: its topic's summary shows. Alpha has a hint and a tooltip: its topic is
# the hint's, so its tooltip keeps its own text. (The tooltip shows after ImGui's hover delay, ~25 frames.)
file(WRITE "${OUT}/help2.json" "{\"format\":1,\"index\":{},\"topics\":{\"helpTest/alpha\":{\"kind\":\"control\",\"title\":\"Alpha\",\"summary\":\"Alpha from its topic\"},\"helpTest/gamma\":{\"kind\":\"control\",\"title\":\"Gamma\",\"summary\":\"Gamma from its topic\"}}}\n")
file(WRITE "${OUT}/htip.txt" "3 move 700 895\n4 helptestwindow\n5 gsfrequest 3\n7 atpath helpTest/alpha\n50 tooltip\n51 gsfrequest 3\n53 atpath helpTest/gamma\n96 tooltip\n")
execute_process(COMMAND ${CMAKE_COMMAND} -E env GRIDLINE_HELP_FILE=${OUT}/help2.json GRIDLINE_DEV_GSF_IDLE=1
                        "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size 1440x900
                        --layout studio --frames 100 --dev-input "${OUT}/htip.txt"
                RESULT_VARIABLE rcp OUTPUT_VARIABLE outp ERROR_VARIABLE errp TIMEOUT 180)
file(WRITE "${OUT}/htip.log" "${outp}\n---- stderr ----\n${errp}")
string(REGEX MATCH "tooltip frame 50: [^\n]*" t50 "${outp}")
string(REGEX MATCH "tooltip frame 96: [^\n]*" t96 "${outp}")
check("tooltip on a hinted item keeps its own text (${t50})" t50 STREQUAL "tooltip frame 50: Alpha tooltip")
check("tooltip alone shows its topic's summary (${t96})" t96 STREQUAL "tooltip frame 96: Gamma from its topic")

# 14. H5: F1 opens the help card of the element under the pointer (help.context; F1 was Keyboard shortcuts, now
# Ctrl+/). Esc closes it; an element without a topic of its own gets a card with its name and, under "In the <window>",
# the topic of the part or window it is in; the song is never changed.
file(WRITE "${OUT}/hcard.txt" "3 move 700 895\n4 helptestwindow\n5 keys label help.context\n6 keys label help.shortcuts\n7 gsfrequest 3\n9 atpath helpTest/alpha\n12 key f1\n18 helpcard\n19 key escape\n22 helpcard\n23 gsfrequest 3\n25 atpath helpTest/beta\n28 key f1\n34 helpcard\n36 docstate\n")
execute_process(COMMAND ${CMAKE_COMMAND} -E env GRIDLINE_HELP_FILE=${OUT}/help.json GRIDLINE_DEV_GSF_IDLE=1
                        "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size 1440x900
                        --layout studio --frames 40 --dev-input "${OUT}/hcard.txt"
                RESULT_VARIABLE rcc OUTPUT_VARIABLE outc ERROR_VARIABLE errc TIMEOUT 180)
file(WRITE "${OUT}/hcard.log" "${outc}\n---- stderr ----\n${errc}")
string(REGEX MATCH "helpcard frame 18: [^\n]*" c18 "${outc}")
string(REGEX MATCH "helpcard frame 22: [^\n]*" c22 "${outc}")
string(REGEX MATCH "helpcard frame 34: [^\n]*" c34 "${outc}")
check("F1 is the help card (help.context)" outc MATCHES "keys label help.context: F1 ")
string(FIND "${outc}" "keys label help.shortcuts: Ctrl+/ " shortcutsAt)
check("Keyboard shortcuts moved to Ctrl+/" NOT shortcutsAt LESS 0)
check("F1 over alpha opens its card (${c18})" c18 STREQUAL "helpcard frame 18: open helpTest/alpha | Alpha | helpTest/alpha")
check("Esc closes the card (${c22})" c22 STREQUAL "helpcard frame 22: closed")
check("F1 over an element with no topic: a card for it (${c34})" c34 STREQUAL "helpcard frame 34: open helpTest/beta | Beta | ")
check("the help card changes nothing" outc MATCHES "docstate modified 0")

# 15. H5: What's this? (help.whatsThis, Shift+F1, Help > What's this?). A click opens the clicked element's card
# instead of acting: the Play button does not start the song. Esc closes the card, Esc again leaves the mode; the
# song is never changed.
file(WRITE "${OUT}/hwhat.txt" "3 move 700 895\n5 keys label help.whatsThis\n6 whatsthis on\n7 whatsthis\n9 gsfrequest 3\n11 atpath topBar/play\n14 down 0\n15 up 0\n22 helpcard\n23 transport\n24 key escape\n27 helpcard\n28 whatsthis\n29 key escape\n32 whatsthis\n33 docstate\n34 whatsthis on\n36 gsfrequest 3\n38 atpath channelRack/row[#channel:30]/step[#step:1]\n41 down 0\n42 up 0\n48 docstate\n49 helpcard\n")
execute_process(COMMAND ${CMAKE_COMMAND} -E env GRIDLINE_DEV_GSF_IDLE=1
                        "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size 1440x900
                        --layout studio --frames 52 --dev-input "${OUT}/hwhat.txt"
                RESULT_VARIABLE rcw OUTPUT_VARIABLE outw ERROR_VARIABLE errw TIMEOUT 180)
file(WRITE "${OUT}/hwhat.log" "${outw}\n---- stderr ----\n${errw}")
string(FIND "${outw}" "keys label help.whatsThis: Shift+F1 " wKey)
check("What's this? is Shift+F1" NOT wKey LESS 0)
string(REGEX MATCH "whatsthis frame 7: [^\n]*" w7 "${outw}")
check("What's this? turns on (${w7})" w7 STREQUAL "whatsthis frame 7: on")
string(REGEX MATCH "helpcard frame 22: [^\n]*" w22 "${outw}")
string(FIND "${w22}" "helpcard frame 22: open topBar/play | Play |" w22At)
check("a click in What's this? opens the element's card (${w22})" w22At EQUAL 0)
string(REGEX MATCH "transport frame 23: [^\n]*" w23 "${outw}")
check("the click did not press Play (${w23})" w23 MATCHES "playing 0")
string(REGEX MATCH "helpcard frame 27: [^\n]*" w27 "${outw}")
string(REGEX MATCH "whatsthis frame 28: [^\n]*" w28 "${outw}")
check("Esc closes the card first, the mode stays (${w27}; ${w28})" w27 STREQUAL "helpcard frame 27: closed" AND w28 STREQUAL "whatsthis frame 28: on")
string(REGEX MATCH "whatsthis frame 32: [^\n]*" w32 "${outw}")
check("Esc again leaves What's this? (${w32})" w32 STREQUAL "whatsthis frame 32: off")
check("What's this? changes nothing" outw MATCHES "docstate modified 0" AND NOT outw MATCHES "docstate modified 1")
string(REGEX MATCH "helpcard frame 49: [^\n]*" w49 "${outw}")
string(FIND "${w49}" "helpcard frame 49: open channelRack/row[#channel:30]/step[#step:1] |" w49At)
check("a click on a step cell (a drawn control) opens its card and toggles nothing (${w49})" w49At EQUAL 0)

# 16. H5: under What's this? nothing looks hovered: a control that tests the pointer against its own rectangle
# (the help test window's probe) sees no pointer while the overlay owns it, and sees it again once the mode is off.
file(WRITE "${OUT}/hprobe.txt" "3 move 700 895\n4 helptestwindow\n5 gsfrequest 3\n7 atpath helpTest/probe\n10 rectprobe\n11 whatsthis on\n14 rectprobe\n15 whatsthis off\n18 rectprobe\n")
execute_process(COMMAND ${CMAKE_COMMAND} -E env GRIDLINE_DEV_GSF_IDLE=1
                        "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size 1440x900
                        --layout studio --frames 20 --dev-input "${OUT}/hprobe.txt"
                RESULT_VARIABLE rcr OUTPUT_VARIABLE outr ERROR_VARIABLE errr TIMEOUT 180)
file(WRITE "${OUT}/hprobe.log" "${outr}\n---- stderr ----\n${errr}")
string(FIND "${outr}" "rectprobe frame 10: hovered 1" r10)
string(FIND "${outr}" "rectprobe frame 14: hovered 0" r14)
string(FIND "${outr}" "rectprobe frame 18: hovered 1" r18)
check("the rectangle probe sees the pointer normally" NOT r10 LESS 0)
check("under What's this? a rectangle-hover control sees no pointer" NOT r14 LESS 0)
check("with What's this? off it sees the pointer again" NOT r18 LESS 0)

# 17. H5 (HELP_PLAN 5.5): a control's right-click menu ends with "Help: <title>   F1"; the row opens the control's
# help card (beside the control, not the menu). The mixer pan's knob menu.
file(WRITE "${OUT}/hrow.txt" "3 move 700 895\n5 gsfrequest 3\n7 atpath mixer/strips/strip[#mixer:2]/pan\n9 down 1\n10 up 1\n14 gsfrequest 3\n16 atpath mixer/strips/strip[#mixer:2]/menu[kmenu]/help\n18 down 0\n19 up 0\n26 helpcard\n27 docstate\n")
execute_process(COMMAND ${CMAKE_COMMAND} -E env GRIDLINE_DEV_GSF_IDLE=1
                        "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size 1440x900
                        --layout studio --frames 30 --dev-input "${OUT}/hrow.txt"
                RESULT_VARIABLE rch2 OUTPUT_VARIABLE outm ERROR_VARIABLE errm TIMEOUT 180)
file(WRITE "${OUT}/hrow.log" "${outm}\n---- stderr ----\n${errm}")
string(FIND "${outm}" "atpath frame 16: mixer/strips/strip[#mixer:2]/menu[kmenu]/help not shown" rowMissing)
check("the knob menu has a Help row" rowMissing LESS 0)
string(REGEX MATCH "helpcard frame 26: [^\n]*" m26 "${outm}")
string(FIND "${m26}" "helpcard frame 26: open mixer/strips/strip[#mixer:2]/pan |" m26At)
check("the Help row opens the control's card (${m26})" m26At EQUAL 0)
check("the Help row changes nothing" outm MATCHES "docstate modified 0")
# the fader's menu names the fader, not its own popup
file(WRITE "${OUT}/hrowf.txt" "3 move 700 895\n5 gsfrequest 3\n7 atpath mixer/strips/strip[#mixer:2]/volume\n9 down 1\n10 up 1\n14 gsfrequest 3\n16 atpath mixer/strips/strip[#mixer:2]/menu[fadermenu]/help\n18 down 0\n19 up 0\n26 helpcard\n")
execute_process(COMMAND ${CMAKE_COMMAND} -E env GRIDLINE_DEV_GSF_IDLE=1
                        "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size 1440x900
                        --layout studio --frames 30 --dev-input "${OUT}/hrowf.txt"
                RESULT_VARIABLE rch3 OUTPUT_VARIABLE outf ERROR_VARIABLE errf TIMEOUT 180)
file(WRITE "${OUT}/hrowf.log" "${outf}\n---- stderr ----\n${errf}")
string(REGEX MATCH "helpcard frame 26: [^\n]*" f26 "${outf}")
string(FIND "${f26}" "helpcard frame 26: open mixer/strips/strip[#mixer:2]/volume |" f26At)
check("the fader menu's Help row opens the fader's card (${f26})" f26At EQUAL 0)

# 18. H5: a control's menu has its final size and place on its first visible frame (the Help row is there from the
# start; nothing grows or jumps): the knob and fader menus of strip 2 and of strip 8 (near the right edge).
foreach(ctl "2]/pan" "2]/volume" "8]/pan" "8]/volume")
  string(REPLACE "]/" "_" tag "${ctl}")
  file(WRITE "${OUT}/hgeom_${tag}.txt" "3 move 700 895\n5 gsfrequest 3\n7 atpath mixer/strips/strip[#mixer:${ctl}\n9 down 1\n10 up 1\n20 menugeom\n")
  execute_process(COMMAND ${CMAKE_COMMAND} -E env GRIDLINE_DEV_GSF_IDLE=1
                          "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size 1440x900
                          --layout studio --frames 22 --dev-input "${OUT}/hgeom_${tag}.txt"
                  RESULT_VARIABLE rcg OUTPUT_VARIABLE outg ERROR_VARIABLE errg TIMEOUT 180)
  file(WRITE "${OUT}/hgeom_${tag}.log" "${outg}\n---- stderr ----\n${errg}")
  string(REGEX MATCH "menugeom frame 20: first ([^ ]+ [^ ]+ [^ ]+ [^ ]+) now ([^ ]+ [^ ]+ [^ ]+ [^ ]+) clamped ([0-9]+)" g "${outg}")
  set(gFirst "${CMAKE_MATCH_1}")
  set(gNow "${CMAKE_MATCH_2}")
  set(gClamped "${CMAKE_MATCH_3}")
  check("menu of ${ctl}: final size and place on its first frame (${gFirst} / ${gNow})" g AND gFirst STREQUAL gNow)
  check("menu of ${ctl}: the edge safety net never moved it (${gClamped})" gClamped STREQUAL "0")
endforeach()

# 19. H5 (5.5, second part): the mixer strip's menu and a playlist clip's menu end with the Help row too; each row
# opens its owner's card (the strip's plate; the clip, which is drawn on the canvas, by its path) and each menu has
# its final size and place on its first frame.
file(WRITE "${OUT}/hctx.txt" "3 move 700 895\n5 gsfrequest 3\n7 atpath mixer/strips/strip[#mixer:2]/plate\n9 down 1\n10 up 1\n19 menugeom\n20 gsfrequest 3\n22 atpath mixer/strips/strip[#mixer:2]/menu[stripmenu]/help\n24 down 0\n25 up 0\n31 helpcard\n32 key escape\n34 menu open region\n45 menugeom\n46 gsfrequest 3\n48 atpath playlist/menu[clipmenu]/help\n50 down 0\n51 up 0\n57 helpcard\n58 docstate\n")
execute_process(COMMAND ${CMAKE_COMMAND} -E env GRIDLINE_DEV_GSF_IDLE=1
                        "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size 1440x900
                        --layout studio --frames 60 --dev-input "${OUT}/hctx.txt"
                RESULT_VARIABLE rcx OUTPUT_VARIABLE outx ERROR_VARIABLE errx TIMEOUT 180)
file(WRITE "${OUT}/hctx.log" "${outx}\n---- stderr ----\n${errx}")
foreach(fr 19 45)
  string(REGEX MATCH "menugeom frame ${fr}: first ([^ ]+ [^ ]+ [^ ]+ [^ ]+) now ([^ ]+ [^ ]+ [^ ]+ [^ ]+) clamped ([0-9]+)" g "${outx}")
  set(gFirst "${CMAKE_MATCH_1}")
  set(gNow "${CMAKE_MATCH_2}")
  set(gClamped "${CMAKE_MATCH_3}")
  check("context menu (frame ${fr}): final size and place on its first frame (${gFirst} / ${gNow}, clamped ${gClamped})" g AND gFirst STREQUAL gNow AND gClamped STREQUAL "0")
endforeach()
string(REGEX MATCH "helpcard frame 31: [^\n]*" x31 "${outx}")
string(FIND "${x31}" "helpcard frame 31: open mixer/strips/strip[#mixer:2]/plate |" x31At)
check("the strip menu's Help row opens the strip's card (${x31})" x31At EQUAL 0)
string(REGEX MATCH "helpcard frame 57: [^\n]*" x57 "${outx}")
string(FIND "${x57}" "helpcard frame 57: open playlist/arrangement/clip[#clip:" x57At)
string(FIND "${x57}" "| playlist" x57Win)
check("the clip menu's Help row opens the clip's card, with the Playlist's topic (${x57})" x57At EQUAL 0 AND NOT x57Win LESS 0)
check("the strip and clip Help rows change nothing" outx MATCHES "docstate modified 0")

# 20. H6: the Help window. Typing searches (the golden's "fader" order); Down picks the next result; a narrow window
# shows the list or the reader (Enter opens, Esc goes back); Esc then clears the search, then closes the window.
# The F1 card's "More help..." opens the window at the card's topic (a strip's plate: the Mixer's).
file(WRITE "${OUT}/hwin.txt" "3 move 700 895\n5 helpwindow open\n8 text fader\n12 helpwindow describe\n13 key down\n16 helpwindow describe\n17 helpwindow size 420 520\n21 helpwindow describe\n22 key enter\n25 helpwindow describe\n26 key escape\n29 helpwindow describe\n30 key escape\n33 helpwindow describe\n34 key escape\n37 helpwindow describe\n39 gsfrequest 3\n41 atpath mixer/strips/strip[#mixer:2]/plate\n43 key f1\n49 helpcard\n50 gsfrequest 3\n52 atpath helpCard/moreHelp\n54 down 0\n55 up 0\n60 helpwindow describe\n61 docstate\n")
# (the frozen topics of the search golden, tests/k482/search_topics.*: content waves do not move this test)
execute_process(COMMAND ${CMAKE_COMMAND} -E env GRIDLINE_DEV_GSF_IDLE=1 "GRIDLINE_HELP_FILE=${CMAKE_CURRENT_LIST_DIR}/k482/search_topics.json"
                        "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size 1440x900
                        --layout studio --frames 64 --dev-input "${OUT}/hwin.txt"
                RESULT_VARIABLE rcw OUTPUT_VARIABLE outw ERROR_VARIABLE errw TIMEOUT 180)
file(WRITE "${OUT}/hwin.log" "${outw}\n---- stderr ----\n${errw}")
foreach(pair "12|open query \"fader\" results 3 topic type:fader.volume wide first type:fader.volume, mixer/inspector/strip/disable, mixer/inspector/sends/row[#mixer:*]/pre"
             "16|topic mixer/inspector/strip/disable wide"
             "21|topic mixer/inspector/strip/disable narrow list"
             "25|topic mixer/inspector/strip/disable narrow reader"
             "29|narrow list"
             "33|open query \"\" results 0"
             "37|closed"
             "60|topic mixer ")
  string(FIND "${pair}" "|" bar)
  string(SUBSTRING "${pair}" 0 ${bar} fr)
  math(EXPR bar "${bar} + 1")
  string(SUBSTRING "${pair}" ${bar} -1 want)
  string(REGEX MATCH "helpwindow frame ${fr}: [^\n]*" line "${outw}")
  string(FIND "${line}" "${want}" at)
  check("help window, frame ${fr}: ${want} (${line})" NOT at LESS 0)
endforeach()
string(FIND "${outw}" "helpcard frame 49: open mixer/strips/strip[#mixer:2]/plate" cardAt)
check("F1 opened the strip's card (the Mixer's topic) before More help" NOT cardAt LESS 0)
check("the Help window changes nothing" outw MATCHES "docstate modified 0")

# 21. H7 wave 3 (and F2): topics compose the status line from their summary, actions or line and the bound
# key; with the default keymap each line is byte for byte the code's old hint (tests/k482/statusline_hints.tsv, recorded
# before the change). A rebound key shows in the line, and F1 opens the control's own topic.
file(STRINGS "${CMAKE_CURRENT_LIST_DIR}/k482/statusline_hints.tsv" tbRows REGEX "^[a-zA-Z]" ENCODING UTF-8)
set(tbIn "")
set(f 10)
foreach(row IN LISTS tbRows)
  string(FIND "${row}" "\t" tab)
  string(SUBSTRING "${row}" 0 ${tab} tbPath)
  math(EXPR f1 "${f} + 2")
  math(EXPR f2 "${f} + 5")
  if(tbPath MATCHES "^pianoRoll/" AND NOT tbPiano)  # (the piano roll opens once, with its key)
    set(tbPiano 1)
    math(EXPR fP "${f} - 3")
    string(APPEND tbIn "${fP} key f7\n")
  endif()
  string(APPEND tbIn "${f} gsfrequest 3\n${f1} atpath ${tbPath}\n${f2} hint\n")
  math(EXPR f "${f} + 8")
endforeach()
math(EXPR fF1a "${f} + 2")
math(EXPR fF1b "${f} + 4")
math(EXPR fF1c "${f} + 10")
string(APPEND tbIn "${f} gsfrequest 3\n${fF1a} atpath topBar/stop\n${fF1b} key f1\n${fF1c} helpcard\n")
# H7 tagging: F1 over a knob with no topic of its own shows how knobs work (its type topic, from the widget's tag)
math(EXPR fTy "${fF1c} + 2")
math(EXPR fTya "${fTy} + 2")
math(EXPR fTyb "${fTy} + 4")
math(EXPR fTyc "${fTy} + 10")
string(APPEND tbIn "${fTy} key f1\n${fTy} gsfrequest 3\n${fTya} atpath topBar/masterVolume\n${fTyb} key f1\n${fTyc} helpcard\n")
math(EXPR tbFrames "${fTyc} + 3")
file(WRITE "${OUT}/tb.txt" "${tbIn}")
# The master volume has a topic of its own now: the type fallback is shown with a copy of help.json without it.
file(READ "${CMAKE_CURRENT_LIST_DIR}/../assets/help/help.json" tbHelp)
string(JSON tbHelp REMOVE "${tbHelp}" topics "topBar/masterVolume")
file(WRITE "${OUT}/help_tb.json" "${tbHelp}")
execute_process(COMMAND ${CMAKE_COMMAND} -E env GRIDLINE_DEV_GSF_IDLE=1 GRIDLINE_HELP_FILE=${OUT}/help_tb.json
                        "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size 1440x900
                        --layout studio --frames ${tbFrames} --dev-input "${OUT}/tb.txt"
                RESULT_VARIABLE rct OUTPUT_VARIABLE outt ERROR_VARIABLE errt TIMEOUT 180)
file(WRITE "${OUT}/tb.log" "${outt}\n---- stderr ----\n${errt}")
set(f 10)
foreach(row IN LISTS tbRows)
  string(FIND "${row}" "\t" tab)
  string(SUBSTRING "${row}" 0 ${tab} tbPath)
  math(EXPR tab "${tab} + 1")
  string(SUBSTRING "${row}" ${tab} -1 tbWant)
  math(EXPR f2 "${f} + 5")
  string(REGEX MATCH "hint frame ${f2}: [^\n]*" tbLine "${outt}")
  string(LENGTH "hint frame ${f2}: " pre)
  string(SUBSTRING "${tbLine}" ${pre} -1 tbGot)
  check("${tbPath}: the status line is the code's old hint, byte for byte (${tbGot})" tbGot STREQUAL tbWant)
  math(EXPR f "${f} + 8")
endforeach()
string(FIND "${outt}" "helpcard frame ${fF1c}: open topBar/stop | Stop | topBar/stop" tbCard)
check("F1 over Stop opens Stop's own topic (its chain starts with topBar/stop)" NOT tbCard LESS 0)
string(FIND "${outt}" "helpcard frame ${fTyc}: open topBar/masterVolume | Knob | type:knob.unipolar" tbType)
check("F1 over the master volume (its topic removed) shows the knob type topic its widget tagged it with" NOT tbType LESS 0)
# rebinding pattern.new: the New pattern line follows the key
set(tbCfg "${OUT}/cfg_rebind")
file(MAKE_DIRECTORY "${tbCfg}/gridline")
file(WRITE "${tbCfg}/gridline/settings.json" "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"keys.bindings\": \"{\\\"pattern.new\\\":[\\\"Ctrl+Alt+F4\\\"]}\"}}\n")
file(WRITE "${OUT}/tbk.txt" "10 gsfrequest 3\n12 atpath topBar/newPattern\n15 hint\n")
execute_process(COMMAND ${CMAKE_COMMAND} -E env GRIDLINE_DEV_GSF_IDLE=1 "GRIDLINE_CONFIG_HOME=${tbCfg}"
                        "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size 1440x900
                        --frames 18 --dev-input "${OUT}/tbk.txt"  # (no --layout: a dev layout keeps the user's bindings out)
                RESULT_VARIABLE rck OUTPUT_VARIABLE outk ERROR_VARIABLE errk TIMEOUT 180)
file(WRITE "${OUT}/tbk.log" "${outk}\n---- stderr ----\n${errk}")
string(REGEX MATCH "hint frame 15: [^\n]*" tbKey "${outk}")
check("a rebound pattern.new shows in the New pattern line (${tbKey})" tbKey STREQUAL "hint frame 15: New pattern (Ctrl+Alt+F4)")
# a tool button's line comes from its topic too (ui::ToolButton through ui::Hint): a help file whose Delete tool topic
# says something else shows that, with the bound key
file(WRITE "${OUT}/tool_topic.json" "{\"format\": 1, \"index\": {}, \"topics\": {\"playlist/toolbar/playlistToolDelete\": {\"kind\": \"control\", \"title\": \"Delete tool\", \"summary\": \"Deletes clips.\", \"statusline\": \"Delete ({key}): the line of its topic\", \"commands\": [\"playlist.toolDelete\"]}}}\n")
file(WRITE "${OUT}/tbt.txt" "10 gsfrequest 3\n12 atpath playlist/toolbar/playlistToolDelete\n15 hint\n")
execute_process(COMMAND ${CMAKE_COMMAND} -E env GRIDLINE_DEV_GSF_IDLE=1 "GRIDLINE_HELP_FILE=${OUT}/tool_topic.json"
                        "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size 1440x900
                        --layout studio --frames 18 --dev-input "${OUT}/tbt.txt"
                RESULT_VARIABLE rct2 OUTPUT_VARIABLE outt2 ERROR_VARIABLE errt2 TIMEOUT 180)
file(WRITE "${OUT}/tbt.log" "${outt2}\n---- stderr ----\n${errt2}")
string(REGEX MATCH "hint frame 15: [^\n]*" tbTool "${outt2}")
check("a tool button's status line comes from its topic (${tbTool})" tbTool STREQUAL "hint frame 15: Delete (D): the line of its topic")
endif()

if(PART EQUAL 3)  # ---- plugin controls, crash reports, German, the Coverage page and the topic editor
# 15. #52: a plugin's control in its window (an effect window's, channel settings') has no topic of its own: F1 and
# What's this? show its plugin's parameter topic (plugin[<type>]/params/<name>); one option of a segmented parameter
# shows the parameter's. The status line keeps the code's value read-out (a run-time line, H7). Demo: mixer track
# index 7 (id 3) has an EQ in slot index 1 ("slot:2"); channel index 8 (id 36) is an Analog synth.
file(WRITE "${OUT}/help52.json" "{\"format\": 1, \"index\": {}, \"topics\": {\"plugin[gl.eq]/params/band{n}Gain\": {\"kind\": \"pluginParam\", \"title\": \"Band {n} gain\", \"summary\": \"How much band {n} raises or lowers.\"}, \"plugin[gl.analog]/params/filterMode\": {\"kind\": \"pluginParam\", \"title\": \"Filter type\", \"summary\": \"The filter's response.\"}}}\n")
file(WRITE "${OUT}/h52.txt" "3 move 700 895\n5 gsfrequest 3\n7 atpath fxEditor[#mixer:3/slot:2]/params/band2Gain\n10 hint\n11 key f1\n17 helpcard\n18 key escape\n21 gsfrequest 3\n23 atpath channelSettings[#channel:36]/params/filterMode[#option:2]\n26 key f1\n32 helpcard\n33 key escape\n36 whatsthis on\n38 gsfrequest 3\n40 atpath channelSettings[#channel:36]/params/filterMode\n43 down 0\n44 up 0\n50 helpcard\n51 key escape\n53 whatsthis off\n54 docstate\n")
execute_process(COMMAND ${CMAKE_COMMAND} -E env GRIDLINE_DEV_GSF_IDLE=1 "GRIDLINE_HELP_FILE=${OUT}/help52.json"
                        "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size 1440x900
                        --layout studio --fx 7 1 --chan 8 --frames 56 --dev-input "${OUT}/h52.txt"
                RESULT_VARIABLE rc52 OUTPUT_VARIABLE out52 ERROR_VARIABLE err52 TIMEOUT 180)
file(WRITE "${OUT}/h52.log" "${out52}\n---- stderr ----\n${err52}")
string(REGEX MATCH "helpcard frame 17: [^\n]*" p17 "${out52}")
check("F1 over an EQ band gain in the effect window: the EQ's parameter topic (${p17})"
      p17 STREQUAL "helpcard frame 17: open fxEditor[#mixer:3/slot:2]/params/band2Gain | Band 2 gain | plugin[gl.eq]/params/band{n}Gain")
string(REGEX MATCH "helpcard frame 32: [^\n]*" p32 "${out52}")
check("F1 over one option of a channel-settings segmented control: its parameter's topic (${p32})"
      p32 STREQUAL "helpcard frame 32: open channelSettings[#channel:36]/params/filterMode[#option:2] | Filter type | plugin[gl.analog]/params/filterMode")
string(REGEX MATCH "helpcard frame 50: [^\n]*" p50 "${out52}")
check("What's this? on a channel-settings control: its plugin's parameter topic (${p50})"
      p50 STREQUAL "helpcard frame 50: open channelSettings[#channel:36]/params/filterMode | Filter type | plugin[gl.analog]/params/filterMode")
string(REGEX MATCH "hint frame 10: [^\n]*" p10 "${out52}")
string(FIND "${p10}" "How much band" p10Topic)
check("the status line over the knob keeps its value read-out, not the topic's summary (${p10})" p10 MATCHES "^hint frame 10: Band 2 gain: " AND p10Topic LESS 0)
check("#52: nothing edited" out52 MATCHES "docstate modified 0")

# 16. #37: crash and error reports name the interface element in play by its GSF path: the window under the pointer,
# the element held and the last one pressed. The Snare strip's pan (mixer track 7) is pressed by its path and held,
# then the run fails: a crash (SIGSEGV), and a caught failure in a frame (the run goes on).
foreach(kind segv exception)
  set(cfg37 "${OUT}/cfg37_${kind}")
  file(REMOVE_RECURSE "${cfg37}")
  file(MAKE_DIRECTORY "${cfg37}/gridline")
  file(WRITE "${cfg37}/gridline/settings.json" "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true}}\n")
  file(WRITE "${OUT}/h37.txt" "3 move 700 895\n20 atpath mixer/strips/strip[#mixer:7]/pan\n22 down 0\n28 notify error k37 test failure\n29 logtail 1\n")
  execute_process(COMMAND ${CMAKE_COMMAND} -E env "GRIDLINE_CONFIG_HOME=${cfg37}" "GRIDLINE_CRASH_TEST_FORCE=${kind}@34"
                          "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size 1440x900
                          --layout studio --show mixer --frames 40 --dev-input "${OUT}/h37.txt"
                  RESULT_VARIABLE rc37 OUTPUT_VARIABLE out37 ERROR_VARIABLE err37 TIMEOUT 180)
  file(WRITE "${OUT}/h37_${kind}.log" "rc ${rc37}\n${out37}\n---- stderr ----\n${err37}")
  if(kind STREQUAL "segv")
    set(rkind crash)
  else()
    set(rkind exception)
  endif()
  file(GLOB rep37 "${cfg37}/gridline/crash-reports/${rkind}-*.txt")
  list(LENGTH rep37 n37)
  set(t37 "")
  if(n37 EQUAL 1)
    file(READ "${rep37}" t37)
  endif()
  check("#37 ${kind}: one ${rkind} report (${n37}, rc ${rc37})" n37 EQUAL 1)
  string(FIND "${t37}" "\nui window: mixer\nui held: mixer/strips/strip[#mixer:7]/pan\nui last pressed: mixer/strips/strip[#mixer:7]/pan (" at37)
  string(REGEX MATCH "\nui [^\n]*" first37 "${t37}")
  check("#37 ${kind}: the report names the window, the held and the last pressed element (${first37})" NOT at37 LESS 0)
  if(kind STREQUAL "exception")
    check("#37 exception: the run goes on" rc37 EQUAL 0)
    string(REGEX MATCH "logtail frame 29: [^\n]*" log37 "${out37}")
    string(FIND "${log37}" "k37 test failure [ui: mixer/strips/strip[#mixer:7]/pan]" logAt37)
    check("#37: an error's log line names the element held (${log37})" NOT logAt37 LESS 0)
  endif()
endforeach()

# 17. H10: help in the interface language. With German (GRIDLINE_LANG=de) and the shipped help, F1 over
# the pattern box shows its German title, and the status line its German line (neither is in the interface
# catalogue: the help catalogue's own texts); a topic the German
# help catalogue has no text for falls back to English (or to the interface catalogue's text).
file(WRITE "${OUT}/h10.txt" "3 move 700 895\n5 gsfrequest 3\n7 atpath topBar/pattern\n10 hint\n11 key f1\n17 helpcard\n18 key escape\n20 gsfrequest 3\n22 atpath mixer/strips/strip[#mixer:7]/plate\n24 key f1\n30 helpcard\n31 docstate\n33 key escape\n35 helpwindow query Statusleiste\n38 helpwindow describe\n40 helpwindow query status\n43 helpwindow describe\n")
execute_process(COMMAND ${CMAKE_COMMAND} -E env GRIDLINE_DEV_GSF_IDLE=1 GRIDLINE_LANG=de
                        "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size 1440x900
                        --layout studio --show mixer --frames 46 --dev-input "${OUT}/h10.txt"
                RESULT_VARIABLE rc10 OUTPUT_VARIABLE out10 ERROR_VARIABLE err10 TIMEOUT 180)
file(WRITE "${OUT}/h10.log" "${out10}\n---- stderr ----\n${err10}")
# The German texts come from the shipped catalogues, so a reviewed wording does not break the check; both
# must exist and differ from the English, so the check still proves German is shown.
# The status line is the help topic's own line with its {actions} filled in, both from help/de.po.
poText(deLine "${CMAKE_CURRENT_LIST_DIR}/../assets/i18n/help/de.po" "topBar/pattern"
       "Selected pattern: {actions} (edited by the channel rack and piano roll)")
poText(deActions "${CMAKE_CURRENT_LIST_DIR}/../assets/i18n/help/de.po" "topBar/pattern"
       "click to choose, scroll to step, right-click: rename & options")
set(deHint "")
if(NOT "${deLine}" STREQUAL "" AND NOT "${deActions}" STREQUAL "")
  string(REPLACE "{actions}" "${deActions}" deHint "${deLine}")
endif()
poText(deTitle "${CMAKE_CURRENT_LIST_DIR}/../assets/i18n/help/de.po" "topBar/pattern" "Selected pattern")
# (check() is a macro and drops empty arguments, so the comparisons are made here)
set(deHintOk FALSE)
if(NOT "${deHint}" STREQUAL "" AND NOT "${deLine}" STREQUAL "Selected pattern: {actions} (edited by the channel rack and piano roll)")
  set(deHintOk TRUE)
endif()
set(deTitleOk FALSE)
if(NOT "${deTitle}" STREQUAL "" AND NOT "${deTitle}" STREQUAL "Selected pattern")
  set(deTitleOk TRUE)
endif()
check("H10: help/de.po has one German status line for the pattern box (${deHint})" deHintOk)
check("H10: help/de.po has one German title for topBar/pattern (${deTitle})" deTitleOk)
string(REGEX MATCH "hint frame 10: [^\n]*" g10 "${out10}")
set(g10At -1)
if("${g10}" STREQUAL "hint frame 10: ${deHint}")
  set(g10At 0)
endif()
check("H10: the pattern box's status line in German (${g10})" g10At EQUAL 0 AND deHintOk)
string(REGEX MATCH "helpcard frame 17: [^\n]*" g17 "${out10}")
string(FIND "${g17}" "helpcard frame 17: open topBar/pattern | ${deTitle} | topBar/pattern" g17At)
check("H10: F1 over the pattern box shows its German title (${g17})" g17At EQUAL 0 AND deTitleOk)
string(REGEX MATCH "helpcard frame 30: [^\n]*" g30 "${out10}")
string(FIND "${g30}" "helpcard frame 30: open mixer/strips/strip[#mixer:7]/plate | " g30At)
string(FIND "${g30}" " | mixer/strips/strip[#mixer:*]/plate" g30Topic)
check("H10: a topic without German falls back (${g30})" g30At EQUAL 0 AND g30Topic GREATER 0)
check("H10: nothing edited" out10 MATCHES "docstate modified 0")
# Help search in the interface language: the German title finds its topic, an English title still does.
string(REGEX MATCH "helpwindow frame 38: [^\n]*" s41 "${out10}")
string(FIND "${s41}" "query \"Statusleiste\"" s41q)
string(FIND "${s41}" " first statusBar" s41At)
check("H10 search: the German title finds its topic (${s41})" s41q GREATER 0 AND s41At GREATER 0)
string(REGEX MATCH "helpwindow frame 43: [^\n]*" s47 "${out10}")
string(FIND "${s47}" "query \"status\"" s47q)
string(FIND "${s47}" " first statusBar," s47At)
check("H10 search: an English word still finds it in German (${s47})" s47q GREATER 0 AND s47At GREATER 0)

# 18. H9 (HELP_PLAN 5.7): the developer Coverage page (GRIDLINE_DEV_HELP=1) counts what the CLI counts (gridline
# help-coverage, itself checked against check_help --coverage by k482_help_coverage); without the switch the page
# is not offered and loads nothing.
get_filename_component(binDir "${APP}" DIRECTORY)
execute_process(COMMAND "${binDir}/gridline" help-coverage "${CMAKE_CURRENT_LIST_DIR}/../help" OUTPUT_VARIABLE cov18)
string(REPLACE "\n" ";" lines18 "${cov18}")
set(p18 0)
set(o18 0)
set(t18 0)
set(y18 0)
set(m18 0)
foreach(line ${lines18})
  string(REPLACE "\t" ";" c "${line}")
  list(LENGTH c nc)
  if(nc EQUAL 6)
    list(GET c 1 v1)
    if(v1 MATCHES "^[0-9]+$")
      list(GET c 2 v2)
      list(GET c 3 v3)
      list(GET c 4 v4)
      list(GET c 5 v5)
      math(EXPR p18 "${p18} + ${v1}")
      math(EXPR o18 "${o18} + ${v2}")
      math(EXPR t18 "${t18} + ${v3}")
      math(EXPR y18 "${y18} + ${v4}")
      math(EXPR m18 "${m18} + ${v5}")
    endif()
  endif()
endforeach()
file(WRITE "${OUT}/h18.txt" "3 move 700 895\n5 helpwindow open page:coverage\n12 helpdev\n13 docstate\n")
foreach(dev 1 0)
  execute_process(COMMAND ${CMAKE_COMMAND} -E env GRIDLINE_DEV_GSF_IDLE=1 GRIDLINE_DEV_HELP=${dev}
                          "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size 1440x900
                          --layout studio --frames 16 --dev-input "${OUT}/h18.txt"
                  RESULT_VARIABLE rc18 OUTPUT_VARIABLE out18 ERROR_VARIABLE err18 TIMEOUT 180)
  file(WRITE "${OUT}/h18_${dev}.log" "${out18}\n---- stderr ----\n${err18}")
  string(REGEX MATCH "helpdev frame 12: [^\n]*" d18 "${out18}")
  if(dev)
    check("H9: the Coverage page counts what the CLI counts (${d18}; CLI ${p18} ${o18} ${t18} ${y18} ${m18})"
          d18 MATCHES "^helpdev frame 12: coverage paths ${p18} own ${o18} template ${t18} type only ${y18} missing ${m18} areas [0-9]+ gaps [0-9]+$"
          AND p18 GREATER 1000)
  else()
    string(FIND "${d18}" "helpdev frame 12: off" off18)
    string(FIND "${d18}" "coverage not loaded" none18)
    check("H9: without GRIDLINE_DEV_HELP the page loads nothing" off18 EQUAL 0 AND none18 GREATER 0)
  endif()
  check("H9: nothing edited (dev ${dev})" out18 MATCHES "docstate modified 0")
endforeach()

# 19. H9 (HELP_PLAN 5.7): the topic editor, on a copy of help/ (GRIDLINE_DEV_HELP_DIR): an existing topic edited and
# saved shows at once (F1 over the plate shows the new title), only its block of its file changes and the other files
# stay byte for byte; a summary of two sentences is refused; a gap ("aboutGridline") gets a new topic in a new file and
# the Coverage page counts one gap less.
set(h19 "${OUT}/help19")
file(REMOVE_RECURSE "${h19}")
file(COPY "${CMAKE_CURRENT_LIST_DIR}/../help/" DESTINATION "${h19}")
# aboutGridline has a topic now: the copy drops it, so the editor has a gap to fill.
file(READ "${h19}/windows/panels.gsfhelp" panels19)
string(FIND "${panels19}" "--- topic\nid: aboutGridline\n" ab0)
string(FIND "${panels19}" "--- topic\nid: autoEdit\n" ab1)
math(EXPR abLen "${ab1} - ${ab0}")
string(SUBSTRING "${panels19}" ${ab0} ${abLen} abTopic)
string(REPLACE "${abTopic}" "" panels19 "${panels19}")
file(WRITE "${h19}/windows/panels.gsfhelp" "${panels19}")
file(READ "${h19}/windows/mixer.gsfhelp" mixerBefore)
file(WRITE "${OUT}/h19.txt" "3 move 700 895
5 helpwindow open page:coverage
8 helpdev
9 helpdev edit mixer/strips/strip[#mixer:7]/plate
10 helpdev set title Mixer track (edited)
11 helpdev save
12 helpwindow close
14 gsfrequest 3
16 atpath mixer/strips/strip[#mixer:7]/plate
18 key f1
24 helpcard
25 key escape
26 helpdev edit aboutGridline
27 helpdev set summary Shows the version. Then the credits.
28 helpdev save
29 helpdev set summary Shows the version, the credits and the licences.
30 helpdev set keywords about, version, credits
31 helpdev save
33 helpwindow open page:coverage
36 helpdev
37 docstate
")
execute_process(COMMAND ${CMAKE_COMMAND} -E env GRIDLINE_DEV_GSF_IDLE=1 GRIDLINE_DEV_HELP=1 "GRIDLINE_DEV_HELP_DIR=${h19}" GRIDLINE_HELP_FILE=${OUT}/help19_none.json
                        "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size 1440x900
                        --layout studio --show mixer --frames 40 --dev-input "${OUT}/h19.txt"
                RESULT_VARIABLE rc19 OUTPUT_VARIABLE out19 ERROR_VARIABLE err19 TIMEOUT 180)
file(WRITE "${OUT}/h19.log" "${out19}\n---- stderr ----\n${err19}")
string(REGEX MATCH "helpdev frame 9: [^\n]*" e9 "${out19}")
string(FIND "${e9}" "helpdev frame 9: editor mixer/strips/strip[#mixer:*]/plate | existing | windows/mixer.gsfhelp | checks 0" e9At)
check("H9 editor: a path opens its topic (${e9})" e9At EQUAL 0)
string(REGEX MATCH "helpdev frame 11: [^\n]*" e11 "${out19}")
string(FIND "${e11}" "| Saved to help/windows/mixer.gsfhelp" e11At)
check("H9 editor: saved (${e11})" e11At GREATER 0)
string(REGEX MATCH "helpcard frame 24: [^\n]*" e24 "${out19}")
string(FIND "${e24}" "helpcard frame 24: open mixer/strips/strip[#mixer:7]/plate | Mixer track (edited) |" e24At)
check("H9 editor: F1 shows the saved topic at once (${e24})" e24At EQUAL 0)
file(READ "${h19}/windows/mixer.gsfhelp" mixerAfter)
string(REPLACE "title: Mixer track\nsummary: One mixer track" "title: Mixer track (edited)\nsummary: One mixer track" mixerExpect "${mixerBefore}")
check("H9 editor: only the topic's title line changed in its file" mixerAfter STREQUAL mixerExpect)
execute_process(COMMAND ${CMAKE_COMMAND} -E compare_files "${h19}/types.gsfhelp" "${CMAKE_CURRENT_LIST_DIR}/../help/types.gsfhelp" RESULT_VARIABLE same19)
check("H9 editor: another file is untouched" same19 EQUAL 0)
string(REGEX MATCH "helpdev frame 28: [^\n]*" e28 "${out19}")
string(FIND "${e28}" "| new | windows/aboutGridline.gsfhelp | checks 1 | Not saved: The summary is more than one sentence." e28At)
check("H9 editor: a two-sentence summary is refused (${e28})" e28At GREATER 0)
string(REGEX MATCH "helpdev frame 31: [^\n]*" e31 "${out19}")
string(FIND "${e31}" "| Saved to help/windows/aboutGridline.gsfhelp" e31At)
check("H9 editor: a new topic for a gap is saved (${e31})" e31At GREATER 0)
set(new19 "")
if(EXISTS "${h19}/windows/aboutGridline.gsfhelp")
  file(READ "${h19}/windows/aboutGridline.gsfhelp" new19)
endif()
check("H9 editor: the new file holds the topic (${new19})" new19 STREQUAL "--- topic\nid: aboutGridline\nkind: window\ntitle: About gridline\nsummary: Shows the version, the credits and the licences.\nkeywords: [about, version, credits]\nstatus: draft\n---\n")
string(REGEX MATCH "helpdev frame 8: coverage paths [0-9]+ own [0-9]+ template [0-9]+ type only [0-9]+ missing ([0-9]+)" c8 "${out19}")
set(miss8 "${CMAKE_MATCH_1}")
string(REGEX MATCH "helpdev frame 36: coverage paths [0-9]+ own [0-9]+ template [0-9]+ type only [0-9]+ missing ([0-9]+)" c36 "${out19}")
set(miss36 "${CMAKE_MATCH_1}")
if(miss8 STREQUAL "")
  set(miss8 0)
endif()
if(miss36 STREQUAL "")
  set(miss36 -1)
endif()
math(EXPR less19 "${miss8} - 1")
check("H9 editor: the Coverage page counts one gap less (${miss8} -> ${miss36})" miss36 EQUAL less19)
check("H9 editor: the song is not edited" out19 MATCHES "docstate modified 0")
endif()

if(fails GREATER 0)
  message(FATAL_ERROR "FAIL: ${fails} check(s) failed")
endif()
