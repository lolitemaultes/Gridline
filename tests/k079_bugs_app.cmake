# Gridline - 0.7.9 Track 1 (K-409) quiet app regression test.
#   K-409: Tempo double-click + Escape cancel + right-click > Type a value in Studio and Tracker,
#          decimals preserved, single undo step.
#
#   cmake -DAPP=<gridline-app> -DDEMO=<test_song.gridline.json> -DOUT=<dir> -P k079_bugs_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{GRIDLINE_QUIET_WINDOWS} "1")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")

function(check msg)
  if(NOT (${ARGN}))
    message(FATAL_ERROR "FAIL: ${msg}")
  endif()
  message(STATUS "ok - ${msg}")
endfunction()

# run_app(<tag> <layout> <dev_input> <frames>)
function(run_app tag layout script frames)
  set(cfg "${OUT}/${tag}/cfg")
  file(MAKE_DIRECTORY "${cfg}/gridline" "${OUT}/${tag}/home")
  configure_file("${DEMO}" "${OUT}/${tag}/song.gridline.json" COPYONLY)
  set(vals "\"ui.layoutChosen\": true, \"ui.layoutDev\": true")
  file(WRITE "${cfg}/gridline/settings.json" "{\"version\": 1, \"values\": {${vals}}}\n")
  file(WRITE "${OUT}/${tag}/input.txt" "3 toasts clear\n${script}")
  set(ENV{GRIDLINE_CONFIG_HOME} "${cfg}")
  set(ENV{HOME} "${OUT}/${tag}/home")
  execute_process(
    COMMAND "${APP}" "${OUT}/${tag}/song.gridline.json"
            --hidden --no-ui-sounds --fixed-dt 16 --size 1440x900
            --layout "${layout}" --layout-dev
            --dev-input "${OUT}/${tag}/input.txt" --frames "${frames}"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 180)
  file(WRITE "${OUT}/${tag}/log.txt" "${out}\n---- stderr ----\n${err}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "FAIL: ${tag}: gridline-app exited ${rc}:\n${err}\n${out}")
  endif()
  set(${tag}_out "${out}" PARENT_SCOPE)
endfunction()

function(verify_tempo_flow lay out)
  string(REGEX MATCHALL "tempo frame [0-9]+: [0-9.]+ undo [0-9]+" tlines "${out}")
  list(LENGTH tlines nt)
  check("K-409 (${lay}): got 4 tempo readings (${nt})" nt EQUAL 4)
  list(GET tlines 0 tl0)
  list(GET tlines 1 tl1)
  list(GET tlines 2 tl2)
  list(GET tlines 3 tl3)
  string(REGEX MATCH "tempo frame [0-9]+: ([0-9.]+) undo ([0-9]+)" _ "${tl0}")
  set(u0 "${CMAKE_MATCH_2}")
  string(REGEX MATCH "tempo frame [0-9]+: ([0-9.]+) undo ([0-9]+)" _ "${tl1}")
  set(v1 "${CMAKE_MATCH_1}")
  set(u1 "${CMAKE_MATCH_2}")
  string(REGEX MATCH "tempo frame [0-9]+: ([0-9.]+) undo ([0-9]+)" _ "${tl2}")
  set(v2 "${CMAKE_MATCH_1}")
  set(u2 "${CMAKE_MATCH_2}")
  string(REGEX MATCH "tempo frame [0-9]+: ([0-9.]+) undo ([0-9]+)" _ "${tl3}")
  set(v3 "${CMAKE_MATCH_1}")
  set(u3 "${CMAKE_MATCH_2}")
  math(EXPR uexp1 "${u0} + 1")
  math(EXPR uexp3 "${u1} + 1")
  check("K-409 (${lay}): double-click commit sets 131.250 in 1 undo step (got ${v1}, undo ${u0}->${u1})"
        v1 STREQUAL "131.250" AND u1 EQUAL uexp1)
  check("K-409 (${lay}): Escape cancels without changing tempo or undo (got ${v2}, undo ${u2})"
        v2 STREQUAL "131.250" AND u2 EQUAL u1)
  check("K-409 (${lay}): right-click Type a value sets 142.750 in 1 undo step (got ${v3}, undo ${u2}->${u3})"
        v3 STREQUAL "142.750" AND u3 EQUAL uexp3)
endfunction()

# Shared K-409 script (frames 6..46): double-click -> 131.25 + Enter, double-click -> 99.5 + Escape,
# right-click -> Type a value... -> 142.75 + Enter.
set(TEMPO_SCRIPT
  "6 tempo\n8 sdlat tempoint\n10 sdldown 0\n11 sdlup 0\n13 sdldown 0\n14 sdlup 0\n17 text 131.25\n19 key enter\n21 tempo\n"
  "23 sdlat tempoint\n25 sdldown 0\n26 sdlup 0\n28 sdldown 0\n29 sdlup 0\n31 text 99.5\n33 key escape\n35 tempo\n"
  "37 sdlat tempoint\n39 sdldown 1\n40 sdlup 1\n42 sdlat tempotype\n44 sdldown 0\n45 sdlup 0\n48 text 142.75\n50 key enter\n52 tempo\n")
string(JOIN "" TEMPO_SCRIPT ${TEMPO_SCRIPT})

# ============================================================================
# 1. Studio: K-409 double-click + Escape + right-click Type a value
# ============================================================================
run_app(studio_tempo studio "${TEMPO_SCRIPT}54 quit discard\n" 60)
verify_tempo_flow(studio "${studio_tempo_out}")

# ============================================================================
# 2. Tracker: K-409 double-click + Escape + right-click Type a value
# ============================================================================
run_app(tracker_tempo tracker "${TEMPO_SCRIPT}54 quit discard\n" 60)
verify_tempo_flow(tracker "${tracker_tempo_out}")
