# Gridline - the layout audit's frame clock (GSF G5 (b), coordinator 12-18). With --fixed-dt, --layout-audit makes the
# app clock count frames and the glyph atlas packs the same way (browserui::auditAtlasBeforeFrame), so two audit runs of
# the same binary draw every editor's first page identically, pixel for pixel, except
# the live audio-engine elements listed in tests/audit_live_states.tsv (masked). Fails without the frame clock.
#   cmake -DAPP=<gridline-app> -DPY=<python3> -DSRC=<gridline dir> -DOUT=<dir> -P audit_still_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_AUDIT_FULL} "1")
foreach(r 1 2)
  file(MAKE_DIRECTORY "${OUT}/r${r}/cfg/home")
  set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/r${r}/cfg")
  set(ENV{HOME} "${OUT}/r${r}/cfg/home")
  execute_process(COMMAND "${APP}" --hidden --no-ui-sounds --fixed-dt 16 --layout-audit "${OUT}/r${r}" --size 2600x1700
                          --screenshot "${OUT}/r${r}/frame.ppm" --frames 100000
                  RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE e TIMEOUT 1500)
  file(WRITE "${OUT}/r${r}/run.log" "${o}\n${e}")
  if(NOT EXISTS "${OUT}/r${r}/full")
    message(FATAL_ERROR "audit run ${r} wrote no editor pictures (exit ${rc}); see ${OUT}/r${r}/run.log")
  endif()
endforeach()
execute_process(COMMAND "${PY}" -I "${SRC}/tests/audit_still_check.py" "${OUT}/r1/full" "${OUT}/r2/full" "${SRC}/tests/audit_live_states.tsv"
                RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE e)
message(STATUS "${o}${e}")
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "two audit runs of the same binary differ outside the live-state masks")
endif()
