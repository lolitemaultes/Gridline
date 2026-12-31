# Gridline - K-358 R1: locations in the real app (hidden, isolated config and HOME, SDL's dummy audio).
# A song with three markers: Intro (beat 0), Verse (beat 16), Chorus (beat 32); 96 PPQ, 4/4 (a bar = 384 ticks).
#   1. Studio, from the command palette (the key commands have no default keys): "Store a location" with no
#      time selection numbers the marker at the song position (Intro: location 1); with a selection (bars 5-6)
#      it stores a range location (Verse: location 2, 1536-2304);
#   2. "Recall location 2" moves the song position to it and selects its range; "Recall location 1" (a point)
#      moves the position and leaves the selection as it was;
#   3. while a take records, a recall waits (pending), and runs once the take stops;
#   4. the Record window's Locations page (page 7) lists both; the last row's Recall (location 2), by the real pointer, recalls
#      it with its range (the selection was cleared first);
#   5. the Tracker's Song page: the Location stepper's down arrow, by the real pointer, recalls the highest
#      location (2), and again the next lower one (1).
#   cmake -DAPP=<gridline-app> -DOUT=<dir> -P k358_locations_app.cmake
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
# line(<var> <frame> <prefix>): the report line "<prefix> frame <frame>: ..." (empty: none)
function(line var frame prefix)
  set(r "")
  string(REGEX MATCH "${prefix} frame ${frame}: [^\n]*" r "${out}")
  set(${var} "${r}" PARENT_SCOPE)
endfunction()

# run(<tag> <layout> <script> [app args...])
# crowdfree(<var> <recallx list> <log> <crowd tsv>): the Record window's crowd findings (CrowdCheck, --align-audit) on the
# rows whose Recall starts at one of the reported screen x: a row's finding starts at its Recall, or shares its y.
function(crowdfree var xs log tsv)
  set(r "")
  if(NOT log MATCHES "dialogfit window \"recordwindow[^\"]*\" pos (-?[0-9]+)[.0-9]*,")
    set(${var} "no Record window" PARENT_SCOPE)
    return()
  endif()
  math(EXPR wx "${CMAKE_MATCH_1}" OUTPUT_FORMAT DECIMAL)
  if(NOT EXISTS "${tsv}")
    set(${var} "no crowd list" PARENT_SCOPE)
    return()
  endif()
  file(STRINGS "${tsv}" rows)
  set(ys "")
  foreach(x IN LISTS xs)
    math(EXPR rx "${x} - ${wx}")
    foreach(row IN LISTS rows)
      if(row MATCHES "^Record###recordwindow\tcrowd\t[^\t]+\t${rx},([0-9]+) ")
        list(APPEND ys "${CMAKE_MATCH_1}")
      endif()
    endforeach()
  endforeach()
  foreach(y IN LISTS ys)
    foreach(row IN LISTS rows)
      if(row MATCHES "^Record###recordwindow\tcrowd\t[^\t]+\t[0-9]+,${y} ")
        string(REPLACE "\t" " " row "${row}")
        list(APPEND r "${row}")
      endif()
    endforeach()
  endforeach()
  list(REMOVE_DUPLICATES r)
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
4 mcp call add_marker {'position': 0, 'name': 'Intro'}
5 mcp call add_marker {'position': 16, 'name': 'Verse'}
6 mcp call add_marker {'position': 32, 'name': 'Chorus'}
")

