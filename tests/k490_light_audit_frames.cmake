# Gridline - K-490: the light audit (K-457) draws only the frames whose pixels it reads.
# At the 0.7.9 tag the audit ran out of its 2400 s on ChromeOS's x86_64 Debian container (a software OpenGL):
# each crawl click took four frames, every one rasterized, while only the last is read. The audit now reports how
# many frames it drew; here, over a few editors (one large, one small, one of the Mini pack, and Pads, whose many
# clicks make the crawl most of the run: with three small editors alone, their opening frames outweigh it), at most
# 1.5 a state.
# (What it finds is unchanged: the full report before and after is identical, see the K-490 commit.)
#   cmake -DAPP=<gridline-app> -DSONG=<song> -DALLOW=<k457_light_exceptions.tsv> -DOUT=<dir> -P k490_light_audit_frames.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/cfg/home")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")
set(ENV{GRIDLINE_AUDIT_NOMARK} "1")
set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/cfg")
set(ENV{HOME} "${OUT}/cfg/home")
set(ENV{GRIDLINE_AUDIT_ONLY} "gl.analog,gl.mute,gl.minibands,gl.pads")
file(READ "${SONG}" demo)
file(WRITE "${OUT}/fixture.gridline.json" "${demo}")
execute_process(COMMAND "${APP}" "${OUT}/fixture.gridline.json" --hidden --no-ui-sounds --light --size 1800x1200 --frames 400000
                        --screenshot "${OUT}/last.ppm" --hide playlist --hide browser --hide piano --hide mixer --hide rack
                        --light-audit "${OUT}" "${ALLOW}"
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 900)
file(WRITE "${OUT}/run.out" "${out}\n${err}")
string(REGEX MATCH "light audit: ([0-9]+) editors, ([0-9]+) states checked" summary "${err}")
set(states "${CMAKE_MATCH_2}")
if(summary STREQUAL "" OR states LESS 50)
  message(FATAL_ERROR "the light audit did not run over the editors (exit ${rc}); see ${OUT}/run.out")
endif()
string(REGEX MATCH "light audit frames: ([0-9]+) drawn for ([0-9]+) states" fl "${err}")
if(fl STREQUAL "")
  message(FATAL_ERROR "the light audit does not report the frames it drew; see ${OUT}/run.out")
endif()
set(drawn "${CMAKE_MATCH_1}")
math(EXPR limit "${states} * 3 / 2")
message(STATUS "light audit: ${states} states, ${drawn} frames drawn (at most ${limit})")
if(drawn GREATER limit)
  message(FATAL_ERROR "the light audit drew ${drawn} frames for ${states} states (more than 1.5 a state): it draws frames nobody reads")
endif()
