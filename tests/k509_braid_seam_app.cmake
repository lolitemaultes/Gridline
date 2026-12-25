# Gridline - K-509 (#99): Braid, a card dragged across the dashed seam (quiet real-app test).
#   1. "Add a device after" the channel's instrument puts the effect on the channel side; dragging its
#      card with the pointer onto the mixer track's first card MOVES the device into the mixer track:
#      the board shows it there and the engine runs it there (its key is a mixer slot), one undo step.
#   2. The instrument dragged across is refused: nothing changes, its card stays on the channel side.
#   3. Undo puts the effect back on the channel side; every card is drawn on its own side of the seam.
#   4. (K-631) A card dropped on the instrument goes back: no edit, no two cards on one place.
#   5. (K-631) An effect dropped on another effect of the mixer track takes its place in the sound: the board says so
#      while it is held, the slots change order, one undo step, and undo brings the order back.
#   cmake -DAPP=<gridline-app> -DDEMO=<song> -DOUT=<dir> -P k509_braid_seam_app.cmake
cmake_minimum_required(VERSION 3.16)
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

# The output after a mark (up to the next mark).
function(after mark var)
  string(REGEX MATCH "braid: mark ${mark}\n(.*)" _ "${out}")
  set(rest "${CMAKE_MATCH_1}")
  string(REGEX REPLACE "braid: mark .*" "" rest "${rest}")
  set(${var} "${rest}" PARENT_SCOPE)
endfunction()
# Every card on its own side: "zone <key> channel col=c" has c < seam, "track" has c >= seam.
function(truthful text var)
  string(REGEX MATCH "braid: seam col=([0-9]+)" _ "${text}")
  set(seam "${CMAKE_MATCH_1}")
  set(ok TRUE)
  if(seam STREQUAL "")
    set(ok FALSE)
  endif()
  string(REGEX MATCHALL "braid: zone [^ ]+ (channel|track) col=[0-9]+" zones "${text}")
  foreach(z ${zones})
    string(REGEX MATCH "braid: zone ([^ ]+) (channel|track) col=([0-9]+)" _ "${z}")
    set(key "${CMAKE_MATCH_1}")
    set(side "${CMAKE_MATCH_2}")
    set(col "${CMAKE_MATCH_3}")
    if(key STREQUAL "notes" OR key STREQUAL "out")
      continue()
    endif()
    if(side STREQUAL "channel" AND NOT col LESS seam)
      set(ok FALSE)
    elseif(side STREQUAL "track" AND col LESS seam)
      set(ok FALSE)
    endif()
  endforeach()
  set(${var} ${ok} PARENT_SCOPE)
endfunction()

set(cfg "${OUT}/cfg")
file(MAKE_DIRECTORY "${cfg}/gridline" "${cfg}/home")
file(WRITE "${cfg}/gridline/settings.json"
     "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true}}\n")
set(ENV{GRIDLINE_CONFIG_HOME} "${cfg}")
set(ENV{HOME} "${cfg}/home")
configure_file("${DEMO}" "${OUT}/song.gridline.json" COPYONLY)

