# Gridline - B2 plugin header, group 1 (the built-in editors in PluginEditors*.cpp and the samplers, platter,
# scribe, tideline and tracker packs): each editor's window shows one header with the plugin's wordmark once, the
# editor's switches (or its pages) on the header, no two header controls overlapping and nothing past the window's
# edges (the core's GL_HEADER_CHECK rules), the switches starting at or right of the header's left edge (never
# pushed past it), and no band row left between the header and the editor (B2GAP: the editor's visible canvas
# starts right under the header). At interface scale 1 and 2, at the default window size and at the smallest
# (50 %) in an 800 x 600 window. The header is read with the core's "hdrlayout" dev input.
#   cmake -DAPP=<gridline-app> -DOUT=<dir> [-DTHEMES=<dark;light;x2;small;x2small>] -P hb2_g1_header_app.cmake
# K-526: ctest runs it as five parts, one per THEMES entry (all five took ~17 min in one test, past its 30 min
# limit under ctest -j4); the checks per run are the same.
cmake_minimum_required(VERSION 3.16)
if(NOT DEFINED THEMES)
  set(THEMES dark light x2 small x2small)
endif()
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_QUIET_WINDOWS} "1")
set(ENV{GRIDLINE_DEV_SCRIBE} "1")
set(ENV{GL_HEADER_CHECK} "1")
set(ENV{GRIDLINE_CRASH_TEST_SENTINEL} "${OUT}")
# (the plugin window fits its room as it does for people, not the size the test suite pins for other tests)
unset(ENV{GRIDLINE_PLUGIN_WINDOW_SIZE})

set(failures 0)
macro(fail msg)
  message(SEND_ERROR "FAIL: ${msg}")
  math(EXPR failures "${failures} + 1")
endmacro()
macro(check msg)
  if(NOT (${ARGN}))
    fail("${msg}")
  else()
    message(STATUS "ok - ${msg}")
  endif()
endmacro()

# Two configurations: the default plugin window size in a 1440 x 900 window, and the smallest (50 %) in an
# 800 x 600 window. Each run starts from a fresh configuration (no window size remembered from the run before).
set(settings_full "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true}}\n")
set(settings_small "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.pluginWindowSize\": 0.5}}\n")
# (read late: the window has settled to its room, also on a loaded machine where resizes arrive late)
file(WRITE "${OUT}/input.txt" "80 hdrlayout\n86 hdrlayout\n")

# The editors whose first strip moved onto the header (their switches are a header item).
set(strip gl.synth gl.keys gl.pads gl.flanger gl.phaser gl.filter gl.freqshift gl.geq gl.tuner gl.gate gl.dist
          gl.bitcrush gl.lowlift gl.analyzer gl.pluck gl.acid gl.granular gl.autopan gl.stereo gl.chorus
          gl.waveshaper gl.comp gl.clipper gl.multiband gl.transient gl.maximizer gl.waveprogram gl.multisampler
          gl.tideline)
# The editors whose pages are the header's tabs.
set(paged gl.patchplayer gl.tracker)
# The editors with nothing to move (their band, if any, only carried the name and is cropped by the header).
set(plain gl.slicer gl.kick gl.snare gl.hat gl.clap gl.fm gl.sampler gl.midiout gl.hwinsert gl.utility gl.timegate
          gl.limiter gl.delay gl.reverb gl.shaper gl.eq gl.scratch gl.platter gl.scribe)

