# Gridline - the overlap crawl (k539_overlap_crawl_app.cmake) over the editors whose own windows once took its clicks:
# Voltage Out and Voltage In open "Voltage calibration", which stayed open over the Clock after them; Notes draws its
# insert menu as a window of its own, which counted as foreign. No click may be taken by the calibration window, and
# none in Notes by any window. (Clicks that miss because an editor got shorter are the full crawl's to check.)
# The wait for an editor to settle after a change of page is not guarded here: these four never change size under a planned
# click. Plasma's crawl guards it (without the wait 24 of its clicks are lost, and a lost click fails the crawl test).
#   cmake -DAPP=<gridline-app> -DDEMO=<song.gridline.json> -DOUT=<dir> -P k629_crawl_windows_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/cfg/home")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")
set(ENV{GRIDLINE_AUDIT_NOMARK} "1")
set(ENV{GRIDLINE_AUDIT_ONE_WIDTH} "1")
set(ENV{GRIDLINE_OVERLAP_CRAWL} "1")
set(ENV{GRIDLINE_AUDIT_ONLY} "gl.cvctl,gl.cvin,gl.clock,gl.notes")
set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/cfg")
set(ENV{HOME} "${OUT}/cfg/home")
file(READ "${DEMO}" demo)
file(WRITE "${OUT}/fixture.gridline.json" "${demo}")
execute_process(COMMAND "${APP}" "${OUT}/fixture.gridline.json" --hidden --no-ui-sounds --size 2600x1700 --frames 600000
                        --screenshot "${OUT}/last.ppm" --hide playlist --hide browser --hide piano --hide mixer --hide rack
                        --layout-audit "${OUT}" --binding-crawl
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 800)
file(WRITE "${OUT}/run.out" "${out}\n${err}")
file(REMOVE "${OUT}/last.ppm")
if(NOT err MATCHES "overlap crawl: 4 editors" OR NOT EXISTS "${OUT}/crawl_windows.tsv")
  message(FATAL_ERROR "the crawl of the four editors did not finish (exit ${rc}); see ${OUT}/run.out")
endif()
file(READ "${OUT}/crawl_windows.tsv" rows)
if(NOT rows MATCHES "gl\\.cv(ctl|in)\t[0-9]+\topened window\t[^\n]*Voltage calibration")
  message(FATAL_ERROR "the crawl no longer opens the calibration window, so this checks nothing: ${OUT}/crawl_windows.tsv")
endif()
string(REGEX MATCHALL "gl\\.clock\t[0-9]+\ttaken by\t[^\n]*Voltage calibration" clock "${rows}")
string(REGEX MATCHALL "gl\\.notes\t[0-9]+\ttaken by[^\n]*" notes "${rows}")
list(LENGTH clock nClock)
list(LENGTH notes nNotes)
message(STATUS "lost clicks: Clock ${nClock} to the calibration window, Notes ${nNotes}")
if(nClock GREATER 0 OR nNotes GREATER 0)
  message(FATAL_ERROR "a window took clicks meant for an editor: ${OUT}/crawl_windows.tsv")
endif()
