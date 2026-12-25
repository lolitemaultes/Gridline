# K-538 cases (included by k538_graphs_app.cmake). Moves are graph fractions "x v" (0..1 across, 0..1 up);
# a move ending in " -" goes past a clamp and is not checked; the next one comes back inside and is.
cmake_minimum_required(VERSION 3.16)

# gl.eq: a band token past 20 kHz and the top (+18 dB), and back.
drag_case(eq eq.graph 3 "0.60 0.70;1.30 0.70 -;0.80 0.80;0.80 1.40 -;0.70 0.60;-0.4 0.20 -;0.30 0.30" 3 --plugin gl.eq)

# Halftone (gl.harmor) and Alloy (gl.alloy) curve editors: the end point dragged out past the axis's end and held
# there (the axis used to refit every frame and run away under it), then back.
drag_case(harmor_curve dusk.hmcurve 3 "0.95 0.30;0.99 0.25;0.99 0.25;0.60 0.40;0.30 0.20" 5 --plugin gl.harmor)
drag_case(alloy_curve dusk.alcurve 3 "0.95 0.30;0.99 0.25;0.99 0.25;0.70 0.40" 4 --plugin gl.alloy)
# The articulator point editor of gl.envctl: the same, on its last point.
drag_case(envctl_points envc.points 3 "0.95 0.30;0.99 0.25;0.99 0.25;0.80 0.60" 4 --plugin gl.envctl)
# X / Y pads whose dot is inset in its well: the dot keeps pace with the pointer, past the edge and back.
drag_case(harmor_xy harmor.xy 0 "0.80 0.70;0.95 0.05;1.60 0.50 -;0.70 0.40" 3 --plugin gl.harmor)
drag_case(mfm_xy mfm.xy 0 "0.80 0.70;0.10 0.95;-0.5 0.50 -;0.30 0.40" 3 --plugin gl.matrixfm)
# gl.xyctl: the hand (a press puts it under the pointer), past the edge and back.
drag_case(xyctl_pad pad 0 "0.80 0.70;1.50 0.70 -;0.75 0.65;0.75 -0.6 -;0.40 0.30" 3 --plugin gl.xyctl)
# gl.multidelay: a tap's handle up past a level of 1 (up to 1.25) and sideways; the time axis holds while dragging.
# (sideways a tempo-synced tap snaps to steps by design: up and down here)
drag_case(multidelay md.taps 0 "0.25 0.60;0.25 1.15;0.25 1.60 -;0.25 0.40" 3 --plugin gl.multidelay)

# The shared envelope editor (gl.waveshaper): a press on a point takes that point (it added a new one there and dragged
# that instead); its end point (on the plot's right edge, pressed 2 px inside) follows the pointer up and down.
set(PRESS "-2 2")
set(NPTS 2)
drag_case(ws_env env.wsenv 1 "1.0 0.60;1.0 0.20;1.0 -0.5 -;1.0 0.80" 3 --plugin gl.waveshaper)
unset(PRESS)
unset(NPTS)
# The shared envelope editor (gl.waveshaper): the dragged point stays on the curve drawn in the same frame, while it moves.
if(NOT PART STREQUAL "2" AND (NOT DEFINED ONLY OR "ws_env_line" MATCHES "${ONLY}"))
  set(s "4 toasts clear\n20 sdlpt env.wsenv pt 1 -2 2\n23 sdldown 0\n")
  set(v 0.95)
  foreach(f RANGE 26 70 2)
    math(EXPR k "(${f} - 26) / 2")
    math(EXPR pct "90 - (${k} * 37) % 80")
    string(APPEND s "${f} sdlpt env.wsenv 1.0 0.${pct}\n")
    math(EXPR g "${f} + 1")
    string(APPEND s "${g} dot env.wsenv.drag\n")
  endforeach()
  string(APPEND s "74 sdlup 0\n")
  run(ws_env_line 78 "${s}" --size 1600x1000 --ui-scale 1 --plugin gl.waveshaper)
  expect_dot(ws_env_line "env.wsenv.drag" 20)