file(WRITE "${OUT}/run.txt" "5 toasts clear
10 layout open Device chain
12 parts chain resize 1300 480
16 atitem \"Braid\"
17 down 0
18 up 0
22 parts braid add gl.chorus ch
26 parts braid add gl.comp
30 parts braid zoom 0.8
34 parts braid mark a
34 parts braid state
34 parts braid seam
38 atitem \"Chorus\"
39 down 0
41 atitem \"Chorus\" 40 0
43 atitem \"Compressor\"
45 atitem \"Compressor\" 2 0
47 up 0
52 parts braid mark b
52 parts braid state
52 parts braid seam
56 atitem \"Kick\"
57 down 0
59 atitem \"Kick\" 40 0
61 atitem \"Out\"
63 up 0
68 parts braid mark c
68 parts braid state
68 parts braid seam
70 undo
74 parts braid mark d
74 parts braid state
74 parts braid seam
78 atitem \"Chorus\"
79 down 0
81 atitem \"Chorus\" -40 0
83 atitem \"Kick\"
85 up 0
90 parts braid mark e
90 parts braid state
90 parts braid seam
92 parts braid add gl.reverb
96 parts braid zoom 0.8
98 parts braid mark f
98 parts braid state
100 atitem \"Reverb\"
101 down 0
103 atitem \"Reverb\" -40 0
105 atitem \"Compressor\"
107 parts braid mark g
107 parts braid state
108 up 0
112 parts braid mark h
112 parts braid state
112 parts braid seam
114 undo
118 parts braid mark i
118 parts braid state
")
execute_process(COMMAND "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --no-update-check --size 1440x900 --fixed-dt 16
                        --dev-input "${OUT}/run.txt" --frames 124
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 300)
file(WRITE "${OUT}/run.log" "${out}\n---- stderr ----\n${err}")
check("gridline-app exited cleanly (${rc})" rc EQUAL 0)

after(a A)
check("start: the chorus is on the channel side" A MATCHES "braid: zone ch/[0-9]+ channel col=[0-9]+\n[^\n]*\n?" AND A MATCHES "braid: dev ch/[0-9]+ Chorus ")
truthful("${A}" okA)
check("start: every card on its own side of the seam" okA)

after(b B)
check("dropped on the track's first card: the chorus is a mixer slot now" B MATCHES "braid: dev s[0-9]+ Chorus ")
check("its card is in the mixer track zone" B MATCHES "braid: zone s[0-9]+ track")
check("the channel holds only its instrument again" NOT B MATCHES "braid: zone ch/")
check("the move is one named undo step" B MATCHES "last=\"Move device to the mixer track\"")
truthful("${B}" okB)
check("after the move: every card on its own side of the seam" okB)
string(REGEX MATCH "hist=([0-9]+)" _ "${B}")
set(histB "${CMAKE_MATCH_1}")

after(c C)
string(REGEX MATCH "hist=([0-9]+)" _ "${C}")
check("the instrument dragged across is refused: no edit" CMAKE_MATCH_1 STREQUAL histB)
check("the instrument stays on the channel side" C MATCHES "braid: zone ch channel")
truthful("${C}" okC)
check("after the refused drop: every card on its own side" okC)

after(d D)
check("undo: the chorus is back on the channel side" D MATCHES "braid: dev ch/[0-9]+ Chorus ")
truthful("${D}" okD)
check("after undo: every card on its own side" okD)

# K-631: a card dropped on another card's place goes back (they used to lie on top of each other).
after(e E)
string(REGEX MATCH "hist=([0-9]+)" _ "${D}")
set(histD "${CMAKE_MATCH_1}")
string(REGEX MATCH "hist=([0-9]+)" _ "${E}")
check("dropped on another card: refused, no edit" CMAKE_MATCH_1 STREQUAL histD)
string(REGEX MATCHALL "col=[0-9]+ row=[0-9]+" places "${E}")
set(unique ${places})
list(REMOVE_DUPLICATES unique)
list(LENGTH places n1)
list(LENGTH unique n2)
check("after it: no card lies on another (${n1} cards, ${n2} places)" n1 GREATER 3 AND n1 EQUAL n2)

# K-631: an effect dropped on another one of the track goes before or after it in the sound.
function(slotOf text name var)
  string(REGEX MATCH "braid: dev s([0-9]+) ${name} " _ "${text}")
  set(${var} "${CMAKE_MATCH_1}" PARENT_SCOPE)
endfunction()
after(f F)
after(g G)
after(h H)
after(i I)
slotOf("${F}" Compressor fc)
slotOf("${F}" Reverb fr)
slotOf("${H}" Compressor hc)
slotOf("${H}" Reverb hr)
slotOf("${I}" Compressor ic)
slotOf("${I}" Reverb ir)
check("before: the compressor (${fc}), then the reverb (${fr})" "x${fc}" STREQUAL "x0" AND "x${fr}" STREQUAL "x1")
string(REGEX MATCH "braid: drag [^\n]*" say "${G}")
check("held over the compressor it says what the drop does (${say})" say STREQUAL "braid: drag can=1 \"Reverb goes first\"")
check("dropped: the reverb (${hr}), then the compressor (${hc})" "x${hr}" STREQUAL "x0" AND "x${hc}" STREQUAL "x1")
string(REGEX MATCH "hist=([0-9]+)" _ "${F}")
math(EXPR want "${CMAKE_MATCH_1} + 1")
string(REGEX MATCH "hist=([0-9]+)" _ "${H}")
check("in one undo step (${CMAKE_MATCH_1} = ${want})" CMAKE_MATCH_1 EQUAL want)
string(REGEX MATCHALL "col=[0-9]+ row=[0-9]+" places "${H}")
set(unique ${places})
list(REMOVE_DUPLICATES unique)
list(LENGTH places n1)
list(LENGTH unique n2)
check("no card lies on another (${n1} cards, ${n2} places)" n1 GREATER 3 AND n1 EQUAL n2)
check("undo brings the order back (${ic}, ${ir})" "x${ic}" STREQUAL "x0" AND "x${ir}" STREQUAL "x1")

if(failures GREATER 0)
  message(FATAL_ERROR "${failures} failure(s)")
endif()
message(STATUS "ok - a Braid card dropped across the seam moves its device there")
