# Gridline - Studio's Device chain: an installed plugin's own interface that is taller than the panel
# still embeds (quiet real-app test with the in-tree CLAP test plugin: a fixed 360 x 700 interface,
# GRIDLINE_TEST_GUI_SIZE, that draws nothing, GRIDLINE_TEST_PLAIN_GUI; real child windows on X11).
#   1. In a panel shorter than 700 px the interface embeds at its own size (mode native, embed
#      360x700), top-aligned, shown only inside its card body (the visible part is the body's
#      height), and the card body scrolls (content 700, a slim scrollbar).
#   2. Scrolling the card body moves the interface up inside the body; the visible part stays put.
#   3. A panel taller than the interface: no scrolling, the whole interface shows.
#   4. The wheel over the card's header scrolls it; over another card (whose editor is scaled, so its
#      pointer is in other coordinates) it stays (K-569).
#   cmake -DAPP=<gridline-app> -DDEMO=<song> -DCLAP=<bundle> -DOUT=<dir> -P k514_tall_embed_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/cfg/gridline" "${OUT}/cfg/home")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_QUIET_WINDOWS} "1")
set(ENV{GRIDLINE_TEST_GAIN_GUI} "1")
set(ENV{GRIDLINE_TEST_PLAIN_GUI} "1")
set(ENV{GRIDLINE_TEST_GUI_SIZE} "360x700")
set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/cfg")
set(ENV{HOME} "${OUT}/cfg/home")
set(ENV{GRIDLINE_CRASH_TEST_SENTINEL} "${OUT}/cfg/sentinel")

if(WIN32)
  message(STATUS "SKIP: the test interface takes a child window on Linux (X11) and macOS")
  return()
endif()

file(WRITE "${OUT}/cfg/gridline/settings.json"
     "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true}}\n")
configure_file("${DEMO}" "${OUT}/song.gridline.json" COPYONLY)
set(GAIN "clap:org.gridline.test.gain")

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