endif()

# Live dots on their drawn lines while the transport plays.
# (the Morph Sync engine with a pan sweep and a Phase offset: the dot is read where the engine reads, less the offset)
dot_case(autopan autopan.sweep "4 toasts clear\n" 30 --plugin gl.autopan --param 12 0 --param 4 0.8 --param 6 0.3 --play)
dot_case(tideline tideline.curve "4 toasts clear\n" 30 --plugin gl.tideline --param 8 50 --play)
dot_case(terrace terrace.lfo0 "4 toasts clear\n" 30 --plugin gl.terrace --play)
# gl.gate at rest: its operating dot on the drawn open path.
dot_case(gate gate.xfer "4 toasts clear\n" 30 --plugin gl.gate)

# The Playlist: an automation clip's point (the k446 fixture's "Kick volume" clip moved onto a track in view) dragged
# up, past the clip's top and back: its body was mapped 2-3 px off the drawn one, so the point never sat under the
# pointer. (x on the snap grid: the point snaps there by design.)
if(NOT PART STREQUAL "2" AND (NOT DEFINED ONLY OR "playlist_auto" MATCHES "${ONLY}"))
  file(READ "${CMAKE_CURRENT_LIST_DIR}/fixtures/k446_automated.gridline.json" song)
  string(REPLACE "\"source\": 57,\n   \"start\": 0,\n   \"track\": 31" "\"source\": 57,\n   \"start\": 1536,\n   \"track\": 12" song "${song}")
  file(WRITE "${OUT}/auto.gridline.json" "${song}")
  drag_case(playlist_auto pl.auto.62 1 "0.375 0.60;0.375 1.50 -;0.625 0.30;0.625 0.85" 3 "${OUT}/auto.gridline.json" --hide rack --hide mixer --hide browser)
endif()

# The LFO board (song LFOs): a card's live dot on its wave while the song plays, with a Phase offset (the engine's
# phase already holds it and the line adds it again, so the dot ran a quarter cycle off the wave), with smoothing.
if(NOT PART STREQUAL "2" AND (NOT DEFINED ONLY OR "lfo_board" MATCHES "${ONLY}"))
  # (the test song's next id is 57: the new LFO; its Phase (index 2) 90 degrees, Smooth (3) 120 ms; linked to the Kick's pan)
  dot_case(lfo_board lfo.57 "2 lfo new\n3 lfo link 1 20 1 0.4\n4 lfo open\n6 setparam 57 2 90\n7 setparam 57 3 120\n" 30
           "${CMAKE_CURRENT_LIST_DIR}/fixtures/test_song.gridline.json" --play)
endif()
# The LFO board's Chaos and Random sources: the dot on the trace they draw (the dot's y was the engine's output, off the
# drawn trace: with Smooth the engine output lags the trace the board draws).
foreach(kind chaos random)
  if(NOT PART STREQUAL "2" AND (NOT DEFINED ONLY OR "lfo_${kind}" MATCHES "${ONLY}"))
    dot_case(lfo_${kind} lfo.57 "2 lfo new ${kind}\n3 lfo link 1 20 1 0.4\n4 lfo open\n6 setparam 57 3 120\n" 30
             "${CMAKE_CURRENT_LIST_DIR}/fixtures/test_song.gridline.json" --play)
  endif()
endforeach()
# The LFO shape editor ("Edit this shape"): its points sit on the wave it draws (they were placed 8 px in from the top
# and bottom while the wave is drawn 6 px in, so a point at the top or bottom sat 2 px off its own line).
if(NOT PART STREQUAL "2" AND (NOT DEFINED ONLY OR "lfo_shape" MATCHES "${ONLY}"))
  foreach(i 0 1)  # (a sine becomes two points)
    dot_case(lfo_shape_pt${i} lfo.shape.pt${i} "2 lfo new\n4 lfo open\n6 lfo select 1\n7 lfo detail\n8 lfo editshape 1\n" 30
             "${CMAKE_CURRENT_LIST_DIR}/fixtures/test_song.gridline.json")
  endforeach()
