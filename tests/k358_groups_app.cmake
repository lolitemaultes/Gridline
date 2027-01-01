# Gridline - K-358 R2: record groups in the real app (hidden, isolated config and HOME, SDL's dummy audio).
# Mixer tracks 1-3 are the group "Vox" with Arm together on (set through the assistant's patch tool).
#   1. Studio, the Record window's Inputs page: the group's arm button, by the real pointer, arms tracks 1-3 (and
#      nothing else); again, disarms them; Ctrl+Z after arming takes the whole group back in one step;
#   2. with track 2 record safe, the button arms 1 and 3 and leaves 2 off;
#   3. the collapsed group's strip in the mixer has the same arm button: by the pointer it arms the group;
#   4. the Tracker: the Inputs page's group arm button arms the group.
#   cmake -DAPP=<gridline-app> -DOUT=<dir> -P k358_groups_app.cmake
cmake_minimum_required(VERSION 3.18)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")

set(failures 0)
set(passes 0)
macro(check ok msg)
  cmake_language(EVAL CODE "if(${ok})\n set(_ok 1)\nelse()\n set(_ok 0)\nendif()")
  if(_ok)
    math(EXPR passes "${passes} + 1")
    message(STATUS "ok - ${msg}")
  else()
    math(EXPR failures "${failures} + 1")
    message(STATUS "FAIL - ${msg}")
  endif()
endmacro()
# armed(<var> <frame>): the armed mixer indices printed by "armstate" at that frame ("1,2,3"; "" none)
function(armed var frame)
  set(r "")
  string(FIND "${out}" "armstate frame ${frame}:" at)
  if(at GREATER_EQUAL 0)
    string(SUBSTRING "${out}" ${at} -1 rest)
    string(FIND "${rest}" "\n" first)
    math(EXPR from "${first} + 1")
    string(SUBSTRING "${rest}" ${from} -1 rest)
    string(REPLACE "\n" ";" lines "${rest}")
    foreach(l IN LISTS lines)
      if(NOT l MATCHES "^  arm ([0-9]+) armed ([01])")
        break()
      endif()
      if(CMAKE_MATCH_2 STREQUAL "1")
        list(APPEND r "${CMAKE_MATCH_1}")
      endif()
    endforeach()
  endif()
  string(REPLACE ";" "," r "${r}")
  set(${var} "${r}" PARENT_SCOPE)
endfunction()

# run(<tag> <layout> <script> [app args...])
function(run tag layout script)
  set(cfg "${OUT}/cfg_${tag}")
  file(REMOVE_RECURSE "${cfg}")
  file(MAKE_DIRECTORY "${cfg}/gridline" "${cfg}/home")
  file(WRITE "${cfg}/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layout\": \"${layout}\", \"keys.profile\": \"${layout}\", \"ui.menuStyle\": \"${layout}\"}}\n")
  set(ENV{GRIDLINE_CONFIG_HOME} "${cfg}")
  set(ENV{HOME} "${cfg}/home")
  file(WRITE "${OUT}/${tag}.txt" "${script}")
  execute_process(COMMAND "${APP}" --hidden --no-ui-sounds --no-update-check --fixed-dt 16 ${ARGN} --dev-input "${OUT}/${tag}.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE err TIMEOUT 300)
  file(WRITE "${OUT}/${tag}.log" "${o}\n${err}")
  file(REMOVE_RECURSE "${cfg}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${tag}: gridline-app failed (${rc}): ${err}\n${o}")
  endif()
  set(out "${o}" PARENT_SCOPE)
endfunction()

set(seed "\
4 mcp call patch {'path': 'mixer/1', 'set': {'group': 'Vox', 'groupArm': true}}
5 mcp call patch {'path': 'mixer/2', 'set': {'group': 'Vox', 'groupArm': true}}
6 mcp call patch {'path': 'mixer/3', 'set': {'group': 'Vox', 'groupArm': true}}
8 toasts clear
")

# ---- 1-3: Studio ----
run(studio studio "${seed}\
10 recmore window 4
18 sdlat grparm
20 down 0
21 up 0
26 armstate
28 sdlat grparm
30 down 0
31 up 0
36 armstate
38 sdlat grparm
40 down 0
41 up 0
46 armstate
48 palette run cmd:edit.undo
56 armstate
58 mcp call patch {'path': 'mixer/2', 'set': {'recordSafe': true}}
62 sdlat grparm
64 down 0
65 up 0
70 armstate
72 sdlat grparm
74 down 0
75 up 0
80 quit discard
" --size 1440x900 --frames 84)
armed(a26 26)
check("\"${a26}\" STREQUAL \"1,2,3\"" "1: the Inputs page's group arm button arms tracks 1-3 [${a26}]")
armed(a36 36)
check("\"${a36}\" STREQUAL \"\"" "1: again: disarms them [${a36}]")
armed(a46 46)
armed(a56 56)
check("\"${a46}\" STREQUAL \"1,2,3\" AND \"${a56}\" STREQUAL \"\"" "1: one Ctrl+Z takes the whole group back [${a46} / ${a56}]")
armed(a70 70)
check("\"${a70}\" STREQUAL \"1,3\"" "2: track 2 record safe: 1 and 3 armed, 2 stays off [${a70}]")

# ---- 3: the collapsed group's strip in Studio's mixer ----
run(strip studio "${seed}\
9 mcp call patch {'path': 'mixer/1', 'set': {'groupFolded': true}}
10 mcp call patch {'path': 'mixer/2', 'set': {'groupFolded': true}}
11 mcp call patch {'path': 'mixer/3', 'set': {'groupFolded': true}}
20 sdlat grparm
22 down 0
23 up 0
28 armstate
32 quit discard
" --size 1440x900 --frames 36)
armed(s28 28)
check("\"${s28}\" STREQUAL \"1,2,3\"" "3: the collapsed group strip's arm button arms the group [${s28}]")

# ---- 4: Tracker ----
run(tracker tracker "${seed}\
10 recmore window 4
18 sdlat grparm
20 down 0
21 up 0
26 armstate
30 quit discard
" --size 1440x900 --frames 34)
armed(t26 26)
check("\"${t26}\" STREQUAL \"1,2,3\"" "4: the Tracker's Inputs page group arm button arms the group [${t26}]")

message(STATUS "${passes} passed, ${failures} failed")
if(failures GREATER 0)
  message(FATAL_ERROR "FAIL: ${failures} checks failed (logs in ${OUT})")
endif()
