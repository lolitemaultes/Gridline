# Gridline - K-457: every built-in plugin editor in the Light theme has no dark surfaces, on its
# first page and in every state a click inside it leads to (pages, tabs, modes, drop-downs and
# the popups they open), in the real app (hidden, isolated config, SDL's dummy audio driver).
#
# `gridline-app --light --light-audit <dir> <allowlist>` draws every instrument, effect and note
# processor at width x1, then clicks every item of the editor once (and the items of the pages
# those clicks open) and checks each state: a region of at least 24 x 24 px (3 x 3 cells of
# 8 px, 90 % of each cell's pixels under luma 0.30, or neutral grey under luma 0.70) fails. light_audit.tsv lists every region,
# light_fail/ holds the first failing state of each editor with its regions outlined.
# Exceptions (tests/k457_light_exceptions.tsv) are true content only, by type with a reason.
# Text contrast: every glyph is measured against the pixels behind it; a run of text under 3:1
# (the floor for disabled text) fails, runs under 4.5:1 are listed (light_contrast.tsv, pictures
# in light_contrast/).
#   cmake -DAPP=<gridline-app> -DDEMO=<song.gridline.json> -DALLOW=<tsv> -DOUT=<dir> [-DSHARD=i/n] -P k457_light_audit_app.cmake
# SHARD: every n-th editor from the i-th, so that the whole catalogue runs as n shorter tests.
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/cfg/home")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")
set(ENV{GRIDLINE_AUDIT_NOMARK} "1")
if(SHARD)
  set(ENV{GRIDLINE_AUDIT_SHARD} "${SHARD}")
endif()
set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/cfg")
set(ENV{HOME} "${OUT}/cfg/home")
file(READ "${DEMO}" demo)
file(WRITE "${OUT}/fixture.gridline.json" "${demo}")
execute_process(COMMAND "${APP}" "${OUT}/fixture.gridline.json" --hidden --no-ui-sounds --light --size 1800x1200 --frames 400000
                        --screenshot "${OUT}/last.ppm" --hide playlist --hide browser --hide piano --hide mixer --hide rack
                        --light-audit "${OUT}" "${ALLOW}"
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 2400)
file(WRITE "${OUT}/run.out" "${out}\n${err}")
file(REMOVE "${OUT}/last.ppm")
string(REGEX MATCH "light audit: [^\n]*" summary "${err}")
if(summary STREQUAL "")
  message(FATAL_ERROR "the light audit did not finish (exit ${rc}); see ${OUT}/run.out")
endif()
message(STATUS "${summary}")
string(REGEX MATCH "([0-9]+) editors with dark regions" m "${summary}")
if(NOT CMAKE_MATCH_1 STREQUAL "0")
  message(FATAL_ERROR "${summary}\nregions: ${OUT}/light_audit.tsv, pictures: ${OUT}/light_fail/")
endif()
string(REGEX MATCH "light contrast: [^\n]*" csum "${err}")
if(csum STREQUAL "")
  message(FATAL_ERROR "the contrast check did not report; see ${OUT}/run.out")
endif()
message(STATUS "${csum}")
string(REGEX MATCH "([0-9]+) editors with text under 3:1" m "${csum}")
if(NOT CMAKE_MATCH_1 STREQUAL "0")
  message(FATAL_ERROR "${csum}\nruns: ${OUT}/light_contrast.tsv, pictures: ${OUT}/light_contrast/")
endif()