endif()

# gl.shaper: the step lane's playhead where the engine reads the lane (Swing 80 % on the volume lane, parameter 77): it
# was the song position over the step size, ahead of a swung step and behind the next.
dot_case(shaper shaper.play "4 toasts clear\n" 30 --plugin gl.shaper --param 77 0.8 --play)

# gl.timegate: each lane's playhead at the engine's position in the slot it plays (time slot 2, volume slot 6: one line
# used to run across both lanes from the time slot's position, over the edited slot's length), and the gate step lit
# where the engine gates (it counted from the time slot's position, so with no slot playing nothing lit).
dot_case(timegate_time tg.time "4 toasts clear\n" 30 --plugin gl.timegate --param 20 2 --param 21 6 --play)
dot_case(timegate_vol tg.vol "4 toasts clear\n" 30 --plugin gl.timegate --param 20 2 --param 21 6 --play)
dot_case(timegate_gate tg.gate "4 toasts clear\n" 30 --plugin gl.timegate --play)

# gl.spectramorph: the morph dot where the engine's motion is (circle motion at 0.7 Hz, a held note): it ran on the UI's
# clock, so it never matched what plays.
dot_case(spectramorph sm.morph "10 noteon 1 60\n" 30 --plugin gl.spectramorph --param 8 1 --param 7 0.7)

# gl.envctl: where the envelope is in time, as a dot on its drawn line (the editor showed only a level line across the
# whole graph): a note held (channel 1, the opened controller), then released (the release ends within ~14 samples).
dot_case(envctl_live envc.live "38 noteon 1 60\n100 noteoff 1 60\n" 10 --plugin gl.envctl)

# The Control Deck's X / Y pad (gl.surface, items 15 + 16): a press puts the dot under the pointer, a drag keeps it there,
# past the edge and back (the pad mapped the whole well while the dot is drawn 6 px in).
set(PRESS "2 -2")  # (its dot starts on the pad's bottom-left corner, the button's edge: pressed just inside)
drag_case(surface_pad surface.pad14 0 "0.70 0.60;1.40 0.60 -;0.50 0.30;0.20 0.80" 3 --plugin gl.surface)
unset(PRESS)
# gl.waveshaper's point bars: a bar's end keeps pace with the pointer (the drag took a fixed 110 px for the full travel,
# about twice the bars' height, so the bar trailed the pointer), and a bar left of the middle moves at all (mirrored,
# the engine reads those from the right half, and the drag set a point it ignores). Bars 5 and 12, up and down.
drag_case(ws_bars_left ws.bars 5 "0.3235 0.85;0.3235 0.30;0.3235 1.40 -;0.3235 0.65" 3 --plugin gl.waveshaper)
drag_case(ws_bars_right ws.bars 12 "0.7353 0.85;0.7353 0.20;0.7353 0.60" 3 --plugin gl.waveshaper)
# ... and with only a volume slot playing (6), the time lane shows no playhead (the one line ran across both lanes).
if(NOT PART STREQUAL "2" AND (NOT DEFINED ONLY OR "timegate_idle" MATCHES "${ONLY}"))
  set(s "4 toasts clear\n")
  foreach(f RANGE 40 100 3)
    string(APPEND s "${f} dot tg.time\n${f} dot tg.vol\n")
  endforeach()
  run(timegate_idle 104 "${s}" --size 1600x1000 --ui-scale 1 --plugin gl.timegate --param 21 6 --play)
  expect_still(timegate_idle tg.time 20)
  expect_dot(timegate_idle tg.vol 20)
endif()

