# Gridline: GitHub #93, the mouse wheel over a channel's mixer track number, no button held
# (hidden app runs, isolated config and home, SDL's dummy audio):
#   1. Studio (the channel rack's number box, a rack whose rows all fit): two notches up move the
#      channel two tracks along as one undo step; one undo takes the whole run back; notches down
#      stop at the Master; a pause between two turns makes two undo steps; the wheel over the
#      channel's name leaves its mixer track alone;
#   2. a rack whose rows scroll (Studio at 1280x600): the plain wheel over the number scrolls the
#      rows and leaves the track alone (the app's rule for every control in a scrolling pane); after
#      a click on the number the wheel steps it, one undo step;
#   3. collaboration (two hidden apps over the app's real network path): Alex's wheel run over the
#      rack's number reaches Sam, and so does its undo.
# The Tracker shows no mixer track number in its Steps page (a channel's track is in its window's header).
#   cmake -DAPP=<gridline-app> -DDEMO=<test_song.gridline.json> -DOUT=<dir> -P gh93_rack_mixer_wheel_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
file(READ "${DEMO}" demo)  # a copy: the fixture is never opened (or saved over) in place
file(WRITE "${OUT}/fixture.gridline.json" "${demo}")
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

function(settings dir layout)
  file(MAKE_DIRECTORY "${dir}/gridline" "${dir}/home")
  file(WRITE "${dir}/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true, \"ui.layout\": \"${layout}\", \"keys.profile\": \"${layout}\", \"ui.menuStyle\": \"${layout}\"}}\n")
endfunction()

