# Gridline: K-520, a selection rectangle (Ctrl+drag, or the Select tool) dragged past an edge of the
# Playlist scrolls the view that way and keeps selecting what comes in. The view stood still: only the
# clips on screen could be taken in one drag. Runs the app hidden over the test song (16 bars of clips
# on tracks 1-3, 32 tracks), the pointer held still past the edge for a while each time:
#   right: zoomed in on the song's start (about 3 bars on screen), Ctrl+drag from an empty row at bar 1
#     out past the window's right edge: every clip ends up selected, the first one (where the drag
#     began) still among them;
#   left: zoomed in on the song's end, Ctrl+drag out past the grid's left edge: every clip selected;
#   down: a clip moved to track 29 (off screen), Ctrl+drag from track 4 down past the window's bottom:
#     the tracks scroll and that clip is selected;
#   still: a Ctrl+drag kept inside the view does not scroll it (and selects only what it covers).
#   cmake -DAPP=<gridline-app> -DDEMO=<test_song.gridline.json> -DOUT=<dir> -P k520_playlist_select_edge_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
file(READ "${DEMO}" demo)
file(WRITE "${OUT}/song.gridline.json" "${demo}")
# The first clip (track 1, bar 1) moved to track 29, bar 11.
string(REPLACE "\"id\": 31,\n      \"length\": 0,\n      \"pattern\": 19,\n      \"start\": 0,\n      \"track\": 0" "\"id\": 31,\n      \"length\": 0,\n      \"pattern\": 19,\n      \"start\": 3840,\n      \"track\": 28" low "${demo}")
if(low STREQUAL demo)
  message(FATAL_ERROR "FAIL: could not move the first clip in the fixture")
endif()
file(WRITE "${OUT}/low.gridline.json" "${low}")
if(APPLE)
  set(ctrl super)
else()
  set(ctrl ctrl)
endif()

function(run tag song script)
  file(REMOVE_RECURSE "${OUT}/cfg_${tag}")
  file(MAKE_DIRECTORY "${OUT}/cfg_${tag}")
  set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/cfg_${tag}")
  set(ENV{HOME} "${OUT}/cfg_${tag}")
  file(WRITE "${OUT}/${tag}.txt" "${script}")
  execute_process(COMMAND "${APP}" "${OUT}/${song}.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size 1440x900 --show playlist
                          --frames 240 --screenshot "${OUT}/${tag}.ppm" --dev-input "${OUT}/${tag}.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 120)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${tag}: gridline-app failed (${rc}): ${err}")
  endif()
  set(${tag}_out "${out}" PARENT_SCOPE)
endfunction()

function(check msg)
  if(NOT (${ARGN}))
    message(FATAL_ERROR "FAIL: ${msg}")
  endif()
  message(STATUS "ok - ${msg}")
endfunction()

# selected count at dump frame <frame> -> <outv>; clip 31's sel flag -> <outv>_31.
function(sel tag frame outv)
  string(REGEX MATCH "dump frame ${frame}: ([0-9]+) clips, ([0-9]+) selected" _ "${${tag}_out}")
  if("${CMAKE_MATCH_2}" STREQUAL "")
    message(FATAL_ERROR "FAIL (${tag}): no dump of frame ${frame}. Output:\n${${tag}_out}")
  endif()
  set(${outv} "${CMAKE_MATCH_2}" PARENT_SCOPE)
  string(FIND "${${tag}_out}" "dump frame ${frame}:" at)
  string(SUBSTRING "${${tag}_out}" ${at} -1 rest)
  string(REGEX MATCH "clip 31 kind [^\n]* sel ([01])" _ "${rest}")
  set(${outv}_31 "${CMAKE_MATCH_1}" PARENT_SCOPE)
endfunction()

# scrollY at plgeom frame <frame> -> <outv> (integer px).
function(scrolly tag frame outv)
  string(REGEX MATCH "plgeom frame ${frame}:[^\n]*\n[^\n]*\n  view scrollY ([0-9.]+)" _ "${${tag}_out}")
  if("${CMAKE_MATCH_1}" STREQUAL "")
    message(FATAL_ERROR "FAIL (${tag}): no plgeom of frame ${frame}. Output:\n${${tag}_out}")
  endif()
  string(REGEX REPLACE "\\..*" "" v "${CMAKE_MATCH_1}")
  set(${outv} "${v}" PARENT_SCOPE)
endfunction()

# Zoomed in at <zx> (three Ctrl+wheel notches of 3), a Ctrl press at <px>,<py>, dragged on to <qx>,<qy>
# and held there till frame 200 (a dump while still held), released, dumped again.
function(drag tag song zx px py qx qy)
  set(zoom "")
  if(NOT zx STREQUAL "-")
    set(zoom "8 move ${zx} 500
10 mod ${ctrl} 1
12 wheel 3
14 wheel 3
16 wheel 3
18 mod ${ctrl} 0
")
  endif()
  run(${tag} ${song} "2 typing off
5 toasts clear
${zoom}30 move ${px} ${py}
32 mod ${ctrl} 1
34 down 0
38 move ${px} ${py}
40 move ${qx} ${qy}
200 dump
201 plgeom
202 up 0
204 mod ${ctrl} 0
206 dump
")
  set(${tag}_out "${${tag}_out}" PARENT_SCOPE)
endfunction()

drag(right song 345 360 400 1650 170)
sel(right 200 r_held)
sel(right 206 r_done)
message(STATUS "right: held ${r_held}, released ${r_done}, first clip ${r_done_31}")
check("dragged past the right edge: the view scrolled on and every clip got selected (${r_done} of 26)" r_done EQUAL 26)
check("the clip where the drag began stays selected" r_done_31 EQUAL 1)

drag(left song 1400 1300 400 150 170)
sel(left 206 l_done)
message(STATUS "left: released ${l_done}, first clip ${l_done_31}")
check("dragged past the left edge: the view scrolled back and every clip got selected (${l_done} of 26)" l_done EQUAL 26)
check("the first clip (bar 1, off screen at the press) is among them" l_done_31 EQUAL 1)

drag(down low - 1000 320 1000 960)
sel(down 206 d_done)
scrolly(down 201 d_sy)
message(STATUS "down: released ${d_done}, clip on track 29 ${d_done_31}, scrollY ${d_sy}")
check("dragged past the bottom: the tracks scrolled down (${d_sy} px)" d_sy GREATER 400)
check("the clip on track 29 (off screen at the press) got selected" d_done_31 EQUAL 1)

drag(still song 345 360 400 900 170)
sel(still 206 s_done)
message(STATUS "still: released ${s_done}, first clip ${s_done_31}")
check("a drag inside the view leaves it put: only the clips it covers (${s_done} < 26)" s_done LESS 26)
check("... and those include the first one" s_done_31 EQUAL 1)
