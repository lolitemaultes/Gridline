# Gridline - K-506 (GitHub #46): a plugin window's header and bar buttons pressed while the plugin's
# interface makes host calls the wrong way. The real app (hidden, an isolated config folder and HOME,
# SDL's dummy audio driver) with the in-tree test effects, whose interfaces draw nothing and take any
# window (CLAP: GRIDLINE_TEST_GAIN_GUI + GRIDLINE_TEST_PLAIN_GUI; VST3: GRIDLINE_TEST_VST3_GUI) and make
# the calls GRIDLINE_TEST_PLUGIN_FAULT names (ui-restart, ui-resize, ui-reenter, ui-edit, ui-keep-frame,
# ui-closed, ui-all: see tests/vst3/TestPlugin.cpp and tests/clap/TestPlugin.cpp). As in plugin_dock_app
# step 6b, while the song plays: presets (header list, bar arrows and menu), A/B, bypass, the settings
# fold, the sandbox switch on and off, a window of its own and back inside, popped out with its effect
# window and docked back, closed and opened again (its interface acting after each window it was in
# closed: "hostset 1 0 15 1" pokes the VST3 effect's hidden parameter, ui-keep-frame); then the same buttons pressed on consecutive
# frames (rapid clicks), several of them while the interface is being resized. ui-all runs again with
# the effect in the sandbox from the start (the bar's sandbox switch covers the other runs). Each run must end
# cleanly (exit 0, no crash, no hang), with never two interfaces, and no window size the plugin asked
# for outside 1..16384.
#   cmake -DAPP=<gridline-app> -DDEMO=<demo.gridline.json> -DCLAP=<bundle> -DVST3=<bundle> -DOUT=<dir> -P k506_header_buttons_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/home")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_QUIET_WINDOWS} "1")
set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}")
set(ENV{HOME} "${OUT}/home")
set(ENV{GRIDLINE_DEV_PLUGIN_WINDOWS} "1")
set(ENV{GRIDLINE_TEST_GAIN_GUI} "1")
set(ENV{GRIDLINE_TEST_PLAIN_GUI} "1")
set(ENV{GRIDLINE_TEST_VST3_GUI} "1")
set(ENV{GRIDLINE_TEST_LOG_GUI} "1")  # the test interfaces log their size requests ("testgui ...")
unset(ENV{GRIDLINE_PLUGIN_WINDOWS})

if(WIN32)
  message(STATUS "SKIP: the test interfaces take a child window on Linux (X11) and macOS (Windows: the PC list)")
  return()
endif()

file(READ "${DEMO}" demo)
file(WRITE "${OUT}/fixture.gridline.json" "${demo}")
set(failures 0)
macro(fail msg)
  message(SEND_ERROR "FAIL: ${msg}")
  math(EXPR failures "${failures} + 1")
endmacro()

# Each run starts from a config folder of its own (the sandbox switch a run leaves on would carry over);
# `sandboxed`: the effect starts in the sandbox (Plugin Manager's list), so ui-... runs there too.
function(run tag script sandboxed type)
  file(WRITE "${OUT}/${tag}.txt" "${script}")
  set(cfg "${OUT}/cfg-${tag}")
  file(REMOVE_RECURSE "${cfg}")
  file(MAKE_DIRECTORY "${cfg}/gridline" "${cfg}/home")
  if(sandboxed)
    file(WRITE "${cfg}/gridline/plugin-manager.json" "{\"sandbox\": [\"${type}\"], \"version\": 1}\n")
  endif()
  set(ENV{GRIDLINE_CONFIG_HOME} "${cfg}")
  set(ENV{HOME} "${cfg}/home")
  execute_process(COMMAND "${APP}" "${OUT}/fixture.gridline.json" --hidden --no-ui-sounds --no-update-check --size 1280x800
                          --dev-input "${OUT}/${tag}.txt" --plugin gl.patcher
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 300)
  file(WRITE "${OUT}/${tag}.out" "${out}\n---- stderr ----\n${err}")
  set(out "${out}\n${err}" PARENT_SCOPE)
  set(rc "${rc}" PARENT_SCOPE)
endfunction()

