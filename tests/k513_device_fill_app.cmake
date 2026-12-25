# Gridline - Studio's Device chain: the cards use the panel's room (quiet real-app test).
#   1. Fill (the default): at three panel heights every card is the panel's height (its rect against
#      the panel's room, `inner WxH`), the cards grow as the panel grows, the built-in editors are
#      top-aligned (offY 0) and a tall panel scales them above 100 %.
#   2. "Natural size (100 %)" keeps the earlier look: the tallest device sets the row height, editors
#      at most 100 %, a shorter editor centred in the row.
#   3. The option is saved per layout: a second start shows Natural size again.
#   4. Controls work where they show at a scale above 100 %: a knob of an upscaled card dragged with
#      the pointer on its magnified place changes.
#   cmake -DAPP=<gridline-app> -DDEMO=<song> -DOUT=<dir> -P k513_device_fill_app.cmake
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

set(cfg "${OUT}/cfg")
file(MAKE_DIRECTORY "${cfg}/gridline" "${cfg}/home")
file(WRITE "${cfg}/gridline/settings.json"
     "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true}}\n")
set(ENV{GRIDLINE_CONFIG_HOME} "${cfg}")
set(ENV{HOME} "${cfg}/home")
set(ENV{GRIDLINE_CRASH_TEST_SENTINEL} "${cfg}/sentinel")
configure_file("${DEMO}" "${OUT}/song.gridline.json" COPYONLY)

