# Gridline: the mixer track number dragged up / down in the channel rack outlines its target in
# the mixer while the drag lasts, and the outline goes away on release (hidden app runs,
# isolated config and home):
#   * pressing the number previews the track the channel plays through;
#   * dragging 24 px up routes the channel three tracks up, and the preview follows in the
#     same frames (the mixer report of the held drag names it);
#   * letting go clears the preview and keeps the route.
#   cmake -DAPP=<gridline-app> -DDEMO=<test_song.gridline.json> -DOUT=<dir> -P rack_route_preview_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
file(READ "${DEMO}" demo)
file(WRITE "${OUT}/fixture.gridline.json" "${demo}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")

function(run tag frames script)
  set(d "${OUT}/${tag}")
  file(MAKE_DIRECTORY "${d}/cfg" "${d}/home")
  set(ENV{GRIDLINE_CONFIG_HOME} "${d}/cfg")
  set(ENV{HOME} "${d}/home")
  file(WRITE "${d}/input.txt" "${script}")
  execute_process(COMMAND "${APP}" "${OUT}/fixture.gridline.json" --hidden --no-ui-sounds --no-update-check --size 1440x900 --frames ${frames}
                          --screenshot "${d}/end.ppm" --dev-input "${d}/input.txt" ${ARGN}
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 240)
  file(WRITE "${d}/run.log" "${out}\n---- stderr ----\n${err}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "FAIL (${tag}): gridline-app exited with ${rc}:\n${err}")
  endif()
  set(${tag}_out "${out}" PARENT_SCOPE)
endfunction()

function(fail tag what)
  message(FATAL_ERROR "FAIL (${tag}): ${what}. Output:\n${${tag}_out}")
endfunction()

# The n-th (0 based) "mixer" report of a run (its frame line and the indented lines after it) -> out.
function(mixdump tag n out)
  string(REGEX MATCHALL "mixer frame [^\n]*\n(  [^\n]*\n)*" all "${${tag}_out}")
  list(LENGTH all count)
  if(count LESS_EQUAL n)
    fail(${tag} "no mixer report ${n} (of ${count})")
  endif()
  list(GET all ${n} d)
  set(${out} "${d}" PARENT_SCOPE)
endfunction()

# A field of mixer report n: <tag> <n> <regex with one group> -> value.
function(mixfield tag n pattern out)
  mixdump(${tag} ${n} d)
  if(NOT d MATCHES "${pattern}")
    fail(${tag} "mixer report ${n} does not match ${pattern}")
  endif()
  set(${out} "${CMAKE_MATCH_1}" PARENT_SCOPE)
endfunction()

# The mixer index of track id `id` in report `d` -> idx (-1: not there).
function(trackindex d id out)
  string(REGEX MATCHALL "  mtrack [0-9]+ id [0-9]+" lines "${d}")
  set(idx -1)
  foreach(l ${lines})
    if(l MATCHES "  mtrack ([0-9]+) id ([0-9]+)")
      if(CMAKE_MATCH_2 STREQUAL id)
        set(idx "${CMAKE_MATCH_1}")
      endif()
    endif()
  endforeach()
  set(${out} "${idx}" PARENT_SCOPE)
endfunction()

# The mixer track id the n-th channel (song order: the rack row index) plays through in report d -> id.
function(channelmixer d n out)
  string(REGEX MATCHALL "  mchannel \\[[^\n]*\\] mixer [0-9]+" lines "${d}")
  list(LENGTH lines count)
  if(count LESS_EQUAL n)
    message(FATAL_ERROR "FAIL: the mixer report lists ${count} channels, no channel ${n}")
  endif()
  list(GET lines ${n} l)
  string(REGEX MATCH "mixer ([0-9]+)" _ "${l}")
  set(${out} "${CMAKE_MATCH_1}" PARENT_SCOPE)
endfunction()

# ---- 1. where row 0's mixer track box is ----
run(geom 16 "5 toasts clear\n6 closeplugins\n12 rack\n" --rack w900,h420 --hide piano)
if(NOT geom_out MATCHES "  rowgeom ([0-9]+) lights [0-9]+ selected [01][^\n]* mix ([-0-9.]+) ([-0-9.]+) ([-0-9.]+) ([-0-9.]+)")
  fail(geom "no channel row drawn with a mixer track box")
endif()
set(row "${CMAKE_MATCH_1}")
set(box "${CMAKE_MATCH_2};${CMAKE_MATCH_3};${CMAKE_MATCH_4};${CMAKE_MATCH_5}")
foreach(k 1 2 3 4)
  math(EXPR j "${k} - 1")
  list(GET box ${j} r)
  string(REGEX REPLACE "\\..*" "" b${k} "${r}")
endforeach()
math(EXPR bx "(${b1} + ${b3}) / 2")
math(EXPR by "(${b2} + ${b4}) / 2")
math(EXPR by2 "${by} - 24")  # 24 px up: three mixer tracks up (8 px each)
message(STATUS "rack_route_preview: row ${row}'s mixer track box at ${bx},${by}")

# ---- 2. press, drag three tracks up, let go ----
# dumps: 0 held (not moved yet), 1 held after the drag, 2 after the release.
run(drag 60 "5 toasts clear
6 closeplugins
12 move ${bx} ${by}
14 move ${bx} ${by}
16 down 0
18 mixer
20 move ${bx} ${by2}
22 move ${bx} ${by2}
26 mixer
28 up 0
32 mixer
40 quit discard
")
mixfield(drag 0 "routepreview ([-0-9]+)" p0)
mixfield(drag 1 "routepreview ([-0-9]+)" p1)
mixfield(drag 2 "routepreview ([-0-9]+)" p2)
mixdump(drag 0 d0)
mixdump(drag 1 d1)
mixdump(drag 2 d2)
channelmixer("${d0}" ${row} id0)
channelmixer("${d1}" ${row} id1)
channelmixer("${d2}" ${row} id2)
trackindex("${d0}" ${id0} i0)
trackindex("${d1}" ${id1} i1)
string(REGEX MATCHALL "  mtrack [0-9]+ id [0-9]+" mts "${d1}")
list(LENGTH mts ntracks)
math(EXPR want "${p0} + 3")
math(EXPR last "${ntracks} - 1")
if(want GREATER last)
  set(want ${last})
endif()
if(NOT p0 EQUAL i0)
  fail(drag "the preview while pressed (${p0}) is not the channel's track (${i0})")
endif()
if(NOT p1 EQUAL want)
  fail(drag "dragging 24 px up previewed track ${p1}, expected ${want} (from ${p0})")
endif()
if(NOT i1 EQUAL p1)
  fail(drag "the preview (${p1}) is not the track the drag routed to (${i1})")
endif()
if(NOT p2 EQUAL -1)
  fail(drag "the preview (${p2}) stays after the release")
endif()
if(NOT id2 STREQUAL id1)
  fail(drag "the release changed the route (${id1} -> ${id2})")
endif()
message(STATUS "rack_route_preview: held ${p0} -> dragged ${p1} -> released ${p2}, route kept")
