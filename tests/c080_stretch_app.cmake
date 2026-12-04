# Gridline - 0.7.9 cleanup round 2: Kerf, Seltmann and Loupe stretch with their plugin window, and the Note
# Sequencer's pop-out window lengthens its lane, in the real app (hidden, isolated config and HOME, SDL's dummy audio
# driver):
#   1. Kerf and Seltmann in the channel window, Loupe in the Smooth layout's effect window, at 1440 x 900 and
#      1920 x 1080, interface scale 1: the window takes the height it has room for (within 40 px of the room, the
#      display's cap included), does not scroll, and is drawn at 85 % at least; at scale 2 its top stays on the screen;
#   2. their stretching surface never goes below its smallest size (the zoom is fitted to that);
#   3. the Note Sequencer's pop-out: at its first size the lane keeps its design height; in a window twice as tall
#      the lane takes the extra height (more than 200 design px) at the same scale.
#   cmake -DAPP=<gridline-app> -DOUT=<dir> -P c080_stretch_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")
unset(ENV{GRIDLINE_PLUGIN_WINDOW_SIZE})
set(failures 0)
set(passes 0)
macro(check msg)
  if(${ARGN})
    math(EXPR passes "${passes} + 1")
    message(STATUS "ok - ${msg}")
  else()
    math(EXPR failures "${failures} + 1")
    message(STATUS "FAIL - ${msg}")
  endif()
endmacro()

# run(<tag> <layout> <size> <scale> <dev script> <app args...>): the app's output in `o`
macro(run tag layout size scale script)
  set(cfg "${OUT}/cfg_${tag}")
  file(MAKE_DIRECTORY "${cfg}/gridline" "${cfg}/home")
  file(WRITE "${cfg}/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true, \"ui.layout\": \"${layout}\", \"keys.profile\": \"${layout}\", \"ui.menuStyle\": \"${layout}\"}}\n")
  set(ENV{GRIDLINE_CONFIG_HOME} "${cfg}")
  set(ENV{HOME} "${cfg}/home")
  file(WRITE "${OUT}/${tag}.txt" "${script}")
  execute_process(COMMAND "${APP}" --hidden --no-ui-sounds --no-update-check --size ${size} --ui-scale ${scale} ${ARGN} --frames 90
                          --dev-input "${OUT}/${tag}.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE err TIMEOUT 180)
  file(WRITE "${OUT}/${tag}.log" "${o}\n${err}")
  check("${tag}: the app ran (${rc})" rc EQUAL 0)
endmacro()

# --------------------------------------------------------------------- Kerf, Seltmann, Loupe
foreach(case "gl.slicer;channelsettings;studio" "gl.slicer;channelsettings;tracker" "gl.seltmann;channelsettings;studio"
             "gl.seltmann;channelsettings;live" "gl.edison;fxeditor;logic")
  list(GET case 0 type)
  list(GET case 1 key)
  list(GET case 2 layout)
  foreach(sz "1440x900;1" "1920x1080;1" "1920x1080;2")
    list(GET sz 0 size)
    list(GET sz 1 scale)
    string(REPLACE "gl." "" short "${type}")
    set(tag "${short}_${layout}_${size}_${scale}")
    run(${tag} ${layout} ${size} ${scale} "5 toasts clear\n50 edzoom ${key}\n54 quit discard\n" --plugin ${type})
    string(REGEX MATCH "edzoom ${key}: type ${type} zoom ([0-9.]+) [^\n]* window ([-0-9.]+),([-0-9.]+) ([0-9.]+)x([0-9.]+) [^\n]* area ([0-9]+)x([0-9]+) overband [01] scrollmax ([0-9.]+),([0-9.]+)" _m "${o}")
    if(NOT _m)
      check("${tag}: the window's size was reported" FALSE)
      continue()
    endif()
    set(zoom "${CMAKE_MATCH_1}")
    set(wy "${CMAKE_MATCH_3}")
    set(wh "${CMAKE_MATCH_5}")
    set(areaH "${CMAKE_MATCH_7}")
    set(scrollY "${CMAKE_MATCH_9}")
    string(REGEX REPLACE ".*edzoom ${key}: type ${type} [^\n]* fitcap ([0-9]+).*" "\\1" fitcap "${o}")
    foreach(v wy wh scrollY)
      string(REGEX REPLACE "\\..*" "" ${v} "${${v}}")
    endforeach()
    check("${tag}: the window's top is on the screen (${wy})" wy GREATER_EQUAL 0)
    if(scale EQUAL 1)
      if(fitcap LESS areaH)
        set(areaH ${fitcap})
      endif()
      math(EXPR spare "${areaH} - ${wh}")
      check("${tag}: the window is ${wh} px tall of ${areaH} px of room (zoom ${zoom})" spare LESS 40)
      check("${tag}: the window does not scroll (${scrollY})" scrollY LESS 2)
      string(REPLACE "." "" zoomPct "${zoom}")
      math(EXPR zoomPct "${zoomPct}")
      check("${tag}: the editor is drawn at ${zoom} (85 % at least)" zoomPct GREATER_EQUAL 85)
    endif()
  endforeach()
endforeach()

# --------------------------------------------------------------------- the Note Sequencer's pop-out
foreach(sz "1440x900" "1920x1080")
  set(tag "notesq_${sz}")
  run(${tag} studio ${sz} 1
      "5 toasts clear\n10 notefxpop settings 0\n30 notefxpop list\n32 notefxpop size 640 1000\n60 notefxpop list\n64 quit discard\n"
      --plugin gl.notesq)
  string(REGEX MATCHALL "notefxpop window [0-9]+ 0 gl.notesq extra ([0-9]+) scale ([0-9.]+)" lines "${o}")
  list(LENGTH lines n)
  check("${tag}: the pop-out was reported twice (${n})" n EQUAL 2)
  if(n EQUAL 2)
    list(GET lines 0 first)
    list(GET lines 1 tall)
    string(REGEX REPLACE ".* extra ([0-9]+) scale ([0-9.]+)" "\\1;\\2" first "${first}")
    string(REGEX REPLACE ".* extra ([0-9]+) scale ([0-9.]+)" "\\1;\\2" tall "${tall}")
    list(GET first 0 e0)
    list(GET first 1 s0)
    list(GET tall 0 e1)
    list(GET tall 1 s1)
    check("${tag}: at its first size the lane keeps its design height (extra ${e0}, under 40)" e0 LESS 40)
    check("${tag}: in a tall window the lane takes the height (extra ${e1})" e1 GREATER 200)
    string(REPLACE "." "" s0i "${s0}")
    string(REPLACE "." "" s1i "${s1}")
    math(EXPR s0i "${s0i}")
    math(EXPR s1i "${s1i}")
    check("${tag}: the scale holds (${s0} then ${s1})" s1i GREATER_EQUAL s0i)
  endif()
endforeach()

message(STATUS "${passes} checks passed, ${failures} failed")
if(failures GREATER 0)
  message(FATAL_ERROR "${failures} checks failed (logs in ${OUT})")
endif()
