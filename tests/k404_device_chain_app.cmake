# Gridline - K-404: quiet app test for Studio inline Device chain & Junction device.
# Verifies:
#   1. Studio Device chain renders the selected channel's instrument + mixer track effects inline
#      with zero floating windows required.
#   2. Adding built-in effects + Junction FX (gl.patcherfx) inline updates the chain immediately
#      and never pops open a floating effect editor window.
#   3. Collapsing a device turns it into a slim 30 px strip with ZERO editor draw calls
#      (skippedCollapsed increments, drawn=0).
#   4. Scrolling devices off-screen skips their editor draw calls (skippedOffscreen > 0).
#   5. Resizing the panel dynamically re-fits device height and vector scale.
#   6. Reordering and removing effects update the chain cleanly.
#   7. Built-in instruments use the same Plugin / Misc page switch inline (624 px Misc card).
#   cmake -DAPP=<gridline-app> -DDEMO=<song> -DOUT=<dir> -P k404_device_chain_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_QUIET_WINDOWS} "1")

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
configure_file("${DEMO}" "${OUT}/song.gridline.json" COPYONLY)

set(script "5 toasts clear
10 layout open Device chain
16 parts chain add gl.eq
18 parts chain add gl.comp
20 parts chain add gl.patcherfx
22 parts chain add gl.reverb
24 parts chain add gl.delay
32 parts chain stats
32 layout bodies
36 parts chain collapse 1
42 parts chain stats
46 parts chain expand 1
50 parts chain scroll 2200
56 parts chain stats
60 parts chain scroll 0
64 parts chain resize 1200 440
70 parts chain stats
74 parts chain move 0 2
78 parts chain stats
82 parts chain remove 2
88 parts chain stats
")
file(WRITE "${cfg}/input.txt" "${script}")

execute_process(COMMAND "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --size 1440x900 --fixed-dt 16
                        --dev-input "${cfg}/input.txt" --frames 94 --screenshot "${OUT}/studio_chain.ppm"
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 300)
file(WRITE "${OUT}/run1.log" "${out}\n---- stderr ----\n${err}")
check("gridline-app exited cleanly (${rc})" rc EQUAL 0)

# Collect each `devchain frame N: ...` snapshot in order (0..5)
string(REGEX MATCHALL "devchain frame [0-9]+: [^\n]+" snapshots "${out}")
list(LENGTH snapshots snapCount)
check("collected all 6 devchain snapshots (${snapCount})" snapCount EQUAL 6)

if(snapCount EQUAL 6)
  list(GET snapshots 0 s0)
  list(GET snapshots 1 s1)
  list(GET snapshots 2 s2)
  list(GET snapshots 3 s3)
  list(GET snapshots 4 s4)
  list(GET snapshots 5 s5)

  string(REGEX MATCH "devices ([0-9]+) drawn ([0-9]+) hosted ([0-9]+) collapsed ([0-9]+) offscreen ([0-9]+) panelH ([0-9]+)" _ "${s0}")
  set(d0 "${CMAKE_MATCH_1}")
  set(dr0 "${CMAKE_MATCH_2}")
  set(off0 "${CMAKE_MATCH_5}")
  set(h0 "${CMAKE_MATCH_6}")
  check("chain shows instrument + 5 added effects incl. Junction FX (devices=${d0})" d0 GREATER_EQUAL 6)
  check("visible expanded built-in devices draw inline (drawn=${dr0})" dr0 GREATER_EQUAL 1)
  check("off-screen devices are culled (offscreen=${off0})" off0 GREATER_EQUAL 1)
  check("Junction FX (gl.patcherfx) is present in the inline Device chain" out MATCHES "gl\\.patcherfx")

  if(out MATCHES "frame 32 bodies \\[([^]\n]*)\\]")
    set(b32 "${CMAKE_MATCH_1}")
    check("adding effects inline never opens a floating effect editor (${b32})" NOT b32 MATCHES "effect editor")
  else()
    fail("no bodies line at frame 32")
  endif()

  check("collapsing device 1 skips its editor draw (${s1})" s1 MATCHES "collapsed 1")
  check("collapsed device 1 is a 30 px strip with drawn=0"
        out MATCHES "dev 1 \"[^\"]+\" type [^ ]+ slot [0-9-]+ collapsed 1 visible [01] drawn 0 scale [0-9.]+ rect [0-9]+ 30 ")

  string(REGEX MATCH "offscreen ([0-9]+)" _ "${s2}")
  set(off2 "${CMAKE_MATCH_1}")
  check("scrolling right culls left off-screen devices (offscreen=${off2})" off2 GREATER_EQUAL 2)

  string(REGEX MATCH "panelH ([0-9]+)" _ "${s3}")
  set(h3 "${CMAKE_MATCH_1}")
  check("resizing Device chain panel taller dynamically re-fits card height (${h0} -> ${h3})" h3 GREATER h0)

  string(REGEX MATCH "devices ([0-9]+)" _ "${s4}")
  set(d4 "${CMAKE_MATCH_1}")
  string(REGEX MATCH "devices ([0-9]+)" _ "${s5}")
  set(d5 "${CMAKE_MATCH_1}")
  math(EXPR expectD5 "${d4} - 1")
  check("removing effect slot 2 drops device count (${d4} -> ${d5})" d5 EQUAL expectD5)
endif()

# Run 2: built-in instrument (Kick) uses the same inline Plugin / Misc page switch as hosted plugins.
# Plugin shows its own editor; Misc shows the channel's Misc page in a 624 px card; Plugin restores it.
set(script2 "4 toasts clear
10 layout open Device chain
14 parts chain resize 1200 420
22 parts chain stats
26 atitem \"Misc\"
28 down 0
29 up 0
42 parts chain stats
46 idconflicts
50 atitem \"Plugin\"
52 down 0
53 up 0
66 parts chain stats
70 quit discard
")
file(WRITE "${OUT}/input2.txt" "${script2}")
execute_process(COMMAND "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --size 1440x900 --fixed-dt 16
                        --dev-input "${OUT}/input2.txt" --frames 82
                RESULT_VARIABLE rc2 OUTPUT_VARIABLE out2 ERROR_VARIABLE err2 TIMEOUT 300)
file(WRITE "${OUT}/run2.log" "${out2}\n---- stderr ----\n${err2}")
check("run 2: gridline-app exited cleanly (${rc2})" rc2 EQUAL 0)

set(snaps2 "")
set(cur2 "")
set(in2 FALSE)
string(REPLACE "\r\n" "\n" norm2 "${out2}")
string(REPLACE ";" "\\;" safe2 "${norm2}")
string(REPLACE "\n" ";" lines2 "${safe2}")
foreach(ln IN LISTS lines2)
  if(ln MATCHES "^devchain frame [0-9]+:")
    if(in2)
      list(APPEND snaps2 "${cur2}")
    endif()
    set(cur2 "${ln}")
    set(in2 TRUE)
  elseif(in2 AND ln MATCHES "^  dev ")
    set(cur2 "${cur2}\n${ln}")
  elseif(in2)
    list(APPEND snaps2 "${cur2}")
    set(cur2 "")
    set(in2 FALSE)
  endif()
endforeach()
if(in2)
  list(APPEND snaps2 "${cur2}")
endif()
list(LENGTH snaps2 n2)
check("run 2: collected all 3 devchain snapshots (${n2})" n2 EQUAL 3)
if(n2 EQUAL 3)
  list(GET snaps2 0 sb0)
  list(GET snaps2 1 sb1)
  list(GET snaps2 2 sb2)
  check("built-in instrument Plugin page draws its own editor"
        sb0 MATCHES "dev 0 \"Kick\" type gl.kick slot -1[^\n]* drawn 1[^\n]* rect [0-9]+ [0-9]+ [0-9]+"
        AND NOT sb0 MATCHES "page misc")
  check("built-in instrument Misc page uses the channel content width (624 px card, scale 1, page misc)"
        sb1 MATCHES "dev 0 \"Kick\" type gl.kick slot -1[^\n]* drawn 1 scale 1\\.000 rect [0-9]+ 624 [0-9]+ page misc")
  check("built-in instrument Misc page has no ImGui ID conflicts"
        out2 MATCHES "idconflicts frame 46 conflicts 0")
  string(REGEX MATCH "rect [0-9]+ [0-9]+ [0-9]+" rect0 "${sb0}")
  string(REGEX MATCH "rect [0-9]+ [0-9]+ [0-9]+" rect2 "${sb2}")
  check("built-in instrument returns to its own editor geometry after choosing Plugin (${rect0} == ${rect2})"
        rect0 STREQUAL rect2 AND NOT sb2 MATCHES "page misc")
endif()

if(failures GREATER 0)
  message(FATAL_ERROR "${failures} failure(s)")
endif()
message(STATUS "ok - K-404 Studio inline Device chain verified")