file(WRITE "${OUT}/script.txt" "5 toasts clear
8 plugwin scan clap ${CLAP}
10 layout open Device chain
14 parts chain resize 1300 560
18 parts chain add ${GAIN}
20 parts chain add gl.squeeze
21 parts chain collapse 0
22 parts chain scroll 0
44 parts chain stats
44 plugwin info
46 parts chain bodyscroll 1 120
58 parts chain stats
58 plugwin info
60 parts chain resize 1300 960
76 parts chain stats
76 plugwin info
80 quit discard
")
execute_process(COMMAND "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --no-update-check --size 1440x1000 --fixed-dt 16
                        --dev-input "${OUT}/script.txt" --frames 110
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 300)
file(WRITE "${OUT}/run.log" "${out}\n---- stderr ----\n${err}")
check("gridline-app exited cleanly (${rc})" rc EQUAL 0)
if(out MATCHES "mode compact reason wayland")
  message(STATUS "SKIP: this display cannot hold a plugin's interface inside Gridline")
  return()
endif()

# The gain is device 1 (after the channel's instrument). Snapshots in order (printed frame numbers
# include the splash's frames): 0 = panel 560, 1 = scrolled, 2 = panel 960.
string(REGEX MATCHALL "devchain frame [0-9]+:[^\n]*\n(  dev [^\n]*\n)*" dblocks "${out}")
string(REGEX MATCHALL "plugwin frame [0-9]+: [0-9]+ windows\n(  plugwin [^\n]*\n)*" wblocks "${out}")
list(LENGTH dblocks nd)
list(LENGTH wblocks nw)
check("3 Device chain and 3 plugin window snapshots (${nd}, ${nw})" nd EQUAL 3 AND nw EQUAL 3)
if(NOT nd EQUAL 3 OR NOT nw EQUAL 3)
  message(FATAL_ERROR "${failures} failure(s)\n${out}")
endif()
macro(devline i var)
  list(GET dblocks ${i} _blk)
  string(REGEX MATCH "  dev 1 [^\n]*" ${var} "${_blk}")
endmacro()
macro(winline i var)
  list(GET wblocks ${i} _blk)
  string(REGEX MATCH "  plugwin [^\n]* inside 1 [^\n]*" ${var} "${_blk}")
endmacro()

# 1. Panel 560: the 700 px interface embeds at its size, top-aligned, its body scrolls.
devline(0 d44)
check("panel 560: the tall interface embeds (mode native, not a compact card): ${d44}"
      d44 MATCHES "type ${GAIN} [^\n]* mode native reason none attached 1 embed 360x700")
set(body44 0)
if(d44 MATCHES "body ([0-9]+) offY ([0-9]+) content ([0-9]+) bodyScroll ([0-9-]+)")
  set(body44 "${CMAKE_MATCH_1}")
  check("panel 560: the card body is shorter than the interface (${CMAKE_MATCH_1} < 700)" CMAKE_MATCH_1 LESS 700)
  check("panel 560: the interface sits at the top (offY ${CMAKE_MATCH_2})" CMAKE_MATCH_2 EQUAL 0)
  check("panel 560: the body's content is the interface's 700 px" CMAKE_MATCH_3 EQUAL 700)
  check("panel 560: the body scrolls, at the top (${CMAKE_MATCH_4})" CMAKE_MATCH_4 EQUAL 0)
else()
  fail("panel 560: no body / scroll fields for the gain: ${d44}")
endif()
winline(0 w44)
set(y44 0)
if(w44 MATCHES "at ([0-9-]+),([0-9-]+) size ([0-9]+)x([0-9]+) visible ([0-9-]+),([0-9-]+) ([0-9]+)x([0-9]+) [^\n]* chain 1")
  set(y44 "${CMAKE_MATCH_2}")
  set(vy44 "${CMAKE_MATCH_6}")
  check("panel 560: the child window is the interface's 360x700" CMAKE_MATCH_3 EQUAL 360 AND CMAKE_MATCH_4 EQUAL 700)
  math(EXPR dv "${CMAKE_MATCH_8} - ${body44}")
  check("panel 560: only the card body's height shows (${CMAKE_MATCH_8} vs body ${body44})" dv GREATER -3 AND dv LESS 3)
  check("panel 560: the interface's top is the body's top (at ${y44}, visible ${vy44})" y44 EQUAL vy44)
else()
  fail("panel 560: the interface is not inside the Device chain: ${w44}")
endif()

# 2. Scrolled by 120: the interface moves up by 120 inside the same visible part.
devline(1 d58)
check("scrolled: the body reports 120 (${d58})" d58 MATCHES "bodyScroll 120$")
winline(1 w58)
if(w58 MATCHES "at ([0-9-]+),([0-9-]+) size [0-9]+x[0-9]+ visible ([0-9-]+),([0-9-]+) ([0-9]+)x([0-9]+)")
  math(EXPR moved "${y44} - ${CMAKE_MATCH_2}")
  check("scrolled: the interface moved up by 120 (${moved})" moved EQUAL 120)
  check("scrolled: the visible part stays at the body's top (${CMAKE_MATCH_4} = ${vy44})" CMAKE_MATCH_4 EQUAL vy44)
else()
  fail("scrolled: the interface is not inside the Device chain: ${w58}")
endif()

# 3. Panel 880: the interface fits; nothing scrolls, all of it shows.
devline(2 d76)
check("panel 960: still embedded (${d76})" d76 MATCHES "mode native reason none attached 1 embed 360x700")
check("panel 960: the body does not scroll" d76 MATCHES "bodyScroll -1$")
winline(2 w76)
check("panel 960: the whole interface shows (${w76})" w76 MATCHES "size 360x700 visible [0-9-]+,[0-9-]+ 360x700 ")

# 4. The wheel over Kick, the scaled card on the left, then over the interface card's own header.
set(wheel "5 toasts clear\n8 plugwin scan clap ${CLAP}\n10 layout open Device chain\n14 parts chain resize 1300 560\n18 parts chain add ${GAIN}\n44 parts chain stats\n44 plugwin info\n")
file(WRITE "${OUT}/wheel0.txt" "${wheel}")
function(wheelrun tag frames)
  execute_process(COMMAND "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --no-update-check --size 1440x1000 --fixed-dt 16
                          --dev-input "${OUT}/${tag}.txt" --frames ${frames}
                  RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE err TIMEOUT 300)
  file(WRITE "${OUT}/${tag}.log" "${o}\n---- stderr ----\n${err}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "FAIL (${tag}): gridline-app exited with ${rc}:\n${err}")
  endif()
  set(out "${o}" PARENT_SCOPE)
endfunction()
wheelrun(wheel0 50)
set(kickW 0)
if(out MATCHES "  dev 0 [^\n]* scale 0[.][0-9]+ rect 0 ([0-9]+) [^\n]*\n  dev 1 [^\n]* rect ([0-9]+) ")
  set(kickW "${CMAKE_MATCH_1}")
  set(gainX "${CMAKE_MATCH_2}")
endif()
set(ix 0)
if(out MATCHES "  plugwin [^\n]* inside 1 [^\n]* at ([0-9]+),([0-9]+) size 360x700")
  set(ix "${CMAKE_MATCH_1}")
  set(iy "${CMAKE_MATCH_2}")
endif()
check("wheel: Kick's editor is scaled and left of the interface (${kickW}, ${ix},${iy})" kickW GREATER 0 AND ix GREATER kickW)
math(EXPR left "${ix} - ${gainX}")  # (the first card's left edge, a few px off)
math(EXPR kx "${left} + ${kickW} - 50")
math(EXPR ky "${iy} + 200")
math(EXPR hx "${ix} + 160")
math(EXPR hy "${iy} - 17")
file(WRITE "${OUT}/wheel1.txt" "${wheel}50 move ${kx} ${ky}\n53 wheel -1\n56 parts chain stats\n60 move ${hx} ${hy}\n63 wheel -1\n66 parts chain stats\n")
wheelrun(wheel1 72)
string(REGEX MATCHALL "  dev 1 [^\n]*" devs "${out}")
list(LENGTH devs n)
check("wheel: 3 snapshots (${n})" n EQUAL 3)
if(n EQUAL 3)
  list(GET devs 1 over)
  list(GET devs 2 head)
  check("wheel over Kick (${kx},${ky}): the interface's card stays (${over})" over MATCHES "bodyScroll 0$")
  check("wheel over its own header (${hx},${hy}): it scrolls (${head})" head MATCHES "bodyScroll 48$")
endif()

if(failures GREATER 0)
  message(FATAL_ERROR "${failures} failure(s)")
endif()
message(STATUS "ok - a tall fixed-size interface embeds and its card scrolls")
