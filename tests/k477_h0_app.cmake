# Gridline - K-477 H0 in the real app (hidden, isolated config and HOME, SDL's dummy audio):
#   1. the piano roll's menu has the chord lane's entries again (K-534 took them away with the Clips/Smooth
#      piano roll's More popup): its tree (the menu code itself, every submenu entered) lists
#      "View > Show chord tones", "View > Snap to chord tones" and "View > Melody..." in that order;
#   2. by the real pointer, in the open piano roll menu: View > Show chord tones turns piano.chordTones on,
#      View > Snap to chord tones turns piano.snapChordTones on, View > Melody... opens the melody card;
#   3. (open item A9) a pattern placed at bar 2 (under Am, key A minor) and bar 6 (under F, key F major):
#      a double-click on the second clip opens the piano roll reading bar 6's chord (F A C) and key (F);
#      a double-click on the first clip reads bar 2's (A C E, A);
#   4. shots of the View submenu at 100 % and 200 %, dark and light, and of the piano roll's chord tones
#      opened from each clip (for the sheet; looked at, not compared).
#   cmake -DAPP=<gridline-app> -DOUT=<dir> -P k477_h0_app.cmake
cmake_minimum_required(VERSION 3.18)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")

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
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layout\": \"studio\", \"keys.profile\": \"studio\", \"ui.menuStyle\": \"studio\", \"view.chordLane\": true${extra}}}\n")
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

# ---- 1. the menu's tree ----
run(tree "" "4 typing off\n" --size 1440x2600 --frames 12 --menu piano)
string(FIND "${out}" "MENUTREE BEGIN piano\n" tb)
string(FIND "${out}" "MENUTREE END" te)
set(tree "")
if(tb GREATER_EQUAL 0 AND te GREATER tb)
  string(LENGTH "MENUTREE BEGIN piano\n" tl)
  math(EXPR tf "${tb} + ${tl}")
  math(EXPR tn "${te} - ${tf}")
  string(SUBSTRING "${out}" ${tf} ${tn} tree)
endif()
file(WRITE "${OUT}/piano.tree" "${tree}")
check("NOT \"${tree}\" STREQUAL \"\"" "the piano roll menu's tree is dumped")
set(at -1)
set(inOrder 1)
foreach(row "View > Show chord tones" "View > Snap to chord tones" "View > Melody...")
  string(FIND "${tree}" "\n${row}\n" p)
  check("${p} GREATER_EQUAL 0" "the piano roll menu has \"${row}\"")
  if(p LESS_EQUAL at)
    set(inOrder 0)
  endif()
  set(at ${p})
endforeach()
check("${inOrder} EQUAL 1" "the three chord lane entries are in order")