# gl.geq (user decision 2026-12-14): a band's node sits at its own set gain, so dragging it keeps it under the pointer
# with the neighbours boosted (+9 dB on 400 Hz and 2.5 kHz): on the summed curve they lifted it off the pointer.
drag_case(geq_nodes geq.nodes 3 "0.5663 0.70;0.5663 0.90;0.5663 1.30 -;0.5663 0.40" 3 --plugin gl.geq --param 2 9 --param 4 9)
# Tideline's dot through its wrap (the coordinator saw it miss at x ~672, where the curve restarts across one
# pixel): every frame, so it passes there; the check is the dot's distance to the drawn line.
set(s "4 toasts clear\n")
foreach(f RANGE 40 1000)
  string(APPEND s "${f} dot tideline.curve\n")
endforeach()
if(PART STREQUAL "2" AND (NOT DEFINED ONLY OR "tideline_wrap" MATCHES "${ONLY}"))
  run(tideline_wrap 1004 "${s}" --size 1600x1000 --ui-scale 1 --plugin gl.tideline --param 8 50 --play)
  expect_dot(tideline_wrap tideline.curve 900)
endif()

# Kerf (gl.slicer): a marker dragged with Alt ("free") stays under the pointer with the beat grid and zero-crossing snap
# on, zoomed in to 4 frames per pixel (dev-input "devview kerf.wave <marker> <frames per px>"; a loaded loop: dropped
# on the editor). Without Alt the same drag lands on the beat grid, thousands of pixels away at this zoom.
if(PART STREQUAL "2" AND DEFINED TESTBIN AND (NOT DEFINED ONLY OR "kerf_alt_free" MATCHES "${ONLY}"))
  execute_process(COMMAND "${TESTBIN}" writeloop "${OUT}/Break 96.wav" RESULT_VARIABLE wrc)
  if(NOT wrc EQUAL 0)
    message(FATAL_ERROR "kerf_alt_free: could not write the synthetic loop (${wrc})")
  endif()
  set(ENV{GRIDLINE_KERF_TRACE} "1")
  foreach(v "w75;0.75;1600x1000;1" "w100;1.0;1600x1000;1" "w150;1.5;2400x1500;1" "s2;1.0;3200x2000;2")
    list(GET v 0 vt)
    list(GET v 1 win)
    list(GET v 2 size)
    list(GET v 3 ui)
    run(kerf_alt_free_${vt}_probe 20 "1 setting ui.pluginWindowSize ${win}\n" --size ${size} --ui-scale ${ui} --plugin gl.slicer)
    string(REGEX MATCHALL " dropzone=[0-9]+,[0-9]+,[0-9]+,[0-9]+" dz "${out}")
    list(LENGTH dz n)
    if(n EQUAL 0)
      set(failures "${failures}\nFAIL kerf_alt_free_${vt}: Kerf's drop zone was not traced (output: ${OUT}/kerf_alt_free_${vt}_probe.out)")
      continue()
    endif()
    math(EXPR i "${n} - 1")
    list(GET dz ${i} r)
    string(REGEX MATCH "=([0-9]+),([0-9]+),([0-9]+),([0-9]+)" _ "${r}")
    math(EXPR dx "(${CMAKE_MATCH_1} + ${CMAKE_MATCH_3}) / 2")
    math(EXPR dy "(${CMAKE_MATCH_2} + ${CMAKE_MATCH_4}) / 2")
    set(s "1 setting ui.pluginWindowSize ${win}
10 dragenter ${dx} ${dy} \"${OUT}/Break 96.wav\"
12 dragmove ${dx} ${dy}
14 dragmove ${dx} ${dy}
16 drop
40 devview kerf.wave 1 4
46 pts kerf.marks
48 sdlpt kerf.marks pt 1
51 sdldown 0
52 mod alt 1
55 sdlpt kerf.marks 0.40 0.5
59 ptat kerf.marks 1
62 sdlpt kerf.marks 0.63 0.5
66 ptat kerf.marks 1
69 sdlpt kerf.marks 0.55 0.5
73 ptat kerf.marks 1
76 sdlup 0
78 mod alt 0
82 pts kerf.marks
")
    run(kerf_alt_free_${vt} 86 "${s}" --size ${size} --ui-scale ${ui} --plugin gl.slicer --param 866 4 --param 867 1)
    expect_ptat(kerf_alt_free_${vt} kerf.marks 3)
  endforeach()
  unset(ENV{GRIDLINE_KERF_TRACE})
endif()
# gl.filter (user decision 2026-12-14, "node at pointer"): the Cutoff x Resonance node is under the pointer while
# dragged (across: the plot's log frequency scale; up and down: drawn at the pointer's height), a faint ring stays on the
# response line ("dot flt.ring" at each check), and after the release the node is back on the line ("dot flt.nodeline").
function(filter_case tag)
  if((DEFINED ONLY AND NOT tag MATCHES "${ONLY}") OR PART STREQUAL "2")
    return()
  endif()
  # gl.filter (user 2026-12-14: "the dot isn't on the line, it's above it"): the node stays on the response line while
  # dragged. Up / down sets the resonance whose crest is at the pointer, so at heights the resonance can reach the node
  # is also under the pointer (ptat, both axes); below the lowest level it can reach (the last move) it stops on the line.
  foreach(v "w75:0.75:1600x1000:1" "w100:1.0:1600x1000:1" "w150:1.5:2400x1500:1" "s2:1.0:3200x2000:2")
    string(REPLACE ":" ";" v "${v}")
    list(GET v 0 vt)
    list(GET v 1 WIN)
    list(GET v 2 size)
    list(GET v 3 ui)
    dragscript(s flt.node 0 "0.25 0.60;0.72 0.70;0.50 0.65;0.40 0.10 -")
    string(REGEX REPLACE "([0-9]+) ptat flt.node 0 *\n" "\\1 ptat flt.node 0\n\\1 dot flt.nodeline\n" s "${s}")
    string(REGEX REPLACE "([0-9]+) sdlup 0\n" "\\1 dot flt.nodeline\n\\1 sdlup 0\n" s "${s}")
    math(EXPR a "${s_frames} + 2")
    math(EXPR b "${s_frames} + 4")
    string(APPEND s "${a} dot flt.nodeline\n${b} dot flt.nodeline\n")
    math(EXPR n "${s_frames} + 6")
    run(${tag}_${vt} ${n} "${s}" --size ${size} --ui-scale ${ui} ${ARGN})
    expect_ptat(${tag}_${vt} flt.node 3)
    string(REGEX MATCHALL "dot frame [0-9]+: flt.nodeline [^\n]*" rel "${out}")
    list(LENGTH rel nrel)
    set(off "")
    foreach(l IN LISTS rel)
      if(NOT l MATCHES " ok$")
        string(APPEND off "\n  ${l}")
      endif()
    endforeach()
    if(NOT nrel EQUAL 6 OR NOT off STREQUAL "")
      set(failures "${failures}\nFAIL ${tag}_${vt}: the node is off the response line (${nrel} checks, want 6):${off}\n  (output: ${OUT}/${tag}_${vt}.out)")
    else()
      math(EXPR passes "${passes} + 1")
      message(STATUS "ok - ${tag}_${vt}: the node stays on the response line while dragged and after the release")
    endif()
  endforeach()
  set(failures "${failures}" PARENT_SCOPE)
  set(passes ${passes} PARENT_SCOPE)
endfunction()
filter_case(filter_node --plugin gl.filter --param 1 1000 --param 2 0.6)
filter_case(filter_node_classic --plugin gl.filter --param 11 1 --param 12 0.45)
# Plasma's Filters page (user 2026-12-17: "its drawing / position referring the parameters needs to be fixed and
# clean"): the cutoff / resonance point is on the response line, at the cutoff (or the resonant crest), while dragged
# and after the release; up / down sets the resonance whose crest is at the pointer (it stood at the resonance's
# height in the box, off the line). Same checks as filter_case.
function(plasma_filter_case tag view g gl moves)
  # (its own test, k538_graphs_plasma_app: -DONLY=plasma_filter; the other parts' time limits stay as they are)
  if(NOT DEFINED ONLY OR NOT tag MATCHES "${ONLY}")
    return()
  endif()
  if(view STREQUAL "-")
    unset(ENV{GL_PLASMA_VIEW})
  else()
    set(ENV{GL_PLASMA_VIEW} "${view}")
  endif()
  foreach(v "w75:0.75:2000x1300:1" "w100:1.0:2000x1300:1" "w150:1.5:3000x1900:1" "s2:1.0:4000x2600:2")
    string(REPLACE ":" ";" v "${v}")
    list(GET v 0 vt)
    list(GET v 1 WIN)
    list(GET v 2 size)
    list(GET v 3 ui)
    dragscript(s ${g} 0 "${moves}")
    string(REGEX REPLACE "([0-9]+) ptat ${g} 0 *\n" "\\1 ptat ${g} 0\n\\1 dot ${gl}\n" s "${s}")
    string(REGEX REPLACE "([0-9]+) sdlup 0\n" "\\1 dot ${gl}\n\\1 sdlup 0\n" s "${s}")
    math(EXPR a "${s_frames} + 2")
    math(EXPR b "${s_frames} + 4")
    string(APPEND s "${a} dot ${gl}\n${b} dot ${gl}\n")
    math(EXPR n "${s_frames} + 6")
    run(${tag}_${vt} ${n} "${s}" --size ${size} --ui-scale ${ui} ${ARGN})
    expect_ptat(${tag}_${vt} ${g} 3)
    string(REGEX MATCHALL "dot frame [0-9]+: ${gl} [^\n]*" rel "${out}")
    list(LENGTH rel nrel)
    set(off "")
    foreach(l IN LISTS rel)
      if(NOT l MATCHES " ok$")
        string(APPEND off "\n  ${l}")
      endif()
    endforeach()
    if(NOT nrel EQUAL 6 OR NOT off STREQUAL "")
      set(failures "${failures}\nFAIL ${tag}_${vt}: the point is off the response line (${nrel} checks, want 6):${off}\n  (output: ${OUT}/${tag}_${vt}.out)")
    else()
      math(EXPR passes "${passes} + 1")
      message(STATUS "ok - ${tag}_${vt}: the point stays on the response line while dragged and after the release")
    endif()
  endforeach()
  unset(ENV{GL_PLASMA_VIEW})
  set(failures "${failures}" PARENT_SCOPE)
  set(passes ${passes} PARENT_SCOPE)
endfunction()
# (filter 1 on, low pass, 1 kHz-ish, resonance 0.5)
plasma_filter_case(plasma_filter_node open:filter1 plasma.fnode0 plasma.fnodeline0 "0.25 0.60;0.72 0.66;0.50 0.63;0.40 0.10 -" --plugin gl.plasma --param 367 1 --param 369 0.55 --param 370 0.5)
# (the Synth page's Filter 1 tile: the same point and law; its plot is short, so the heights the resonance
# reaches are near its top)
plasma_filter_case(plasma_filter_tile - plasma.ftile0 plasma.ftileline0 "0.25 0.75;0.72 0.86;0.50 0.80;0.40 0.10 -" --plugin gl.plasma --param 367 1 --param 369 0.55 --param 370 0.5)
# gl.effector: the X / Y pad's set point travels over the inset square it is drawn in (the drag took the whole well).
drag_case(effector_pad ef.pad 0 "0.20 0.30;0.85 0.80;1.20 1.20 -;0.50 0.50" 3 --plugin gl.effector)
# gl.split (Key Zones): a velocity range bar's end measured from the press (past the bar's end and back it trailed).
# (a tall editor. K-630: at 75 % the page has no room for it at its own size, so there it is dragged in the window that
# Open settings opens.)
set(SIZES "w100:1.0:1600x1400:1;w150:1.5:2400x2000:1;s2:1.0:3200x2800:2")
drag_case(split_range nfx.range4 1 "0.60 0.5;1.30 0.5 -;0.80 0.5;-0.20 0.5 -;0.70 0.5" 3 --plugin gl.split)
set(SIZES "w75:0.75:1600x1500:1")
set(BEFORE "8 notefxpop settings 0")
drag_case(split_range nfx.range4 1 "0.60 0.5;1.30 0.5 -;0.80 0.5;-0.20 0.5 -;0.70 0.5" 3 --plugin gl.split)
unset(BEFORE)
unset(SIZES)
# The playlist: an automation clip cut short and looping its window (K-140: 0 .. 1152 of a curve to 1536) shows each
# point once, in the window. Its middle point dragged out past the window's end (into the repeat) stops at the end
# and is under the pointer back in the window (its neighbour let it leave the window, unseen and unplayed, and it
# stayed there when released). (x on the snap grid: points snap there by design.)
if(NOT PART STREQUAL "2" AND (NOT DEFINED ONLY OR "playlist_loop" MATCHES "${ONLY}"))
  file(READ "${CMAKE_CURRENT_LIST_DIR}/fixtures/k446_automated.gridline.json" song)
  string(REPLACE "\"length\": 1536,\n   \"source\": 57,\n   \"start\": 0,\n   \"track\": 31"
                 "\"length\": 3072,\n   \"loop\": true,\n   \"loopLength\": 1152,\n   \"loopStart\": 0,\n   \"source\": 57,\n   \"start\": 1536,\n   \"track\": 12"
                 song "${song}")
  string(REGEX REPLACE "^{" "{\n \"clipLoops\": true," song "${song}")  # (a project with clips' own loops)
  file(WRITE "${OUT}/autoloop.gridline.json" "${song}")
  set(WIN 1.0)
  dragscript(s pl.auto.62 1 "0.3125 0.60;0.80 0.70 -;0.3125 0.30;0.90 0.50 -")
  unset(WIN)
  run(playlist_loop ${s_frames} "${s}" --size 1600x1000 --ui-scale 1 "${OUT}/autoloop.gridline.json" --hide rack --hide mixer --hide browser)
  expect_ptat(playlist_loop pl.auto.62 2)
  string(REGEX MATCHALL "pts frame [0-9]+: pl.auto.62 n 3 [^\n]*\n  pt 0[^\n]*\n  pt 1 x [0-9.]+" all "${out}")
  list(GET all -1 last)
  string(REGEX MATCH "pt 1 x ([0-9.]+)$" _ "${last}")
  set(endX "${CMAKE_MATCH_1}")
  if(endX STREQUAL "" OR endX GREATER 0.3751)
    set(failures "${failures}\nFAIL playlist_loop: the released point left the loop window (x ${endX} of the clip, window end 0.375; output: ${OUT}/playlist_loop.out)")
  else()
    math(EXPR passes "${passes} + 1")
    message(STATUS "ok - playlist_loop: the point stays in the loop window (x ${endX})")
  endif()
endif()
# gl.matrixfm: the operator envelope's curve editor (shown by default): its last point dragged out to the right and
# back (the time axis fitted to the curve every frame stretched under it, so the point ran away from the pointer; it
# is held while dragging).
# (the point is drawn under the pointer either way: the run-away shows in the axis, so point 2 must keep its place)
set(KEEPX "2 0.5")
drag_case(mfm_env mfm.env 3 "0.95 0.30;0.97 0.50;0.80 0.20" 3 --plugin gl.matrixfm)
unset(KEEPX)
# gl.pads: a pad's multi-point envelope (pad 1's volume envelope given as the instrument's data: 16 sample lines, then
# "E1.v on sustain loopFrom loopTo t,v,tension ..."): its span is held while a point is dragged.
string(REPEAT "\n" 16 padLines)
drag_case(pads_env pads.env 1 "0.30 0.80;0.80 0.40;0.45 0.20" 3 --plugin gl.pads --plugin-data "${padLines}E1.v 1 -1 -1 -1 0,1,0 0.5,0.6,0 1,0,0.2")
# Edison's point graphs (the Equalize and Envelope tools, opened over the demo audio): an EQ point dragged right past
# two neighbours stays the dragged one and under the pointer (the neighbour it passed took its index and followed the
# pointer instead); an envelope end point (its time pinned) dragged up and down.
set(ENV{GRIDLINE_EDISON_DEMO} "1")
set(ENV{GRIDLINE_EDISON_TOOL} "2")
set(PTATI drag)
set(KEEPPTS "0.660:0.673;0.861:0.874")  # (the two neighbours passed: at 0.667 and 0.867)
drag_case(edison_eq edison.eqgraph 2 "0.55 0.70;0.80 0.30;0.92 0.60" 3 --plugin gl.edison)
unset(KEEPPTS)
unset(PTATI)
set(ENV{GRIDLINE_EDISON_TOOL} "11")
drag_case(edison_env edison.envgraph 0 "0.0 0.85;0.0 0.20;0.0 0.60" 3 --plugin gl.edison)
unset(ENV{GRIDLINE_EDISON_TOOL})
unset(ENV{GRIDLINE_EDISON_DEMO})
# Kerf's Mod X / Y pad (its Mod page: the tab clicked first, where the editor's trace places it at 100 %): the dot
# under the pointer, past the pad's edges and back.
if(NOT PART STREQUAL "2" AND (NOT DEFINED ONLY OR "kerf_modxy" MATCHES "${ONLY}"))
  foreach(v "w100:1.0:1600x1000:1" "s2:1.0:3200x2000:2")
    string(REPLACE ":" ";" v "${v}")
    list(GET v 0 vt)
    list(GET v 1 WIN)
    list(GET v 2 size)
    list(GET v 3 ui)
    set(ENV{GRIDLINE_KERF_TRACE} "1")
    run(kerf_modxy_${vt}_probe 20 "1 setting ui.pluginWindowSize ${WIN}\n" --size ${size} --ui-scale ${ui} --plugin gl.slicer)
    unset(ENV{GRIDLINE_KERF_TRACE})
    string(REGEX MATCHALL " tab_mod=[0-9]+,[0-9]+,[0-9]+,[0-9]+" tm "${out}")
    list(GET tm -1 tm)
    string(REGEX MATCH "=([0-9]+),([0-9]+),([0-9]+),([0-9]+)" _ "${tm}")
    math(EXPR tx "(${CMAKE_MATCH_1} + ${CMAKE_MATCH_3}) / 2")
    math(EXPR ty "(${CMAKE_MATCH_2} + ${CMAKE_MATCH_4}) / 2")
    dragscript(s kerf.modxy 0 "0.20 0.80;1.30 1.30 -;0.75 0.25;0.40 0.60")
    run(kerf_modxy_${vt} ${s_frames} "8 move ${tx} ${ty}\n10 down 0\n12 up 0\n${s}" --size ${size} --ui-scale ${ui} --plugin gl.slicer)
    expect_ptat(kerf_modxy_${vt} kerf.modxy 3)
  endforeach()
endif()
# gl.envctl's simple envelope (Model 0): the last point dragged out to the right and back; its axis is held while
# dragging (point 2 keeps its place after the release).
set(KEEPX "2 0.4")
drag_case(envctl_simple envc.simple 3 "0.95 0.30;0.97 0.50;0.80 0.20" 3 --plugin gl.envctl --param 113 0)
unset(KEEPX)
