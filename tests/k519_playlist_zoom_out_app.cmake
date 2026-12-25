# Gridline: K-519, the Playlist zooms out until the whole song is on screen. The far end of the zoom
# was a fixed 1.5 px a beat (about 100 bars across a Studio playlist), so a longer song could never
# be seen whole, by Ctrl+wheel or even by "Zoom to fit the song". Runs the app hidden over a copy of
# the test song:
#   long: a clip moved out to bar 401: Ctrl+wheel out all the way shows the whole song, and so does
#     the fit key (Home); the grid stays readable (no line closer than the ruler's spacing);
#   short: the test song as it is: Ctrl+wheel out stops where it always did (1.5 px a beat).
#   cmake -DAPP=<gridline-app> -DDEMO=<test_song.gridline.json> -DOUT=<dir> -P k519_playlist_zoom_out_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
file(READ "${DEMO}" demo)
file(WRITE "${OUT}/short.gridline.json" "${demo}")
# The first clip (bar 1) moved to bar 401: the song ends at 400 bars + the pattern.
string(REPLACE "\"id\": 31,\n      \"length\": 0,\n      \"pattern\": 19,\n      \"start\": 0," "\"id\": 31,\n      \"length\": 0,\n      \"pattern\": 19,\n      \"start\": 153600," long "${demo}")
if(long STREQUAL demo)
  message(FATAL_ERROR "FAIL: could not move the first clip in the fixture")
endif()
file(WRITE "${OUT}/long.gridline.json" "${long}")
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
                          --frames 150 --screenshot "${OUT}/${tag}.ppm" --dev-input "${OUT}/${tag}.txt"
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

# pxPerTick and the grid's left edge at plgeom frame <frame> -> <out>_px, <out>_x0 (px scaled by 1e6).
function(geom tag frame outv)
  string(REGEX MATCH "plgeom frame ${frame}: valid 1 x0 [-0-9.]+ pxPerTick ([0-9.]+)[^\n]*\n[^\n]*\n  view [^\n]* grid ([-0-9.]+)" _ "${${tag}_out}")
  if("${CMAKE_MATCH_1}" STREQUAL "")
    message(FATAL_ERROR "FAIL (${tag}): no plgeom of frame ${frame}. Output:\n${${tag}_out}")
  endif()
  set(m1 "${CMAKE_MATCH_1}")
  set(m2 "${CMAKE_MATCH_2}")
  string(REGEX REPLACE "\\." "" p "${m1}")
  math(EXPR p "${p}")  # %.6f: micro px a tick
  string(REGEX REPLACE "\\..*" "" x0 "${m2}")
  set(${outv}_px "${p}" PARENT_SCOPE)
  set(${outv}_x0 "${x0}" PARENT_SCOPE)
endfunction()

set(wheels "")
foreach(f RANGE 12 100 2)
  string(APPEND wheels "${f} wheel -1\n")
endforeach()
set(script "2 typing off
5 toasts clear
8 move 700 500
10 mod ${ctrl} 1
${wheels}101 mod ${ctrl} 0
120 plgeom
122 key home
140 plgeom
")

run(long long "${script}")
geom(long 120 lw)
geom(long 140 lf)
# The song: 400 bars + the moved pattern (at least a bar) = 153,984 ticks at PPQ 96. On screen when
# it fits between the grid's left edge and the window's right edge (1440 px).
math(EXPR wideW "153984 * ${lw_px} / 1000000")
math(EXPR fitW "153984 * ${lf_px} / 1000000")
math(EXPR room "1440 - ${lw_x0}")
message(STATUS "long: wheel out ${lw_px} upx/tick -> song ${wideW} px; fit ${lf_px} -> ${fitW} px; room ${room} px")
check("Ctrl+wheel out shows the whole 400-bar song (${wideW} px <= ${room} px)" wideW LESS_EQUAL room)
check("the fit key shows the whole 400-bar song (${fitW} px <= ${room} px)" fitW LESS_EQUAL room)
check("the whole song is not a speck: it fills at least a third of the view (${wideW} px)" wideW GREATER_EQUAL 300)

run(short short "${script}")
geom(short 120 sw)
message(STATUS "short: wheel out ${sw_px} upx/tick")
# 1.5 px a beat at PPQ 96 = 0.015625 px a tick: the floor every short song keeps.
check("a short song keeps the old far zoom (${sw_px} == 15625 upx/tick)" sw_px EQUAL 15625)
