# Gridline: K-563, a key command that only the other layout answers is grey in the command palette, in the real app
# (hidden, isolated config). Some Studio commands (the playlist's tools and views, the mixer's stem renders) have
# no counterpart on the Tracker's pages and some Tracker commands none in Studio: their rows did nothing.
#   1. the other layout's commands are listed but can't be run;
#   2. in its own layout each one can, by its menu item or because a handler asks for it (GRIDLINE_DEV_KEYPOLL).
#   3. a grey row still says where the command lives ("Draw tool" is in two editors), then the reason; without room
#      for both the place goes, never the reason.
#   cmake -DAPP=<gridline-app> -DDEMO=<song> -DOUT=<dir> -P k563_palette_rows_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")
set(ENV{GRIDLINE_DEV_KEYPOLL} "1")

set(studio playlist.selectAll playlist.deselect playlist.cut playlist.copy playlist.paste playlist.delete playlist.mute
    playlist.toolDraw playlist.toolPaint playlist.toolDelete playlist.toolMute playlist.toolSlip playlist.toolSlice
    playlist.toolSelect playlist.toolZoom playlist.toolPlay playlist.toolWarp playlist.loopMarkers playlist.meterChange
    playlist.stretchResize playlist.fades playlist.zeroCross playlist.picker playlist.quickZoom1 playlist.quickZoom2
    playlist.quickZoom3 playlist.zoomSelection playlist.zoomIn playlist.zoomOut playlist.zoomFit playlist.chopWindow
    playlist.sliceGrid playlist.duplicateTime playlist.insertSpace playlist.deleteSpace playlist.consolidateTime
    piano.chordStamp rack.graphEditor mixer.waveforms mixer.inspector mixer.renderArmed mixer.renderSelected)
set(tracker view.headerBand view.transposeBox view.cleanUp view.advancedEdit view.midiBox view.sampleTools view.zoomTracksIn
    view.zoomTracksOut view.zoomTracksFit view.files view.sampleEditor help.trackerKeys transport.cycle)
set(failures 0)
foreach(layout studio tracker)
  file(MAKE_DIRECTORY "${OUT}/${layout}/gridline" "${OUT}/${layout}/home")
  set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/${layout}")
  set(ENV{HOME} "${OUT}/${layout}/home")
  file(WRITE "${OUT}/${layout}/gridline/settings.json" "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true}}\n")
  configure_file("${DEMO}" "${OUT}/${layout}/song.gridline.json" COPYONLY)
  set(script "5 toasts clear\n20 palette dump\n")
  set(f 30)
  foreach(id IN LISTS ${layout})
    string(APPEND script "${f} palette run cmd:${id}\n")
    math(EXPR f "${f} + 16")
    string(APPEND script "${f} closepopups\n")
    math(EXPR f "${f} + 4")
  endforeach()
  string(APPEND script "${f} keypoll\n")
  math(EXPR f "${f} + 5")
  string(APPEND script "${f} quit discard\n")
  file(WRITE "${OUT}/${layout}/input.txt" "${script}")
  execute_process(COMMAND "${APP}" "${OUT}/${layout}/song.gridline.json" --hidden --no-ui-sounds --no-draw --size 1440x900 --layout ${layout}
                          --dev-input "${OUT}/${layout}/input.txt" --fixed-dt 16
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 600)
  file(WRITE "${OUT}/${layout}/run.log" "${out}\n---- stderr ----\n${err}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "FAIL: ${layout}: gridline-app failed (${rc})")
  endif()
  string(REGEX MATCH "\nkeypoll: on[^\n]*" polled "${out}")
  set(polled "${polled} ")
  if(layout STREQUAL "studio")
    set(other tracker)
  else()
    set(other studio)
  endif()
  foreach(id IN LISTS ${other})
    if(NOT out MATCHES "\tcmd:${id}\t${id}\t0\t")
      message(STATUS "FAIL - ${layout}: ${id} can be run, but nothing there answers it")
      math(EXPR failures "${failures} + 1")
    endif()
  endforeach()
  foreach(id IN LISTS ${layout})
    if(id STREQUAL "playlist.paste")  # (grey until something is copied)
      continue()
    endif()
    if(NOT out MATCHES "\tcmd:${id}\t${id}\t1\t")
      message(STATUS "FAIL - ${layout}: ${id} can't be run")
      math(EXPR failures "${failures} + 1")
    elseif(NOT out MATCHES "\nMENU\tcmd:${id}\t" AND NOT polled MATCHES " ${id} ")
      message(STATUS "FAIL - ${layout}: ${id} is offered but nothing runs it")
      math(EXPR failures "${failures} + 1")
    endif()
  endforeach()
endforeach()
# 3. what the rows show, in the palette at its usual width and at its narrowest
foreach(size 1440x900 480x900)
  set(shot)
  if(size STREQUAL "480x900")  # (the smallest window at 200 %, 480 wide; a screenshot run may be that small)
    set(shot --frames 60 --screenshot "${OUT}/tracker/narrow.ppm")
  endif()
  file(WRITE "${OUT}/tracker/drawn-${size}.txt" "5 toasts clear\n20 palette open\n24 text draw tool\n34 palette drawn\n36 palette close\n40 palette open\n44 text cancel the drag\n54 palette drawn\n58 quit discard\n")
  execute_process(COMMAND "${APP}" "${OUT}/tracker/song.gridline.json" --hidden --no-ui-sounds --size ${size} --layout tracker ${shot}
                          --dev-input "${OUT}/tracker/drawn-${size}.txt" --fixed-dt 16
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 300)
  file(WRITE "${OUT}/tracker/drawn-${size}.log" "${out}\n---- stderr ----\n${err}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "FAIL: drawn rows at ${size}: gridline-app failed (${rc})")
  endif()
  set(clip "Playlist")
  set(note "Piano roll")
  foreach(want "cmd:playlist.toolDraw\t0\tDraw tool\tPlaylist\tWorks in the Studio layout"
               "cmd:auto.toolDraw\t0\tDraw tool\tAutomation clip editor\tOpen an automation clip first"
               "cmd:playlist.cancelDrag\t0\tCancel the clip drag\t${clip}\tWorks while dragging"
               "cmd:piano.cancelDrag\t0\tCancel the note drag\t${note}\tWorks while dragging")
    string(FIND "${out}" "palettedrawn\t${want}\n" at)
    if(at EQUAL -1)
      message(STATUS "FAIL - at ${size} a grey row should read: ${want}")
      math(EXPR failures "${failures} + 1")
    endif()
  endforeach()
endforeach()
if(failures GREATER 0)
  message(FATAL_ERROR "FAIL: ${failures} rows")
endif()
message(STATUS "PASS: each layout's palette offers the commands it can run")
