# Gridline - K-490b: the light audit gives the same report every run. Pads' and Membrane Kit's hit flashes come
# from notes the audio engine plays on its own thread, so which crawl state caught a flash (and so the contrast of
# the text over it) changed from run to run of the same build: their light_contrast.tsv rows differed by hundreds
# of lines. The audit's crawl now shows no pad flashes (thumb mode only; the app's own views are unchanged).
# Here: the audit over those two editors twice, and the two reports byte for byte.
#   cmake -DAPP=<gridline-app> -DSONG=<song> -DALLOW=<k457_light_exceptions.tsv> -DOUT=<dir> -P k490b_light_audit_repeat.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")
set(ENV{GRIDLINE_AUDIT_NOMARK} "1")
set(ENV{GRIDLINE_AUDIT_ONLY} "gl.pads,gl.membranekit")
file(READ "${SONG}" demo)
foreach(run a b)
  set(d "${OUT}/${run}")
  file(MAKE_DIRECTORY "${d}/cfg/home")
  set(ENV{GRIDLINE_CONFIG_HOME} "${d}/cfg")
  set(ENV{HOME} "${d}/cfg/home")
  file(WRITE "${d}/fixture.gridline.json" "${demo}")
  execute_process(COMMAND "${APP}" "${d}/fixture.gridline.json" --hidden --no-ui-sounds --light --size 1800x1200 --frames 400000
                          --screenshot "${d}/last.ppm" --hide playlist --hide browser --hide piano --hide mixer --hide rack
                          --light-audit "${d}" "${ALLOW}"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 900)
  file(WRITE "${d}/run.out" "${out}\n${err}")
  string(REGEX MATCH "light audit: ([0-9]+) editors, ([0-9]+) states checked" summary "${err}")
  if(summary STREQUAL "" OR CMAKE_MATCH_2 LESS 100 OR NOT EXISTS "${d}/light_contrast.tsv")
    message(FATAL_ERROR "run ${run}: the light audit did not run over the two editors (exit ${rc}); see ${d}/run.out")
  endif()
  file(READ "${d}/light_contrast.tsv" rows_${run})
  file(READ "${d}/light_audit.tsv" dark_${run})
  message(STATUS "run ${run}: ${CMAKE_MATCH_2} states")
endforeach()
string(LENGTH "${rows_a}" la)
string(LENGTH "${rows_b}" lb)
if(NOT rows_a STREQUAL rows_b)
  message(FATAL_ERROR "the two runs' light_contrast.tsv differ (${la} vs ${lb} bytes): diff ${OUT}/a/light_contrast.tsv ${OUT}/b/light_contrast.tsv")
endif()
if(NOT dark_a STREQUAL dark_b)
  message(FATAL_ERROR "the two runs' light_audit.tsv differ: diff ${OUT}/a/light_audit.tsv ${OUT}/b/light_audit.tsv")
endif()
message(STATUS "the two runs' reports are identical (${la} bytes of contrast rows)")