set(fitted 0)  # runs where the switches start right at the header's left edge (the strip drawn smaller to fit)
foreach(type IN LISTS strip paged plain)
  # dark, light: scale 1, default size; x2: scale 2; small: scale 1 at 50 %; x2small: scale 2 at 50 %
  foreach(theme IN LISTS THEMES)
    set(extra "")
    set(c full)
    set(size 1440x900)
    if(theme STREQUAL "light")
      set(extra "--light")
    elseif(theme STREQUAL "x2")
      set(extra --ui-scale 2)
    elseif(theme STREQUAL "small")
      set(c small)
      set(size 800x600)
    elseif(theme STREQUAL "x2small")
      set(extra --ui-scale 2)
      set(c small)
      set(size 800x600)
    endif()
    set(cfg "${OUT}/cfg/${type}_${theme}")
    file(MAKE_DIRECTORY "${cfg}/gridline" "${cfg}/home")
    file(WRITE "${cfg}/gridline/settings.json" "${settings_${c}}")
    set(ENV{GRIDLINE_CONFIG_HOME} "${cfg}")
    set(ENV{HOME} "${cfg}/home")
    execute_process(COMMAND "${APP}" --hidden --no-ui-sounds --no-update-check --size ${size} --fixed-dt 16 --plugin ${type} ${extra}
                            --dev-input "${OUT}/input.txt" --frames 90
                    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 120)
    set(tag "${type} ${theme}")
    file(WRITE "${OUT}/${type}_${theme}.log" "${out}\n---- stderr ----\n${err}")
    check("${tag}: the app exited cleanly (${rc})" rc EQUAL 0)

    # the core's B2 rules on this plugin's header: one wordmark, no overlap, nothing past either edge
    string(REGEX MATCHALL "B2CHECK ${type} [^\n]*" checks "${err}")
    list(LENGTH checks nchecks)
    check("${tag}: the header was checked (${nchecks})" nchecks GREATER 0)
    foreach(l IN LISTS checks)
      check("${tag}: ${l}" NOT l MATCHES " FAIL ")
    endforeach()

    # the header as laid out (the last report for this plugin)
    string(REGEX MATCHALL "hdrlayout frame [0-9]+: key [0-9]+ type ${type} [^\n]*" lines "${out}")
    list(LENGTH lines n)
    check("${tag}: the header layout was reported (${n})" n GREATER 0)
    if(n GREATER 0)
      math(EXPR last "${n} - 1")
      list(GET lines ${last} l)
      string(REGEX MATCHALL " wordmark " marks "${l}")
      list(LENGTH marks nmarks)
      check("${tag}: the wordmark is drawn once (${nmarks})" nmarks EQUAL 1)
      set(hasleft 0)
      if(l MATCHES " menu (-?[0-9.]+),")
        set(left "${CMAKE_MATCH_1}")
        set(hasleft 1)
      endif()
      if(type IN_LIST strip)
        set(hassw 0)
        if(l MATCHES " switches (-?[0-9.]+),")
          set(swx "${CMAKE_MATCH_1}")
          set(hassw 1)
        endif()
        # K-543: on the header row, or (fold 2: no room on the row) in the editor's own body, never on a second row
        set(inbody 0)
        if(l MATCHES " fold 2 ")
          set(inbody 1)
        endif()
        check("${tag}: the editor's switches are on the header or (fold 2) in its body" hassw EQUAL 1 OR inbody EQUAL 1)
        if(hassw AND hasleft)
          # the first switch starts at the header's left edge or right of it: nothing pushed past it and cut off
          check("${tag}: the switches start inside the header (${swx} against its left edge ${left})" swx GREATER_EQUAL left)
          if(swx EQUAL left)
            math(EXPR fitted "${fitted} + 1")
          endif()
        endif()
      endif()
      if(type IN_LIST paged)
        check("${tag}: the editor's pages are the header's tabs" l MATCHES " tabs ")
      endif()
    endif()

    # the editor's visible canvas starts within a few px of the header's bottom: no band row in between
    string(REGEX MATCHALL "B2GAP [0-9]+ gap -?[0-9]+" gaps "${err}")
    foreach(g IN LISTS gaps)
      string(REGEX MATCH "gap (-?[0-9]+)" _ "${g}")
      check("${tag}: no band row under the header (gap ${CMAKE_MATCH_1} px)" CMAKE_MATCH_1 GREATER -2 AND CMAKE_MATCH_1 LESS 28)
    endforeach()
  endforeach()
endforeach()
message(STATUS "${fitted} runs drew the switches from the header's left edge (the strip made to fit)")

if(failures GREATER 0)
  message(FATAL_ERROR "${failures} check(s) failed")
endif()
