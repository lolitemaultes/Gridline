# Gridline - K-404 part 2 (0.8.0): quiet real-app test verifying native third-party plugin view
# embedding inside Studio's Device chain on macOS (CLAP + VST3 test plugins):
#   1. Real CLAP effect (resizable via GRIDLINE_TEST_RESIZABLE_GUI=1) and VST3 synth (fixed 360x220)
#      embed their real Cocoa NSView interfaces inline inside Studio's Device chain (`inside 1 ... chain 1`)
#      with edge-to-edge card widths and live frame coordinates.
#   2. Resizing the Device chain panel taller smoothly re-fits the resizable CLAP view via adjust_size;
#      shrinking the panel shorter than the plugins' minimum heights cleanly detaches and falls back to
#      compact cards (`mode compact reason tootall`); growing back re-embeds automatically.
#   3. Single-editor guarantee: opening a device's floating window detaches its inline embed FIRST
#      (NEVER 2 native views simultaneously!), card shows `mode window reason floating`, and bringing it
#      back inline closes the floating window and re-embeds inline.
#   4. Hard CPU & Idle rules (K-142): collapsing, scrolling off-screen, partial dialog overlay (`holes 1`),
#      full cover (`kHideCovered` -> `visible 0,0 0x0`, `deepIdle 1`), main window minimize/hide (`mainvis off`),
#      Wayland simulation (`wayland on`), Sandboxed mode (`sandbox on`), and closing the Device chain panel
#      each immediately hide/detach so `deepIdle 1` and `0 windows` hold cleanly.
#   cmake -DAPP=<gridline-app> -DDEMO=<song> -DCLAP=<bundle> -DVST3=<bundle> -DOUT=<dir> -P k404_native_embed_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/cfg/gridline" "${OUT}/cfg/home")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_QUIET_WINDOWS} "1")
set(ENV{GRIDLINE_DEV_PLUGIN_WINDOWS} "1")
set(ENV{GRIDLINE_TEST_GAIN_GUI} "1")
set(ENV{GRIDLINE_TEST_RESIZABLE_GUI} "1")
set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/cfg")
set(ENV{HOME} "${OUT}/cfg/home")

if(NOT APPLE)
  message(STATUS "SKIP: real Cocoa NSView test plugins embed on macOS")
  return()
endif()

file(WRITE "${OUT}/cfg/gridline/settings.json"
     "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true}}\n")
configure_file("${DEMO}" "${OUT}/song.gridline.json" COPYONLY)

set(VST3_SYNTH "vst3:475249444C494E455453593100000001")
set(CLAP_GAIN "clap:org.gridline.test.gain")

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

