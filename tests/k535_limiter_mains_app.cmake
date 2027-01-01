# Gridline - K-535: the Limiter's main knobs (Braid's open card, Row view's device row, the Tracker's
# device band) turn the Release the limiter uses. A new Limiter has "Release range: From 0 ms" and reads
# the wide Release; a limiter from an older song (range "From 1 ms") reads the legacy one. Before, the
# main knobs always showed the legacy Release, which a new Limiter ignores. One quiet hidden app run:
# the demo song's selected track gets an older song's limiter (slot 3) and a new one added on the board.
#   cmake -DAPP=<gridline-app> -DDEMO=<song> -DOUT=<dir> -P k535_limiter_mains_app.cmake
cmake_minimum_required(VERSION 3.19)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_QUIET_WINDOWS} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")

set(failures 0)
macro(fail msg)
  message(SEND_ERROR "FAIL: ${msg}")
  math(EXPR failures "${failures} + 1")
endmacro()
macro(check msg)
  if(NOT (${ARGN}))
    fail("${msg}")
  else()
    message(STATUS "ok - ${msg}")
  endif()
endmacro()

set(cfg "${OUT}/cfg")
file(MAKE_DIRECTORY "${cfg}/gridline" "${cfg}/home")
file(WRITE "${cfg}/gridline/settings.json"
     "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true}}\n")
set(ENV{GRIDLINE_CONFIG_HOME} "${cfg}")
set(ENV{HOME} "${cfg}/home")

# The older song's limiter (the master's: three saved values, no release range) copied to the selected
# channel's track (Kick: the demo song's mixer entry 1, track id 3), slot 3.
file(READ "${DEMO}" song)
string(JSON kick GET "${song}" mixer 1 name)
check("the demo song's mixer entry 1 is Kick (${kick})" kick STREQUAL "Kick")
string(JSON old GET "${song}" mixer 0 slots 1)
string(JSON song SET "${song}" mixer 1 slots 2 "${old}")
file(WRITE "${OUT}/song.gridline.json" "${song}")

file(WRITE "${cfg}/input.txt" "5 toasts clear
10 parts braid on
12 layout open Device chain
18 parts braid add gl.limiter
22 parts braid state
24 parts braid mains s0
24 parts braid mains s1
24 parts braid mains s2
24 parts braid mains s3
28 quit discard
")
execute_process(COMMAND "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --size 1440x900 --fixed-dt 16
                        --dev-input "${cfg}/input.txt" --frames 40
                RESULT_VARIABLE rc OUTPUT_VARIABLE log ERROR_VARIABLE err TIMEOUT 300)
file(WRITE "${OUT}/run.log" "${log}\n---- stderr ----\n${err}")
check("gridline-app exited cleanly (${rc})" rc EQUAL 0)
check("the board's state names track 3" log MATCHES "braid: state [^\n]* track=3 ")

# Which card is which: the two Limiters on the board; the older song's is slot 3 (s2), the added one
# the card the add picked (the state's sel=).
string(REGEX MATCHALL "braid: dev s[0-9]+ Limiter" devs "${log}")
list(LENGTH devs nDevs)
check("two Limiters on the board (${nDevs})" nDevs EQUAL 2)
string(REGEX MATCH "braid: state [^\n]* sel=(s[0-9]+) " _ "${log}")
set(added "${CMAKE_MATCH_1}")
check("the added Limiter is picked (${added}), not the older song's" added MATCHES "^s[0-9]+$" AND NOT added STREQUAL "s2")
string(REGEX MATCH "braid: mains s2 [^\n]*" oldLine "${log}")
set(newLine "")
if(NOT added STREQUAL "")
  string(REGEX MATCH "braid: mains ${added} [^\n]*" newLine "${log}")
endif()
message(STATUS "new: ${newLine}")
message(STATUS "old: ${oldLine}")
check("the new Limiter's main knobs are listed" newLine MATCHES "\"Gain\"")
check("the new Limiter's main knobs turn the Release it uses (the wide one)" newLine MATCHES "\"Release\"")
check("the new Limiter's main knobs leave the legacy Release out" NOT newLine MATCHES "Release [(]legacy[)]")
check("the older song's Limiter keeps its legacy Release knob" oldLine MATCHES "\"Release [(]legacy[)]\"")
check("the older song's Limiter has no wide Release knob" NOT oldLine MATCHES "\"Release\"")

if(failures GREATER 0)
  message(FATAL_ERROR "${failures} check(s) failed; log in ${OUT}/run.log")
endif()
