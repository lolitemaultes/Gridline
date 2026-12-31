# Gridline - K-477 H3 (Fit to chords) in the real app (hidden, isolated config and HOME, SDL's dummy audio), by the
# real pointer and keyboard. The song's chord lane: C (bar 1), F (bar 2), key C major; pattern 1 holds, on channel 1,
# D (beat 1), F# (between beats) and E (beat 3), all under C.
#   1. Studio: the piano roll's menu button > Edit > Fit to chords... opens the popover (mode: the default, Keep
#      passing notes); its elements have stable paths (fitToChords/title, mode options, modeHint, cancel, fit);
#   2. the keyboard: Tab moves to Fit, Shift+Tab back to the modes, Right picks Nearest chord tone, Enter fits:
#      D->C, F#->G, E stays (2 of 3), one undo step; Ctrl+Z puts the notes back;
#   3. the command palette opens it again with the last mode remembered; Esc closes it and changes nothing;
#   4. without chords the menu row is disabled and its hint says why;
#   5. a pattern placed at bars 1 and 2 (C, then F), opened from the bar-2 clip: the popover asks (copy for bar 2);
#      choosing the copy fits a copy to F (E->F) while bar 1 keeps the original; Ctrl+Z removes copy and fit;
#   6. Tracker: a right-click on the pattern grid opens its block menu; Fit to chords... fits the cursor's row (D->C);
#   7. the question's copy choice spans the mode choice's width; the mode hint meets 4.5:1 (dark, light);
#   8. shots: the popover (plain and with the question) and the two menu rows, dark and light, 100 % and 200 %.
#   cmake -DAPP=<gridline-app> -DOUT=<dir> -P k477_h3_app.cmake
cmake_minimum_required(VERSION 3.18)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")

set(failures 0)
set(passes 0)
macro(check ok msg)
  cmake_language(EVAL CODE "if(${ok})\n set(_ok 1)\nelse()\n set(_ok 0)\nendif()")
  if(_ok)
    math(EXPR passes "${passes} + 1")
    message(STATUS "ok - ${msg}")
  else()
    math(EXPR failures "${failures} + 1")
    message(STATUS "FAIL - ${msg}")
  endif()
endmacro()
# has(<var> <regex>): var = 1 when the output matches
macro(has var re)
  if(out MATCHES "${re}")
    set(${var} 1)
  else()
    set(${var} 0)
  endif()
endmacro()

