# Gridline - K-358 R3: record setups in the real app (hidden, isolated config and HOME, SDL's dummy audio).
# Mixer tracks 1 and 2 armed with inputs (set through the assistant's patch tool).
#   1. Studio, the Record window's Inputs page, by the real pointer: "Save the current setup..." opens a name field with
#      "Setup 1"; Enter saves it (two tracks armed);
#   2. with tracks 1-2 disarmed and track 3 armed, the setup's Recall arms 1 and 2 and disarms 3; one Ctrl+Z undoes it;
#   3. Delete removes the setup;
#   4. the Tracker: the same page saves and recalls.
#   cmake -DAPP=<gridline-app> -DOUT=<dir> -P k358_recsets_app.cmake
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
function(line var frame prefix)
  set(r "")
  string(REGEX MATCH "${prefix} frame ${frame}:[^\n]*" r "${out}")
  set(${var} "${r}" PARENT_SCOPE)
endfunction()
# armed(<var> <frame>): the armed mixer indices printed by "armstate" ("1,2"; "" none)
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

# crowdfree(<var> <recallx list> <log> <crowd tsv>): the Record window's crowd findings (CrowdCheck, --align-audit) on the
# rows whose Recall starts at one of the reported screen x: a row's finding starts at its Recall, or shares its y.
function(crowdfree var xs log tsv)
  set(r "")
  if(NOT log MATCHES "dialogfit window \"recordwindow[^\"]*\" pos (-?[0-9]+)[.0-9]*,")
    set(${var} "no Record window" PARENT_SCOPE)
    return()
  endif()
  math(EXPR wx "${CMAKE_MATCH_1}" OUTPUT_FORMAT DECIMAL)
  if(NOT EXISTS "${tsv}")
    set(${var} "no crowd list" PARENT_SCOPE)
    return()
  endif()
  file(STRINGS "${tsv}" rows)
  set(ys "")
  foreach(x IN LISTS xs)
    math(EXPR rx "${x} - ${wx}")
    foreach(row IN LISTS rows)
      if(row MATCHES "^Record###recordwindow\tcrowd\t[^\t]+\t${rx},([0-9]+) ")
        list(APPEND ys "${CMAKE_MATCH_1}")
      endif()
    endforeach()
  endforeach()
  foreach(y IN LISTS ys)
    foreach(row IN LISTS rows)
      if(row MATCHES "^Record###recordwindow\tcrowd\t[^\t]+\t[0-9]+,${y} ")
        string(REPLACE "\t" " " row "${row}")
        list(APPEND r "${row}")
      endif()
    endforeach()
  endforeach()
  list(REMOVE_DUPLICATES r)
  set(${var} "${r}" PARENT_SCOPE)
