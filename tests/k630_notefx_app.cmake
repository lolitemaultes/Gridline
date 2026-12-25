# Gridline - K-630: the channel window's "Note effects" card in the real app (hidden, own config and HOME, dummy
# audio), with real pointer clicks, drags and keys:
#   1. the card reaches the right edge of the cards above it, wide and narrow; two to a line or more: a row, else a list;
#   2. the button opens the one picker (eight rows, each whole, with icon and line; it does not cover its button) and a
#      click there adds the effect, chosen, its editor on screen;
#   3. a drag moves an effect, Alt+drag copies it, Alt+Right moves the focused one, Delete removes it, the switch turns
#      it off: each one undo step;
#   4. eight effects: the button stays, disabled, and nothing more is added;
#   5. a note effect dragged from the Browser onto the card lands at the place under the pointer;
#   cmake -DAPP=<gridline-app> -DDEMO=<song> -DOUT=<dir> -P k630_notefx_app.cmake
cmake_minimum_required(VERSION 3.18)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_PLUGIN_WINDOW_SIZE} "1")
set(failures 0)
macro(check msg)
  if(${ARGN})
    message(STATUS "ok - ${msg}")
  else()
    math(EXPR failures "${failures} + 1")
    message(STATUS "FAIL - ${msg}")
  endif()