# ---- 2. the entries work, by the real pointer in the open menu (a click closes it: one run per entry) ----
function(pick tag item)
  run(${tag} "" "\
4 typing off
6 harmonypattern 2
8 harmonytype \"Am F\"
10 harmonyctx
14 atitem \"View\"
20 atitem \"${item}\"
22 down 0
23 up 0
30 harmonyctx
32 melody
" --size 1440x900 --frames 36 --menu piano)
  set(out "${out}" PARENT_SCOPE)
endfunction()
macro(ctx f)
  if(out MATCHES "harmonyctx frame ${f}: [^\n]* chordTones ([01]) snap ([01])")
    set(ct ${CMAKE_MATCH_1})
    set(sn ${CMAKE_MATCH_2})
  else()
    set(ct -1)
    set(sn -1)
  endif()
endmacro()
pick(tones "Show chord tones")
ctx(10)
check("${ct} EQUAL 0 AND ${sn} EQUAL 0" "both chord switches start off")
ctx(30)
check("${ct} EQUAL 1 AND ${sn} EQUAL 0" "View > Show chord tones turns the chord tones on (only)")
pick(snap "Snap to chord tones")
ctx(30)
check("${sn} EQUAL 1 AND ${ct} EQUAL 0" "View > Snap to chord tones turns the chord snap on (only)")
pick(melody "Melody...")
check("\"${out}\" MATCHES \"melody frame 32: open 1\"" "View > Melody... opens the melody card")

# ---- 3. A9: the placement the piano roll was opened from ----
set(a9 "\
4 typing off
6 harmonypattern 2
8 harmonytype \"Am Am Am Am F F F F\"
9 harmonykey 9 2
10 harmonykey 5 1 5
12 harmonyplace 9 2 2
13 harmonyplace 10 6 2
16 atclip p2
20 atclip p2
24 down 0
25 up 0
27 down 0
28 up 0
36 harmonyctx
38 shot \"${OUT}/a9_second.ppm\"
40 key f5
42 atclip p1
44 atclip p1
46 down 0
47 up 0
49 down 0
50 up 0
56 harmonyctx
58 shot \"${OUT}/a9_first.ppm\"
")
run(a9 ", \"piano.chordTones\": true" "${a9}" --size 1440x900 --frames 64)
if(out MATCHES "harmonyplace frame 12: clip [0-9]+ start ([0-9]+)")
  set(firstAt ${CMAKE_MATCH_1})
else()
  set(firstAt -1)
endif()
if(out MATCHES "harmonyplace frame 13: clip [0-9]+ start ([0-9]+)")
  set(secondAt ${CMAKE_MATCH_1})
else()
  set(secondAt -2)
endif()
foreach(f 36 56)
  if(out MATCHES "harmonyctx frame ${f}: pattern [0-9]+ from [0-9]+ at ([0-9]+) key ([0-9-]+) tones ([01none]+)")
    set(at${f} ${CMAKE_MATCH_1})
    set(key${f} ${CMAKE_MATCH_2})
    set(tones${f} ${CMAKE_MATCH_3})
  else()
    set(at${f} -3)
    set(key${f} -3)
    set(tones${f} none)
  endif()
endforeach()
#                   C D EF G A B
set(fTones  "100001000100")  # F A C
set(amTones "100010000100")  # A C E
check("${at36} EQUAL ${secondAt}" "A9: opened from the clip at bar 6, the piano roll reads bar 6 (${at36}, clip at ${secondAt})")
check("${key36} EQUAL 5 AND \"${tones36}\" STREQUAL \"${fTones}\"" "A9: there it reads F major and the chord F (key ${key36}, tones ${tones36})")
check("${at56} EQUAL ${firstAt}" "A9: opened from the clip at bar 2, it reads bar 2 (${at56}, clip at ${firstAt})")
check("${key56} EQUAL 9 AND \"${tones56}\" STREQUAL \"${amTones}\"" "A9: there it reads A minor and the chord Am (key ${key56}, tones ${tones56})")

# ---- 4. shots of the View submenu: 100 % and 200 %, dark and light ----
foreach(theme dark light)
  foreach(scale 1 2)
    if(scale EQUAL 2)
      set(sz 2880x1800)
    else()
      set(sz 1440x900)
    endif()
    run(view_${theme}_${scale} ", \"theme.mode\": \"${theme}\", \"piano.chordTones\": true"
        "4 typing off\n6 harmonypattern 2\n8 harmonytype \"Am F\"\n14 atitem \"View\"\n22 atitem \"Snap to chord tones\"\n30 shot \"${OUT}/view_${theme}_${scale}x.ppm\"\n"
        --size ${sz} --ui-scale ${scale} --frames 34 --menu piano)
    check("EXISTS \"${OUT}/view_${theme}_${scale}x.ppm\"" "View submenu shot, ${theme}, ${scale}x")
  endforeach()
endforeach()

message(STATUS "k477_h0: ${passes} passed, ${failures} failed")
if(failures GREATER 0)
  message(FATAL_ERROR "k477_h0: ${failures} failed")
endif()
