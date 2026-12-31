# Gridline - K-569: a plugin taller than a low Device chain, even at the smallest scale, is not cut off: its card scrolls
# up and down. In the real app, hidden, with Keys (Chords, shown there by a click in the rack) in a chain
# 210 px high, its card on "Whole plugin" (K-631: the smallest scale is now 75 %, was 35 %, so the card scrolls further):
#   the card says its content is taller than its body and starts at the top;
#   the wheel over a knob turns that knob and the card stays; over free space (inside the card and on its header) the
#     card scrolls and no value changes, also when knobs slide under the pointer meanwhile;
#   scrolled to its end, Keys' keyboard is inside the card and a press there plays the key drawn under the pointer;
#   a knob dragged in the scrolled card is the one that changes, and nothing above the body takes a press;
#   the scrollbar drags it back to the top; a chain with room does not scroll;
#   with "Show channel plugins in the Device chain" off (the default) the card scrolls the same;
#   (K-631) left to itself, so low a chain shows Keys' main knobs: they fit, nothing scrolls, the wheel turns one.
#   cmake -DAPP=<gridline-app> -DDEMO=<test_song.gridline.json> -DOUT=<dir> -P k569_low_chain_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/cfg/gridline" "${OUT}/home")
configure_file("${DEMO}" "${OUT}/song.gridline.json" COPYONLY)
file(WRITE "${OUT}/cfg/gridline/settings.json"
     "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.pluginsInDeviceChain\": true}}\n")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/cfg")
set(ENV{HOME} "${OUT}/home")
set(failures 0)
macro(check msg)
  if(${ARGN})
    message(STATUS "ok - ${msg}")
  else()
    message(SEND_ERROR "FAIL: ${msg}")
    math(EXPR failures "${failures} + 1")
  endif()
