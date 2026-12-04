# Gridline - c080-clips-rdel: a right-click on a clip in the Clips layout's Arrangement deletes it, as in
# Studio's playlist (J-79 / J-142), in the real app (hidden, isolated config and HOME, SDL's dummy audio
# driver, 1440x900, a fixed 16 ms frame time, the song opened on the Arrangement). A copy of the test song
# keeps only these pattern clips (Bassline):
#   track 0: clip 70 alone;          track 1: clip 71 alone (its name box and menu arrow);
#   track 2: clip 72, track 3: clip 73 (a sweep down across both);
#   track 4: clip 74, clip 75 lying on its right part (75 is on top in the overlap).
# Checks, with the real pointer:
#   1. a right-click on a clip's body deletes it, no menu opens;
#   2. a right-drag from clip 72 down across clip 73 deletes both, as one undo step; undo brings both back;
#   3. a right-click (and a right-drag along it) in the overlap deletes only the clip on top (75); 74 stays;
#   4. the clip menu is still there: a right-click on the name box or a click on the menu arrow opens it,
#      nothing is deleted, and its rows (Rename, Colour, Duplicate, Split, Deactivate, Delete) are shown.
# Then (5) in a collaboration session (two hidden Gridline windows over real ICE, Alex in Clips): Alex's
# right-drag deletes clips 72 and 73 on both computers, and Alex's one undo brings both back on both.
#   cmake -DAPP=<gridline-app> -DDEMO=<test_song.gridline.json> -DOUT=<dir> -P clips_rdel_app.cmake
cmake_minimum_required(VERSION 3.19)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")
if(APPLE)
  set(M super)
else()
  set(M ctrl)
endif()
file(READ "${DEMO}" demo)  # a copy: the fixture is never opened (or saved over) in place
set(clips "{\"id\": 70, \"track\": 0, \"start\": 0, \"length\": 1536, \"pattern\": 29}, ")
string(APPEND clips "{\"id\": 71, \"track\": 1, \"start\": 0, \"length\": 1536, \"pattern\": 29}, ")
string(APPEND clips "{\"id\": 72, \"track\": 2, \"start\": 0, \"length\": 1536, \"pattern\": 29}, ")
string(APPEND clips "{\"id\": 73, \"track\": 3, \"start\": 0, \"length\": 1536, \"pattern\": 29}, ")
string(APPEND clips "{\"id\": 74, \"track\": 4, \"start\": 0, \"length\": 1536, \"pattern\": 29}, ")
string(APPEND clips "{\"id\": 75, \"track\": 4, \"start\": 768, \"length\": 1536, \"pattern\": 29}")
string(REGEX REPLACE "\"playlist\": \\[[^]]*\\]" "\"playlist\": [${clips}]" demo "${demo}")
string(REGEX REPLACE "\"nextId\": *[0-9]+" "\"nextId\": 100" demo "${demo}")
set(SONG "${OUT}/song.gridline.json")
file(WRITE "${SONG}" "${demo}")

function(fail msg)
  message(FATAL_ERROR "FAIL: ${msg}\nOutput:\n${out}")
endfunction()
function(check msg)
  if(NOT (${ARGN}))
    fail("${msg}")
  endif()
  message(STATUS "ok - ${msg}")
endfunction()
function(int var v)  # "123.4" -> 123
  string(REGEX REPLACE "\\..*" "" i "${v}")
  set(${var} ${i} PARENT_SCOPE)
endfunction()

