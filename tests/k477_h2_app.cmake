# Gridline - K-477 H2 in the real app (hidden, isolated config and HOME, SDL's dummy audio), by the real pointer,
# Studio's piano roll over a chord lane of C (bar 1) and F (bar 2), "Show chord tones" and "Snap to chord tones" on:
#   1. the keyboard's dots show the chord under the pointer: C E G over bar 1, F A C over bar 2;
#   2. a note drawn on E over C stays E; hovering it names its role ("the 3rd of C");
#   3. a note drawn on E over F lands on F (the nearest tone of F);
#   4. the E note dragged up two rows (F#) lands on G (the nearest tone of C), not on F#;
#   5. the stamp's "Chord of the lane" (picked in the stamp picker) draws C E G from a click on D in bar 1;
#   6. shots of the keyboard dots and of the stamp picker (its new first row) at 100 % and 200 %, dark and light (for the sheet).
#   cmake -DAPP=<gridline-app> -DOUT=<dir> -P k477_h2_app.cmake
cmake_minimum_required(VERSION 3.18)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")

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

# run(<tag> <extra settings json> <script> [app args...])
function(run tag extra script)
  set(cfg "${OUT}/cfg_${tag}")
  file(REMOVE_RECURSE "${cfg}")
  file(MAKE_DIRECTORY "${cfg}/gridline" "${cfg}/home")
  file(WRITE "${cfg}/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layout\": \"studio\", \"keys.profile\": \"studio\", \"ui.menuStyle\": \"studio\", \"view.chordLane\": true, \"piano.chordTones\": true, \"piano.snapChordTones\": true${extra}}}\n")
  set(ENV{GRIDLINE_CONFIG_HOME} "${cfg}")
  set(ENV{HOME} "${cfg}/home")
  file(WRITE "${OUT}/${tag}.txt" "${script}")
  execute_process(COMMAND "${APP}" --hidden --no-ui-sounds --no-update-check --fixed-dt 16 --hide rack --edit 0 0 --show piano ${ARGN}
                          --dev-input "${OUT}/${tag}.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE err TIMEOUT 300)
  file(WRITE "${OUT}/${tag}.log" "${o}\n${err}")
  file(REMOVE_RECURSE "${cfg}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${tag}: gridline-app failed (${rc}): ${err}\n${o}")
  endif()
  set(out "${o}" PARENT_SCOPE)
endfunction()

# The notes printed at a frame: "start:pitch" items in note order.
function(notesAt frame var)
  set(r "")
  string(FIND "${out}" "notes frame ${frame}:" at)
  if(at GREATER_EQUAL 0)
    string(SUBSTRING "${out}" ${at} -1 rest)
    string(FIND "${rest}" "\nnotes frame" nx)
    string(FIND "${rest}" "\n" first)
    math(EXPR from "${first} + 1")
    string(SUBSTRING "${rest}" ${from} -1 rest)
    string(REPLACE "\n" ";" lines "${rest}")
    foreach(l IN LISTS lines)
      if(NOT l MATCHES "^  note [0-9]+ start ([0-9]+) len [0-9]+ pitch ([0-9]+)")
        break()
      endif()
      list(APPEND r "${CMAKE_MATCH_1}:${CMAKE_MATCH_2}")
    endforeach()
  endif()
  set(${var} "${r}" PARENT_SCOPE)
endfunction()

run(h2 "" "\
4 typing off
8 harmonytype \"C F\"
12 atpiano 96 60 6
16 atpiano 96 60 6
18 harmonyctx
20 atpiano 480 60 6
24 harmonyctx
26 atpiano 96 64 6
28 down 0
29 up 0
32 notes
34 atpiano 96 64 8
38 hint
40 atpiano 480 64 6
42 down 0
43 up 0
46 notes
48 atpiano 96 64 6
50 down 0
52 atpiano 96 65 6
54 atpiano 96 66 6
56 up 0
60 notes
64 sdlat prstamp
66 sdldown 0
68 sdlup 0
74 atitem \"Chord of the lane\"
76 down 0
77 up 0
80 stampstate
84 atpiano 192 62 6
86 down 0
87 up 0
92 notes
" --size 1440x900 --frames 96)

foreach(f 18 24)
  if(out MATCHES "harmonyctx frame ${f}: [^\n]* dots ([01]+) dotsAt ([0-9-]+)")
    set(dots${f} ${CMAKE_MATCH_1})
    set(dat${f} ${CMAKE_MATCH_2})
  else()
    set(dots${f} none)
    set(dat${f} -1)
  endif()
endforeach()
#            C D EF G A B
set(cTones "100010010000")
set(fTones "100001000100")
check("\"${dots18}\" STREQUAL \"${cTones}\"" "1: over bar 1 the keyboard dots show C E G (${dots18} at ${dat18})")
check("\"${dots24}\" STREQUAL \"${fTones}\"" "1: over bar 2 they show F A C (${dots24} at ${dat24})")

notesAt(32 n32)
check("\"${n32}\" STREQUAL \"96:64\"" "2: a note drawn on E over C stays E (${n32})")
set(roleOk 0)
if(out MATCHES "hint frame 38: [^\n]*the 3rd of C")
  set(roleOk 1)
endif()
check("${roleOk} EQUAL 1" "2: hovering it names its role: the 3rd of C")
notesAt(46 n46)
check("\"${n46}\" MATCHES \"480:65\"" "3: a note drawn on E over F lands on F (${n46})")
notesAt(60 n60)
check("\"${n60}\" MATCHES \"96:67\"" "4: the E note dragged up to F# lands on G, C's nearest tone (${n60})")
set(laneOk 0)
if(out MATCHES "stampstate frame 80: on 1 chord -1 inversion [0-9] auto 3 label \"Lane\"")
  set(laneOk 1)
endif()
check("${laneOk} EQUAL 1" "5: the stamp picker's Chord of the lane turns the lane stamp on")
notesAt(92 n92)
foreach(want "192:60" "192:64" "192:67")
  list(FIND n92 "${want}" i)
  check("${i} GREATER_EQUAL 0" "5: the lane stamp from a click on D in bar 1 places ${want} (C E G)")
endforeach()

# ---- 6. shots: the keyboard dots, 100 % and 200 %, dark and light ----
foreach(theme dark light)
  foreach(scale 1 2)
    if(scale EQUAL 2)
      set(sz 2880x1800)
    else()
      set(sz 1440x900)
    endif()
    run(dots_${theme}_${scale} ", \"theme.mode\": \"${theme}\""
        "4 typing off\n8 harmonytype \"C F\"\n12 atpiano 96 60 6\n16 atpiano 96 60 6\n24 shot \"${OUT}/dots_${theme}_${scale}x.ppm\"\n"
        --size ${sz} --ui-scale ${scale} --frames 28)
    check("EXISTS \"${OUT}/dots_${theme}_${scale}x.ppm\"" "6: keyboard dots shot, ${theme}, ${scale}x")
    run(picker_${theme}_${scale} ", \"theme.mode\": \"${theme}\""
        "4 typing off\n8 harmonytype \"C F\"\n12 sdlat prstamp\n14 sdldown 0\n16 sdlup 0\n26 shot \"${OUT}/picker_${theme}_${scale}x.ppm\"\n"
        --size ${sz} --ui-scale ${scale} --frames 30)
    check("EXISTS \"${OUT}/picker_${theme}_${scale}x.ppm\"" "6: stamp picker shot, ${theme}, ${scale}x")
  endforeach()
endforeach()

# ---- 7. K-574: a clip trimmed a bar on its left side: over the pattern's bar 2, the chord heard there ----
set(tr "4 typing off\n6 harmonypattern 4\n8 harmonytype \"C F G Am\"\n10 harmonyplace 5 2 3\n")
run(trimid "" "${tr}14 quit discard\n" --size 1440x900 --frames 18)
string(REGEX MATCH "harmonyplace frame 10: clip ([0-9]+)" _ "${out}")
run(trim "" "${tr}\
12 mcp call patch {'path': 'clip/${CMAKE_MATCH_1}', 'set': {'offset': 384}}
16 toasts clear
18 atpiano 480 60 6
22 atpiano 480 60 6
26 harmonyctx
28 atpiano 480 69 6
30 down 0
31 up 0
34 atpiano 480 69 8
38 hint
40 notes
" --size 1440x900 --frames 44)
set(dots none)
if(out MATCHES "harmonyctx frame 26: [^\n]* dots ([01]+) dotsAt")
  set(dots ${CMAKE_MATCH_1})
endif()
check("\"${dots}\" STREQUAL \"${fTones}\"" "7: trimmed clip: the keyboard dots show F A C (${dots})")
set(roleOk 0)
if(out MATCHES "hint frame 38: [^\n]*the 3rd of F")
  set(roleOk 1)
endif()
check("${roleOk} EQUAL 1" "7: trimmed clip: a note on A is named the 3rd of F")

message(STATUS "k477_h2: ${passes} passed, ${failures} failed")
if(failures GREATER 0)
  message(FATAL_ERROR "k477_h2: ${failures} failed")
endif()
