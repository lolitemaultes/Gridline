# Gridline - GSF G4 (K-530): the canvas part, in the real app (hidden, isolated config and HOME, SDL's dummy audio).
# The dev "GSF controls" window (gsfdemo) has a canvas, gsfDemo/pad: a drag sets the master's volume (x) and pan (y),
# the wheel nudges the pan, its right-click menu resets both, the volume's handle is a named region. By the real pointer:
#   1. the canvas and its handle are named on their GSF paths (gsfDemo/pad, gsfDemo/pad/handle);
#   2. a drag over many frames (an edit every frame) is ONE undo step, and one undo takes it all back;
#   3. no undo group is left open after the release;
#   4. the wheel over the canvas changes the pan;
#   5. the right-click menu's "Reset the pad" resets both (one step);
#   6. the window shut mid-drag leaves no undo group open (the frame end closes the gesture).
#   cmake -DAPP=<gridline-app> -DDEMO=<song.gridline.json> -DOUT=<dir> -P gsf_g4_canvas_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/cfg/gridline" "${OUT}/home")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")
set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/cfg")
set(ENV{HOME} "${OUT}/home")
file(WRITE "${OUT}/cfg/gridline/settings.json" "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true}}\n")
file(READ "${DEMO}" demo)
file(WRITE "${OUT}/song.gridline.json" "${demo}")
set(failures 0)
function(run tag frames script)
  file(WRITE "${OUT}/${tag}.txt" "${script}")
  execute_process(COMMAND "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size 1440x900 --layout studio
                          --frames ${frames} --dev-input "${OUT}/${tag}.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE e TIMEOUT 180)
  file(WRITE "${OUT}/${tag}.log" "${o}\n---- stderr ----\n${e}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${tag}: gridline-app failed (${rc}): ${e}")
  endif()
  set(out "${o}" PARENT_SCOPE)
  set(err "${e}" PARENT_SCOPE)
endfunction()
macro(check msg)
  if(${ARGN})
    message(STATUS "ok - ${msg}")
  else()
    message(STATUS "FAIL - ${msg}")
    math(EXPR failures "${failures} + 1")
  endif()
endmacro()
# st(<p> <frame>): volume, pan (x1000, whole), open groups and undo position at a report frame
macro(st p f)
  string(REGEX MATCH "gsfdemo frame ${f}: shown [01] choice -?[0-9]+ of [0-9]+ \\([^)]*\\) mute [01] undo ([0-9]+)" _m "${out}")
  set(${p}_undo "${CMAKE_MATCH_1}")
  string(REGEX MATCH "gsfdemo frame ${f}: pad volume (-?[0-9]+)\\.([0-9]+) pan (-?)([0-9]+)\\.([0-9]+) groups ([0-9]+)" _n "${out}")
  set(${p}_vol "${CMAKE_MATCH_1}${CMAKE_MATCH_2}")
  set(${p}_pan "${CMAKE_MATCH_3}${CMAKE_MATCH_4}${CMAKE_MATCH_5}")
  set(${p}_groups "${CMAKE_MATCH_6}")
  if(_m STREQUAL "" OR _n STREQUAL "")
    set(${p}_undo -1)
    set(${p}_vol -1)
    set(${p}_pan -99999)
    set(${p}_groups -1)
  endif()
endmacro()

# ---- 1. names and where the pad is
run(map 22 "4 typing off\n6 gsfdemo on\n8 pathcoverage on\n12 gsfdemo\n14 paths gsfDemo/\n")
foreach(p "gsfDemo/pad" "gsfDemo/pad/handle")
  string(REGEX MATCH "path ${p} at [^\n]*" line "${out}")
  check("${p} is named (${line})" line MATCHES " at ")
endforeach()
string(REGEX MATCH "gsfdemo rect pad ([0-9]+)[.0-9]* ([0-9]+)[.0-9]* ([0-9]+)[.0-9]* ([0-9]+)" _m "${out}")
set(x0 "${CMAKE_MATCH_1}")
set(y0 "${CMAKE_MATCH_2}")
set(x1 "${CMAKE_MATCH_3}")
set(y1 "${CMAKE_MATCH_4}")
check("the pad has a rectangle (${x0},${y0} ${x1},${y1})" x1 GREATER x0 AND y1 GREATER y0)
math(EXPR ax "${x0} + 30")
math(EXPR bx "${x0} + 120")
math(EXPR cx "${x0} + 210")
math(EXPR dx "${x1} - 20")
math(EXPR ty "${y0} + 8")
math(EXPR my "(${y0} + ${y1}) / 2")
math(EXPR by "${y1} - 8")

# ---- 2-5. a drag over many frames, undo, the wheel, the menu
run(drag 70 "4 typing off\n6 gsfdemo on\n10 gsfdemo\n12 move ${ax} ${ty}\n14 down 0\n15 move ${ax} ${ty}\n16 move ${bx} ${my}\n\
17 move ${cx} ${my}\n18 move ${dx} ${by}\n19 move ${dx} ${by}\n20 gsfdemo\n21 up 0\n24 gsfdemo\n26 undo\n28 gsfdemo\n\
30 move ${bx} ${my}\n32 wheel 2\n34 gsfdemo\n36 move ${bx} ${my}\n38 down 1\n39 up 1\n42 atitem \"Reset the pad\"\n44 down 0\n45 up 0\n48 gsfdemo\n")
st(a 10)
st(h 20)
st(b 24)
st(c 28)
st(w 34)
st(r 48)
math(EXPR u1 "${a_undo} + 1")
check("while held, one group is open (${h_groups})" h_groups EQUAL 1)
check("the drag moved the volume and pan (${a_vol} -> ${b_vol}, ${a_pan} -> ${b_pan})" NOT b_vol EQUAL a_vol AND NOT b_pan EQUAL a_pan)
check("the whole drag is one undo step (${a_undo} -> ${b_undo})" b_undo EQUAL u1)
check("no undo group is left open after the release (${b_groups})" b_groups EQUAL 0)
check("one undo takes the whole drag back (vol ${c_vol}, pan ${c_pan})" c_vol EQUAL a_vol AND c_pan EQUAL a_pan)
check("the wheel over the canvas changes the pan (${c_pan} -> ${w_pan})" NOT w_pan EQUAL c_pan)
math(EXPR uw "${w_undo} + 1")
check("the menu's Reset the pad puts the pan to 0 (${r_pan}), one step (${w_undo} -> ${r_undo})" r_pan EQUAL 0 AND r_undo EQUAL uw)

# ---- 6. the window shut mid-drag
run(shut 40 "4 typing off\n6 gsfdemo on\n10 gsfdemo\n12 move ${ax} ${my}\n14 down 0\n16 move ${cx} ${my}\n18 gsfdemo\n20 gsfdemo off\n\
24 gsfdemo\n26 up 0\n28 gsfdemo\n")
st(s 18)
st(t 24)
st(u 28)
check("held, a group is open (${s_groups})" s_groups EQUAL 1)
check("the window shut mid-drag: the frame end closed the gesture (${t_groups} open)" t_groups EQUAL 0)
math(EXPR su1 "${s_undo} + 1")
check("the edits so far are one step (${t_undo})" t_undo EQUAL su1 AND u_groups EQUAL 0)
if(failures GREATER 0)
  message(FATAL_ERROR "${failures} failure(s)")
endif()