# Run 1: full lifecycle with real VST3 synth + resizable CLAP gain + built-in effects for scrolling
set(script "5 toasts clear
8 plugwin scan clap ${CLAP}
9 plugwin scan vst3 ${VST3}
10 layout open Device chain
14 parts chain resize 1200 360
18 parts chain inst ${VST3_SYNTH}
22 parts chain add ${CLAP_GAIN}
24 parts chain add gl.eq
26 parts chain add gl.reverb
28 parts chain add gl.delay
30 parts chain scroll 0
# Snapshot 0 (frame 42): both VST3 + CLAP embedded inline side-by-side
42 parts chain stats
42 plugwin info
# Snapshot 1 (frame 56): panel resized taller -> resizable CLAP gain grows smoothly
46 parts chain resize 1200 480
56 parts chain stats
56 plugwin info
# Snapshot 2 (frame 70): panel resized too short (160px -> body ~96px < 160px min) -> both detach & fall back
60 parts chain resize 1200 160
70 parts chain stats
70 plugwin info
# Snapshot 3 (frame 84): panel grown back -> both re-embed inline cleanly
74 parts chain resize 1200 370
84 parts chain stats
84 plugwin info
# Snapshot 4 (frame 100): single-editor guarantee -> open CLAP gain in floating window
88 parts chain float 1
100 parts chain stats
100 plugwin info
# Snapshot 5 (frame 116): Show inline closes floating window and re-embeds CLAP gain inline
104 parts chain inline 1
116 parts chain stats
116 plugwin info
# Snapshot 6 (frame 128): collapse device 1 -> immediate detach of device 1
120 parts chain collapse 1
128 parts chain stats
128 plugwin info
# Snapshot 7 (frame 142): expand device 1 -> immediate re-attach
132 parts chain expand 1
142 parts chain stats
# Snapshot 8 (frame 154): drag horizontal scrollbar thumb to end (1.0) -> BOTH inline embeds immediately detach (0 windows, deepIdle 1)
146 parts chain sbdrag 1.0
154 parts chain stats
154 plugwin info
# Snapshot 9 (frame 168): page left via rail click + scroll back to 0 -> both re-attach
156 parts chain sbpage left
160 parts chain scroll 0
168 parts chain stats
# Partial dialog overlay cuts native holes (holes 1), closing restores (holes 0)
172 plugwin dialog
180 plugwin info
184 plugwin nodialog
192 plugwin info
# Snapshot 10 (frame 202): full cover (kHideCovered) immediately hides native views (visible 0,0 0x0, deepIdle 1)
196 parts chain covered on
202 parts chain stats
202 plugwin info
206 parts chain covered off
214 plugwin info
# Snapshot 11 (frame 224): main window minimized/hidden -> immediate detach (0 windows, deepIdle 1)
218 parts chain mainvis off
224 parts chain stats
224 plugwin info
# Snapshot 12 (frame 238): main window restored -> both re-embed
228 parts chain mainvis on
238 parts chain stats
# Snapshot 13 (frame 250): Wayland fallback -> compact cards, 0 inline native views, deepIdle 1
242 parts chain wayland on
250 parts chain stats
250 plugwin info
# Snapshot 14 (frame 264): Wayland off -> both re-embed
254 parts chain wayland off
264 parts chain stats
# Snapshot 15 (frame 288): Sandboxed fallback -> CLAP gain falls back to compact card without opening a floating window
268 parts chain sandbox 1 on
288 parts chain stats
288 plugwin info
# Snapshot 16 (frame 304): Dock Device chain along bottom of studio.main -> keeps live VST3 inline embed + horizontal scrollbar!
292 layout dockinto Device chain|studio.main:bottom:0.42
304 layout where Device chain
304 parts chain stats
304 plugwin info
# Snapshot 17 (frame 318): Dock Device chain into narrow right sidebar (studio.mixer) -> auto-switches to Vertical Stack (orient V)!
308 layout dockinto Device chain|studio.mixer
318 layout where Device chain
318 parts chain stats
# Close Device chain -> 0 windows left attached (zero CPU when closed)
322 layout close Device chain
330 plugwin info
334 quit discard
")
file(WRITE "${OUT}/script.txt" "${script}")

execute_process(COMMAND "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --no-update-check --size 1440x900 --fixed-dt 16
                        --dev-input "${OUT}/script.txt"
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 300)
file(WRITE "${OUT}/run1.log" "${out}\n---- stderr ----\n${err}")
check("gridline-app exited cleanly (${rc})" rc EQUAL 0)

# Parse sequential devchain snapshots (independent of splash frame offset)
set(snaps "")
set(cur "")
set(in_snap FALSE)
string(REPLACE "\r\n" "\n" norm "${out}")
string(REPLACE ";" "\\;" safe_norm "${norm}")
string(REPLACE "\n" ";" lines "${safe_norm}")
foreach(ln IN LISTS lines)
  if(ln MATCHES "^devchain frame [0-9]+:")
    if(in_snap)
      list(APPEND snaps "${cur}")
    endif()
    set(cur "${ln}")
    set(in_snap TRUE)
  elseif(in_snap AND ln MATCHES "^  dev ")
    set(cur "${cur}\n${ln}")
  elseif(in_snap)
    list(APPEND snaps "${cur}")
    set(cur "")
    set(in_snap FALSE)
  endif()
endforeach()
if(in_snap)
  list(APPEND snaps "${cur}")
endif()
list(LENGTH snaps nsnaps)
check("collected all 18 devchain snapshots (${nsnaps})" nsnaps EQUAL 18)
if(NOT nsnaps EQUAL 18)
  message(FATAL_ERROR "Expected 18 devchain snapshots, got ${nsnaps}:\n${out}")
endif()

macro(get_snap idx var)
  list(GET snaps ${idx} ${var})
endmacro()

# Snapshot 0 (frame 42): Both VST3 synth (360x220) and CLAP gain attached inline inside Device chain
get_snap(0 s0)
check("frame 42: VST3 + CLAP attached inline as 2 windows"
      out MATCHES "plugwin frame 42: 2 windows")
check("frame 42: real NSView containers placed with non-zero visible rect and chain 1"
      out MATCHES "plugwin frame 42: 2 windows\n[^\n]+\n  plugwin [^\n]* inside 1 host 0x[0-9a-f]+ at [0-9]+,[0-9]+ size [1-9][0-9]*x[1-9][0-9]* visible [0-9]+,[0-9]+ [1-9][0-9]*x[1-9][0-9]* holes 0 drawn [0-9]+ chain 1")
check("frame 42: devchain reports 2 native-embedded hosted devices (deepIdle 0)"
      s0 MATCHES "native 2 showninwin 0 deepIdle 0")
check("frame 42: VST3 synth embeds at 360x220"
      s0 MATCHES "dev 0 \"[^\"]*\" type ${VST3_SYNTH}[^\n]* mode native reason none attached 1 embed 360x220")
check("frame 42: CLAP gain embeds inline (attached 1)"
      s0 MATCHES "dev 1 \"[^\"]*\" type ${CLAP_GAIN}[^\n]* mode native reason none attached 1 embed [1-9][0-9]*x[1-9][0-9]*")
check("frame 42: overflowing chain activates custom horizontal scrollbar (sb 1, maxScroll > 0)"
      s0 MATCHES "sb 1 maxScroll [1-9][0-9]* thumb 0[.][.][1-9][0-9]*")

# Snapshot 1 (frame 56): Resizing panel taller to 440 re-fits resizable CLAP gain taller than initial height!
get_snap(1 s1)
string(REGEX MATCH "dev 1 [^\n]* embed ([0-9]+)x([0-9]+)" _ "${s0}")
set(clapW42 "${CMAKE_MATCH_1}")
set(clapH42 "${CMAKE_MATCH_2}")
string(REGEX MATCH "dev 1 [^\n]* embed ([0-9]+)x([0-9]+)" _ "${s1}")
set(clapW56 "${CMAKE_MATCH_1}")
set(clapH56 "${CMAKE_MATCH_2}")
check("frame 56: resizable CLAP gain grew taller when panel resized 320 -> 440 (${clapW42}x${clapH42} -> ${clapW56}x${clapH56})"
      clapH56 GREATER clapH42)

# Snapshot 2 (frame 70): Panel shrunk too short (130px) -> 0 windows, both fall back to compact cards (tootall), deepIdle 1
get_snap(2 s2)
check("frame 70: shrinking panel below minimum height detaches both native views (0 windows)"
      out MATCHES "plugwin frame 70: 0 windows")
check("frame 70: devchain reports compact fallback with native 0 and deepIdle 1"
      s2 MATCHES "native 0 showninwin 0 deepIdle 1")
check("frame 70: VST3 fell back cleanly with reason tootall"
      s2 MATCHES "dev 0 [^\n]* mode compact reason tootall attached 0")
check("frame 70: CLAP fell back cleanly with reason tootall"
      s2 MATCHES "dev 1 [^\n]* mode compact reason tootall attached 0")

# Snapshot 3 (frame 84): Panel grown back to 340 -> both re-embed inline cleanly
get_snap(3 s3)
check("frame 84: growing panel back re-embeds both native views (2 windows)"
      out MATCHES "plugwin frame 84: 2 windows")
check("frame 84: devchain reports 2 native embeds again"
      s3 MATCHES "native 2 showninwin 0 deepIdle 0")

# Snapshot 4 (frame 100): Single-editor guarantee when floating CLAP gain -> NEVER > 2 total windows (1 VST3 chain + 1 CLAP standalone)
get_snap(4 s4)
check("frame 100: floating CLAP gain keeps single-editor guarantee (no 3rd editor)"
      NOT out MATCHES "plugwin frame 100: [3-9] windows")
check("frame 100: CLAP gain window opened standalone (chain 0)"
      out MATCHES "plugwin frame 100: 2 windows\n[^\n]+\n  plugwin \"Gridline Test Gain[^\n]* inside 1 [^\n]* chain 0")
check("frame 100: CLAP gain Device chain slot shows Shown in window card (mode window reason floating)"
      s4 MATCHES "native 1 showninwin 1" AND s4 MATCHES "dev 1 [^\n]* mode window reason floating attached 0")

# Snapshot 5 (frame 116): Bring back inline -> CLAP gain returns to native embed (2 chain 1 windows)
get_snap(5 s5)
check("frame 116: Show inline closes floating window and re-embeds CLAP gain inline"
      s5 MATCHES "native 2 showninwin 0" AND s5 MATCHES "dev 1 [^\n]* mode native reason none attached 1")
check("frame 116: 2 windows active again"
      out MATCHES "plugwin frame 116: 2 windows")

# Snapshot 6 (frame 128): Collapse device 1 -> device 1 immediately detaches (only 1 window left)
get_snap(6 s6)
check("frame 128: collapsing device 1 immediately detaches its native view (1 window left)"
      out MATCHES "plugwin frame 128: 1 windows")
check("frame 128: collapsed device 1 has drawn 0 attached 0"
      s6 MATCHES "collapsed 1" AND s6 MATCHES "dev 1 [^\n]* collapsed 1 [^\n]* drawn 0 [^\n]* attached 0")

# Snapshot 7 (frame 142): Expand device 1 -> re-attaches immediately
get_snap(7 s7)
check("frame 142: expanding device 1 re-attaches native view (native 2)"
      s7 MATCHES "native 2 showninwin 0")

# Snapshot 8 (frame 154): Dragging scrollbar thumb to end -> BOTH detach immediately (0 windows, deepIdle 1)
get_snap(8 s8)
check("frame 154: dragging horizontal scrollbar thumb off-screen immediately detaches all native views (0 windows)"
      out MATCHES "plugwin frame 154: 0 windows")
check("frame 154: scrollbar drag updates thumb position and restores IdlePace deep sleep (deepIdle 1)"
      s8 MATCHES "offscreen [2-9][^\n]* native 0 showninwin 0 deepIdle 1 sb 1 maxScroll [1-9][0-9]* thumb [1-9][0-9]*[.][.][1-9][0-9]*")

# Snapshot 9 (frame 168): Scroll back -> both re-attach
get_snap(9 s9)
check("frame 168: scrolling back to 0 re-attaches both native views (native 2)"
      s9 MATCHES "native 2 showninwin 0")

# Frame 180 & 192: Floating dialog overlay occludes native view (either holes >= 1 or trimmed visible rect); closing restores full view (holes 0)
string(REGEX MATCH "plugwin frame 180: 2 windows\n[^\n]+\n  plugwin [^\n]* inside 1 [^\n]* size ([0-9]+)x([0-9]+) visible [0-9]+,[0-9]+ ([0-9]+)x([0-9]+) holes ([0-9]+) " _m180 "${out}")
set(_occ180 FALSE)
if(_m180)
  if(CMAKE_MATCH_5 GREATER 0 OR CMAKE_MATCH_3 LESS CMAKE_MATCH_1 OR CMAKE_MATCH_4 LESS CMAKE_MATCH_2)
    set(_occ180 TRUE)
  endif()
endif()
check("frame 180: floating dialog over Device chain occludes native view (holes or trimmed visible rect)"
      _occ180)
string(REGEX MATCH "plugwin frame 192: 2 windows\n[^\n]+\n  plugwin [^\n]* inside 1 [^\n]* size ([0-9]+)x([0-9]+) visible [0-9]+,[0-9]+ ([0-9]+)x([0-9]+) holes ([0-9]+) " _m192 "${out}")
set(_rest192 FALSE)
if(_m192)
  if(CMAKE_MATCH_5 EQUAL 0 AND CMAKE_MATCH_3 EQUAL CMAKE_MATCH_1 AND CMAKE_MATCH_4 EQUAL CMAKE_MATCH_2)
    set(_rest192 TRUE)
  endif()
endif()
check("frame 192: closing dialog restores full unclipped native view (holes 0)"
      _rest192)

# Snapshot 10 (frame 202) & 214: kHideCovered hides native views (visible 0,0 0x0) and allows deepIdle 1; clearing restores
get_snap(10 s10)
check("frame 202: kHideCovered hides native view (visible 0,0 0x0)"
      out MATCHES "plugwin frame 202: 2 windows\n[^\n]+\n  plugwin [^\n]* inside 1 [^\n]* visible 0,0 0x0 ")
check("frame 202: kHideCovered restores IdlePace deep sleep (deepIdle 1)"
      s10 MATCHES "deepIdle 1")
check("frame 214: clearing kHideCovered restores visible native view"
      out MATCHES "plugwin frame 214: 2 windows\n[^\n]+\n  plugwin [^\n]* inside 1 [^\n]* visible [0-9]+,[0-9]+ [1-9][0-9]*x[1-9]")

# Snapshot 11 (frame 224) & 12 (frame 238): Main window minimized/hidden -> immediate detach (0 windows, deepIdle 1)
get_snap(11 s11)
get_snap(12 s12)
check("frame 224: minimizing/hiding main window immediately detaches all inline views (0 windows)"
      out MATCHES "plugwin frame 224: 0 windows")
check("frame 224: minimized/hidden main window restores IdlePace deep sleep (deepIdle 1)"
      s11 MATCHES "native 0 [^\n]* deepIdle 1")
check("frame 238: restoring main window re-embeds both views (native 2)"
      s12 MATCHES "native 2 showninwin 0")

# Snapshot 13 (frame 250) & 14 (frame 264): Wayland simulation -> compact cards, reason wayland, 0 windows, deepIdle 1
get_snap(13 s13)
get_snap(14 s14)
check("frame 250: Wayland simulation detaches native views (0 windows)"
      out MATCHES "plugwin frame 250: 0 windows")
check("frame 250: Wayland simulation renders compact card with reason wayland and deepIdle 1"
      s13 MATCHES "native 0 [^\n]* deepIdle 1" AND s13 MATCHES "dev 0 [^\n]* mode compact reason wayland attached 0")
check("frame 264: clearing Wayland simulation re-embeds both views (native 2)"
      s14 MATCHES "native 2 showninwin 0")

# Snapshot 15 (frame 288): Sandboxed CLAP gain falls back cleanly to compact card (reason sandboxed), NO floating window popped
get_snap(15 s15)
check("frame 288: sandboxed CLAP gain falls back to compact card (reason sandboxed) while in-process VST3 stays embedded"
      s15 MATCHES "native 1 showninwin 0" AND s15 MATCHES "dev 1 [^\n]* mode compact reason sandboxed attached 0")
check("frame 288: switching chain-only device to sandbox never pops a floating window (1 window total = VST3)"
      out MATCHES "plugwin frame 288: 1 windows")

# Snapshot 16 (frame 304): Docking Device chain into bottom of studio.main preserves live native embed + scrollbar
get_snap(16 s16)
check("frame 304: Device chain actually docked into Studio dock tree (docked 1)"
      out MATCHES "frame 292 dockinto Device chain[|]studio[.]main:bottom:0[.]42 ok" AND
      out MATCHES "frame 304 where Device chain layout studio drawn 1 docked 1")
check("frame 304: docked Device chain keeps VST3 native view embedded with live NSView coordinates and scrollbar active"
      s16 MATCHES "native 1 showninwin 0 deepIdle 0 sb 1" AND out MATCHES "plugwin frame 304: 1 windows\n[^\n]+\n  plugwin [^\n]* inside 1 [^\n]* visible [0-9]+,[0-9]+ [1-9][0-9]*x[1-9][0-9]* [^\n]* chain 1")

# Snapshot 17 (frame 318): Docking Device chain into narrow right sidebar switches to Vertical Stack mode (orient V)
get_snap(17 s17)
check("frame 318: narrow portrait sidebar auto-switches to Vertical Stack mode (orient V) with vertical scrollbar"
      out MATCHES "frame 308 dockinto Device chain[|]studio[.]mixer ok" AND s17 MATCHES "sb 1 maxScroll [1-9][0-9]* [^\n]* orient V")

# Frame 330: Closing docked Device chain -> 0 windows left attached (zero extra CPU when closed)
check("frame 330: closing docked Device chain immediately detaches all inline native views (0 windows)"
      out MATCHES "plugwin frame 330: 0 windows")

# Run 2: hosted instrument Plugin / Misc page switch in Studio's inline Device chain card.
# Choosing Misc detaches the native view and shows the channel's Misc page at its 600 px content
# width (624 px card); choosing Plugin brings the native view back inline.
set(script2 "4 toasts clear
8 plugwin scan vst3 ${VST3}
10 layout open Device chain
14 parts chain resize 1200 420
18 parts chain inst ${VST3_SYNTH}
30 parts chain scroll 0
44 parts chain stats
44 plugwin info
48 atitem \"Misc\"
50 down 0
51 up 0
62 parts chain stats
62 plugwin info
66 idconflicts
70 atitem \"Plugin\"
72 down 0
73 up 0
90 parts chain stats
90 plugwin info
94 quit discard
")
file(WRITE "${OUT}/script2.txt" "${script2}")

execute_process(COMMAND "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --no-update-check --size 1440x900 --fixed-dt 16
                        --dev-input "${OUT}/script2.txt"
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
if(NOT n2 EQUAL 3)
  message(FATAL_ERROR "Expected 3 devchain snapshots in run 2, got ${n2}:\n${out2}")
endif()
list(GET snaps2 0 s2_0)
list(GET snaps2 1 s2_1)
list(GET snaps2 2 s2_2)

check("frame 44: hosted VST3 instrument starts inline on its Plugin page (1 window, native 360x220)"
      out2 MATCHES "plugwin frame 44: 1 windows"
      AND s2_0 MATCHES "native 1 showninwin 0 deepIdle 0"
      AND s2_0 MATCHES "dev 0 \"[^\"]*\" type ${VST3_SYNTH} slot -1[^\n]* rect [0-9]+ 368 [0-9]+ mode native reason none attached 1 embed 360x220 page plugin")
check("frame 62: choosing Misc detaches the native view (0 windows, native 0, deepIdle 1)"
      out2 MATCHES "plugwin frame 62: 0 windows"
      AND s2_1 MATCHES "native 0 showninwin 0 deepIdle 1")
check("frame 62: inline Misc card is 624 px wide and renders the Misc page as a compact card"
      s2_1 MATCHES "dev 0 \"[^\"]*\" type ${VST3_SYNTH} slot -1[^\n]* rect [0-9]+ 624 [0-9]+ mode compact reason none attached 0 embed 0x0 page misc")
check("frame 66: no ImGui ID conflicts on the inline Misc page"
      out2 MATCHES "idconflicts frame 66 conflicts 0")
check("frame 90: choosing Plugin re-embeds the native view inline (1 window, native 360x220)"
      out2 MATCHES "plugwin frame 90: 1 windows"
      AND s2_2 MATCHES "native 1 showninwin 0 deepIdle 0"
      AND s2_2 MATCHES "dev 0 \"[^\"]*\" type ${VST3_SYNTH} slot -1[^\n]* rect [0-9]+ 368 [0-9]+ mode native reason none attached 1 embed 360x220 page plugin")

if(failures GREATER 0)
  message(FATAL_ERROR "${failures} failure(s)")
endif()
message(STATUS "ok - K-404 part 2 native view embedding verified end-to-end on macOS")
