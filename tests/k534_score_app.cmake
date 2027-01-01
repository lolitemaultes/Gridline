# Gridline - K-534: the Score editor stays in Studio and the Tracker after Smooth's panels go.
#   The Score editor's home is a part in every layout (homes row N15): floating in Studio, a page in the
#   Tracker. Shared ways in (a zone key, a workspace, a dock plan, "layout open") open it by its window
#   flag in any layout. For Studio and the Tracker the app opens it, and checks:
#     1. it is drawn where its home says;
#     2. it answers on the 1/16 grid, Select tool (its state as the part draws it);
#     3. its clef and grid switches apply.
#   cmake -DAPP=<gridline-app> -DDEMO=<song> -DOUT=<dir> -P k534_score_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_QUIET_WINDOWS} "1")

function(scoreRun layout extra want)
  set(cfg "${OUT}/${layout}/cfg")
  file(MAKE_DIRECTORY "${cfg}/gridline" "${cfg}/home")
  set(ENV{GRIDLINE_CONFIG_HOME} "${cfg}")
  set(ENV{HOME} "${cfg}/home")
  file(WRITE "${cfg}/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true, \"ui.layout\": \"${layout}\"}}\n")
  file(WRITE "${OUT}/${layout}/input.txt" "5 toasts clear
10 layout open Score
${extra}16 parts score state
18 parts score clef treble
19 parts score quant 8
22 parts score state
24 parts score clef bass
25 parts score quant 4
28 parts score state
30 layout where Score
")
  configure_file("${DEMO}" "${OUT}/${layout}/song.gridline.json" COPYONLY)
  execute_process(COMMAND "${APP}" "${OUT}/${layout}/song.gridline.json" --hidden --no-ui-sounds --layout ${layout}
                          --size 1440x900 --dev-input "${OUT}/${layout}/input.txt" --fixed-dt 16 --frames 40
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 180)
  file(WRITE "${OUT}/${layout}/run.log" "${out}\n---- stderr ----\n${err}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "FAIL: ${layout}: gridline-app failed (${rc})")
  endif()
  if(NOT out MATCHES "where Score layout ${layout} drawn 1 ${want}")
    message(FATAL_ERROR "FAIL: ${layout}: the Score editor is not drawn where its home says (${want}):\n${out}")
  endif()
  message(STATUS "ok - ${layout}: the Score editor is drawn (${want})")
  string(REGEX MATCHALL "score clef [0-9] quant [0-9] tool [0-9] rendered [0-9]+ sel [0-9]+" states "${out}")
  list(LENGTH states n)
  if(NOT n EQUAL 3)
    message(FATAL_ERROR "FAIL: ${layout}: the Score editor answered ${n} of 3 state asks:\n${out}")
  endif()
  list(GET states 0 s0)
  list(GET states 1 s1)
  list(GET states 2 s2)
  if(NOT s0 MATCHES "^score clef [0-9] quant 2 tool 0 ")
    message(FATAL_ERROR "FAIL: ${layout}: the Score editor does not start on the 1/16 grid with the Select tool: ${s0}")
  endif()
  message(STATUS "ok - ${layout}: the Score editor starts on the 1/16 grid, Select tool (${s0})")
  if(NOT s1 MATCHES "^score clef 0 quant 1 " OR NOT s2 MATCHES "^score clef 1 quant 0 ")
    message(FATAL_ERROR "FAIL: ${layout}: clef / grid switches did not apply: ${s1} | ${s2}")
  endif()
  message(STATUS "ok - ${layout}: clef and grid switches apply")
endfunction()

scoreRun(studio "" "docked 0")
scoreRun(tracker "12 tracker page Score\n" "docked [01] region tracker\\.pages")
message(STATUS "ok - K-534 Score editor in Studio and the Tracker")
