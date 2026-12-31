# Gridline - Q-16: the app in panels too small for their content, where computed clamp bounds cross
# (hi < lo). std::clamp is undefined there and a hardened standard library (libstdc++ with
# _GLIBCXX_ASSERTIONS, as Fedora and Arch build packages; libc++ hardening) aborts; gl::clampSafe keeps
# the content at its start edge. In a normal build this checks the app survives; in a build with
# -D_GLIBCXX_ASSERTIONS it is the trap detector for any call the source guard (q16_clamp_audit) cannot see.
#   MODE=windows: Studio and Tracker at UI scale 1 and 2 in a 320x240 window resized to 200x150 halfway,
#                 with the main windows, Settings and the busiest dialogs open.
#   MODE=editors: every built-in plugin editor drawn at a fifth of its width, then clicked through
#                 (--layout-audit --binding-crawl; SHARD=i/n draws every n-th editor from the i-th).
#   cmake -DAPP=<gridline-app> -DDEMO=<song.gridline.json> -DOUT=<dir> -DMODE=windows|editors [-DSHARD=i/n] -P q16_tiny_panels_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/cfg/home")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")
set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/cfg")
set(ENV{HOME} "${OUT}/cfg/home")
file(READ "${DEMO}" demo)
file(WRITE "${OUT}/fixture.gridline.json" "${demo}")

# A stop is a signal (SIGABRT from a library assertion: exit 134, a crash: 139) or an assertion message; the
# layout audit itself exits 1 when it has findings (overlaps at a fifth of the width are expected, not checked here).
function(check_run name rc out err)
  file(WRITE "${OUT}/${name}.out" "${out}\n${err}")
  if(NOT rc MATCHES "^[01]$" OR err MATCHES "Assertion .* failed" OR (MODE STREQUAL "windows" AND NOT rc STREQUAL "0"))
    string(REGEX MATCH "[^\n]*(Assertion|assert|clamp|Abort|abort)[^\n]*" why "${err}")
    message(FATAL_ERROR "${name}: the app stopped (exit ${rc}) ${why}\nsee ${OUT}/${name}.out")
  endif()
endfunction()

if(MODE STREQUAL "windows")
  foreach(layout studio tracker)
    foreach(scale 1 2)
      set(name "${layout}_x${scale}")
      execute_process(COMMAND "${APP}" "${OUT}/fixture.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --layout ${layout}
                              --ui-scale ${scale} --size 320x240 --resize 200x150 --frames 60
                              --show playlist --show mixer --show piano --show settings --show export --show stage --show history
                              --show plugins --show groove --show livepads --show master --show stems --show performance
                              --screenshot "${OUT}/${name}.ppm"
                      RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 600)
      check_run("${name}" "${rc}" "${out}" "${err}")
      file(REMOVE "${OUT}/${name}.ppm")
    endforeach()
  endforeach()
  message(STATUS "tiny windows: 4 runs clean")
elseif(MODE STREQUAL "editors")
  set(ENV{GRIDLINE_AUDIT_NOMARK} "1")
  set(ENV{GRIDLINE_AUDIT_ONE_WIDTH} "1")
  set(ENV{GRIDLINE_AUDIT_TINY} "0.2")
  if(SHARD)
    set(ENV{GRIDLINE_AUDIT_SHARD} "${SHARD}")
  endif()
  execute_process(COMMAND "${APP}" "${OUT}/fixture.gridline.json" --hidden --no-ui-sounds --size 1600x1200 --frames 600000
                          --screenshot "${OUT}/last.ppm" --hide playlist --hide browser --hide piano --hide mixer --hide rack
                          --layout-audit "${OUT}" --binding-crawl
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 3600)
  file(REMOVE "${OUT}/last.ppm")
  check_run("editors" "${rc}" "${out}" "${err}")
  string(REGEX MATCH "layout audit: ([0-9]+) editors" summary "${err}")
  if(summary STREQUAL "" OR CMAKE_MATCH_1 LESS 20)
    message(FATAL_ERROR "the tiny editor crawl did not finish (${summary}); see ${OUT}/editors.out")
  endif()
  message(STATUS "tiny editors: ${summary}, clean")
else()
  message(FATAL_ERROR "MODE must be windows or editors")
endif()