set(size 1440x900)
function(run tag layout frames script)
  set(d "${OUT}/${tag}")
  file(REMOVE_RECURSE "${d}")
  settings("${d}/cfg" ${layout})
  set(ENV{GRIDLINE_CONFIG_HOME} "${d}/cfg")
  set(ENV{HOME} "${d}/cfg/home")
  file(WRITE "${d}/input.txt" "${script}")
  execute_process(COMMAND "${APP}" "${OUT}/fixture.gridline.json" --hidden --no-ui-sounds --no-update-check --size ${size} --frames ${frames}
                          --dev-input "${d}/input.txt" ${ARGN}
                  RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE err TIMEOUT 300)
  file(WRITE "${d}/run.log" "${o}\n---- stderr ----\n${err}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "FAIL (${tag}): gridline-app exited with ${rc}:\n${err}")
  endif()
  set(out "${o}" PARENT_SCOPE)
endfunction()

# dump(n): the n-th "rack frame" dump (0 based) of `out` -> d
function(dump n)
  string(REGEX MATCHALL "rack frame [0-9]+:[^\n]*\n(  [^\n]*\n)*" dumps "${out}")
  list(LENGTH dumps count)
  if(count LESS_EQUAL n)
    set(d "" PARENT_SCOPE)
  else()
    list(GET dumps ${n} x)
    set(d "${x}" PARENT_SCOPE)
  endif()
endfunction()
# state(n row): mixer track number (m) of channel `row` and the undo position (u) in dump n
function(state n row)
  dump(${n})
  set(m -1)
  set(u -1)
  if(d MATCHES " undo ([0-9]+)")
    set(u ${CMAKE_MATCH_1})
  endif()
  if(d MATCHES "\n  channel ${row} [^\n]* mixer ([0-9]+)\n")
    set(m ${CMAKE_MATCH_1})
  endif()
  set(m ${m} PARENT_SCOPE)
  set(u ${u} PARENT_SCOPE)
endfunction()
# centre(row part): the centre of a row's control in dump 0 -> cx cy
function(centre row part)
  dump(0)
  if(NOT d MATCHES "  rowgeom ${row} [^\n]* ${part} ([-0-9.]+) ([-0-9.]+) ([-0-9.]+) ([-0-9.]+)")
    message(FATAL_ERROR "FAIL: no ${part} rectangle for row ${row}:\n${out}")
  endif()
  set(r "${CMAKE_MATCH_1};${CMAKE_MATCH_2};${CMAKE_MATCH_3};${CMAKE_MATCH_4}")
  foreach(k 0 1 2 3)
    list(GET r ${k} v)
    string(REGEX REPLACE "\\..*" "" v${k} "${v}")
  endforeach()
  math(EXPR x "(${v0} + ${v2}) / 2")
  math(EXPR y "(${v1} + ${v3}) / 2")
  set(cx ${x} PARENT_SCOPE)
  set(cy ${y} PARENT_SCOPE)
endfunction()

# ---- 1. the channel rack, Studio (tall enough that the rows do not scroll) ----
set(size 1440x1200)
foreach(layout studio)
  run(geom_${layout} ${layout} 20 "5 toasts clear\n6 closeplugins\n9 focus \"Channel rack\"\n14 rack\n" --pane rack)
  centre(1 mix)
  set(mx ${cx})
  set(my ${cy})
  centre(1 name)
  set(nx ${cx})
  set(ny ${cy})
  # dumps: 0 start, 1 two notches up, 2 undo, 3 five notches down, 4 undo, 5 up / pause / up,
  # 6 the wheel over the name
  run(act_${layout} ${layout} 160 "5 toasts clear
6 closeplugins
9 focus \"Channel rack\"
14 rack
16 move ${mx} ${my}
18 wheel 1
20 wheel 1
24 rack
26 undo
30 rack
32 waitfor never 1
34 wheel -1
36 wheel -1
38 wheel -1
40 wheel -1
42 wheel -1
46 rack
48 undo
52 rack
54 waitfor never 1
56 wheel 1
58 waitfor never 1
64 wheel 1
68 rack
70 move ${nx} ${ny}
72 waitfor never 1
74 wheel 1
76 wheel 1
80 rack
84 quit discard
" --pane rack)
  state(0 1)
  set(m0 ${m})
  set(u0 ${u})
  dump(0)
  check("d MATCHES \" wheelScrolls 0 \"" "${layout}: the rack's rows fit (the plain wheel is the controls')")
  state(1 1)
  math(EXPR want "${m0} + 2")
  math(EXPR u1w "${u0} + 1")
  check("m0 GREATER -1 AND m EQUAL ${want} AND u EQUAL ${u1w}" "${layout}: two notches up over the number: track ${m0} -> ${m} (want ${want}), one undo step (${u0} -> ${u})")
  state(2 1)
  check("m EQUAL ${m0} AND u EQUAL ${u0}" "${layout}: one undo takes the whole run back (track ${m}, undo ${u})")
  state(3 1)
  check("m EQUAL 0 AND u EQUAL ${u1w}" "${layout}: five notches down stop at the Master, one undo step (track ${m}, undo ${u})")
  state(4 1)
  check("m EQUAL ${m0}" "${layout}: undo after the run down (track ${m})")
  state(5 1)
  math(EXPR u2w "${u0} + 2")
  check("m EQUAL ${want} AND u EQUAL ${u2w}" "${layout}: a pause between turns: two turns, two undo steps (track ${m}, undo ${u0} -> ${u})")
  state(6 1)
  check("m EQUAL ${want}" "${layout}: the wheel over the channel's name leaves its mixer track alone (track ${m})")
endforeach()

# ---- 2. a rack whose rows scroll (Studio at 1280x600): the plain wheel scrolls, a click gives the number the wheel ----
set(size 1280x600)
run(scroll studio 80 "5 toasts clear
6 closeplugins
9 focus \"Channel rack\"
14 rack
16 sdlat rackmix1
18 wheel -1
20 wheel -1
30 rack
31 waitfor never 1
32 sdlat rackmix1
34 down 0
36 up 0
38 wheel 1
42 rack
46 quit discard
" --pane rack)
state(0 1)
set(m0 ${m})
set(u0 ${u})
dump(0)
check("d MATCHES \" wheelScrolls 1 \"" "scrolling rack: the rows scroll in Studio at 1280x600")
state(1 1)
dump(1)
set(sc 0)
if(d MATCHES " rowsScroll ([0-9]+)\\.")
  set(sc ${CMAKE_MATCH_1})
endif()
check("m0 GREATER -1 AND m EQUAL ${m0} AND u EQUAL ${u0} AND sc GREATER 0" "scrolling rack: the plain wheel over the number scrolls the rows (${sc}) and leaves the track alone (${m0} -> ${m}, undo ${u})")
state(2 1)
math(EXPR want "${m0} + 1")
math(EXPR u1w "${u0} + 1")
check("m EQUAL ${want} AND u EQUAL ${u1w}" "scrolling rack: after a click on the number the wheel steps it (${m0} -> ${m}, undo ${u0} -> ${u})")

set(size 1440x900)  # (the collaboration runs keep the size they had)

# ---- 3. collaboration: Alex's wheel run over the rack's number reaches Sam, and its undo too ----
foreach(who A B)
  settings("${OUT}/cfg${who}" studio)
endforeach()
set(A "5 collab profile Alex
10 collab new \"${OUT}/Alex/Song\"
20 collab invite \"${OUT}/invite.txt\"
21 waitfor collab-invite-ready 30
30 waitfor collab-connected 120
31 waitfor collab-synced 60
32 waitfor never 3
33 collab report \"${OUT}/a0.json\"
34 focus \"Channel rack\"
35 waitfor never 1
40 sdlat rackmix0
41 wheel 1
43 wheel 1
44 rack
46 waitfor collab-synced 60
47 waitfor never 3
49 collab report \"${OUT}/a1.json\"
50 waitfor \"file:${OUT}/b1.json\" 150
55 undo
56 waitfor collab-synced 60
57 waitfor never 3
58 collab report \"${OUT}/a2.json\"
59 waitfor \"file:${OUT}/b2.json\" 150
65 quit discard
")
set(B "5 collab profile Sam
6 waitfor never 3
10 collab join \"${OUT}/invite.txt\" \"${OUT}/Sam/Song\"
11 waitfor collab-joined 120
20 waitfor \"file:${OUT}/a1.json\" 300
21 waitfor never 3
22 collab report \"${OUT}/b1.json\"
30 waitfor \"file:${OUT}/a2.json\" 150
31 waitfor never 3
32 collab report \"${OUT}/b2.json\"
40 quit discard
")
# collab apps get a fixed size so the rack is not truncated by the machine's default window
file(WRITE "${OUT}/a.txt" "${A}")
file(WRITE "${OUT}/b.txt" "${B}")
execute_process(
  COMMAND ${CMAKE_COMMAND} -E env GRIDLINE_CONFIG_HOME=${OUT}/cfgB HOME=${OUT}/cfgB/home "${APP}" --size ${size} --hidden --no-ui-sounds --no-update-check --dev-input "${OUT}/b.txt"
  COMMAND ${CMAKE_COMMAND} -E env GRIDLINE_CONFIG_HOME=${OUT}/cfgA HOME=${OUT}/cfgA/home "${APP}" --size ${size} --pane rack --hidden --no-ui-sounds --no-update-check --dev-input "${OUT}/a.txt"
  RESULTS_VARIABLE rcs OUTPUT_FILE "${OUT}/collab.out" ERROR_FILE "${OUT}/collab.err" TIMEOUT 600)
function(digest name outv)
  if(NOT EXISTS "${OUT}/${name}.json")
    set(${outv} "missing ${name}" PARENT_SCOPE)
    return()
  endif()
  file(READ "${OUT}/${name}.json" j)
  string(JSON s GET "${j}" song)
  set(${outv} "${s}" PARENT_SCOPE)
endfunction()
digest(a0 A0)
digest(a1 A1)
digest(b1 B1)
digest(a2 A2)
digest(b2 B2)
file(READ "${OUT}/collab.out" cout)
set(out "${cout}")
state(0 0)
check("NOT A0 MATCHES \"^missing\" AND NOT A1 STREQUAL A0" "collab: the wheel over the rack's number changed Alex's song (row 0 now on track ${m})")
check("B1 STREQUAL A1" "collab: Sam has Alex's song after the wheel run")
check("A2 STREQUAL A0" "collab: one undo takes the whole wheel run back")
check("B2 STREQUAL A2" "collab: Sam has Alex's song after the undo")
check("rcs STREQUAL \"0;0\"" "collab: both apps quit cleanly (${rcs})")

message(STATUS "${passes} checks passed, ${failures} failed")
if(failures GREATER 0)
  message(FATAL_ERROR "FAIL: ${failures} checks failed")
endif()