# run(<tag> <layout> <extra settings json> <script> [app args...])
function(run tag layout extra script)
  set(cfg "${OUT}/cfg_${tag}")
  file(REMOVE_RECURSE "${cfg}")
  file(MAKE_DIRECTORY "${cfg}/gridline" "${cfg}/home")
  file(WRITE "${cfg}/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layout\": \"${layout}\", \"keys.profile\": \"${layout}\", \"ui.menuStyle\": \"${layout}\", \"view.chordLane\": true${extra}}}\n")
  set(ENV{GRIDLINE_CONFIG_HOME} "${cfg}")
  set(ENV{HOME} "${cfg}/home")
  file(WRITE "${OUT}/${tag}.txt" "${script}")
  execute_process(COMMAND "${APP}" --hidden --no-ui-sounds --no-update-check --fixed-dt 16 ${ARGN} --dev-input "${OUT}/${tag}.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE err TIMEOUT 300)
  file(WRITE "${OUT}/${tag}.log" "${o}\n${err}")
  file(REMOVE_RECURSE "${cfg}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${tag}: gridline-app failed (${rc}): ${err}\n${o}")
  endif()
  set(out "${o}" PARENT_SCOPE)
endfunction()

# The pitches printed by "notes" at a frame, in note order ("62,66,64").
function(pitchesAt frame var)
  set(r "")
  string(FIND "${out}" "notes frame ${frame}:" at)
  if(at GREATER_EQUAL 0)
    string(SUBSTRING "${out}" ${at} -1 rest)
    string(FIND "${rest}" "\n" first)
    math(EXPR from "${first} + 1")
    string(SUBSTRING "${rest}" ${from} -1 rest)
    string(REPLACE "\n" ";" lines "${rest}")
    foreach(l IN LISTS lines)
      if(NOT l MATCHES "^  note [0-9]+ start [0-9]+ len [0-9]+ pitch ([0-9]+)")
        break()
      endif()
      list(APPEND r "${CMAKE_MATCH_1}")
    endforeach()
  endif()
  string(REPLACE ";" "," r "${r}")
  set(${var} "${r}" PARENT_SCOPE)
endfunction()

set(seed "\
4 typing off
6 harmonytype \"C F\"
7 harmonykey 0 1
8 mcp call set_notes {'pattern': 1, 'channel': 1, 'notes': [{'start': 0, 'length': 0.25, 'pitch': 62}, {'start': 0.5, 'length': 0.25, 'pitch': 66}, {'start': 2, 'length': 0.25, 'pitch': 64}]}
")
set(studio --hide rack --edit 0 0 --show piano --size 1440x900)

# ---- 1-3: the Edit menu, the keyboard, undo, the palette, Esc ----
run(edit studio "" "${seed}\
12 notes
14 atpath pianoRoll/menubtn
16 down 0
17 up 0
22 atitem \"Edit\"
28 atitem \"Fit to chords...\"
30 down 0
31 up 0
36 fitchords
37 paths
40 key tab
42 fitchords
44 sdlkey tab down shift
45 sdlkey tab up
48 fitchords
50 key right
52 fitchords
54 key enter
58 fitchords
60 notes
62 hint
64 sdlkey z down ctrl
65 sdlkey z up
68 notes
72 palette run cmd:piano.fitToChords
78 fitchords
80 key escape
84 fitchords
86 notes
" ${studio} --frames 90)
pitchesAt(12 p12)
check("\"${p12}\" STREQUAL \"62,66,64\"" "seed: D, F#, E (${p12})")
has(o36 "fitchords frame 36: open 1 mode 0 focus 0 reused 0")
check("${o36}" "1: Edit > Fit to chords... opens the popover (Keep passing notes, focus on the modes)")
foreach(p "fitToChords/title" "fitToChords/mode.#option:0." "fitToChords/mode.#option:2." "fitToChords/modeHint" "fitToChords/cancel" "fitToChords/fit")
  has(pp "path [^\n]*${p} at [0-9]")
  check("${pp}" "1: the popover names ${p}")
endforeach()
has(o42 "fitchords frame 42: open 1 mode 0 focus 2")
check("${o42}" "2: Tab moves to Fit (the copy choice is skipped when there is no question)")
has(o48 "fitchords frame 48: open 1 mode 0 focus 0")
check("${o48}" "2: Shift+Tab goes back to the modes")
has(o52 "fitchords frame 52: open 1 mode 1 focus 0")
check("${o52}" "2: Right picks Nearest chord tone")
has(o58 "fitchords frame 58: open 0 mode 1 [^\n]* moved 2 total 3")
check("${o58}" "2: Enter fits: 2 of 3 moved, the popover closes")
pitchesAt(60 p60)
check("\"${p60}\" STREQUAL \"60,67,64\"" "2: D->C, F#->G, E stays (${p60})")
has(h62 "fitchords frame 58: [^\n]* said \"Moved 2 of 3 notes\"")
check("${h62}" "2: the result is told: Moved 2 of 3 notes")
pitchesAt(68 p68)
check("\"${p68}\" STREQUAL \"62,66,64\"" "2: one Ctrl+Z puts the notes back (${p68})")
has(o78 "fitchords frame 78: open 1 mode 1")
check("${o78}" "3: the palette opens it again, the last mode remembered")
has(o84 "fitchords frame 84: open 0")
pitchesAt(86 p86)
check("${o84} AND \"${p86}\" STREQUAL \"62,66,64\"" "3: Esc closes it and changes nothing")

# ---- 4: no chords: the row is disabled and says why ----
run(nochords studio "" "\
4 typing off
14 atpath pianoRoll/menubtn
16 down 0
17 up 0
22 atitem \"Edit\"
28 atitem \"Fit to chords...\"
32 hint
34 fitchords
" ${studio} --frames 36)
has(h32 "hint frame 32: Add chords to the song's chord lane first")
check("${h32}" "4: without chords the disabled row says why")
has(o34 "fitchords frame 34: open 0")
check("${o34}" "4: nothing opens")

# ---- 5: the reused pattern: a copy for bar 2 ----
run(reused studio "" "${seed}\
10 harmonyplace 9 1 1
11 harmonyplace 10 2 1
16 atclip p2
20 atclip p2
22 down 0
23 up 0
25 down 0
26 up 0
32 palette run cmd:piano.fitToChords
38 fitchords
40 key right
42 key tab
44 key right
46 fitchords
48 key enter
52 fitchords
54 notes
56 harmonyctx
58 sdlkey z down ctrl
59 sdlkey z up
62 notes
64 mcp call list_patterns {}
" --hide rack --size 1440x900 --frames 68)
has(o38 "fitchords frame 38: open 1 mode 0 focus 0 reused 1 copy 0 here 2 other 1")
check("${o38}" "5: opened from the bar-2 clip it asks (here bar 2, other bar 1)")
has(o46 "fitchords frame 46: open 1 mode 1 focus 1 reused 1 copy 1")
check("${o46}" "5: Tab reaches the question; Right picks Make a copy")
has(o52 "fitchords frame 52: open 0 [^\n]* moved 3 total 3")
check("${o52}" "5: Enter fits the copy (3 of 3 moved: over F, D goes to C too)")
pitchesAt(54 p54)
check("\"${p54}\" STREQUAL \"60,65,65\"" "5: the copy is fitted to F: D->C, F#->F, E->F (${p54})")
pitchesAt(62 p62)
check("\"${p62}\" STREQUAL \"62,66,64\" OR \"${p62}\" STREQUAL \"\"" "5: after Ctrl+Z the original notes stand (${p62})")
has(pats "list_patterns[^\n]*\"count\": *1[^0-9]")
string(FIND "${out}" "Pattern 1 #2" copyLeft)
check("${copyLeft} LESS 0" "5: one Ctrl+Z also removed the copy")

# ---- 6: Tracker: the block menu ----
run(tracker tracker "" "${seed}\
12 palette run cmd:view.patternEditor
18 atpath patternEditor/trackergrid
20 down 1
21 up 1
26 atitem \"Fit to chords...\"
28 down 0
29 up 0
34 fitchords
36 key enter
40 fitchords
42 notes
" --size 1440x900 --frames 46)
has(o34 "fitchords frame 34: open 1")
check("${o34}" "6: Tracker: the grid's right-click menu opens Fit to chords")
has(o40 "fitchords frame 40: open 0 [^\n]* moved 1 total 1")
check("${o40}" "6: the cursor's row (D) is fitted: 1 of 1")
pitchesAt(42 p42)
check("\"${p42}\" STREQUAL \"60,66,64\"" "6: D->C on the cursor's row only (${p42})")

# ---- 7: layout and contrast (coordinator review of the H3 sheet) ----
# The question's copy choice spans the popover's content width like the mode choice: same left and right edges.
foreach(theme dark light)
  run(geo_${theme} studio ", \"theme.mode\": \"${theme}\"" "${seed}\
10 harmonyplace 9 1 1
11 harmonyplace 10 2 1
16 atclip p2
20 atclip p2
22 down 0
23 up 0
25 down 0
26 up 0
32 palette run cmd:piano.fitToChords
40 paths
41 fitchords
" --hide rack --size 1440x900 --frames 44)
  set(edges "")
  foreach(seg "mode.#option:0." "mode.#option:2." "copy.#option:0." "copy.#option:1.")
    if(out MATCHES "path fitToChords/${seg} at ([0-9]+),[0-9]+ ([0-9]+)x")
      math(EXPR right "${CMAKE_MATCH_1} + ${CMAKE_MATCH_2}")
      list(APPEND edges "${CMAKE_MATCH_1}:${right}")
    else()
      list(APPEND edges "-1:-1")
    endif()
  endforeach()
  list(GET edges 0 m0)
  list(GET edges 1 m2)
  list(GET edges 2 c0)
  list(GET edges 3 c1)
  string(REGEX REPLACE ":.*" "" mL "${m0}")
  string(REGEX REPLACE ".*:" "" mR "${m2}")
  string(REGEX REPLACE ":.*" "" cL "${c0}")
  string(REGEX REPLACE ".*:" "" cR "${c1}")
  math(EXPR dl "${mL} - ${cL}")
  math(EXPR dr "${mR} - ${cR}")
  check("${dl} GREATER -2 AND ${dl} LESS 2 AND ${dr} GREATER -2 AND ${dr} LESS 2"
        "7 (${theme}): the copy choice spans the mode choice's width (left ${cL}/${mL}, right ${cR}/${mR})")
  # The mode hint meets WCAG AA (4.5:1) against the popover's fill.
  set(hc 0)
  if(out MATCHES "fitchords frame 41: [^\n]* hintContrast ([0-9.]+)")
    set(hc ${CMAKE_MATCH_1})
  endif()
  check("${hc} GREATER_EQUAL 4.5" "7 (${theme}): the mode hint's contrast is at least 4.5:1 (${hc})")
endforeach()

# ---- 8: shots ----
foreach(theme dark light)
  foreach(scale 1 2)
    if(scale EQUAL 2)
      set(sz 2880x1800)
    else()
      set(sz 1440x900)
    endif()
    run(pop_${theme}_${scale} studio ", \"theme.mode\": \"${theme}\""
        "${seed}14 atpath pianoRoll/menubtn\n16 down 0\n17 up 0\n22 atitem \"Edit\"\n28 atitem \"Fit to chords...\"\n29 paths\n29 shot \"${OUT}/menu_${theme}_${scale}x.ppm\"\n30 down 0\n31 up 0\n38 paths\n39 fitchords\n40 shot \"${OUT}/pop_${theme}_${scale}x.ppm\"\n"
        --hide rack --edit 0 0 --show piano --size ${sz} --ui-scale ${scale} --frames 44)
    file(WRITE "${OUT}/pop_${theme}_${scale}x.paths" "${out}")
    run(ask_${theme}_${scale} studio ", \"theme.mode\": \"${theme}\""
        "${seed}10 harmonyplace 9 1 1\n11 harmonyplace 10 2 1\n16 atclip p2\n20 atclip p2\n22 down 0\n23 up 0\n25 down 0\n26 up 0\n32 palette run cmd:piano.fitToChords\n38 key tab\n42 paths\n43 fitchords\n44 shot \"${OUT}/ask_${theme}_${scale}x.ppm\"\n"
        --hide rack --size ${sz} --ui-scale ${scale} --frames 48)
    file(WRITE "${OUT}/ask_${theme}_${scale}x.paths" "${out}")
    run(trk_${theme}_${scale} tracker ", \"theme.mode\": \"${theme}\""
        "${seed}12 palette run cmd:view.patternEditor\n18 atpath patternEditor/trackergrid\n20 down 1\n21 up 1\n26 atitem \"Fit to chords...\"\n28 paths\n28 fitchords\n28 shot \"${OUT}/trk_${theme}_${scale}x.ppm\"\n"
        --size ${sz} --ui-scale ${scale} --frames 32)
    file(WRITE "${OUT}/trk_${theme}_${scale}x.paths" "${out}")
    check("EXISTS \"${OUT}/pop_${theme}_${scale}x.ppm\" AND EXISTS \"${OUT}/ask_${theme}_${scale}x.ppm\" AND EXISTS \"${OUT}/trk_${theme}_${scale}x.ppm\""
          "7: shots, ${theme}, ${scale}x")
  endforeach()
endforeach()

# ---- 9. K-574: the selection stays with its notes when the fit changes their order (A goes under G#) ----
run(resort studio "" "\
4 typing off
6 harmonytype \"C F\"
8 mcp call set_notes {'pattern': 1, 'channel': 1, 'notes': [{'start': 0, 'length': 0.25, 'pitch': 68}, {'start': 0, 'length': 0.25, 'pitch': 69}]}
14 selnotes 1
18 palette run cmd:piano.fitToChords
24 key right
28 key enter
34 notes
" ${studio} --frames 40)
pitchesAt(34 p34)
check("\"${p34}\" STREQUAL \"67,68\"" "9: only the selected A moved, to G (${p34})")
set(selOk 0)
if(out MATCHES "pitch 67 [^\n]* sel 1" AND out MATCHES "pitch 68 [^\n]* sel 0")
  set(selOk 1)
endif()
check("${selOk} EQUAL 1" "9: it is still the selected note")

message(STATUS "k477_h3: ${passes} passed, ${failures} failed")
if(failures GREATER 0)
  message(FATAL_ERROR "k477_h3: ${failures} failed")
endif()
