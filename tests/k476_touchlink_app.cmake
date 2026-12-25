# Gridline - K-476 M3: touch to link in the real app (hidden, isolated config and HOME, SDL's dummy audio),
# with the in-tree CLAP test gain on Insert 1 in its own window (its X11 interface: GRIDLINE_TEST_GAIN_GUI):
#   1. LFO 1's card handle (the Modulation board, popped out) dragged and released over the plugin's own
#      window arms touch to link for that plugin, links nothing yet and leaves no undo step; no control
#      of the main window behind it takes the drop;
#   2. the plugin then moves its Level in its own interface (plugwin ownedit: the edit as the frame's pump
#      takes it into the song): that parameter gets the link, in one undo step "Touch-link LFO 1" (after
#      the plugin's own edit, its own step);
#   3. armed again, Esc cancels it and links nothing;
#   4. with the plugin's window over a main-window knob (Master pan), a macro dropped there arms touch to
#      link: the knob behind gets no link and there is no undo step;
#   5. the time-out: 20 s after arming (modlearn advance), it is no longer armed and links nothing.
#   (Macro learn shares the "next touched" step: k245_macros_app covers it.)
#   cmake -DAPP=<gridline-app> -DFIXTURE=<k476_mod_baseline.gridline.json> -DCLAP=<GridlineTest.clap> -DOUT=<dir> -P k476_touchlink_app.cmake
cmake_minimum_required(VERSION 3.16)
if(WIN32)
  message(STATUS "SKIP: the test interfaces take a child window on Linux (X11) and macOS (Windows: the PC list)")
  return()
endif()
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_QUIET_WINDOWS} "1")
set(ENV{GRIDLINE_DEV_PLUGIN_WINDOWS} "1")
set(ENV{GRIDLINE_TEST_GAIN_GUI} "1")
set(ENV{GRIDLINE_TEST_PLAIN_GUI} "1")
unset(ENV{GRIDLINE_PLUGIN_WINDOWS})
unset(ENV{GRIDLINE_HIDE_PLUGINS})
file(READ "${FIXTURE}" fx)
file(WRITE "${OUT}/p.gridline.json" "${fx}")