# run(<tag> <frames> <script> [app args]): Clips, the song on the Arrangement.
function(run tag frames script)
  set(cfg "${OUT}/cfg_${tag}")
  file(REMOVE_RECURSE "${cfg}")
  file(MAKE_DIRECTORY "${cfg}/gridline" "${cfg}/home")
  file(WRITE "${cfg}/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layout\": \"live\", \"keys.profile\": \"live\", \"ui.menuStyle\": \"live\", \"clips.arrangementSets\": \"${SONG}\"}}\n")
  set(ENV{GRIDLINE_CONFIG_HOME} "${cfg}")
  set(ENV{HOME} "${cfg}/home")
  file(WRITE "${OUT}/${tag}.txt" "${script}")
  execute_process(COMMAND "${APP}" "${SONG}" --hidden --no-ui-sounds --no-update-check --fixed-dt 16 --size 1440x900
                          ${ARGN} --frames ${frames} --screenshot "${OUT}/${tag}.ppm" --dev-input "${OUT}/${tag}.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE err TIMEOUT 180)
  file(WRITE "${OUT}/${tag}.out" "${o}\n---- stderr ----\n${err}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${tag}: gridline-app failed (${rc}): ${err}\n${o}")
  endif()
  set(out "${o}" PARENT_SCOPE)
endfunction()

# Geometry of clip <id> at <frame>: <id>_x0 _x1 _y0 _y1 _head _m0 _m1 _n0 _n1 (integers).
function(clipgeom frame id)
  string(REGEX MATCH "plgeom frame ${frame}:[^\n]*\n(  [^\n]*\n)*" d "${out}")
  string(REGEX MATCH "  clip ${id} x ([-0-9.]+) ([-0-9.]+) y ([-0-9.]+) ([-0-9.]+) head ([0-9.]+) menu ([-0-9.]+) ([-0-9.]+) name ([-0-9.]+) ([-0-9.]+)" _ "${d}")
  if(CMAKE_MATCH_1 STREQUAL "")
    fail("no geometry for clip ${id} at frame ${frame}")
  endif()
  set(k 1)
  foreach(n x0 x1 y0 y1 head m0 m1 n0 n1)
    int(v "${CMAKE_MATCH_${k}}")
    set(${id}_${n} ${v} PARENT_SCOPE)
    math(EXPR k "${k} + 1")
  endforeach()
endfunction()
# The "dump" of <frame> -> clips_<frame> (the block) and undo_<frame>.
function(dump frame)
  string(REGEX MATCH "dump frame ${frame}: [0-9]+ clips, [0-9]+ selected, undo ([0-9]+)\n(  clip [^\n]*\n)*" d "${out}")
  if(d STREQUAL "")
    fail("no clip dump at frame ${frame}")
  endif()
  set(clips_${frame} "${d}" PARENT_SCOPE)
  set(undo_${frame} "${CMAKE_MATCH_1}" PARENT_SCOPE)
endfunction()
function(has var frame id)  # 1 when clip <id> is in dump <frame>
  set(r 0)
  if(clips_${frame} MATCHES "  clip ${id} kind")
    set(r 1)
  endif()
  set(${var} ${r} PARENT_SCOPE)
endfunction()
function(menuopen var frame)  # 1 when a popup window is open in the windows dump of <frame>
  string(REGEX MATCH "windows frame ${frame}:[^\n]*\n(  [^\n]*\n)*" w "${out}")
  if(w STREQUAL "")
    fail("no windows dump at frame ${frame}")
  endif()
  set(r 0)
  if(w MATCHES "Popup")
    set(r 1)
  endif()
  set(${var} ${r} PARENT_SCOPE)
endfunction()

# ---- geometry ----
run(geo 30 "4 typing off\n24 plgeom\n")
foreach(id 70 71 72 73 74 75)
  clipgeom(24 ${id})
endforeach()
check("clip 71 is drawn with its menu arrow and name box (${71_m0}..${71_m1}, ${71_n0}..${71_n1})"
      71_m1 GREATER 71_m0 AND 71_n1 GREATER 71_n0 AND 71_n0 GREATER_EQUAL 71_m1 AND 71_x1 GREATER 71_n1)
check("clip 75 lies on clip 74 (${75_x0} inside ${74_x0}..${74_x1})" 75_x0 GREATER 74_x0 AND 75_x0 LESS 74_x1 AND 75_y0 EQUAL 74_y0)
math(EXPR body70x "(${70_x0} + ${70_x1}) / 2")
math(EXPR body70y "(${70_y0} + ${70_head} + ${70_y1}) / 2")
math(EXPR body72x "${72_x0} + 80")
math(EXPR body72y "(${72_y0} + ${72_head} + ${72_y1}) / 2")
math(EXPR body73y "(${73_y0} + ${73_head} + ${73_y1}) / 2")
math(EXPR body73yEnd "${73_y1} - 3")
math(EXPR ovX "(${75_x0} + ${74_x1}) / 2")
math(EXPR ovX2 "${ovX} + 20")
math(EXPR ovY "(${74_y0} + ${74_head} + ${74_y1}) / 2")
math(EXPR head71y "${71_y0} + ${71_head} / 2")
math(EXPR name71x "(${71_n0} + ${71_n1}) / 2")
math(EXPR arrow71x "(${71_m0} + ${71_m1}) / 2")

# ---- 1. a right-click on the body deletes the clip ----
run(rbody 30 "4 typing off\n6 dump\n8 move ${body70x} ${body70y}\n10 down 1\n12 up 1\n14 windows\n16 dump\n")
dump(6)
dump(16)
has(b 6 70)
has(g 16 70)
menuopen(menu 15)
check("right-click on clip 70's body: it is deleted, no menu" b EQUAL 1 AND g EQUAL 0 AND menu EQUAL 0)
math(EXPR want "${undo_6} + 1")
check("... one undo step (${undo_6} -> ${undo_16})" undo_16 EQUAL want)

# ---- 2. a sweep deletes every clip it crosses, one undo step, undo brings them back ----
run(rsweep 50 "4 typing off
6 dump
8 move ${body72x} ${body72y}
10 down 1
12 move ${body72x} ${body73y}
14 move ${body72x} ${body73yEnd}
16 up 1
18 windows
20 dump
22 undo
26 dump
")
foreach(f 6 20 26)
  dump(${f})
endforeach()
has(a72 20 72)
has(a73 20 73)
has(o70 20 70)
has(o74 20 74)
menuopen(menu 19)
check("right-drag from clip 72 down across clip 73: both deleted, the others stay, no menu" a72 EQUAL 0 AND a73 EQUAL 0 AND o70 EQUAL 1 AND menu EQUAL 0)
# (track 3 is left empty and unnamed: Clips closes such a row, but only after the sweep, so track 4's clip
# never slides under the pointer and is deleted with them)
check("... clip 74 on the track below stays" o74 EQUAL 1)
math(EXPR want "${undo_6} + 1")
check("... one undo step for the sweep (${undo_6} -> ${undo_20})" undo_20 EQUAL want)
has(u72 26 72)
has(u73 26 73)
check("one undo brings both back" u72 EQUAL 1 AND u73 EQUAL 1 AND undo_26 EQUAL undo_6)

# ---- 3. overlapping clips: only the topmost goes ----
run(rover 40 "4 typing off\n6 dump\n8 move ${ovX} ${ovY}\n10 down 1\n12 up 1\n16 dump\n20 move ${ovX} ${ovY}\n22 down 1\n24 move ${ovX2} ${ovY}\n26 up 1\n30 dump\n")
foreach(f 6 16 30)
  dump(${f})
endforeach()
has(t75 16 75)
has(t74 16 74)
check("right-click in the overlap: the clip on top (75) is deleted, the clip beneath (74) stays" t75 EQUAL 0 AND t74 EQUAL 1)
has(s74 30 74)
check("a second right-drag starting where 75 was: 74 is deleted then (it is the top clip there now)" s74 EQUAL 0)
run(rover2 30 "4 typing off\n6 dump\n8 move ${ovX} ${ovY}\n10 down 1\n12 move ${ovX2} ${ovY}\n14 move ${ovX2} ${ovY}\n16 up 1\n20 dump\n")
dump(6)
dump(20)
has(t75 20 75)
has(t74 20 74)
check("one right-drag along the overlap: only the clip on top goes" t75 EQUAL 0 AND t74 EQUAL 1)
math(EXPR want "${undo_6} + 1")
check("... one undo step (${undo_6} -> ${undo_20})" undo_20 EQUAL want)

# ---- 4. the clip menu is still reachable ----
foreach(way name arrow)
  if(way STREQUAL "name")
    set(press "8 move ${name71x} ${head71y}\n10 down 1\n12 up 1\n")
  else()
    set(press "8 move ${arrow71x} ${head71y}\n10 down 0\n12 up 0\n")
  endif()
  run(menu_${way} 40 "4 typing off\n6 dump\n${press}16 windows\n18 dump\n20 atitem \"Rename\"\n21 atitem \"Colour\"\n22 atitem \"Duplicate\"\n23 atitem \"Split\"\n24 atitem \"Deactivate\"\n25 atitem \"Delete\"\n28 shot \"${OUT}/menu_${way}.ppm\"\n")
  dump(6)
  dump(18)
  has(k 18 71)
  menuopen(menu 17)
  check("${way}: the clip menu opens and clip 71 stays" k EQUAL 1 AND menu EQUAL 1 AND undo_18 EQUAL undo_6)
  check("${way}: the menu's rows are shown (Rename, Colour, Duplicate, Split, Deactivate, Delete)" NOT out MATCHES "atitem frame [0-9]+: ")
endforeach()

# ---- 5. collaboration: the sweep and its undo reach the other computer ----
string(JSON nclips LENGTH "${demo}" playlist)
math(EXPR nless "${nclips} - 2")
set(C "${OUT}/collab")
file(MAKE_DIRECTORY "${C}/cfgA/gridline" "${C}/cfgB")
file(WRITE "${C}/cfgA/gridline/settings.json"
     "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layout\": \"live\", \"keys.profile\": \"live\", \"ui.menuStyle\": \"live\", \"clips.arrangementSets\": \"${SONG}\"}}\n")
set(A "4 typing off
5 collab profile Alex
10 collab new \"${C}/Alex/Song\"
20 collab invite \"${C}/invite.txt\"
21 waitfor collab-invite-ready 30
30 waitfor collab-connected 120
31 waitfor collab-synced 60
32 waitfor never 2
33 collab report \"${C}/a-start.json\"
34 plgeom
36 move ${body72x} ${body72y}
38 down 1
40 move ${body72x} ${body73y}
42 move ${body72x} ${body73yEnd}
44 up 1
48 waitfor collab-clips:${nless} 30
49 waitfor collab-synced 60
50 waitfor never 3
51 collab report \"${C}/a-deleted.json\"
55 forget collab-clips:${nclips}
56 sdlkey z down ${M}
57 sdlkey z up ${M}
58 waitfor collab-clips:${nclips} 30
59 waitfor collab-synced 60
60 waitfor never 3
61 collab report \"${C}/a-undone.json\"
70 waitfor file:${C}/b-undone.json 120
71 quit discard
")
set(B "5 collab profile Sam
10 collab join \"${C}/invite.txt\" \"${C}/Sam/Song\"
11 waitfor collab-joined 120
12 waitfor collab-synced 60
13 waitfor collab-clips:${nclips} 60
14 collab report \"${C}/b-start.json\"
20 waitfor collab-clips:${nless} 120
21 waitfor never 1
22 collab report \"${C}/b-deleted.json\"
30 forget collab-clips:${nclips}
31 waitfor collab-clips:${nclips} 120
32 waitfor never 1
33 collab report \"${C}/b-undone.json\"
40 waitfor never 2
41 quit discard
")
file(WRITE "${C}/a.txt" "${A}")
file(WRITE "${C}/b.txt" "${B}")
execute_process(
  COMMAND ${CMAKE_COMMAND} -E env GRIDLINE_CONFIG_HOME=${C}/cfgA HOME=${C}/homeA SDL_AUDIODRIVER=dummy GRIDLINE_NO_PLUGIN_SCAN=1
          sh -c "exec \"$0\" \"$@\" > \"${C}/a.out\" 2>&1" "${APP}" "${SONG}" --hidden --no-ui-sounds --no-update-check --size 1440x900 --dev-input "${C}/a.txt"
  COMMAND ${CMAKE_COMMAND} -E env GRIDLINE_CONFIG_HOME=${C}/cfgB HOME=${C}/homeB SDL_AUDIODRIVER=dummy GRIDLINE_NO_PLUGIN_SCAN=1
          "${APP}" --hidden --no-ui-sounds --no-update-check --layout studio --dev-input "${C}/b.txt"
  RESULTS_VARIABLE rcs OUTPUT_FILE "${C}/run.out" ERROR_FILE "${C}/run.err" TIMEOUT 420)
# has(<report> <clip> <want 1|0> <what>)
function(inreport file id want what)
  if(NOT EXISTS "${file}")
    fail("collab: no report ${file}")
  endif()
  file(READ "${file}" j)
  string(JSON cl GET "${j}" clips)
  if(cl MATCHES "(^|[^0-9.])${id}([^0-9.]|$)")
    set(got 1)
  else()
    set(got 0)
  endif()
  check("collab: ${what} (clip ${id} present ${got})" got EQUAL want)
endfunction()
foreach(id 72 73)
  inreport("${C}/a-start.json" ${id} 1 "Alex has the clip at the start")
  inreport("${C}/b-start.json" ${id} 1 "Sam has the clip at the start")
  inreport("${C}/a-deleted.json" ${id} 0 "Alex's right-drag in Clips deleted it")
  inreport("${C}/b-deleted.json" ${id} 0 "the delete reached Sam")
  inreport("${C}/a-undone.json" ${id} 1 "Alex's one undo brought it back")
  inreport("${C}/b-undone.json" ${id} 1 "the undo reached Sam")
endforeach()
inreport("${C}/b-deleted.json" 70 1 "the sweep left clip 70 alone")
inreport("${C}/b-deleted.json" 74 1 "the sweep left clip 74 (the track below) alone")
file(READ "${C}/a-undone.json" ja)
file(READ "${C}/b-undone.json" jb)
string(JSON sa GET "${ja}" song)
string(JSON sb GET "${jb}" song)
check("collab: both songs are the same after the undo" sa STREQUAL sb)
string(REPLACE ";" "," rcs "${rcs}")
check("collab: both apps exit cleanly (${rcs})" rcs STREQUAL "0,0")

file(REMOVE_RECURSE "${OUT}")  # passed: nothing kept (disk)
