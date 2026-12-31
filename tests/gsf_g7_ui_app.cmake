# Gridline - GSF G7 (K-530): the reference client. The dev "GSF controls" window (gsfdemo) uses every GSF piece
# together (G1 controls, G3 command, G4 canvas, G6 knob); an assistant drives it by GSF path through the app's
# assistant bridge (the same calls as MCP), in the real app (hidden, isolated config and HOME, SDL's dummy audio):
#   1. ui_controls lists the window's controls by path, with kind, value, text and a choice's options;
#   2. ui_set sets a choice (by value, then by option label), the [Off | On] pair and the knob, each as ONE undo step;
#   3. one undo takes the last set back; a lamp, an unknown path and an unknown option are refused (nothing changes);
#   4. the window's G3 command runs through run_command gsf:<path> in the same session;
#   5. once the window is shut, ui_controls says nothing is named.
#   cmake -DAPP=<gridline-app> -DDEMO=<song.gridline.json> -DOUT=<dir> -P gsf_g7_ui_app.cmake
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
file(WRITE "${OUT}/in.txt" "4 typing off\n6 gsfdemo on\n8 gsfdemo\n10 mcp call ui_controls {'path': 'gsfDemo'}\n\
12 mcp call ui_set {'path': 'gsfDemo/wave', 'value': 0}\n14 gsfdemo\n16 mcp call ui_set {'path': 'gsfDemo/mute', 'value': true}\n18 gsfdemo\n\
20 mcp call ui_set {'path': 'gsfDemo/width', 'value': 0.5}\n22 mcp call ui_controls {'path': 'gsfDemo/width'}\n\
24 mcp call ui_set {'path': 'gsfDemo/wave', 'option': '1+2+3+4'}\n26 gsfdemo\n28 undo\n30 gsfdemo\n\
32 mcp call ui_set {'path': 'gsfDemo/muted', 'value': false}\n34 mcp call ui_set {'path': 'gsfDemo/nothing', 'value': 1}\n\
36 mcp call ui_set {'path': 'gsfDemo/wave', 'option': 'Nope'}\n38 gsfdemo\n40 mcp call run_command {'id': 'gsf:gsfDemo/reset'}\n42 gsfdemo\n\
44 gsfdemo off\n48 mcp call ui_controls {'path': 'gsfDemo'}\n")
execute_process(COMMAND "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size 1440x900 --layout studio
                        --frames 52 --dev-input "${OUT}/in.txt"
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 180)
file(WRITE "${OUT}/run.log" "${out}\n---- stderr ----\n${err}")
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "gridline-app failed (${rc}): ${err}")
endif()
set(failures 0)
macro(check msg)
  if(${ARGN})
    message(STATUS "ok - ${msg}")
  else()
    message(STATUS "FAIL - ${msg}")
    math(EXPR failures "${failures} + 1")
  endif()
endmacro()
macro(state p f)
  string(REGEX MATCH "gsfdemo frame ${f}: shown [01] choice (-?[0-9]+) of [0-9]+ \\([^)]*\\) mute ([01]) undo ([0-9]+)" _m "${out}")
  set(${p}_choice "${CMAKE_MATCH_1}")
  set(${p}_mute "${CMAKE_MATCH_2}")
  set(${p}_undo "${CMAKE_MATCH_3}")
  if(_m STREQUAL "")
    set(${p}_choice -1)
    set(${p}_mute -1)
    set(${p}_undo -1)
  endif()
endmacro()
string(REGEX MATCHALL "MCP RESULT ui_controls [^\n]*" lists "${out}")
string(REGEX MATCHALL "MCP RESULT ui_set [^\n]*" sets "${out}")
string(REGEX MATCHALL "MCP RESULT run_command [^\n]*" runs "${out}")
list(LENGTH lists nl)
list(LENGTH sets ns)
list(LENGTH runs nr)
check("every call replied (${nl} lists, ${ns} sets, ${nr} runs)" nl EQUAL 3 AND ns EQUAL 7 AND nr EQUAL 1)
foreach(v l0 l1 l2 s0 s1 s2 s3 s4 s5 s6 r0)
  set(${v} "")
endforeach()
if(nl EQUAL 3 AND ns EQUAL 7 AND nr EQUAL 1)
  list(GET lists 0 l0)
  list(GET lists 1 l1)
  list(GET lists 2 l2)
  foreach(i 0 1 2 3 4 5 6)
    list(GET sets ${i} s${i})
  endforeach()
  list(GET runs 0 r0)
endif()
# 1. the list
check("ui_controls lists the choice with its options" l0 MATCHES "\"path\":\"gsfDemo/wave" AND l0 MATCHES "\"kind\":\"choice" AND l0 MATCHES "options")
check("... the [Off | On] pair, the power switch, the lamp and the knob"
      l0 MATCHES "gsfDemo/mute" AND l0 MATCHES "gsfDemo/power" AND l0 MATCHES "gsfDemo/muted" AND l0 MATCHES "gsfDemo/width" AND l0 MATCHES "\"total\":5")
check("... as project parameters" l0 MATCHES "\"project\":true" AND NOT l0 MATCHES "\"project\":false")
# 2. sets, one undo step each
state(a 8)
state(b 14)
state(c 18)
state(d 26)
state(e 30)
state(f 38)
state(g 42)
math(EXPR u1 "${a_undo} + 1")
math(EXPR u2 "${a_undo} + 2")
math(EXPR u4 "${a_undo} + 4")
math(EXPR u3 "${a_undo} + 3")
check("the choice set by value (${a_choice} -> ${b_choice}) as one undo step (${a_undo} -> ${b_undo})" a_choice GREATER 0 AND b_choice EQUAL 0 AND b_undo EQUAL u1)
check("the pair set on (mute ${b_mute} -> ${c_mute}), one step (${c_undo})" b_mute EQUAL 0 AND c_mute EQUAL 1 AND c_undo EQUAL u2)
check("the knob set and read back by path" s2 MATCHES "isError.:false" AND l1 MATCHES "gsfDemo/width" AND l1 MATCHES "\"value\":0.5" AND l1 MATCHES "\"total\":1")
check("the choice set by its option label (${d_choice}), one step (${d_undo})" d_choice EQUAL a_choice AND d_undo EQUAL u4)
# 3. undo, refusals
check("one undo takes the last set back (choice ${e_choice}, undo ${e_undo})" e_choice EQUAL 0 AND e_undo EQUAL u3)
check("a lamp is refused as a read-out" s4 MATCHES "read-out")
check("an unknown path is refused" s5 MATCHES "no control at gsfDemo/nothing")
check("an unknown option is refused" s6 MATCHES "not an option")
check("the refusals changed nothing (choice ${f_choice}, mute ${f_mute}, undo ${f_undo})" f_choice EQUAL e_choice AND f_mute EQUAL 1 AND f_undo EQUAL e_undo)
# 4. the part's command, same session
check("run_command gsf:gsfDemo/reset ran (choice ${g_choice}, mute ${g_mute})" r0 MATCHES "ran.:true" AND g_choice EQUAL 0 AND g_mute EQUAL 1)
# 5. shut
check("once the window is shut, nothing is named" l2 MATCHES "no GSF controls were named")
if(failures GREATER 0)
  message(FATAL_ERROR "${failures} failure(s)")
endif()