endfunction()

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
4 mcp call patch {'path': 'mixer/1', 'set': {'armed': true, 'input': 0}}
5 mcp call patch {'path': 'mixer/2', 'set': {'armed': true, 'input': 2}}
8 toasts clear
10 recmore window 4
")
set(save "\
18 atitem \"Save the current setup...\"
20 down 0
21 up 0
26 key enter
32 recsets
34 mcp call patch {'path': 'mixer/1', 'set': {'armed': false}}
35 mcp call patch {'path': 'mixer/2', 'set': {'armed': false}}
36 mcp call patch {'path': 'mixer/3', 'set': {'armed': true, 'input': 1}}
40 atitem \"Recall\"
42 down 0
43 up 0
48 armstate
")

# ---- 1-3: Studio ----
run(studio studio "${seed}${save}\
50 palette run cmd:edit.undo
58 armstate
60 atitem \"Delete\"
62 down 0
63 up 0
68 recsets
72 quit discard
" --size 1440x900 --frames 76)
line(r32 32 recsets)
check("\"${r32}\" MATCHES \"^recsets frame 32: .Setup 1.:2 recallx\"" "1: Save the current setup... then Enter saves Setup 1 with two tracks armed [${r32}]")
armed(a48 48)
check("\"${a48}\" STREQUAL \"1,2\"" "2: Recall arms tracks 1 and 2 and disarms 3 [${a48}]")
armed(a58 58)
check("\"${a58}\" STREQUAL \"3\"" "2: one Ctrl+Z undoes the recall [${a58}]")
line(r68 68 recsets)
check("\"${r68}\" MATCHES \" none recallx\"" "3: Delete removes the setup [${r68}]")

# ---- 4: Tracker ----
run(tracker tracker "${seed}${save}\
52 quit discard
" --size 1440x900 --frames 56)
line(t32 32 recsets)
check("\"${t32}\" MATCHES \"^recsets frame 32: .Setup 1.:2 recallx\"" "4: the Tracker saves Setup 1 [${t32}]")
armed(t48 48)
check("\"${t48}\" STREQUAL \"1,2\"" "4: and recalls it [${t48}]")

# ---- 5: the setups' rows line up (review fix): "2 tracks armed" and "1 track armed" rows' Recall at the same x ----
foreach(sc 1 2)
  math(EXPR w "1440 * ${sc}")
  math(EXPR h "900 * ${sc}")
  run(align${sc} studio "${seed}\
18 atitem \"Save the current setup...\"
20 down 0
21 up 0
26 key enter
28 mcp call patch {'path': 'mixer/2', 'set': {'armed': false}}
30 atitem \"Save the current setup...\"
32 down 0
33 up 0
38 key enter
44 recsets
48 quit discard
" --size ${w}x${h} --ui-scale ${sc} --frames 52)
  line(ra 44 recsets)
  set(xs "")
  if(ra MATCHES "recallx ([0-9]+) ([0-9]+)$")
    set(xs "${CMAKE_MATCH_1} ${CMAKE_MATCH_2}")
  endif()
  check("NOT \"${xs}\" STREQUAL \"\" AND \"${CMAKE_MATCH_1}\" STREQUAL \"${CMAKE_MATCH_2}\"" "5: ui scale ${sc}: both setups' Recall buttons start at the same x [${ra}]")
endforeach()

# ---- 6: CrowdCheck (K-544): Recall, Rename... and Delete keep the 8 px group gap on every setups row (review fix) ----
foreach(lay studio tracker)
  run(crowd_${lay} ${lay} "${seed}\
18 atitem \"Save the current setup...\"
20 down 0
21 up 0
26 key enter
28 mcp call patch {'path': 'mixer/2', 'set': {'armed': false}}
30 atitem \"Save the current setup...\"
32 down 0
33 up 0
38 key enter
40 toasts clear
42 move 3 3
44 recsets
46 dialogfit
" --size 1440x900 --frames 52 --align-audit "${OUT}/crowd_${lay}.tsv" --screenshot "${OUT}/crowd_${lay}.ppm")  # (the audit runs on the shot frame)
  line(rc 44 recsets)
  set(xs "")
  if(rc MATCHES "recallx ([0-9]+) ([0-9]+)$")
    set(xs "${CMAKE_MATCH_1};${CMAKE_MATCH_2}")
  endif()
  crowdfree(cf "${xs}" "${out}" "${OUT}/crowd_${lay}.tsv.crowd.tsv")
  check("NOT \"${xs}\" STREQUAL \"\" AND \"${cf}\" STREQUAL \"\"" "6: ${lay}: no crowded buttons on the setups rows [${cf}]")
endforeach()

# ---- 7: a name another setup has: a warning, not a success ----
run(samename studio "${seed}\
18 atitem \"Save the current setup...\"
20 down 0
21 up 0
26 key enter
30 atitem \"Save the current setup...\"
32 down 0
33 up 0
38 key enter
44 toasts clear
46 atitem \"Rename...\"
48 down 0
49 up 0
56 text \"Setup 1\"
60 key enter
66 toasts list
70 quit discard
" --size 1440x900 --frames 74)
string(REGEX MATCH "toasts frame 66: 1[^\n]*\n[^\n]*" n "${out}")
string(REGEX REPLACE "^[^\n]*\n *" "" n "${n}")
check("\"${n}\" STREQUAL \"toast warning: Another record setup has that name\"" "7: a name another setup has: a warning [${n}]")

message(STATUS "${passes} passed, ${failures} failed")
if(failures GREATER 0)
  message(FATAL_ERROR "FAIL: ${failures} checks failed (logs in ${OUT})")
endif()
