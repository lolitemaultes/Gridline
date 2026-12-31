# Gridline: K-534 R1 / R4, Clips and Smooth are not in 0.8.0 and every way in lands in Studio. The app runs
# hidden (isolated config and HOME, SDL's dummy audio):
#   1. a saved ui.layout of live / logic (and performance / tracks): Studio, the card once with OK and Read more
#      (no close box), the settings file now says studio and keeps the layouts' own keys; Read more opens the
#      docs page (a hidden run prints "open url: ...");
#   2. the next start: Studio, no card;
#   3. --layout live / logic / clips / smooth: Studio this run, one line on stderr, no card, nothing saved;
#   4. --switch-layout logic@10 from the Tracker: Studio;
#   5. the Tracker and Studio as saved: unchanged, no card, no note;
#   6. nothing offers Clips or Smooth any more (D1b): no row under View > Window layout (Studio, Tracker), no card on
#      the welcome screen's layout page or in Settings > Interface.
#   6b. a saved Clips/Smooth shortcut set or menu style in Studio or the Tracker: the layout's own, stored values kept;
#   7. stacked with another notice: one width, one right edge, a gap of at least 8 px.
#   8. notices of one line, of two and of a text that wraps: the card has room for all of its text.
#   cmake -DAPP=<gridline-app> -DDEMO=<song> -DOUT=<dir> -P k534_redirect_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/home")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")
set(ENV{HOME} "${OUT}/home")
set(ENV{GRIDLINE_CACHE_DIR} "${OUT}/cache")
set(NOTE "Clips and Smooth are being rebuilt. Your projects and their clips are untouched. Gridline opens in Studio for now; both layouts return in a later version.")
string(REPLACE "." "\\." NOTE_RE "${NOTE}")
string(REPLACE ";" "." NOTE_RE "${NOTE_RE}")  # (a ; would split the check's arguments)

# run(<tag> <settings values json, "" = keep the file> <script> [app args...]): out, err and the settings file afterwards (cfg)
function(run tag values script)
  set(cfgdir "${OUT}/cfg_${tag}")
  if(NOT values STREQUAL "")
    file(REMOVE_RECURSE "${cfgdir}")
    file(MAKE_DIRECTORY "${cfgdir}/gridline")
    file(WRITE "${cfgdir}/gridline/settings.json" "{\"format\": \"gridline-settings\", \"values\": {${values}}}\n")
  endif()
  set(ENV{GRIDLINE_CONFIG_HOME} "${cfgdir}")
  file(WRITE "${OUT}/${tag}.txt" "${script}")
  execute_process(COMMAND "${APP}" --hidden --no-ui-sounds --size 1440x900 --frames 40 --dev-input "${OUT}/${tag}.txt" ${ARGN}
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 240)
  file(WRITE "${OUT}/${tag}.out" "${out}\n--- stderr\n${err}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${tag}: gridline-app failed (${rc}): ${err}\n${out}")
  endif()
  set(cfg "")
  if(EXISTS "${cfgdir}/gridline/settings.json")
    file(READ "${cfgdir}/gridline/settings.json" cfg)
  endif()
  set(out "${out}" PARENT_SCOPE)
  set(err "${err}" PARENT_SCOPE)
  set(cfg "${cfg}" PARENT_SCOPE)
endfunction()
function(check msg)
  if(NOT (${ARGN}))
    message(FATAL_ERROR "FAIL: ${msg}\nOutput:\n${out}\nStderr:\n${err}")
  endif()
  message(STATUS "ok - ${msg}")
endfunction()

