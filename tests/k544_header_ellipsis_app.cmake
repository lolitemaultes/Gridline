# Gridline - K-544 (coordinator 12-18): no editor's header word is cut to fit. The layout audit draws every editor as
# it opens at width x1 (hidden window, isolated config and HOME, SDL's dummy audio) and lists in header_ellipsis.tsv
# each text a fit helper shortened with an ellipsis (U+2026) in the editor's top band (the first 40 px: its header-row
# items or its own title band). Any row fails (fail-first: Transient's "Effect…", Acid's "Sequen…", Chorus's "WetO…",
# Folio's "Autogli…", Warm Trio's "Ring1…", Junction's cable filters). No baseline.
#   cmake -DAPP=<gridline-app> -DDEMO=<song.gridline.json> -DOUT=<dir> -P k544_header_ellipsis_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/cfg/home")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")
set(ENV{GRIDLINE_AUDIT_NOMARK} "1")
set(ENV{GRIDLINE_AUDIT_ONE_WIDTH} "1")
set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/cfg")
set(ENV{HOME} "${OUT}/cfg/home")
file(READ "${DEMO}" demo)
file(WRITE "${OUT}/fixture.gridline.json" "${demo}")
execute_process(COMMAND "${APP}" "${OUT}/fixture.gridline.json" --hidden --no-ui-sounds --no-update-check --size 2600x1700 --frames 600000
                        --hide playlist --hide browser --hide piano --hide mixer --hide rack --layout-audit "${OUT}"
                WORKING_DIRECTORY "${OUT}" RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 1500)
file(WRITE "${OUT}/run.out" "${out}\n${err}")
string(REGEX MATCH "layout audit: ([0-9]+) editors" _ "${err}")
set(editors "${CMAKE_MATCH_1}")
string(REGEX MATCH "header ellipsis \\(width x1\\): ([0-9]+) in ([0-9]+) editors" line "${err}")
if(NOT rc EQUAL 0 OR line STREQUAL "" OR NOT EXISTS "${OUT}/header_ellipsis.tsv")
  message(FATAL_ERROR "gridline-app failed (${rc}) or wrote no header ellipsis report (${OUT}/run.out)")
endif()
if(editors LESS 180)
  message(FATAL_ERROR "the layout audit drew ${editors} editors, fewer than every editor")
endif()
message(STATUS "K-544 header ellipsis: ${line} (${editors} editors drawn)")
file(STRINGS "${OUT}/header_ellipsis.tsv" rows)
if(rows)
  list(JOIN rows "\n  " msg)
  message(FATAL_ERROR "K-544: header words cut to fit (type, x,y w x h, text):\n  ${msg}")
endif()