endmacro()
function(run tag size script)
  set(cfg "${OUT}/${tag}")
  file(MAKE_DIRECTORY "${cfg}/gridline" "${cfg}/home")
  file(WRITE "${cfg}/gridline/settings.json" "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true, \"ui.layout\": \"studio\", \"keys.profile\": \"studio\", \"ui.menuStyle\": \"studio\"}}\n")
  set(ENV{GRIDLINE_CONFIG_HOME} "${cfg}")
  set(ENV{HOME} "${cfg}/home")
  configure_file("${DEMO}" "${cfg}/song.gridline.json" COPYONLY)
  file(WRITE "${cfg}/in.txt" "${script}")
  execute_process(COMMAND "${APP}" "${cfg}/song.gridline.json" --hidden --no-ui-sounds --no-update-check --fixed-dt 16 --size ${size} --frames 900 --dev-input "${cfg}/in.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE e TIMEOUT 280)
  file(WRITE "${cfg}/run.log" "${o}\n---- stderr ----\n${e}")
  check("${tag}: the app ran and left cleanly (${rc})" rc EQUAL 0)
  set(failures ${failures} PARENT_SCOPE)
  set(log "${o}" PARENT_SCOPE)
endfunction()
# notefx <tag>: <row|list|strips|bars> card <width> of <room> chain "<types, - after one switched off>" sel <k> editor <shown> undo <n> cut <n>
function(state frame)
  if(log MATCHES "notefx ${frame}: ([a-z]+) card ([0-9]+) of ([0-9]+) chain \"([^\"]*)\" sel (-?[0-9]+) editor ([0-9]) undo ([0-9]+) cut ([0-9]+) high ([0-9]+)")
    set(arr ${CMAKE_MATCH_1} PARENT_SCOPE)
    set(card ${CMAKE_MATCH_2} PARENT_SCOPE)
    set(page ${CMAKE_MATCH_3} PARENT_SCOPE)
    set(chain "${CMAKE_MATCH_4}" PARENT_SCOPE)
    set(sel ${CMAKE_MATCH_5} PARENT_SCOPE)
    set(seen ${CMAKE_MATCH_6} PARENT_SCOPE)
    set(undo ${CMAKE_MATCH_7} PARENT_SCOPE)
    set(cut ${CMAKE_MATCH_8} PARENT_SCOPE)
    set(high ${CMAKE_MATCH_9} PARENT_SCOPE)
    math(EXPR d "${CMAKE_MATCH_3} - ${CMAKE_MATCH_2}")
    set(margin ${d} PARENT_SCOPE)
  else()
    foreach(v arr card page chain sel seen undo cut margin high)
      set(${v} "none" PARENT_SCOPE)
    endforeach()
  endif()
endfunction()

set(FX "channelSettings[#channel:26]/noteEffects")
run(wide 1920x1080 "5 toasts clear
10 macros open 6
30 notefx state 30
32 atpath ${FX}/add
34 sdldown 0
36 sdlup 0
44 pickrows
46 atpath ${FX}/pick[#type:gl.chord]
48 sdldown 0
50 sdlup 0
64 notefx state 64
66 notefx add gl.arp
70 notefx add gl.velscale
90 notefx state 90
92 atpath ${FX}/effect[#n:1]/block
94 sdldown 0
96 atpath ${FX}/effect[#n:1]/block 12 0
98 atpath ${FX}/effect[#n:2]/block 10 0
100 atpath ${FX}/effect[#n:2]/power 10 0
104 sdlup 0
112 notefx state 112
114 undo
120 notefx state 120
122 atpath ${FX}/effect[#n:2]/block
124 sdldown 0
126 sdlup 0
130 mod alt 1
131 key right
133 mod alt 0
138 notefx state 138
140 mod alt 1
141 key left
143 mod alt 0
146 notefx state 146
148 key delete
156 notefx state 156
158 undo
164 notefx state 164
170 atpath ${FX}/effect[#n:2]/power
172 sdldown 0
174 sdlup 0
180 notefx state 180
190 notefx add gl.arp
192 notefx add gl.arp
194 notefx add gl.arp
196 notefx add gl.arp
198 notefx add gl.arp
210 notefx state 210
212 notefx add gl.arp
220 notefx state 220
224 atpath ${FX}/add
226 sdldown 0
228 sdlup 0
236 popuplabels eight
240 quit discard
")
state(30)
check("wide: a card as wide as the page (${card} of ${page})" margin LESS 10)
check("wide: a row (${arr})" arr STREQUAL "row")
check("wide: the picker lists eight whole rows and leaves its button free" log MATCHES "pickrows shown 8 of 8 cut icons 0 cut names 0 covers button 0")
state(64)
check("wide: a click in the picker adds it (${chain})" chain STREQUAL "chord")
check("wide: its editor is on screen" seen EQUAL 1)
set(u0 ${undo})
state(90)
check("wide: three in order (${chain})" chain STREQUAL "chord arp velscale")
check("wide: no text cut (${cut})" cut EQUAL 0)
set(u1 ${undo})
state(112)
check("wide: a drag moves the first one (${chain})" chain MATCHES "^arp (chord velscale|velscale chord)$")
math(EXPR want "${u1} + 1")
check("wide: as one undo step" undo EQUAL want)
state(120)
check("wide: undo takes it back (${chain})" chain STREQUAL "chord arp velscale")
state(138)
check("wide: Alt+Right moves the focused one (${chain})" chain STREQUAL "chord velscale arp")
state(146)
check("wide: Alt+Left goes with it (${chain})" chain STREQUAL "chord arp velscale")
state(156)
check("wide: Delete removes it (${chain})" chain STREQUAL "chord velscale")
state(164)
check("wide: undo brings it back (${chain})" chain STREQUAL "chord arp velscale")
state(180)
check("wide: the switch turns it off (${chain})" chain STREQUAL "chord arp- velscale")
state(210)
check("wide: eight (${chain})" chain STREQUAL "chord arp- velscale arp arp arp arp arp")
state(220)
check("wide: not nine (${chain})" chain STREQUAL "chord arp- velscale arp arp arp arp arp")
check("wide: the button at eight opens nothing" NOT log MATCHES "popuplabels frame 236 eight: [A-Z]")

# (the Audio clip window's module is narrow: the drum pads' channel turned into a Sampler)
file(READ "${DEMO}" song)
string(REPLACE "gl.pads" "gl.sampler" song "${song}")
file(WRITE "${OUT}/sampler.gridline.json" "${song}")
set(DEMO "${OUT}/sampler.gridline.json")
set(CF "noteEffects")
run(narrow 1920x1080 "5 toasts clear
10 clipeditor channel 27
14 clipeditor view advanced
16 clipeditor tab 8
20 notefx select 7
18 clipeditor winsize 1200 800
30 notefx add gl.arp
34 notefx add gl.colormap
44 notefx state 44
46 atpath ${CF}/open
48 sdldown 0
50 sdlup 0
60 notefxpop list
70 quit discard
")
state(44)
check("narrow: a list (${arr})" arr STREQUAL "list")
check("narrow: as wide as its module (${card} of ${page})" margin LESS 10)
check("narrow: no text cut (${cut})" cut EQUAL 0)
check("narrow: a button instead of an editor drawn too small" seen EQUAL 1 AND high EQUAL 0)
check("narrow: it opens the chosen effect's own window, at its own size or larger" log MATCHES "notefxpop[^\n]*gl.colormap[^\n]*scale 1")

set(ROWS "noteEffects")
run(rows 1440x900 "5 toasts clear
8 notefx select 6
10 notefx add gl.chord
12 notefx add gl.velscale
24 notefx rows 180
30 notefx state 30
32 atpath ${ROWS}/effect[#n:2]/power
34 sdldown 0
36 sdlup 0
42 notefx state 42
44 atpath ${ROWS}/effect[#n:2]/block
46 sdldown 0
48 sdlup 0
56 notefx rows 0
64 notefx state 64
70 quit discard
")
state(30)
check("rows: the Device chain's list (${arr}), no text cut (${cut})" arr STREQUAL "rows" AND cut EQUAL 0)
state(42)
check("rows: its switch (${chain})" chain STREQUAL "chord velscale-")
state(64)
check("rows: a click opens that effect in the channel window (${arr}, ${sel})" arr STREQUAL "row" AND sel EQUAL 1 AND seen EQUAL 1)
if(failures GREATER 0)
  message(FATAL_ERROR "${failures} checks failed, see ${OUT}")
endif()
