# Gridline - patterns dragged from the playlist's picker, in the real app (hidden, isolated configs, 1440x900,
# the playlist filling the window, on a copy of the test song: patterns Beat 19, Fill 28, Bassline 29):
#   1. two selected rows dragged by one of them land on two tracks at the same time, each track named after its
#      pattern, in one undo step; the ghosts show where before the drop; Undo takes clips and names away;
#   2. a row outside the selection carries only itself;
#   3. a track with a name keeps it.
# Screenshots: <OUT>/ghosts.ppm, <OUT>/dropped.ppm.
#   cmake -DAPP=<gridline-app> -DDEMO=<test_song.gridline.json> -DOUT=<dir> [-DTHEME=light] -P pattern_drop_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
configure_file("${DEMO}" "${OUT}/fixture.gridline.json" COPYONLY)

function(run tag frames script)
  file(MAKE_DIRECTORY "${OUT}/cfg_${tag}")
  set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/cfg_${tag}")
  file(WRITE "${OUT}/${tag}.txt" "${script}")
  execute_process(COMMAND "${APP}" "${OUT}/fixture.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size 1440x900 --show playlist
                          --frames ${frames} --screenshot "${OUT}/${tag}.ppm" --dev-input "${OUT}/${tag}.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 120)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${tag}: gridline-app failed (${rc}): ${err}\n${out}")
  endif()
  file(WRITE "${OUT}/${tag}.out" "${out}")
  set(out "${out}" PARENT_SCOPE)
endfunction()
function(check msg)
  if(NOT (${ARGN}))
    message(FATAL_ERROR "FAIL: ${msg}\nOutput:\n${out}")
  endif()
  message(STATUS "ok - ${msg}")
endfunction()
# The plgeom block of frame <frame>: undo position, number of clips, names of tracks 1, 5, 6 and 7.
function(state frame)
  string(FIND "${out}" "plgeom frame ${frame}:" at)
  string(SUBSTRING "${out}" ${at} -1 block)
  string(FIND "${block}" "\n  corner 6" end)
  string(SUBSTRING "${block}" 0 ${end} block)
  string(REGEX MATCH "undo ([0-9]+) \"([^\"]*)\"" _ "${block}")
  set(undo "${CMAKE_MATCH_1}" PARENT_SCOPE)
  set(label "${CMAKE_MATCH_2}" PARENT_SCOPE)
  string(REGEX MATCHALL "\n  clip [0-9]+ x" clips "${block}")
  list(LENGTH clips n)
  set(nclips "${n}" PARENT_SCOPE)
  foreach(t 0 4 5 6)
    string(REGEX MATCH "\n  track ${t} [^\n]* name \"([^\"]*)\"" _ "${block}")
    set(name${t} "${CMAKE_MATCH_1}" PARENT_SCOPE)
  endforeach()
endfunction()

run(geo 12 "8 plgeom\n")
state(8)
set(u0 "${undo}")
set(n0 "${nclips}")
foreach(id 19 28 29)
  string(REGEX MATCH "\n  row ${id} x ([0-9]+)[0-9.]* y ([0-9]+)" _ "${out}")
  set(px${id} "${CMAKE_MATCH_1}")
  set(py${id} "${CMAKE_MATCH_2}")
endforeach()
string(REGEX MATCH "x0 ([0-9]+)" _ "${out}")
math(EXPR lx "${CMAKE_MATCH_1} + 300")
foreach(t 0 4)
  string(REGEX MATCH "\n  track ${t} top ([0-9]+)[0-9.]* h ([0-9]+)" _ "${out}")
  math(EXPR y${t} "${CMAKE_MATCH_1} + ${CMAKE_MATCH_2} / 2")
endforeach()
check("the picker lists the three patterns" px19 GREATER 0 AND px28 GREATER 0 AND px29 GREATER 0)

# ---- 1. two selected rows
set(select "10 move ${px28} ${py28}
14 down 0
15 up 0
20 mod ctrl 1
22 move ${px29} ${py29}
26 down 0
27 up 0
30 mod ctrl 0
")
run(two 90 "${select}32 move ${px28} ${py28}
36 down 0
39 move ${lx} ${y0}
42 move ${lx} ${y4}
56 move ${lx} ${y4}
57 windows
58 plgeom
59 shot \"${OUT}/ghosts.ppm\"
62 up 0
68 plgeom
69 shot \"${OUT}/dropped.ppm\"
74 undo
80 plgeom
")
check("pressing a pattern to hear it leaves the channel rack closed" NOT out MATCHES "window \"Channel rack\"")
state(58)
check("nothing is placed while the drag is held" nclips EQUAL n0 AND undo EQUAL u0)
state(68)
math(EXPR n2 "${n0} + 2")
math(EXPR u1 "${u0} + 1")
check("two selected patterns land as two clips (${n0} -> ${nclips})" nclips EQUAL n2)
check("... on two tracks named after them (${name4}, ${name5})" "x${name4}" STREQUAL "xFill" AND "x${name5}" STREQUAL "xBassline" AND "x${name6}" STREQUAL "x")
check("... in one undo step (\"${label}\")" undo EQUAL u1 AND label STREQUAL "add clips")
state(80)
check("Undo takes the clips and the names away" nclips EQUAL n0 AND "x${name4}" STREQUAL "x" AND "x${name5}" STREQUAL "x")

# ---- 2. a row outside the selection
run(one 80 "${select}32 move ${px19} ${py19}
36 down 0
39 move ${lx} ${y0}
42 move ${lx} ${y4}
50 up 0
56 plgeom
")
state(56)
math(EXPR n1 "${n0} + 1")
check("a row outside the selection carries only itself (${name4})" nclips EQUAL n1 AND "x${name4}" STREQUAL "xBeat" AND "x${name5}" STREQUAL "x")

# ---- 3. a track with a name
run(named 70 "10 move ${px29} ${py29}
14 down 0
17 move ${lx} ${y4}
20 move ${lx} ${y0}
28 up 0
34 plgeom
")
state(34)
check("a track with a name keeps it (${name0})" undo EQUAL u1 AND "x${name0}" STREQUAL "xDrums")