# ---- 1-4: Studio ----
# (a command run from the palette takes effect a few frames later: each step waits 8 frames)
run(studio studio "${seed}\
8 palette run cmd:location.store
16 locations
18 liverec select 4 6
20 palette run cmd:location.store
28 locations
30 liverec select 0 0
32 palette run cmd:location.recall2
40 locations
40 transport
42 palette run cmd:location.recall1
50 locations
50 transport
52 liverec arm 1
54 liverec start
58 palette run cmd:location.recall2
66 locations
66 transport
68 liverec stop
80 locations
80 transport
82 palette run cmd:location.recall1
84 liverec select 0 0
90 recmore window 7
98 atitem \"Recall\"
100 down 0
101 up 0
108 locations
108 transport
112 quit discard
" --size 1440x900 --frames 118)
line(l16 16 locations)
check("\"${l16}\" MATCHES \" locations 1@0 recallx\"" "1: Store with no selection numbers Intro (location 1) [${l16}]")
line(l28 28 locations)
check("\"${l28}\" MATCHES \" locations 1@0 2@1536-2304 recallx\"" "1: Store with a selection: a range location 2 at Verse, to bar 7 [${l28}]")
line(l40 40 locations)
line(t40 40 transport)
check("\"${l40}\" MATCHES \"sel 1536-2304 \" AND \"${t40}\" MATCHES \"pos 1536 \"" "2: Recall location 2: position 1536 and its range selected [${l40} / ${t40}]")
line(l50 50 locations)
line(t50 50 transport)
check("\"${l50}\" MATCHES \"sel 1536-2304 \" AND \"${t50}\" MATCHES \"pos 0 \"" "2: Recall location 1 (a point): position 0, the selection stays [${l50} / ${t50}]")
line(l66 66 locations)
line(t66 66 transport)
check("\"${l66}\" MATCHES \"pending 2 take 1 \" AND NOT \"${t66}\" MATCHES \"pos 1536 \"" "3: while a take records, the recall waits [${l66} / ${t66}]")
line(l80 80 locations)
line(t80 80 transport)
check("\"${l80}\" MATCHES \"pending 0 take 0 \" AND \"${t80}\" MATCHES \"seek 1536 \"" "3: once the take stops, the recall runs [${l80} / ${t80}]")
line(l108 108 locations)
line(t108 108 transport)
check("\"${t108}\" MATCHES \"seek 1536 \" AND \"${l108}\" MATCHES \"sel 1536-2304\"" "4: the Locations page's Recall in the last row (location 2) by the pointer: the position and the range [${l108} / ${t108}]")

# ---- 5: Tracker ----
run(tracker tracker "${seed}\
8 palette run cmd:location.store
18 liverec select 4 6
20 palette run cmd:location.store
30 liverec select 0 0
32 palette run win:Playlist
42 locations
42 sdlat locstepdn
44 down 0
45 up 0
52 transport
54 sdlat locstepdn
56 down 0
57 up 0
64 transport
68 quit discard
" --size 1440x900 --frames 72)
line(l42 42 locations)
check("\"${l42}\" MATCHES \" locations 1@0 2@1536-2304 recallx\"" "5: the Tracker: two locations stored [${l42}]")
line(t52 52 transport)
check("\"${t52}\" MATCHES \"seek 1536 \"" "5: the Tracker's Location stepper (down) recalls the highest location, 2 [${t52}]")
line(t64 64 transport)
check("\"${t64}\" MATCHES \"seek 0 \"" "5: and again the next lower, 1 [${t64}]")

# ---- 6: the Locations page's rows line up (review fix): every row's Recall starts at the same x, 100% and 200% ----
foreach(sc 1 2)
  math(EXPR w "1440 * ${sc}")
  math(EXPR h "900 * ${sc}")
  run(align${sc} studio "${seed}\
8 palette run cmd:location.store
18 liverec select 4 6
20 palette run cmd:location.store
30 liverec select 0 0
32 recmore window 7
40 locations
44 quit discard
" --size ${w}x${h} --ui-scale ${sc} --frames 48)
  line(la 40 locations)
  set(xs "")
  if(la MATCHES "recallx ([0-9]+) ([0-9]+)$")
    set(xs "${CMAKE_MATCH_1} ${CMAKE_MATCH_2}")
  endif()
  check("NOT \"${xs}\" STREQUAL \"\" AND \"${CMAKE_MATCH_1}\" STREQUAL \"${CMAKE_MATCH_2}\"" "6: ui scale ${sc}: both rows' Recall buttons start at the same x [${la}]")
endforeach()

# ---- 7: CrowdCheck (K-544): Recall and Remove keep the 8 px group gap on every location row (review fix) ----
foreach(lay studio tracker)
  run(crowd_${lay} ${lay} "${seed}\
8 palette run cmd:location.store
18 liverec select 4 6
20 palette run cmd:location.store
30 liverec select 0 0
32 recmore window 7
36 move 3 3
40 locations
42 dialogfit
" --size 1440x900 --frames 48 --align-audit "${OUT}/crowd_${lay}.tsv" --screenshot "${OUT}/crowd_${lay}.ppm")  # (the audit runs on the shot frame)
  line(lc 40 locations)
  set(xs "")
  if(lc MATCHES "recallx ([0-9]+) ([0-9]+)$")
    set(xs "${CMAKE_MATCH_1};${CMAKE_MATCH_2}")
  endif()
  crowdfree(cf "${xs}" "${out}" "${OUT}/crowd_${lay}.tsv.crowd.tsv")
  check("NOT \"${xs}\" STREQUAL \"\" AND \"${cf}\" STREQUAL \"\"" "7: ${lay}: no crowded buttons on the location rows [${cf}]")
endforeach()

message(STATUS "${passes} passed, ${failures} failed")
if(failures GREATER 0)
  message(FATAL_ERROR "FAIL: ${failures} checks failed (logs in ${OUT})")
endif()
