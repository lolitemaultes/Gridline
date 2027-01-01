# Gridline - GSF G6 (K-530): GSF controls on K-476's modulation layer, in the real app (hidden, isolated config and HOME,
# SDL's dummy audio). The dev "GSF controls" window (gsfdemo) has gsf::knob on the second insert's stereo separation and
# gsf::choice / gsf::toggle bound to parameters. By the real pointer, dragging the Pad's Macro 3 (channel window Misc):
#   1. while the macro is dragged, the GSF controls offer drops (more drop targets with the window than without);
#   2. dropping it on the GSF knob links the macro to the knob's parameter, one undo step; undo takes it back;
#   3. dropping it on a GSF choice segment links it to the choice's parameter;
#   4. at rest the knob shows the K-476 ring of its link (rings counted with the window shown).
#   cmake -DAPP=<gridline-app> -DFIXTURE=<k476_mod_baseline.gridline.json> -DOUT=<dir> -P gsf_g6_modring_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/home" "${OUT}/cfg/gridline")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")
set(ENV{HOME} "${OUT}/home")
set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/cfg")
set(ENV{GRIDLINE_CACHE_DIR} "${OUT}/cache")
file(WRITE "${OUT}/cfg/gridline/settings.json" "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true}}\n")
file(READ "${FIXTURE}" fx)
file(WRITE "${OUT}/p.gridline.json" "${fx}")

function(run tag frames script)
  file(WRITE "${OUT}/${tag}.txt" "${script}")
  execute_process(COMMAND "${APP}" "${OUT}/p.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size 1440x1200 ${ARGN}
                          --frames ${frames} --screenshot "${OUT}/${tag}.ppm" --dev-input "${OUT}/${tag}.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 180)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${tag}: gridline-app failed (${rc}): ${err}\n${out}")
  endif()
  file(WRITE "${OUT}/${tag}.out" "${out}")
  set(out "${out}" PARENT_SCOPE)
endfunction()
function(check msg)
  if(NOT (${ARGN}))
    message(FATAL_ERROR "FAIL: ${msg}\nOutput:\n${out}")
  endif()
  message(STATUS "ok - ${msg}")
endfunction()
# ring(<p> <frame>): the "modring frame <frame>" report into <p>_overlays _rings _stacked _drops _revision _links _undo.
function(ring p frame)
  string(REGEX MATCH "modring frame ${frame}: overlays ([0-9]+) skipped [0-9]+ rings ([0-9]+) stacked ([0-9]+) drops ([0-9]+) revision ([0-9]+) links ([0-9]+) undo ([0-9]+)" m "${out}")
  if(m STREQUAL "")
    message(FATAL_ERROR "no modring report at frame ${frame}\n${out}")
  endif()
  set(g 0)
  foreach(i overlays rings stacked drops revision links undo)
    math(EXPR g "${g} + 1")
    set(${p}_${i} "${CMAKE_MATCH_${g}}" PARENT_SCOPE)
  endforeach()
endfunction()
macro(check2 msg)
  if(${ARGN})
    message(STATUS "ok - ${msg}")
  else()
    message(STATUS "FAIL - ${msg}")
    math(EXPR failures "${failures} + 1")
  endif()
endmacro()
set(failures 0)
macro(rect n)
  string(REGEX MATCH "gsfdemo rect ${n} ([0-9]+)[.0-9]* ([0-9]+)[.0-9]* ([0-9]+)[.0-9]* ([0-9]+)" _m "${out}")
  set(${n}_x0 "${CMAKE_MATCH_1}")
  set(${n}_y0 "${CMAKE_MATCH_2}")
  set(${n}_x1 "${CMAKE_MATCH_3}")
  set(${n}_y1 "${CMAKE_MATCH_4}")
  if(_m STREQUAL "")
    foreach(_c x0 y0 x1 y1)
      set(${n}_${_c} 0)
    endforeach()
  endif()
  math(EXPR ${n}_cx "(${${n}_x0} + ${${n}_x1}) / 2")
  math(EXPR ${n}_cy "(${${n}_y0} + ${${n}_y1}) / 2")
endmacro()

# ---- where things are
run(map 26 "6 gsfdemo on\n20 knobs\n21 macros\n22 modring\n23 gsfdemo\n" --chan 1:misc)
string(REGEX MATCH "macros frame [0-9]+: drawn [^\n]*\n  knob 0 [^\n]*\n  knob 1 [^\n]*\n  knob 2 ([0-9]+) ([0-9]+)" mm "${out}")
set(k2x "${CMAKE_MATCH_1}")
math(EXPR k2y "${CMAKE_MATCH_2} + 28")  # the macro's name, under its knob
rect(knob)
rect(choice)
check2("the macro and the GSF knob and choice are drawn (${k2x},${k2y}; knob ${knob_cx},${knob_cy}; choice ${choice_x0}..${choice_x1})"
       k2x GREATER 0 AND knob_cx GREATER 0 AND choice_x1 GREATER choice_x0)
ring(m 22)
set(links0 ${m_links})
math(EXPR segX "${choice_x0} + 8")

# ---- 1. drop targets while the macro is dragged, with and without the window
foreach(shown on off)
  run(drag_${shown} 40 "6 gsfdemo ${shown}\n20 move ${k2x} ${k2y}\n22 down 0\n24 move ${k2x} 880\n26 move 900 400\n28 move 900 400\n30 modring\n32 up 0\n" --chan 1:misc)
  ring(d_${shown} 30)
endforeach()
check2("the GSF controls offer drops while the macro is dragged (${d_on_drops} with the window, ${d_off_drops} without)" d_on_drops GREATER d_off_drops)

# ---- 2. drop on the GSF knob, then undo
run(knobdrop 60 "6 gsfdemo on\n20 move ${k2x} ${k2y}\n22 down 0\n24 move ${k2x} 880\n26 move 700 300\n28 move ${knob_cx} ${knob_cy}\n30 move ${knob_cx} ${knob_cy}\n\
32 up 0\n38 modring\n40 modring links\n42 undo\n46 modring\n50 modring\n" --chan 1:misc)
ring(k 38)
ring(u 46)
math(EXPR l1 "${links0} + 1")
check2("dropping the macro on the GSF knob links it (${links0} -> ${k_links} links)" k_links EQUAL l1)
string(REGEX MATCH "  link macro [^\n]*" ml "${out}")
check2("as one undo step, and undo takes it back (${u_links} links)" u_links EQUAL links0)
check2("at rest the knob shows rings (${k_rings})" k_rings GREATER 0)

# ---- 3. drop on a GSF choice segment
run(choicedrop 50 "6 gsfdemo on\n20 move ${k2x} ${k2y}\n22 down 0\n24 move ${k2x} 880\n26 move 400 300\n28 move ${segX} ${choice_cy}\n30 move ${segX} ${choice_cy}\n\
32 up 0\n38 modring\n" --chan 1:misc)
ring(c 38)
check2("dropping the macro on a GSF choice segment links it (${links0} -> ${c_links})" c_links EQUAL l1)

if(failures GREATER 0)
  message(FATAL_ERROR "${failures} failure(s)")
endif()