set(SCRIPT "18 launcher
20 toastlist
24 toastaction 1
26 toastlist
32 quit discard
")
set(PLAIN "18 launcher
20 toastlist
32 quit discard
")
set(OWN "\"ui.layoutChosen\": true, \"clips.tileSize\": 2, \"ui.layout.live.view\": \"session\", \"keys.bindings.logic\": \"k534-kept\"")

# ---- 1-2. The saved choice, then the next start.
foreach(old live logic performance tracks)
  run(saved_${old} "\"ui.layout\": \"${old}\", ${OWN}" "${SCRIPT}")
  check("${old}: Studio" out MATCHES "layout active=studio setting=studio")
  check("${old}: the card, with OK and Read more and no close box"
        out MATCHES "toastlist frame 20: 1\n  toast \"${NOTE_RE}\" \\[OK\\] \\[Read more\\] {no-close}")
  check("${old}: Read more opens the docs page" out MATCHES "open url: https://github\\.com/lolitemaultes/Gridline/blob/main/docs/clips-and-smooth\\.md")
  check("${old}: the card closes" out MATCHES "toastlist frame 26: 0")
  check("${old}: the settings file says studio, the card is done" cfg MATCHES "\"ui\\.layout\": \"studio\"" AND cfg MATCHES "\"ui\\.notice\\.k534\": false")
  check("${old}: the first-run picker stays away" cfg MATCHES "\"ui\\.layoutChosen\": true")
  check("${old}: the layouts' own keys stay" cfg MATCHES "\"clips\\.tileSize\": 2" AND cfg MATCHES "\"ui\\.layout\\.live\\.view\": \"session\""
        AND cfg MATCHES "\"keys\\.bindings\\.logic\": \"k534-kept\"")
  run(saved_${old} "" "${PLAIN}")
  check("${old}: the next start is Studio without the card" out MATCHES "layout active=studio" AND out MATCHES "toastlist frame 20: 0")
endforeach()

# ---- 3. --layout for this run.
foreach(arg live logic clips smooth)
  run(flag_${arg} "\"ui.layoutChosen\": true, \"ui.layout\": \"tracker\"" "${PLAIN}" --layout ${arg})
  check("--layout ${arg}: Studio this run" out MATCHES "layout active=studio setting=tracker")
  check("--layout ${arg}: one line on stderr" err MATCHES "gridline: ${NOTE_RE}")
  check("--layout ${arg}: no card" out MATCHES "toastlist frame 20: 0")
  check("--layout ${arg}: the saved choice stays the Tracker" cfg MATCHES "\"ui\\.layout\": \"tracker\"")
endforeach()

# ---- 4. --switch-layout while running.
run(switch "\"ui.layoutChosen\": true, \"ui.layout\": \"tracker\"" "${PLAIN}" --switch-layout logic@6)
check("--switch-layout logic: Studio" out MATCHES "layout active=studio setting=studio")
check("--switch-layout logic: one line on stderr" err MATCHES "gridline: ${NOTE_RE}")

# ---- 5. Studio and the Tracker as saved: nothing changes.
foreach(keep studio tracker)
  run(keep_${keep} "\"ui.layoutChosen\": true, \"ui.layout\": \"${keep}\"" "${PLAIN}")
  check("${keep}: unchanged" out MATCHES "layout active=${keep} setting=${keep}")
  check("${keep}: no card" out MATCHES "toastlist frame 20: 0")
  check("${keep}: no note" NOT err MATCHES "being rebuilt")
endforeach()

# ---- 6. Nothing in the running app offers Clips or Smooth (D1b, coordinator 12-13; until then the menu rows and the
#      chooser's cards were there, and choosing one gave Studio): View > Window layout in Studio and the Tracker
#      (its rows in the command palette), the welcome screen's layout page and Settings > Interface's cards.
foreach(lay studio tracker)
  run(menu_${lay} "\"ui.layoutChosen\": true, \"ui.layout\": \"${lay}\"" "6 palette dump
18 launcher
32 quit discard
")
  check("${lay}: the palette lists the Window layout rows" out MATCHES "Window layout[^\n]*\tStudio\t" AND out MATCHES "Window layout[^\n]*\tTracker\t")
  check("${lay}: no Clips or Smooth row under Window layout" NOT out MATCHES "Window layout[^\n]*\t(Clips|Smooth)\t")
  check("${lay}: unchanged" out MATCHES "layout active=${lay} setting=${lay}")
endforeach()
foreach(where launcher interface)
  if(where STREQUAL "launcher")
    set(show --show launcher --pane launcher-layout)
    set(lay tracker)
  else()
    set(show "${DEMO}" --show interface)  # (with a song: no welcome screen over the Settings window)
    set(lay studio)  # (the Tracker's Settings page has its own look, without the cards)
  endif()
  run(cards_${where} "\"ui.layoutChosen\": true, \"ui.layout\": \"${lay}\"" "30 launcher
34 quit discard
" ${show})
  check("${where}: the Studio and Tracker cards" out MATCHES "layoutcard 0 studio x=" AND out MATCHES "layoutcard 1 tracker x=")
  check("${where}: no Clips or Smooth card" NOT out MATCHES "layoutcard [0-9]+ (live|logic) ")
endforeach()

# ---- 6b. A saved Clips/Smooth shortcut set or menu style (user 2026-12-12): the layout's own, the stored values kept.
foreach(lay studio tracker)
  foreach(old live logic)
    run(mix_${lay}_${old} "\"ui.layoutChosen\": true, \"ui.layout\": \"${lay}\", \"ui.layoutLinkKeys\": false, \"ui.layoutLinkMenus\": false, \"keys.profile\": \"${old}\", \"ui.menuStyle\": \"${old}\"" "18 launcher
20 toastlist
24 menutree dump
32 quit discard
")
    check("${lay} with ${old}'s keys and menus: the layout's own" out MATCHES "layout active=${lay} setting=${lay} keys=${lay} menus=${lay}")
    check("${lay} with ${old}'s keys and menus: no card" out MATCHES "toastlist frame 20: 0")
    check("${lay} with ${old}'s keys and menus: the stored values stay" cfg MATCHES "\"keys\\.profile\": \"${old}\"" AND cfg MATCHES "\"ui\\.menuStyle\": \"${old}\"")
  endforeach()
endforeach()

# ---- 7. Stacked with another notice (the song's "Opened ..." card): one width, one right edge, a gap of at least 8 px.
# (These two runs count time in frames: a notice stays 3.5 s, and on a slow machine 20 frames can take longer than that.)
set(ENV{GRIDLINE_DEV_STILL} "1")
run(stacked "\"ui.layoutChosen\": true, \"ui.layout\": \"logic\"" "20 toastlist
21 toastrects
32 quit discard
" "${DEMO}" --fixed-dt 16)
check("stacked: two cards" out MATCHES "toastrect 1 ")
# (whole pixels: the cards sit on whole coordinates; math() takes integers. The matches are copied before
# check(), whose if(... MATCHES ...) would reset them.)
check("stacked: the cards are on whole pixels" out MATCHES "toastrect 1 [0-9]+\\.0 [0-9]+\\.0 [0-9]+\\.0 [0-9]+\\.0")
string(REGEX MATCH "toastrect 0 ([0-9]+)\\.0 ([0-9]+)\\.0 ([0-9]+)\\.0 ([0-9]+)\\.0\ntoastrect 1 ([0-9]+)\\.0 ([0-9]+)\\.0 ([0-9]+)\\.0 ([0-9]+)\\.0" m "${out}")
set(newX0 "${CMAKE_MATCH_1}")
set(newY0 "${CMAKE_MATCH_2}")
set(newX1 "${CMAKE_MATCH_3}")
set(oldX0 "${CMAKE_MATCH_5}")
set(oldX1 "${CMAKE_MATCH_7}")
set(oldY1 "${CMAKE_MATCH_8}")
check("stacked: the same width and right edge (${newX0}-${newX1}, ${oldX0}-${oldX1})" newX0 EQUAL oldX0 AND newX1 EQUAL oldX1)
math(EXPR gap "${newY0} - ${oldY1}")
check("stacked: a clear gap of at least 8 px (${gap})" gap GREATER_EQUAL 8)

# ---- 8. A notice of two short lines, and one that wraps, have room for all their text (K-560: a line break was not counted).
run(lines "\"ui.layoutChosen\": true, \"ui.layout\": \"studio\"" "18 toasts clear
19 notify plain \"One line\"
22 toastrects
23 toasts clear
24 notify plain \"Imported 5 channels\\nLeft out: grace notes\"
27 toastrects
28 toasts clear
29 notify plain \"Imported 5 channels. Left out: grace notes, repeats, further verses, tempo changes, playing signs, quarter tones\"
32 toastrects
36 quit discard
" "${DEMO}" --fixed-dt 16)
unset(ENV{GRIDLINE_DEV_STILL})
set(rest "${out}")
foreach(what "one line" "two lines" "a text that wraps")
  string(REGEX MATCH "toastroom 0 ([0-9]+)\\.[0-9] of ([0-9]+)\\.[0-9](.*)" m "${rest}")
  set(need "${CMAKE_MATCH_1}")
  set(room "${CMAKE_MATCH_2}")
  set(rest "${CMAKE_MATCH_3}")
  check("lines: ${what}: the card is as high as its text (${need} of ${room})" need AND need LESS_EQUAL room)
endforeach()
message(STATUS "done")
