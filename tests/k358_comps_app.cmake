# Gridline - K-358 R4: comp versions in the real app (hidden, isolated config and HOME, SDL's dummy audio).
# Three takes on playlist track 1 (the dev "rectake make": take 3 plays), lanes shown.
#   1. Studio: the comp chip on the track's header reads Comp 1; clicking it opens its menu, whose
#      "New comp version" makes Comp 2 (active);
#   2. a lane comp on Comp 2 (take 1 over the whole group), then the chip menu's "Comp 1" switches back: take 3
#      plays again; one Ctrl+Z undoes the switch; "Next comp version" (the command) wraps from Comp 2 to Comp 1;
#   3. Flatten with two versions asks first (the confirm prompt), changes nothing before its OK, then leaves no takes;
#   4. the Tracker: the Record window's Takes page Comp row: "New" adds Comp 2, "Comp 1" switches back.
#   7, 8. a locked track: its versions and takes stay as they are, and each disabled row says why.
#   cmake -DAPP=<gridline-app> -DOUT=<dir> -P k358_comps_app.cmake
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
function(line var frame prefix)
  set(r "")
  string(REGEX MATCH "${prefix} frame ${frame}:[^\n]*" r "${out}")
  set(${var} "${r}" PARENT_SCOPE)
endfunction()
function(run tag layout script)
  set(cfg "${OUT}/cfg_${tag}")
  file(REMOVE_RECURSE "${cfg}")
  file(MAKE_DIRECTORY "${cfg}/gridline" "${cfg}/home")
  file(WRITE "${cfg}/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layout\": \"${layout}\", \"keys.profile\": \"${layout}\", \"ui.menuStyle\": \"${layout}\"}}\n")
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