# The buttons, as plugin_dock_app step 6b presses them, then closed and opened, A/B, and rapid clicks.
function(script_for fmt bundle type out_var)
  set(s "10 junction scan ${fmt} ${bundle}\n14 plugwin pick 1 0 ${type}\n30 sdlkeyin main space down\n31 sdlkeyin main space up\n110 plugwin stalls\n")
  set(f 112)
  foreach(i RANGE 1 2)
    foreach(c "pickpreset 0" "pickpreset 1" "plugwin compare 1 0 store" "plugwin compare 1 0 flip" "plugwin place own 1 0"
              "plugwin bar prev" "plugwin bar next" "plugwin bar preset" "key escape" "plugwin bar bypass" "plugwin bar bypass"
              "plugwin bar settings" "plugwin bar settings" "plugwin bar sandbox" "plugwin bar sandbox" "plugwin bar dockin"
              "popout fxeditor" "dockback fxeditor" "plugwin hostset 1 0 15 1" "plugwin fxtoggle 1 0" "plugwin hostset 1 0 15 1"
              "plugwin fxtoggle 1 0" "plugwin compare 1 0 flip" "plugwin info" "plugwin stalls")
      string(APPEND s "${f} ${c}\n")
      math(EXPR f "${f} + 20")
    endforeach()
  endforeach()
  # Rapid clicks: one button a frame, in its own window and inside, the sandbox switch among them.
  string(APPEND s "${f} plugwin place own 1 0\n")
  math(EXPR f "${f} + 30")
  foreach(c "plugwin bar bypass" "plugwin bar next" "plugwin bar prev" "plugwin bar settings" "plugwin bar bypass" "plugwin bar settings"
            "plugwin compare 1 0 flip" "plugwin compare 1 0 flip" "plugwin bar sandbox" "plugwin bar next" "plugwin bar sandbox" "plugwin bar dockin"
            "pickpreset 0" "plugwin compare 1 0 flip" "plugwin fxtoggle 1 0" "plugwin hostset 1 0 15 1" "plugwin fxtoggle 1 0" "pickpreset 1"
            "plugwin hostset 1 0 15 1")
    string(APPEND s "${f} ${c}\n")
    math(EXPR f "${f} + 1")
  endforeach()
  math(EXPR f "${f} + 60")
  string(APPEND s "${f} plugwin playing\n${f} plugwin stalls\n")
  math(EXPR f "${f} + 2")
  string(APPEND s "${f} plugwin info\n")
  math(EXPR f "${f} + 4")
  string(APPEND s "${f} quit discard\n")
  set(${out_var} "${s}" PARENT_SCOPE)
endfunction()

set(CLAP_GAIN "clap:org.gridline.test.gain")
set(VST3_GAIN "vst3:475249444C494E455453593100000003")

foreach(fmt clap vst3)
  if(fmt STREQUAL "clap")
    set(bundle "${CLAP}")
    set(type "${CLAP_GAIN}")
    set(faults none ui-restart ui-resize ui-reenter ui-edit ui-closed ui-all sandbox:ui-all)
  else()
    set(bundle "${VST3}")
    set(type "${VST3_GAIN}")
    set(faults none ui-restart ui-resize ui-reenter ui-edit ui-keep-frame ui-all sandbox:ui-all)
  endif()
  script_for(${fmt} "${bundle}" "${type}" script)
  foreach(entry ${faults})
    set(sandboxed OFF)
    set(fault "${entry}")
    if(entry MATCHES "^sandbox:(.*)$")
      set(sandboxed ON)
      set(fault "${CMAKE_MATCH_1}")
    endif()
    if(fault STREQUAL "none")
      unset(ENV{GRIDLINE_TEST_PLUGIN_FAULT})
    else()
      set(ENV{GRIDLINE_TEST_PLUGIN_FAULT} "${fault}")
    endif()
    set(tag "${fmt}-${fault}")
    if(sandboxed)
      set(tag "${fmt}-sandbox-${fault}")
    endif()
    set(before ${failures})
    run(${tag} "${script}" ${sandboxed} "${type}")
    if(out MATCHES "mode compact reason wayland" OR out MATCHES "plugin interfaces need XWayland")
      message(STATUS "SKIP: this display cannot hold a plugin's interface")
      return()
    endif()
    if(NOT rc EQUAL 0)
      fail("${tag}: gridline-app ended with ${rc} (see ${OUT}/${tag}.out)")
      continue()
    endif()
    if(NOT out MATCHES "junction scan ok 1")
      fail("${tag}: the test bundle was not scanned")
      continue()
    endif()
    if(sandboxed AND NOT out MATCHES "format (VST3|CLAP) \\(sandbox\\)")
      fail("${tag}: the effect did not start in the sandbox")
    endif()
    if(NOT out MATCHES "plugwin frame [0-9]+: playing 1")
      fail("${tag}: the song stopped playing")
    endif()
    if(out MATCHES "plugwin frame [0-9]+: [2-9] windows")
      fail("${tag}: two interfaces at once")
    endif()
    # Every size the window took from the plugin (the stalls line) stays a size a window can have.
    string(REGEX MATCHALL "  plugwin \"[^\"]*\" size -?[0-9]+x-?[0-9]+" sizes "${out}")
    foreach(sz ${sizes})
      string(REGEX MATCH "size (-?[0-9]+)x(-?[0-9]+)" _ "${sz}")
      if(CMAKE_MATCH_1 LESS 1 OR CMAKE_MATCH_2 LESS 1 OR CMAKE_MATCH_1 GREATER 16384 OR CMAKE_MATCH_2 GREATER 16384)
        fail("${tag}: the window took an impossible size from the plugin (${sz})")
      endif()
    endforeach()
    # The faults really ran: the interface asked for 100000 x 100000 (its own log, GRIDLINE_TEST_LOG_GUI).
    if(fault MATCHES "ui-resize|ui-all" AND NOT out MATCHES "testgui (vst3 resizeView|request_resize) 100000x100000")
      fail("${tag}: the interface never made its wrong size requests (were the faults on?)")
    endif()
    if(out MATCHES "AddressSanitizer|runtime error:|terminate called|Segmentation")
      fail("${tag}: the sanitizer or the runtime reported an error")
    endif()
    if(failures EQUAL before)
      message(STATUS "ok - ${tag}: every button pressed, clean end")
    endif()
  endforeach()
endforeach()
unset(ENV{GRIDLINE_TEST_PLUGIN_FAULT})

if(failures GREATER 0)
  message(FATAL_ERROR "${failures} check(s) failed")
endif()