# A tall instrument and two short effects, at three panel heights, then Natural size.
set(heights 400 600 820)
file(WRITE "${OUT}/run1.txt" "5 toasts clear
10 layout open Device chain
12 parts chain resize 1300 400
14 parts chain inst gl.sweepkick
16 parts chain add gl.squeeze
18 parts chain add gl.banddelay
20 parts chain scroll 0
30 parts chain stats
32 parts chain resize 1300 600
42 parts chain stats
44 parts chain resize 1300 820
50 parts chain collapse 0
54 parts chain stats
54 parts chain atknob 1 0
54 parts chain atknob 1 1
54 parts chain atknob 1 2
54 parts chain atknob 1 3
54 parts chain atknob 1 4
54 parts chain atknob 1 5
54 parts chain atknob 1 6
54 parts chain atknob 1 7
54 parts chain atknob 1 8
54 parts chain atknob 1 9
54 parts chain atknob 1 10
54 parts chain atknob 1 11
54 parts chain atknob 1 12
54 parts chain atknob 1 13
54 parts chain atknob 1 14
54 parts chain atknob 1 15
56 parts chain natural on
64 parts chain stats
66 quit discard
")
execute_process(COMMAND "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --no-update-check --size 1440x900 --fixed-dt 16
                        --dev-input "${OUT}/run1.txt" --frames 90
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 300)
file(WRITE "${OUT}/run1.log" "${out}\n---- stderr ----\n${err}")
check("run 1: gridline-app exited cleanly (${rc})" rc EQUAL 0)

# Each snapshot: the header line and its device lines.
function(snapshots text outvar)
  string(REPLACE ";" "," text "${text}")
  string(REPLACE "\n" ";" lines "${text}")
  set(snaps "")
  set(cur "")
  foreach(ln IN LISTS lines)
    if(ln MATCHES "^devchain frame [0-9]+:")
      if(NOT cur STREQUAL "")
        list(APPEND snaps "${cur}")
      endif()
      set(cur "${ln}")
    elseif(NOT cur STREQUAL "" AND ln MATCHES "^  dev ")
      set(cur "${cur}|${ln}")
    elseif(NOT cur STREQUAL "")
      list(APPEND snaps "${cur}")
      set(cur "")
    endif()
  endforeach()
  if(NOT cur STREQUAL "")
    list(APPEND snaps "${cur}")
  endif()
  set(${outvar} "${snaps}" PARENT_SCOPE)
endfunction()

snapshots("${out}" snaps)
list(LENGTH snaps nsnaps)
check("run 1: 4 Device chain snapshots (${nsnaps})" nsnaps EQUAL 4)
if(NOT nsnaps EQUAL 4)
  message(FATAL_ERROR "${failures} failure(s)\n${out}")
endif()

# Fill at three heights.
set(prevH 0)
set(idx 0)
foreach(ph ${heights})
  list(GET snaps ${idx} s)
  math(EXPR idx "${idx} + 1")
  string(REPLACE "|" ";" parts "${s}")
  list(GET parts 0 head)
  set(innerH -1)
  if(head MATCHES "inner ([0-9]+)x([0-9]+) size ([a-z]+)")
    set(innerH "${CMAKE_MATCH_2}")
    set(mode "${CMAKE_MATCH_3}")
  else()
    set(mode "?")
  endif()
  string(REGEX MATCH "panelH ([0-9]+)" _ "${head}")
  set(panelH "${CMAKE_MATCH_1}")
  check("panel ${ph}: the chain reports its room and fills it (mode ${mode})" mode STREQUAL "fill")
  math(EXPR dRow "${panelH} - ${innerH}")
  check("panel ${ph}: the row is the panel's height (row ${panelH}, room ${innerH})" dRow GREATER -2 AND dRow LESS 2)
  check("panel ${ph}: the row grows with the panel (${prevH} -> ${panelH})" panelH GREATER prevH)
  set(prevH "${panelH}")
  set(ndev 0)
  set(maxScale 0)
  foreach(ln ${parts})
    if(NOT ln MATCHES "^  dev [0-9]+ \"([^\"]*)\" type (gl[.][a-z0-9]+) slot [-0-9]+ collapsed 0 [^|]* scale ([0-9.]+) rect ([0-9]+) ([0-9]+) ([0-9]+) body ([0-9]+) offY ([0-9]+) content ([0-9]+)")
      continue()
    endif()
    set(dn "${CMAKE_MATCH_1}")
    set(sc "${CMAKE_MATCH_3}")
    set(h "${CMAKE_MATCH_6}")
    set(body "${CMAKE_MATCH_7}")
    set(offY "${CMAKE_MATCH_8}")
    set(content "${CMAKE_MATCH_9}")
    math(EXPR ndev "${ndev} + 1")
    math(EXPR dH "${h} - ${innerH}")
    check("panel ${ph}: ${dn}'s card is the panel's height (${h} vs ${innerH})" dH GREATER -2 AND dH LESS 2)
    check("panel ${ph}: ${dn}'s editor is at the top of its card (offY ${offY})" offY EQUAL 0)
    check("panel ${ph}: ${dn}'s editor stays inside its card (${content} <= ${body})" NOT content GREATER body)
    string(REPLACE "." "" scInt "${sc}")
    if(scInt GREATER maxScale)
      set(maxScale "${scInt}")
    endif()
  endforeach()
  if(ph EQUAL 820)
    check("panel ${ph}: two expanded built-in devices next to the collapsed instrument (${ndev})" ndev EQUAL 2)
  else()
    check("panel ${ph}: three built-in devices (${ndev})" ndev EQUAL 3)
  endif()
  if(ph EQUAL 820)
    check("panel ${ph}: a tall panel scales built-ins above 100 % (largest scale ${maxScale} / 1000)" maxScale GREATER 1000)
  endif()
endforeach()

# Natural size at 820: earlier numbers (row = tallest device, at most 100 %, short ones centred).
list(GET snaps 3 s)
string(REPLACE "|" ";" parts "${s}")
list(GET parts 0 head)
check("natural: the chain reports Natural size" head MATCHES "size natural")
string(REGEX MATCH "panelH ([0-9]+)" _ "${head}")
set(natH "${CMAKE_MATCH_1}")
check("natural: the row is shorter than the 820 px fill row (${natH} < ${prevH})" natH LESS prevH)
set(centred 0)
foreach(ln ${parts})
  if(ln MATCHES "^  dev [0-9]+ \"[^\"]*\" type gl[.][a-z0-9]+ [^|]* scale ([0-9.]+) rect [0-9]+ [0-9]+ [0-9]+ body [0-9]+ offY ([0-9]+)")
    string(REPLACE "." "" scInt "${CMAKE_MATCH_1}")
    check("natural: built-ins at most 100 % (${CMAKE_MATCH_1})" NOT scInt GREATER 1000)
    if(CMAKE_MATCH_2 GREATER 0)
      math(EXPR centred "${centred} + 1")
    endif()
  endif()
endforeach()
check("natural: a shorter editor is centred in the row as before (${centred})" centred GREATER 0)

# Run 3: a knob drag on the upscaled card (fresh settings: Fill), pointer on the knob's magnified place.
set(kx "")
# (the first of Pinch's parameters drawn in its card)
if(out MATCHES "chain atknob frame [0-9]+: device 1 param ([0-9]+) at [0-9.]+ [0-9.]+ centre ([0-9]+)[.0-9]* ([0-9]+)[.0-9]* value ([-0-9.]+)")
  set(kp "${CMAKE_MATCH_1}")
  set(kx "${CMAKE_MATCH_2}")
  set(ky "${CMAKE_MATCH_3}")
  set(kv0 "${CMAKE_MATCH_4}")
endif()
check("the upscaled card's control is shown (param ${kp} at ${kx},${ky})" DEFINED kp)
if(DEFINED kp)
  set(cfg3 "${OUT}/cfg3")
  file(MAKE_DIRECTORY "${cfg3}/gridline" "${cfg3}/home")
  file(WRITE "${cfg3}/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true}}\n")
  set(ENV{GRIDLINE_CONFIG_HOME} "${cfg3}")
  set(ENV{HOME} "${cfg3}/home")
  math(EXPR ky1 "${ky} - 30")
  math(EXPR ky2 "${ky} - 60")
  file(WRITE "${OUT}/run3.txt" "5 toasts clear
10 layout open Device chain
12 parts chain resize 1300 400
14 parts chain inst gl.sweepkick
16 parts chain add gl.squeeze
18 parts chain add gl.banddelay
20 parts chain scroll 0
32 parts chain resize 1300 600
44 parts chain resize 1300 820
50 parts chain collapse 0
54 parts chain stats
56 move ${kx} ${ky}
58 down 0
60 move ${kx} ${ky1}
62 move ${kx} ${ky2}
64 up 0
68 parts chain atknob 1 ${kp}
70 quit discard
")
  execute_process(COMMAND "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --no-update-check --size 1440x900 --fixed-dt 16
                          --dev-input "${OUT}/run3.txt" --frames 90
                  RESULT_VARIABLE rc3 OUTPUT_VARIABLE out3 ERROR_VARIABLE err3 TIMEOUT 300)
  file(WRITE "${OUT}/run3.log" "${out3}\n---- stderr ----\n${err3}")
  check("run 3: gridline-app exited cleanly (${rc3})" rc3 EQUAL 0)
  set(kv1 "")
  if(out3 MATCHES "chain atknob frame [0-9]+: device 1 param ${kp} [^\n]* value ([-0-9.]+)")
    set(kv1 "${CMAKE_MATCH_1}")
  endif()
  set(up3 FALSE)
  if(out3 MATCHES "dev 1 [^\n]* scale 1[.][0-9]*[1-9][0-9]* " OR out3 MATCHES "dev 1 [^\n]* scale 2[.]000 ")
    set(up3 TRUE)
  endif()
  check("run 3: the card is upscaled as in run 1" up3)
  set(changed FALSE)
  if(NOT kv1 STREQUAL "" AND NOT kv1 STREQUAL kv0)
    set(changed TRUE)
  endif()
  check("a knob dragged on the upscaled card changes (${kv0} -> ${kv1})" changed)
  set(ENV{GRIDLINE_CONFIG_HOME} "${cfg}")
  set(ENV{HOME} "${cfg}/home")
endif()

# Run 2: the option was saved for Studio.
file(WRITE "${OUT}/run2.txt" "5 toasts clear
10 layout open Device chain
12 parts chain resize 1300 820
20 parts chain stats
22 quit discard
")
execute_process(COMMAND "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --no-update-check --size 1440x900 --fixed-dt 16
                        --dev-input "${OUT}/run2.txt" --frames 40
                RESULT_VARIABLE rc2 OUTPUT_VARIABLE out2 ERROR_VARIABLE err2 TIMEOUT 300)
file(WRITE "${OUT}/run2.log" "${out2}\n---- stderr ----\n${err2}")
check("run 2: gridline-app exited cleanly (${rc2})" rc2 EQUAL 0)
check("run 2: Natural size is remembered for the Studio layout" out2 MATCHES "devchain frame [0-9]+: [^\n]* size natural")
file(READ "${cfg}/gridline/settings.json" saved)
check("the option is saved under Studio's key" saved MATCHES "\"ui[.]devchain[.]natural[.]studio\": *true")

if(failures GREATER 0)
  message(FATAL_ERROR "${failures} failure(s)")
endif()
message(STATUS "ok - the Device chain fills the panel; Natural size keeps the earlier look")