set(seed "\
4 rectake make 0
8 toasts clear
")

# ---- 1-3: Studio ----
run(studio studio "${seed}\
12 comps
14 sdlat compchip
15 down 0
16 up 0
18 atitem \"New comp version\"
20 down 0
21 up 0
26 comps
28 comps lane 0 0
32 comps
34 sdlat compchip
35 down 0
36 up 0
38 atitem \"Comp 1\"
40 down 0
41 up 0
46 comps
48 palette run cmd:edit.undo
56 comps
64 palette run cmd:comp.next
72 comps
74 comps flatten 0
76 comps
78 comps confirm
84 quit discard
" --size 1440x900 --frames 88 --hide rack)  # (the channel rack would cover the track headers)
line(c12 12 comps)
check("\"${c12}\" MATCHES \"track 0 active 0 .Comp 1. playing 2@\"" "1: one version, Comp 1, take 3 plays [${c12}]")
line(c26 26 comps)
check("\"${c26}\" MATCHES \"track 0 active 1 .Comp 1.Comp 2. \" AND \"${c26}\" MATCHES \"new comp version\"" "1: the chip's menu: New comp version adds Comp 2, active, one undo step [${c26}]")
line(c32 32 comps)
check("\"${c32}\" MATCHES \"active 1 .Comp 1.Comp 2. playing 0@\"" "2: Comp 2 comped: take 1 plays [${c32}]")
line(c46 46 comps)
check("\"${c46}\" MATCHES \"active 0 .Comp 1.Comp 2. playing 2@\" AND \"${c46}\" MATCHES \"switch comp version\"" "2: the chip's menu: Comp 1 switches back, take 3 plays [${c46}]")
line(c56 56 comps)
check("\"${c56}\" MATCHES \"active 1 .Comp 1.Comp 2. playing 0@\"" "2: one Ctrl+Z undoes the switch [${c56}]")
line(c72 72 comps)
check("\"${c72}\" MATCHES \"active 0 .Comp 1.Comp 2. playing 2@\" AND \"${c72}\" MATCHES \"switch comp version\"" "2: Next comp version (the command) from Comp 2 wraps to Comp 1 [${c72}]")
line(f78 78 comps)
line(f76 76 comps)
check("\"${f76}\" MATCHES \"active 0 .Comp 1.Comp 2. playing 2@\"" "3: until it is answered nothing changes [${f76}]")
check("\"${f78}\" MATCHES \"confirm .Flatten the comp.. done\"" "3: Flatten with two versions asks first [${f78}]")
# its OK, on recorded audio takes (the takes above are pattern clips, which Flatten leaves alone)
set(ENV{GRIDLINE_J8_DEMO} "1")
run(flatten studio "\
8 toasts clear
10 comps new 1
14 comps
16 comps flatten 1
18 comps
20 comps confirm
24 comps
28 palette run cmd:edit.undo
34 comps
38 quit discard
" --size 1440x900 --frames 42 --hide rack)
unset(ENV{GRIDLINE_J8_DEMO})
line(f14 14 comps)
line(f18 18 comps)
line(f24 24 comps)
line(f34 34 comps)
string(REGEX MATCH "track 1 active [^;]*" g14 "${f14}")
string(REGEX MATCH "track 1 active [^;]*" g18 "${f18}")
string(REGEX MATCH "track 1 active [^;]*" g34 "${f34}")
check("NOT \"${g14}\" STREQUAL \"\" AND \"${g18}\" STREQUAL \"${g14}\"" "3: audio takes: nothing changes before the OK [${g14}] [${g18}]")
check("NOT \"${f24}\" STREQUAL \"\" AND NOT \"${f24}\" MATCHES \"track 1 active\" AND \"${f24}\" MATCHES \"undo .flatten comp.\"" "3: its OK flattens: no takes or versions left, one undo step [${f24}]")
check("NOT \"${g14}\" STREQUAL \"\" AND \"${g34}\" STREQUAL \"${g14}\"" "3: one undo brings the takes and both versions back [${g34}]")

# ---- 4: the Tracker: the Takes page's Comp row ----
run(tracker tracker "${seed}\
10 recmore window 3
16 atitem \"New\"
18 down 0
19 up 0
24 comps
26 comps lane 0 0
30 sdlat compseg0
32 down 0
33 up 0
38 comps
42 quit discard
" --size 1440x900 --frames 46)
line(t24 24 comps)
check("\"${t24}\" MATCHES \"active 1 .Comp 1.Comp 2. \"" "4: the Tracker's Takes page: New adds Comp 2 [${t24}]")
line(t38 38 comps)
check("\"${t38}\" MATCHES \"active 0 .Comp 1.Comp 2. playing 2@\"" "4: and Comp 1 switches back [${t38}]")

# ---- 5: Studio at the default header width with two versions: the track's name stays whole (the chip is on the
#      handle line, never cutting the name) and the chip shows the version that plays ----
run(header studio "${seed}\
12 comps new 0
16 move 900 600
20 comps
24 quit discard
" --size 1440x900 --frames 28 --hide rack)
line(h20 20 comps)
check("\"${h20}\" MATCHES \"header track 0 name full chip .[^]]+.\"" "5: default header width, two versions: the name is not cut, the chip shows [${h20}]")

# ---- 6: the Takes page (review fix): the Comp control starts on the take info column, and no two buttons on the page
#      are crowded (CrowdCheck: joined segments or the 8 px group gap) ----
foreach(lay studio tracker)
  run(takes_${lay} ${lay} "${seed}\
10 comps new 0
12 recmore window 3
16 move 3 3
18 comps
20 dialogfit
" --size 1440x900 --frames 24 --align-audit "${OUT}/takes_${lay}.tsv" --screenshot "${OUT}/takes_${lay}.ppm")
  line(r18 18 comps)
  set(dx 99)
  if(r18 MATCHES "takesrow x ([0-9.]+) info ([0-9.]+)")
    set(xs "${CMAKE_MATCH_1}")
    set(is "${CMAKE_MATCH_2}")
    string(REGEX REPLACE "\\..*" "" xi "${xs}")
    string(REGEX REPLACE "\\..*" "" ii "${is}")
    math(EXPR dx "${xi} - ${ii}")
  endif()
  check("\"${dx}\" STREQUAL \"0\"" "6: ${lay}: the Comp control starts on the take info column [${r18}]")
  set(crowd "")
  if(EXISTS "${OUT}/takes_${lay}.tsv.crowd.tsv")
    file(STRINGS "${OUT}/takes_${lay}.tsv.crowd.tsv" rows)
    foreach(row IN LISTS rows)
      if(row MATCHES "^Record###recordwindow\tcrowd\t[^\t]+\t[0-9]+,[0-9]+ ")
        string(REPLACE "\t" " " row "${row}")
        list(APPEND crowd "${row}")
      endif()
    endforeach()
  else()
    set(crowd "no crowd list")
  endif()
  check("\"${crowd}\" STREQUAL \"\"" "6: ${lay}: no crowded buttons on the Takes page [${crowd}]")
endforeach()

# ---- 7: a locked track: each disabled row says why in the status line; a refused name is a warning, not a success ----
run(locked studio "${seed}\
10 comps new 0
11 comps rename 0 1 \"Comp 1\"
12 dump
13 toasts list
14 toasts clear
15 mcp call patch {'path': 'track/1', 'set': {'locked': true}}
18 toasts clear
20 sdlat compchip
22 down 0
23 up 0
30 atitem \"Comp 1\"
36 hint
40 atitem \"New comp version\"
46 hint
50 atitem \"Delete this version\"
56 hint
60 quit discard
" --size 1440x900 --frames 64 --hide rack)
string(REGEX MATCH "toasts frame 13: 1[^\n]*\n[^\n]*" n "${out}")
string(REGEX REPLACE "^[^\n]*\n *" "" n "${n}")
check("\"${n}\" STREQUAL \"toast warning: Another comp version has that name\"" "7: a name another version has: a warning [${n}]")
foreach(f 36 46 56)
  line(h ${f} hint)
  check("\"${h}\" MATCHES \"This track is locked\"" "7: a locked track's comp row says so (frame ${f}) [${h}]")
endforeach()
string(REGEX MATCH "\n  clip ([0-9]+) kind [0-9]+ track 0 " _ "${out}")  # (a take of the group; the ids are the same in the next run)
run(lockednext studio "${seed}\
10 comps new 0
11 mcp call patch {'path': 'track/1', 'set': {'locked': true}}
14 clipsel ${CMAKE_MATCH_1}
16 toasts clear
20 palette run cmd:comp.next
28 toasts list
32 quit discard
" --size 1440x900 --frames 36 --hide rack)
string(REGEX MATCH "toasts frame 28: 1[^\n]*\n[^\n]*" n "${out}")
string(REGEX REPLACE "^[^\n]*\n *" "" n "${n}")
check("\"${n}\" STREQUAL \"toast warning: This track is locked\"" "7: Next comp version on a locked track: a warning [${n}]")
run(lockedpage tracker "${seed}\
9 comps new 0
11 mcp call patch {'path': 'track/1', 'set': {'locked': true}}
14 toasts clear
16 recmore window 3
24 atitem \"New\"
30 hint
34 quit discard
" --size 1440x900 --frames 38)
line(h 30 hint)
check("\"${h}\" MATCHES \"This track is locked\"" "7: the Takes page's Comp row on a locked track says so [${h}]")

# ---- 8: K-574: the takes of a locked track stay as they are from every menu, and the rows say why. The audio demo's
#      guitar takes (playlist track 2, bar 3; takes 1 to 3): the clip's own menu, the clip window's Clip card, the
#      lanes' menu; and a take on another track that is locked, from an unlocked clip of the group.
set(ENV{GRIDLINE_J8_DEMO} "1")
set(lock2 "mcp call patch {'path': 'track/2', 'set': {'locked': true}}")
set(clipmenu "\
14 toasts clear
16 move 594 211
20 down 1
21 up 1
26 atitem \"Takes\"
32 atitem \"Take 1\"
36 down 0
37 up 0
40 hint
42 dump
44 quit discard
")
macro(takesUntouched label)
  string(REGEX MATCHALL "  clip [0-9]+ kind 1 track [0-9]+ start 768 len 192 [^\n]* muted [01]" rows "${out}")
  list(LENGTH rows n)
  set(audible "")
  foreach(r IN LISTS rows)
    if(r MATCHES "clip ([0-9]+) .* muted 0")
      string(APPEND audible "${CMAKE_MATCH_1} ")
    endif()
  endforeach()
  check("${n} EQUAL 3 AND \"${audible}\" STREQUAL \"33 \"" "8: ${label}: take 3 still plays [${n}: ${audible}]")
endmacro()
macro(saysLocked f label)
  line(h ${f} hint)
  check("\"${h}\" MATCHES \"This track is locked$\"" "8: ${label} says so [${h}]")
endmacro()
run(l8free studio "${clipmenu}" --size 1440x900 --frames 48 --hide rack)
string(REGEX MATCH "clip 33 kind [^\n]* muted ([01])" _ "${out}")
check("\"${CMAKE_MATCH_1}\" STREQUAL \"1\"" "8: not locked, Take 1 in the clip's menu plays take 1")
run(l8clip studio "8 ${lock2}\n${clipmenu}" --size 1440x900 --frames 48 --hide rack)
takesUntouched("the clip's menu, Take 1")
run(l8rows studio "8 ${lock2}\n\
14 toasts clear
16 move 594 211
20 down 1
21 up 1
26 atitem \"Takes\"
32 atitem \"Take 1\"
38 hint
42 atitem \"Flatten the comp\"
48 hint
52 atitem \"Remove unused takes\"
58 hint
62 quit discard
" --size 1440x900 --frames 66 --hide rack)
saysLocked(38 "the clip's menu, Take 1")
saysLocked(48 "the clip's menu, Flatten the comp")
saysLocked(58 "the clip's menu, Remove unused takes")
run(l8other studio "6 mcp call patch {'path': 'clip/29', 'set': {'track': 2}}\n8 mcp call patch {'path': 'track/3', 'set': {'locked': true}}\n${clipmenu}"
    --size 1440x900 --frames 48 --hide rack)
takesUntouched("a take on another, locked track")
run(l8window studio "\
16 move 600 235
20 down 0
21 up 0
23 down 0
24 up 0
28 ${lock2}
32 toasts clear
34 clipeditor tab 0
40 move 574 587
42 down 0
43 up 0
46 atitem \"Take 3 of 3\"
52 atitem \"Take 1\"
56 hint
58 down 0
59 up 0
64 dump
66 quit discard
" --size 1440x900 --frames 70 --hide rack)
saysLocked(56 "the clip window's Take 1")
takesUntouched("the clip window's Take 1")
run(l8lanes studio "8 ${lock2}\n\
14 toasts clear
16 move 420 262
20 down 1
21 up 1
26 atitem \"Flatten the comp\"
32 hint
36 atitem \"Remove unused takes\"
42 hint
46 quit discard
" --size 1440x900 --frames 50 --hide rack)
saysLocked(32 "the lanes' menu, Flatten the comp")
saysLocked(42 "the lanes' menu, Remove unused takes")
unset(ENV{GRIDLINE_J8_DEMO})

message(STATUS "${passes} passed, ${failures} failed")
if(failures GREATER 0)
  message(FATAL_ERROR "FAIL: ${failures} checks failed (logs in ${OUT})")
endif()
