# Gridline - the one plugin header (B2) on every built-in plugin, in the real app (hidden, off-screen,
# isolated configs, SDL's dummy audio driver).
#
# The app opens every built-in instrument, effect and note processor in turn ("fitall") and checks each
# plugin window's header (GL_HEADER_CHECK prints one B2CHECK line per plugin and width):
#   * the wordmark is drawn exactly once;
#   * every item on the row sits on one centre line, in the order menu, wordmark, preset group, compare,
#     the plugin's switches, the window items, with no two items overlapping;
#   * nothing on the row or the strip runs past the window's edges, and the strip's items do not overlap;
#   * a note processor is shown in its channel's window (its Misc page, under the instrument's B2 header, which
#     is checked) and keeps its own 32 px strip with its wordmark there and in its own window.
# Sweeps: the default window at interface scale 1, and the smallest window (75 %) at scale 2 on a small
# screen, where the header folds. The fold rules: Plasma's header (a long preset group, switches and pages)
# folds in the narrow sweep but keeps its menu, preset group and window items, and its pages sit on the row
# (K-543: one header row, no strip).
#   cmake -DAPP=<gridline-app> -DDEMO=<song.gridline.json> -DOUT=<dir> -P c080_header_b2_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")
set(ENV{GL_HEADER_CHECK} "1")
unset(ENV{GRIDLINE_PLUGIN_WINDOW_SIZE})
file(READ "${DEMO}" demo)
file(WRITE "${OUT}/fixture.gridline.json" "${demo}")
set(failures "")

function(sweep tag ui size win)
  file(MAKE_DIRECTORY "${OUT}/cfg_${tag}/home")
  set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/cfg_${tag}")
  set(ENV{HOME} "${OUT}/cfg_${tag}/home")
  set(ENV{GRIDLINE_CRASH_TEST_SENTINEL} "${OUT}/cfg_${tag}/sentinel")
  set(script "")
  if(NOT "${size}" STREQUAL "default")
    string(APPEND script "1 setting ui.pluginWindowSize ${size}\n")
  endif()
  string(APPEND script "4 fitall 12\n")
  file(WRITE "${OUT}/${tag}.txt" "${script}")
  execute_process(COMMAND "${APP}" "${OUT}/fixture.gridline.json" --hidden --no-ui-sounds --no-update-check --size ${win} --ui-scale ${ui}
                          --frames 2400 --hide playlist --hide browser --hide piano --hide mixer --hide rack --dev-input "${OUT}/${tag}.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 300)
  file(WRITE "${OUT}/${tag}.out" "${out}\n${err}")
  if(NOT rc EQUAL 0)
    list(APPEND failures "${tag}: gridline-app failed (${rc})")
  endif()
  # (note processors, kind 2, are drawn under their channel's header: not a plugin window of their own)
  string(REGEX MATCHALL "edfit plugin [^ ]+ kind [01]" opened "${out}")
  list(LENGTH opened nopened)
  string(REGEX MATCHALL "B2CHECK [^\n]*" checks "${err}")
  list(LENGTH checks nchecks)
  set(checked "")
  foreach(c IN LISTS checks)
    string(REGEX MATCH "^B2CHECK ([^ ]+)" _ "${c}")
    list(APPEND checked "${CMAKE_MATCH_1}")
    if(c MATCHES " FAIL ")
      list(APPEND failures "${tag}: ${c}")
    endif()
  endforeach()
  string(REGEX MATCHALL "B2NOTESTRIP [^\n]*" strips "${err}")
  foreach(c IN LISTS strips)
    string(REPLACE "B2NOTESTRIP " "" ty "${c}")
    list(APPEND checked "${ty}")
  endforeach()
  list(REMOVE_DUPLICATES checked)
  list(LENGTH checked nchecked)
  message(STATUS "${tag}: ${nopened} plugins opened, ${nchecked} headers checked (${nchecks} checks)")
  if(nopened LESS 90)
    list(APPEND failures "${tag}: only ${nopened} plugins opened")
  endif()
  # every plugin window that opened has a checked B2 header
  foreach(o IN LISTS opened)
    string(REGEX REPLACE "edfit plugin ([^ ]+) kind.*" "\\1" ty "${o}")
    list(FIND checked "${ty}" at)
    if(at LESS 0)
      list(APPEND failures "${tag}: ${ty} drew no B2 header")
    endif()
  endforeach()
  set(failures "${failures}" PARENT_SCOPE)
  set(lastChecks "${checks}" PARENT_SCOPE)
endfunction()

sweep(wide 1 default 1920x1080)
foreach(c IN LISTS lastChecks)
  if(c MATCHES "^B2CHECK gl.plasma .* fold ([0-9]) strip ([0-9])")
    if(NOT CMAKE_MATCH_2 EQUAL 0)  # K-543: the pages are on the row (one header row, no strip)
      list(APPEND failures "wide: Plasma's header drew a strip: ${c}")
    endif()
  endif()
endforeach()
sweep(narrow 2 75 1280x800)
set(plasmaFold -1)
foreach(c IN LISTS lastChecks)
  if(c MATCHES "^B2CHECK gl.plasma .* fold ([0-9])")
    set(plasmaFold ${CMAKE_MATCH_1})
  endif()
endforeach()
if(plasmaFold LESS 1)
  list(APPEND failures "narrow: Plasma's header did not fold (fold ${plasmaFold})")
endif()

if(failures)
  list(JOIN failures "\n  " msg)
  message(FATAL_ERROR "B2 header check failed:\n  ${msg}")
endif()
message(STATUS "B2 header: all checks passed")