endmacro()
function(run tag frames script)
  file(WRITE "${OUT}/${tag}.txt" "${script}")
  execute_process(COMMAND "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --no-update-check --fixed-dt 16 --size 1440x900 --layout studio
                          --frames ${frames} --dev-input "${OUT}/${tag}.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE err TIMEOUT 240)
  file(WRITE "${OUT}/${tag}.log" "${o}\n---- stderr ----\n${err}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "FAIL (${tag}): gridline-app exited with ${rc}:\n${err}")
  endif()
  set(out "${o}" PARENT_SCOPE)
endfunction()
# nth(<var> <n> <regex>): the n-th line of ${out} that matches
macro(nth var n re)
  string(REGEX MATCHALL "${re}" _all "${out}")
  set(${var} "")
  list(LENGTH _all _n)
  if(_n GREATER ${n})
    list(GET _all ${n} ${var})
  endif()
endmacro()
set(DEV "  dev 0 [^\n]*")

# The rack's Chords row, and where Keys' controls are inside its editor (their own coordinates; the card scales them).
set(show "5 toasts clear\n6 parts chain view whole\n10 layout open Device chain\n16 rack\n20 parts chain resize 1200 210\n")
run(geom 24 "${show}")
set(cx 0)
if(out MATCHES "rowgeom 6 [^\n]* name ([0-9]+)[.][0-9] ([0-9]+)[.][0-9] ([0-9]+)[.][0-9] ([0-9]+)[.]")
  math(EXPR cx "${CMAKE_MATCH_1} + 40")
  math(EXPR cy "(${CMAKE_MATCH_2} + ${CMAKE_MATCH_4}) / 2")
endif()
check("the rack's Chords row is found (${cx},${cy})" cx GREATER 0)
set(show "${show}30 move ${cx} ${cy}\n32 down 0\n33 up 0\n")  # (the click counts once the double-click time has passed)
run(place 106 "${show}100 parts chain stats\n102 keybeds\n102 knobs\n102 parts chain atknob 0 2\n")
nth(d 0 "${DEV}")
check("Keys is in the chain (${d})" d MATCHES "type gl.keys slot -1 collapsed 0 visible 1 drawn 1")
set(body 0)
set(content 0)
if(d MATCHES " body ([0-9]+) offY [0-9]+ content ([0-9]+)")
  set(body "${CMAKE_MATCH_1}")
  set(content "${CMAKE_MATCH_2}")
endif()
check("at the smallest scale it is taller than the card's body (${content} > ${body})" d MATCHES "scale 0.750" AND content GREATER body)
check("the card scrolls, and starts at its top" d MATCHES "bodyScroll 0$")
macro(centre var pid)  # a control's centre inside the editor (whole numbers)
  set(${var}_x 0)
  if(out MATCHES "win \"Device chain\" id \"p${pid}\"[^\n]* at (-?[0-9]+)[.][0-9]+ (-?[0-9]+)[.]")
    set(${var}_x "${CMAKE_MATCH_1}")
    set(${var}_y "${CMAKE_MATCH_2}")
  endif()
endmacro()
centre(hard 26.102)     # Hardness: parameter 2, on the first row of knobs
centre(treble 26.103)   # Treble: parameter 3, above Overdrive
centre(over 26.109)     # Overdrive: parameter 9
set(key_x 0)
if(out MATCHES "keybed keys x0 [^\n]* probes[^\n]* 48:([0-9]+):([0-9]+)")  # C3
  set(key_x "${CMAKE_MATCH_1}")
  set(key_y "${CMAKE_MATCH_2}")
endif()
check("Keys' knobs and keyboard are found" hard_x GREATER 0 AND treble_x GREATER 0 AND over_x GREATER 0 AND key_x GREATER 0)
if(NOT hard_x GREATER 0 OR NOT key_x GREATER 0)
  message(FATAL_ERROR "k569_low_chain: ${failures} failed")
endif()
# The scrollbar: the card's right edge, from a knob's place inside the editor and on the screen (tenths of a pixel).
set(bar_x 0)
if(out MATCHES "param 2 at ([0-9]+)[.]([0-9]) ([0-9]+)[.]([0-9]) ")
  math(EXPR bx0 "(${CMAKE_MATCH_1}${CMAKE_MATCH_2} * 100 - 750 * ${hard_x}) / 250")
  math(EXPR by0 "(${CMAKE_MATCH_3}${CMAKE_MATCH_4} * 100 - 750 * ${hard_y}) / 250")
  string(REGEX MATCH " rect [0-9]+ ([0-9]+) " _ "${d}")
  math(EXPR bar_x "${bx0} + ${CMAKE_MATCH_1} - 2 * 8 - 4")
  math(EXPR bar_y "${by0} + ${body} - 14")
  math(EXPR bar_top "${by0} - 40")
endif()
# at(<var> <x> <y> <scrolled>): a place inside the editor, on the screen of the card scrolled that far
macro(at var x y scrolled)
  math(EXPR _sx "${bx0} + (${x} - ${bx0}) * 75 / 100")
  math(EXPR _sy "${by0} + (${y} - ${by0}) * 75 / 100 - ${scrolled}")
  set(${var} "${_sx} ${_sy}")
endmacro()
math(EXPR want "${content} - ${body}")  # how far the card scrolls
at(onHard ${hard_x} ${hard_y} 150)
math(EXPR gap_x "${over_x} + (${over_x} - ${hard_x}) / 4")  # free space: right of Treble, inside its panel's edge
at(free ${gap_x} ${hard_y} 150)
at(onKey ${key_x} ${key_y} ${want})
at(onOver ${over_x} ${over_y} 220)
math(EXPR up_y "${over_y} - 60")
at(overUp ${over_x} ${up_y} 220)
math(EXPR line_y "(${treble_y} + ${over_y}) / 2 + 16")  # free space between Treble and Overdrive
at(between ${over_x} ${line_y} 190)
at(goneHard ${hard_x} ${hard_y} ${want})
math(EXPR up_y "${hard_y} - 40")
at(goneUp ${hard_x} ${up_y} ${want})

# ---- the wheel: over a knob, then over free space (Hardness is parameter 2 of device 0)
run(wheel 230 "${show}96 parts chain bodyscroll 0 150
100 move ${onHard}
104 wheel 1
110 parts chain stats
110 parts chain atknob 0 2
112 knobs
140 move ${free}
142 wheel -1
144 wheel -1
146 wheel -1
148 wheel -1
150 wheel -1
154 parts chain stats
154 parts chain atknob 0 2
156 knobs
")
set(re "chain atknob frame [0-9]+: device 0 param 2 [^\n]*")
nth(k1 0 "${re}")
set(v0 "0.450000")
string(REGEX REPLACE ".* value " "" v1 "${k1}")
check("the wheel over a knob turns it (${v0} -> ${v1})" v1 GREATER v0)
nth(d 0 "${DEV}")
check("and the card stays (${d})" d MATCHES "bodyScroll 150$")
nth(d 1 "${DEV}")
check("the wheel over free space scrolls the card (${d})" d MATCHES "bodyScroll (1[6-9][0-9]|[23][0-9][0-9])$")
nth(k3 1 "${re}")
string(REGEX REPLACE ".* value " "" v3 "${k3}")
check("and the knob keeps its value (${v3})" v3 STREQUAL v1)
nth(u1 0 "knobs frame [0-9]+ undo [0-9]+")
nth(u2 1 "knobs frame [0-9]+ undo [0-9]+")
string(REGEX REPLACE ".* undo " "" u1 "${u1}")
string(REGEX REPLACE ".* undo " "" u2 "${u2}")
check("no value changed on the way (undo ${u1} = ${u2})" u1 STREQUAL u2)

run(slide 130 "${show}96 parts chain bodyscroll 0 190
100 move ${between}
104 wheel -0.2
106 wheel -0.2
108 wheel -0.2
110 wheel -0.2
114 parts chain stats
114 parts chain atknob 0 9
")
nth(d 0 "${DEV}")
nth(k9 0 "chain atknob frame [0-9]+: device 0 param 9 at [0-9.]+ [0-9]+")
string(REGEX REPLACE ".* " "" ky "${k9}")
string(REGEX REPLACE ".* " "" py "${between}")
math(EXPR off "${ky} - ${py}")
check("small steps bring Overdrive under the pointer (${off} px from it) and scroll on (${d})" off LESS 0 AND off GREATER -35 AND d MATCHES "bodyScroll (22[5-9]|230)$")
check("without turning it" out MATCHES "param 9 at [^\n]* value 0.100000")

# ---- the end of the card: the keyboard plays the key under the pointer
run(keys 170 "${show}
96 parts chain bodyscroll 0 9999
100 parts chain stats
100 layout bodies
104 move ${onKey}
106 down 0
110 keybeds
110 instview
112 up 0
116 keybeds
")
nth(d 0 "${DEV}")
set(sy 0)
if(d MATCHES "bodyScroll ([0-9]+)$")
  set(sy "${CMAKE_MATCH_1}")
endif()
check("the end of the card is reached (${sy} = ${want})" sy GREATER 0 AND sy EQUAL want)
nth(b 0 "keybeds frame 110 live [0-9]+\nkeybed keys [^\n]* held -?[0-9]+")
check("a press on C3 plays C3 (${b})" b MATCHES "live 1" AND b MATCHES " held 48$")
nth(b 0 "keybeds frame 116 live [0-9]+\nkeybed keys [^\n]* held -?[0-9]+")
check("and letting go ends it (${b})" b MATCHES "live 0" AND b MATCHES " held -1$")

# ---- a knob in the scrolled card; and the ones scrolled away take nothing
run(drag 170 "${show}96 parts chain bodyscroll 0 220
100 parts chain atknob 0 9
100 parts chain atknob 0 3
102 move ${onOver}
104 down 0
106 move ${overUp}
110 up 0
114 parts chain atknob 0 9
114 parts chain atknob 0 3
130 parts chain bodyscroll 0 9999
134 parts chain atknob 0 2
135 move ${goneHard}
137 down 0
139 move ${goneUp}
142 up 0
146 parts chain atknob 0 2
")
macro(value var n p)
  nth(${var} ${n} "chain atknob frame [0-9]+: device 0 param ${p} at [^\n]*")
  string(REGEX REPLACE ".* value " "" ${var} "${${var}}")
endmacro()
value(o0 0 9)
value(o1 1 9)
value(t0 0 3)
value(t1 1 3)
check("Overdrive, dragged in the scrolled card, moves (${o0} -> ${o1})" o1 GREATER o0)
check("and Treble above it does not (${t0} = ${t1})" t0 STREQUAL t1)
value(h0 0 2)
value(h1 1 2)
check("a knob scrolled out of the card takes no press (${h0} = ${h1})" h0 STREQUAL h1)

# ---- the scrollbar
run(bar 140 "${show}96 parts chain bodyscroll 0 9999\n100 knobs\n102 move ${bar_x} ${bar_y}\n104 down 0\n106 parts chain stats\n108 move ${bar_x} ${bar_top}\n112 parts chain stats\n114 up 0\n120 knobs\n")
nth(d 0 "${DEV}")
check("pressed on, the scrollbar's handle holds the end (${d})" d MATCHES "bodyScroll ${want}$")
nth(d 1 "${DEV}")
check("dragged up, the card is at its top again (${d})" d MATCHES "bodyScroll 0$")
nth(u1 0 "knobs frame [0-9]+ undo [0-9]+")
nth(u2 1 "knobs frame [0-9]+ undo [0-9]+")
string(REGEX REPLACE ".* undo " "" u1 "${u1}")
string(REGEX REPLACE ".* undo " "" u2 "${u2}")
check("and no value changed (undo ${u1} = ${u2})" u1 STREQUAL u2)

# ---- room for it: no scrolling
run(tall 110 "${show}84 parts chain resize 1200 620\n100 parts chain stats\n")
nth(d 0 "${DEV}")
check("a chain with room does not scroll (${d})" d MATCHES "bodyScroll -1$")
# ---- the setting off: the same (Keys put into the chain; a click in the rack would open its window over it)
file(WRITE "${OUT}/cfg/gridline/settings.json" "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true}}\n")
set(show "5 toasts clear\n6 parts chain view whole\n10 layout open Device chain\n16 rack\n20 parts chain resize 1200 210\n30 parts chain inst gl.keys\n")
run(off 130 "${show}100 parts chain stats\n101 parts chain bodyscroll 0 150\n102 move ${free}\n104 wheel -1\n106 wheel -1\n108 wheel -1\n110 wheel -1\n112 wheel -1\n116 parts chain stats\n")
nth(d 0 "${DEV}")
check("off: the card scrolls too, with room for its scrollbar (${d})" d MATCHES "type gl.keys .* rect 0 686 132 body 86 offY 0 content 432 bodyScroll 0$")
nth(d 1 "${DEV}")
check("off: the wheel over free space scrolls it on (${d})" d MATCHES "bodyScroll (1[6-9][0-9]|[23][0-9][0-9])$")
at(onKey ${key_x} ${key_y} 346)  # (no scrollbar under the cards here: 432 - 86)
run(offkeys 130 "${show}96 parts chain bodyscroll 0 9999\n100 parts chain stats\n104 move ${onKey}\n106 down 0\n110 keybeds\n112 up 0\n116 keybeds\n")
nth(d 0 "${DEV}")
check("off: its end is reached (${d})" d MATCHES "bodyScroll 346$")
nth(b 0 "keybeds frame 110 live [0-9]+\nkeybed keys [^\n]* held -?[0-9]+")
check("off: the keyboard at the card's end is in reach: a press on C3 plays C3 (${b})" b MATCHES "live 1" AND b MATCHES " held 48$")
# ---- 210 px high and left to itself: the main knobs
run(knobs 130 "5 toasts clear\n10 layout open Device chain\n20 parts chain resize 1200 210\n30 parts chain inst gl.keys\n60 parts chain stats\n62 parts chain atknob 0 2\n70 parts chain atknob 0 2\n")
nth(d 0 "${DEV}")
check("210 px: the main knobs fit the card, nothing scrolls (${d})" d MATCHES "type gl.keys .* scale 1.000 .* bodyScroll -1$")
nth(k 0 "chain atknob frame [0-9]+: device 0 param 2 at ([0-9]+)[^\n]* centre [0-9]+[^\n]*")
set(kx 0)
if(k MATCHES " centre ([0-9]+)[.][0-9] ([0-9]+)[.]")
  set(kx "${CMAKE_MATCH_1}")
  set(ky "${CMAKE_MATCH_2}")
endif()
check("Hardness is one of them (${k})" kx GREATER 0)
run(knobwheel 130 "5 toasts clear\n10 layout open Device chain\n20 parts chain resize 1200 210\n30 parts chain inst gl.keys\n62 move ${kx} ${ky}\n66 wheel 1\n80 parts chain atknob 0 2\n")
nth(k 0 "chain atknob frame [0-9]+: device 0 param 2 at [^\n]*")
string(REGEX REPLACE ".* value " "" v "${k}")
check("the wheel turns it (0.450000 -> ${v})" v GREATER 0.45)
# ---- the end of the chain is in reach at 210 px, whole plugins and main knobs alike
foreach(view whole knobs)
  run(end_${view} 60 "5 toasts clear\n6 parts chain view ${view}\n10 layout open Device chain\n20 parts chain resize 700 210\n24 parts chain add gl.comp\n28 parts chain add gl.reverb\n40 parts chain scroll 99999\n50 parts chain stats\n52 atitem \"+ Add effect\"\n54 parts chain stats\n")
  string(REGEX MATCH "devchain frame [0-9]+: devices ([0-9]+)" _ "${out}")
  math(EXPR last "${CMAKE_MATCH_1} - 1")
  string(REGEX MATCH "  dev ${last} [^\n]*" d "${out}")
  check("${view}: scrolled to the end, the last card is in view and drawn (${d})" d MATCHES "type gl.reverb .* visible 1 drawn 1")
  check("${view}: and so is Add effect behind it" NOT out MATCHES "\"[+] Add effect\" not shown")
endforeach()

# ---- (K-631) a card goes back to the whole plugin only with 16 px to spare: grown and shrunk 2 px at a time
set(sweep "5 toasts clear\n10 layout open Device chain\n14 parts chain inst gl.keys\n20 parts chain resize 1200 520\n")
set(f 30)
foreach(step RANGE 1 60)
  math(EXPR h "520 + ${step} * 2")
  math(EXPR g "${f} + 3")
  string(APPEND sweep "${f} parts chain resize 1200 ${h}\n${g} parts chain stats\n")
  math(EXPR f "${f} + 4")
endforeach()
foreach(step RANGE 1 60)
  math(EXPR h "640 - ${step} * 2")
  math(EXPR g "${f} + 3")
  string(APPEND sweep "${f} parts chain resize 1200 ${h}\n${g} parts chain stats\n")
  math(EXPR f "${f} + 4")
endforeach()
run(sweep ${f} "${sweep}")
string(REGEX MATCHALL "  dev 0 [^\n]*" cards "${out}")
set(flips "")
set(was "")
set(k 0)
foreach(c IN LISTS cards)
  math(EXPR k "${k} + 1")
  set(now knobs)
  if(c MATCHES " scale 0[.]")
    set(now whole)
  endif()
  if(NOT was STREQUAL "" AND NOT was STREQUAL now)
    if(k LESS_EQUAL 60)
      math(EXPR h "520 + ${k} * 2")
    else()
      math(EXPR h "640 - (${k} - 60) * 2")
    endif()
    list(APPEND flips ${h})
  endif()
  set(was ${now})
endforeach()
list(LENGTH flips n)
set(gap 0)
if(n EQUAL 2)
  list(GET flips 0 up)
  list(GET flips 1 down)
  math(EXPR gap "${up} - ${down}")
endif()
check("one change on the way up, one on the way down, 16 to 18 px apart (at ${flips}: ${gap})" gap GREATER 15 AND gap LESS 20)
if(failures GREATER 0)
  message(FATAL_ERROR "k569_low_chain: ${failures} failed")
endif()