function(run tag frames script)
  set(d "${OUT}/${tag}")
  file(MAKE_DIRECTORY "${d}/cfg/gridline" "${d}/home")
  file(WRITE "${d}/cfg/gridline/settings.json" "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true}}\n")
  set(ENV{GRIDLINE_CONFIG_HOME} "${d}/cfg")
  set(ENV{HOME} "${d}/home")
  set(ENV{GRIDLINE_CACHE_DIR} "${d}/cache")
  file(WRITE "${d}/input.txt" "${script}")
  execute_process(COMMAND "${APP}" "${OUT}/p.gridline.json" --hidden --no-ui-sounds --no-update-check --fixed-dt 16 --size 1440x1200 --frames ${frames}
                          --screenshot "${d}/end.ppm" --dev-input "${d}/input.txt" --chan 1:misc
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 240)
  file(WRITE "${d}/run.log" "${out}\n---- stderr ----\n${err}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "FAIL (${tag}): gridline-app exited with ${rc}:\n${err}")
  endif()
  set(out "${out}" PARENT_SCOPE)
endfunction()
function(check msg)
  if(NOT (${ARGN}))
    message(FATAL_ERROR "FAIL: ${msg}\nOutput:\n${out}")
  endif()
  message(STATUS "ok - ${msg}")
endfunction()
# learn(<p> <frame>): the "modlearn frame <frame>" report into <p>_main_x _main_y _armed _scope _last _links _undo _label.
function(learn p frame)
  if(NOT out MATCHES "modlearn frame ${frame}: main at (-?[0-9]+) (-?[0-9]+) armed ([01]) source \"[^\"]*\" scope ([0-9]+/-?[0-9]+) left [-0-9.]+ drag \"[^\"]*\" last \"([^\"]*)\" links ([0-9]+) undo ([0-9]+) label \"([^\"]*)\"")
    message(FATAL_ERROR "FAIL: no modlearn report at frame ${frame}\n${out}")
  endif()
  set(${p}_main_x "${CMAKE_MATCH_1}" PARENT_SCOPE)
  set(${p}_main_y "${CMAKE_MATCH_2}" PARENT_SCOPE)
  set(${p}_armed "${CMAKE_MATCH_3}" PARENT_SCOPE)
  set(${p}_scope "${CMAKE_MATCH_4}" PARENT_SCOPE)
  set(${p}_last "${CMAKE_MATCH_5}" PARENT_SCOPE)
  set(${p}_links "${CMAKE_MATCH_6}" PARENT_SCOPE)
  set(${p}_undo "${CMAKE_MATCH_7}" PARENT_SCOPE)
  set(${p}_label "${CMAKE_MATCH_8}" PARENT_SCOPE)
endfunction()

set(SETUP "4 plugwin scan clap ${CLAP}
8 plugwin pick 1 0 clap:org.gridline.test.gain
12 plugwin place own 1 0
16 lfo open
18 lfo popout
")

# ---- where things are: the plugin's window (screen), the main window (screen), LFO 1's handle (main window)
run(map 60 "${SETUP}50 plugwin info\n52 lfo\n54 modlearn\n")
string(REGEX MATCH "  plugwin \"[^\"]*\" format [^ ]+ external [01] window [^ ]+ container [^ ]+ at (-?[0-9]+),(-?[0-9]+) size ([0-9]+)x([0-9]+)" w "${out}")
set(wx "${CMAKE_MATCH_1}")
set(wy "${CMAKE_MATCH_2}")
set(ww "${CMAKE_MATCH_3}")
set(wh "${CMAKE_MATCH_4}")
check("the test gain's own window is open (${ww}x${wh} at ${wx},${wy})" ww GREATER 50 AND wh GREATER 50)
learn(m 54)
string(REGEX MATCH "\\[lfo\\] card [^\n]* handle ([-0-9]+) ([-0-9]+)" c "${out}")
set(hx "${CMAKE_MATCH_1}")
set(hy "${CMAKE_MATCH_2}")
check("LFO 1's card handle is drawn (${hx},${hy})" hx GREATER 0)
# The plugin window's middle, in main window coordinates.
math(EXPR px "${wx} + ${ww} / 2 - ${m_main_x}")
math(EXPR py "${wy} + ${wh} / 2 - ${m_main_y}")
math(EXPR hy2 "${hy} + 30")

# ---- 1. + 2. the drop arms; the plugin's own Level move links it
run(touch 110 "${SETUP}50 modlearn\n52 move ${hx} ${hy}\n54 down 0\n56 move ${hx} ${hy2}\n58 move ${px} ${py}\n60 move ${px} ${py}\n62 up 0\n64 modlearn\n70 plugwin ownedit 1 0 0 1.4\n90 modlearn\n92 modring links\n")
learn(b 50)
learn(d 64)
check("released over the plugin's window, touch to link is armed (scope ${d_scope}, ${d_last})" d_armed EQUAL 1 AND d_last MATCHES "^dropped ")
check("the drop itself links nothing and adds no undo step (${b_links} -> ${d_links}, ${b_undo} -> ${d_undo})" d_links EQUAL b_links AND d_undo EQUAL b_undo)
learn(e 90)
check("the plugin's own Level move takes the link (${e_last})" e_armed EQUAL 0 AND e_last MATCHES "^linked ")
math(EXPR one "${e_undo} - ${d_undo}")
math(EXPR more "${e_links} - ${d_links}")
# (two steps: the plugin's own Level edit, as any edit in its interface, then the link)
check("one more link (${more}) in its own undo step \"${e_label}\", after the plugin's own edit (${one} steps)" more EQUAL 1 AND one EQUAL 2 AND e_label STREQUAL "Touch-link LFO 1")
string(REGEX MATCH "  link LFO [0-9]+ -3 0 -> [0-9]+ 1000 " l "${out}")
string(LENGTH "${l}" ln)
check("the link goes from LFO 1 to the effect's Level (slot 0, parameter 0)" ln GREATER 0)

# ---- 3. Esc cancels
run(esc 80 "${SETUP}50 modlearn arm 1 1 0\n52 modlearn\n56 key escape\n60 plugwin ownedit 1 0 0 1.4\n70 modlearn\n")
learn(f 52)
learn(g 70)
check("armed, then Esc: not armed, nothing linked (${g_last})" f_armed EQUAL 1 AND g_armed EQUAL 0 AND g_last STREQUAL "esc" AND g_links EQUAL f_links)

# ---- 4. a knob behind the plugin's window does not take the drop
set(SETUP2 "4 plugwin scan clap ${CLAP}
8 plugwin pick 1 0 clap:org.gridline.test.gain
12 plugwin place own 1 0
16 plugwin chan 1
17 plugwin tab 1
")
run(map2 40 "${SETUP2}30 knobs\n31 macros\n32 plugwin info\n")
string(REGEX MATCH "win \"Mixer\" id \"pan\" name \"Pan\" value [^ ]+ norm [^ ]+ def [^ ]+ step [^ ]+[^\n]* at ([0-9]+)[.0-9]* ([0-9]+)[.0-9]* size" pm "${out}")
set(pan_x "${CMAKE_MATCH_1}")
set(pan_y "${CMAKE_MATCH_2}")
string(REGEX MATCH "macros frame [0-9]+: drawn [^\n]*\n  knob 0 [^\n]*\n  knob 1 [^\n]*\n  knob 2 ([0-9]+) ([0-9]+)" mm "${out}")
set(k2x "${CMAKE_MATCH_1}")
math(EXPR k2y "${CMAKE_MATCH_2} + 28")  # the macro's name, under its knob
check("the Master pan knob and Macro 3 are drawn (${k2x},${k2y} -> ${pan_x},${pan_y})" pan_x GREATER 0 AND k2x GREATER 0)
math(EXPR mvx "${pan_x} - ${ww} / 2")
math(EXPR mvy "${pan_y} - ${wh} / 2")
run(behind 90 "${SETUP2}20 plugwin moveto ${mvx} ${mvy}\n40 modlearn\n42 move ${k2x} ${k2y}\n44 down 0\n46 move ${k2x} 880\n48 move 900 400\n50 move ${pan_x} ${pan_y}\n52 move ${pan_x} ${pan_y}\n54 up 0\n58 modlearn\n60 modring links\n")
learn(h0 40)
learn(h1 58)
string(FIND "${out}" "Macro 3 -> Master › Pan" onPan)
check("dropped over the plugin's window on top of Master pan: touch to link is armed (${h1_last})" h1_armed EQUAL 1 AND h1_last MATCHES "^dropped ")
check("the knob behind it gets no link (${h0_links} -> ${h1_links}) and there is no undo step (${h0_undo} -> ${h1_undo})"
      h1_links EQUAL h0_links AND h1_undo EQUAL h0_undo AND onPan EQUAL -1)

# ---- 5. the time-out ends it
run(timeout 70 "${SETUP}50 modlearn arm 1 1 0\n52 modlearn\n54 modlearn advance 21\n58 modlearn\n60 plugwin ownedit 1 0 0 1.4\n66 modlearn\n")
learn(t0 52)
learn(t1 58)
learn(t2 66)
check("armed, then 21 s later: not armed (${t1_last}), and a move then links nothing (${t0_links} -> ${t2_links})"
      t0_armed EQUAL 1 AND t1_armed EQUAL 0 AND t1_last STREQUAL "timeout" AND t2_links EQUAL t0_links)
