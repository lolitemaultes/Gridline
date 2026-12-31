# Gridline - K-505 (GitHub #49): a Kerf loop sent to Seltmann, in the real app (hidden, isolated
# config, dummy audio).
#   1. A loop is dropped into Kerf; once it is sliced, Kerf's Tools menu > Send to Seltmann.
#   2. The rack has a Seltmann channel right after Kerf; the project, saved, holds it with Kerf's
#      loop and one region per Kerf region, each starting where Kerf's does (Kerf's own trace lists
#      its starts); Kerf still holds its loop (gridline_test_seltmann_kerf sent).
#   3. One undo takes the Seltmann channel away again.
#   cmake -DAPP=<gridline-app> -DSELT=<gridline_test_seltmann> -DTESTBIN=<gridline_test_seltmann_kerf> -DOUT=<dir> -P k505_kerf_seltmann_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/cfg")
execute_process(COMMAND "${SELT}" writeloop "${OUT}/Break 96.wav" RESULT_VARIABLE rc)
if(NOT rc EQUAL 0 OR NOT EXISTS "${OUT}/Break 96.wav")
  message(FATAL_ERROR "FAIL: could not write the synthetic break (${rc})")
endif()
set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/cfg")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_KERF_TRACE} "1")

function(run tag frames script)
  file(WRITE "${OUT}/${tag}.txt" "${script}")
  execute_process(COMMAND "${APP}" --hidden --no-ui-sounds --no-update-check --size 1440x900 --frames ${frames} --fixed-dt 16
                          --screenshot "${OUT}/${tag}.ppm" --dev-input "${OUT}/${tag}.txt" ${ARGN}
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 280)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${tag}: gridline-app failed (${rc}): ${err}\n${out}")
  endif()
  file(WRITE "${OUT}/${tag}.log" "${out}")
  set(${tag}_out "${out}" PARENT_SCOPE)
endfunction()

function(check msg)
  if(NOT (${ARGN}))
    message(FATAL_ERROR "FAIL: ${msg}")
  endif()
  message(STATUS "ok - ${msg}")
endfunction()

# Where Kerf's drop zone and its Tools menu are (an empty Kerf).
run(empty 40 "30 channels\n" --plugin gl.slicer)
string(REGEX MATCHALL "kerf-ui:[^\n]*" kl "${empty_out}")
list(LENGTH kl n)
check("kerf: the editor reports its places" n GREATER 0)
math(EXPR i "${n} - 1")
list(GET kl ${i} l)
if(NOT l MATCHES " dropzone=([0-9]+),([0-9]+),([0-9]+),([0-9]+)")
  message(FATAL_ERROR "FAIL: no drop zone: ${l}")
endif()
math(EXPR zx "(${CMAKE_MATCH_1} + ${CMAKE_MATCH_3}) / 2")
math(EXPR zy "(${CMAKE_MATCH_2} + ${CMAKE_MATCH_4}) / 2")
if(l MATCHES " menu_tools=([0-9]+),([0-9]+),([0-9]+),([0-9]+)")
  math(EXPR tx "(${CMAKE_MATCH_1} + ${CMAKE_MATCH_3}) / 2")
  math(EXPR ty "(${CMAKE_MATCH_2} + ${CMAKE_MATCH_4}) / 2")
elseif(l MATCHES " menu_regions=([0-9]+),([0-9]+),([0-9]+),([0-9]+)")  # (a build that does not report it: the menu left of Regions)
  math(EXPR tx "${CMAKE_MATCH_1} - 12")
  math(EXPR ty "(${CMAKE_MATCH_2} + ${CMAKE_MATCH_4}) / 2")
else()
  message(FATAL_ERROR "FAIL: no Tools menu: ${l}")
endif()

run(send 200 "10 dragenter ${zx} ${zy} \"${OUT}/Break 96.wav\"
42 dragmove ${zx} ${zy}
44 dragmove ${zx} ${zy}
46 drop
60 waitfor kerf-regions 120
62 waitfor never-reported 1
70 move ${tx} ${ty}
72 down 0
73 up 0
78 atitem \"Send to Seltmann\"
80 down 0
81 up 0
96 waitfor never-reported 1
100 channels
102 shot \"${OUT}/sent.ppm\"
104 save \"${OUT}/sent.gridline\"
120 undo
126 channels
" --plugin gl.slicer)
check("kerf: the dropped loop is loaded and sliced" send_out MATCHES "waitfor kerf-regions: reached")
check("kerf: the Tools menu has Send to Seltmann" NOT send_out MATCHES "atitem frame [0-9]+: \"Send to Seltmann\" not shown")
# Kerf's region starts, as its trace lists them (the last line before the send)
string(REGEX MATCHALL "kerf-ui:[^\n]* starts=[0-9,]+" kl "${send_out}")
list(LENGTH kl n)
check("kerf: the trace lists its regions" n GREATER 0)
math(EXPR i "${n} - 1")
list(GET kl ${i} l)
string(REGEX MATCH " starts=([0-9,]+)" _ "${l}")
set(starts "${CMAKE_MATCH_1}")
string(REPLACE "," ";" startList "${starts}")
list(LENGTH startList nStarts)
check("kerf: the loop has several regions (${nStarts})" nStarts GREATER 2)
# the channel dumps: after the send, then after the undo
string(FIND "${send_out}" "save frame" savedAt)
check("the project was saved" savedAt GREATER -1)
string(SUBSTRING "${send_out}" 0 ${savedAt} beforeSave)
string(SUBSTRING "${send_out}" ${savedAt} -1 afterSave)
check("the rack has a Seltmann channel after the send" beforeSave MATCHES "\n  channel [0-9]+ [^\n]*type gl\\.seltmann")
check("one undo takes the Seltmann channel away" NOT afterSave MATCHES "\n  channel [0-9]+ [^\n]*type gl\\.seltmann")
check("the project saved" send_out MATCHES "save frame [0-9]+: saved")
execute_process(COMMAND "${TESTBIN}" sent "${OUT}/sent.gridline" "${starts}" RESULT_VARIABLE rc OUTPUT_VARIABLE sent ERROR_VARIABLE serr)
message(STATUS "${sent}")
check("the saved Seltmann channel follows Kerf, holds its loop and starts every region where Kerf does (${starts})" rc EQUAL 0)
message(STATUS "k505: Kerf > Tools > Send to Seltmann makes a Seltmann channel with Kerf's regions; one undo takes it back")
