# Gridline - K-556: Steam Deck Game mode, in the real app (hidden, isolated config and HOME; the stick comes from the
# "gamepad right" dev op, as SDL's controller events would; a hidden run prints Steam's address instead of opening it):
#   1. a click into the browser's search field opens Steam's on-screen keyboard, once;
#   2. from there to nothing (Escape) closes it, once;
#   3. the right stick held down scrolls the browser's list under the pointer, and let go it stops;
#   4. the same steps outside Game mode, a controller in use, do none of this;
#   5. the command pad's lit tile has a label that reads at AA.
#   cmake -DAPP=<gridline-app> -DPY=<python3> -DDEMO=<song.gridline.json> -DOUT=<dir> -P k556_gamemode_app.cmake
cmake_minimum_required(VERSION 3.18)
file(REMOVE_RECURSE "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
foreach(v SteamDeck XDG_CURRENT_DESKTOP GAMESCOPE_WAYLAND_DISPLAY SteamGamepadUI SteamTenfoot)
  unset(ENV{${v}})
endforeach()
set(failed 0)
macro(check msg)
  if(${ARGN})
    message(STATUS "ok - ${msg}")
  else()
    message(SEND_ERROR "FAIL: ${msg}")
    set(failed 1)
  endif()
endmacro()

foreach(mode game desktop)
  set(D "${OUT}/${mode}")
  file(MAKE_DIRECTORY "${D}/hm" "${D}/cfg/gridline")
  file(WRITE "${D}/cfg/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layout\": \"studio\"}}\n")
  set(ENV{HOME} "${D}/hm")
  set(ENV{GRIDLINE_CONFIG_HOME} "${D}/cfg")
  if(mode STREQUAL "game")
    set(ENV{SteamDeck} "1")
  else()
    unset(ENV{SteamDeck})
  endif()
  configure_file("${DEMO}" "${D}/fixture.gridline.json" COPYONLY)
  file(WRITE "${D}/input.txt"
       "5 toasts clear\n8 gamepad button dpdown\n9 gamepad state\n"
       "12 atpath \"browser/tabs/tab[#tab:plugins]\"\n14 down 0\n16 up 0\n"
       "30 atpath browser/toolbar/search\n32 down 0\n34 up 0\n60 gamepad state\n"
       "62 sdlkey Escape down\n64 sdlkey Escape up\n66 sdlkey Escape down\n68 sdlkey Escape up\n100 gamepad state\n"
       "102 atpath browser/toolbar/search 0 200\n106 paths\n107 gamepad state\n"
       "108 gamepad right 0 32767\n113 gamepad right 0 0\n150 paths\n151 gamepad state\n170 paths\n172 gamepad button y\n182 shot \"${D}/pad.ppm\"\n186 quit discard\n")
  execute_process(COMMAND "${APP}" "${D}/fixture.gridline.json" --hidden --layout-dev --no-ui-sounds --fixed-dt 16 --size 1440x560
                          --dev-input "${D}/input.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 240)
  file(WRITE "${D}/out.txt" "${out}\n---- stderr ----\n${err}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "gridline-app failed (${rc}): ${err}\n${out}")
  endif()
  string(REGEX MATCHALL "gamepad url [^\n]*" urls "${out}")
  string(REPLACE ";" ", " urls "x${urls}")  # (never empty, never a list: if() takes it as one word)
  # the browser's first row whose place is listed in all three looks: before the stick, after it, and a little later
  string(FIND "${out}" "gamepad frame 107:" a)
  string(FIND "${out}" "gamepad frame 151:" b)
  if(a LESS 0 OR b LESS 0)
    message(FATAL_ERROR "the script did not run to its end:\n${out}")
  endif()
  math(EXPR n "${b} - ${a}")
  string(SUBSTRING "${out}" 0 ${a} before)
  string(SUBSTRING "${out}" ${a} ${n} held)
  string(SUBSTRING "${out}" ${b} -1 later)
  set(ys "")
  string(REGEX MATCHALL "browser/tree/row\\[#node:[0-9a-f]+\\]" rows "${before}")
  foreach(r ${rows})
    string(REGEX MATCH "#node:([0-9a-f]+)" _ "${r}")
    set(id ${CMAKE_MATCH_1})
    set(ys "")
    foreach(part before held later)
      if(${part} MATCHES "browser/tree/row\\[#node:${id}\\] at -?[0-9]+,(-?[0-9]+) ")
        list(APPEND ys ${CMAKE_MATCH_1})
      endif()
    endforeach()
    list(LENGTH ys n)
    if(n EQUAL 3)
      break()
    endif()
  endforeach()
  list(LENGTH ys n)
  if(NOT n EQUAL 3)
    message(FATAL_ERROR "${mode}: no browser row was listed in all three looks:\n${out}")
  endif()
  list(GET ys 0 y0)
  list(GET ys 1 y1)
  list(GET ys 2 y2)
  if(mode STREQUAL "game")
    execute_process(COMMAND "${PY}" -I "${CMAKE_CURRENT_LIST_DIR}/k556_lit_tile_check.py" "${D}/pad.ppm" RESULT_VARIABLE crc OUTPUT_VARIABLE cout ERROR_VARIABLE cerr)
    string(STRIP "${cout}${cerr}" cout)
    check("the command pad: ${cout}" crc EQUAL 0)
    check("Game mode: the search field opens Steam's keyboard and leaving it closes it, once each (${urls})"
          urls STREQUAL "xgamepad url steam://open/keyboard, gamepad url steam://close/keyboard")
    check("Game mode: the right stick held down scrolls the list under the pointer (a row from y ${y0} to ${y1})" y1 LESS y0)
    check("Game mode: let go, it stops (${y1}, then ${y2})" y1 EQUAL y2)
  else()
    check("outside Game mode a controller is in use" out MATCHES "gamepad frame 9: listening 1 game-mode 0")
    check("outside Game mode no keyboard opens (${urls})" urls STREQUAL "x")
    check("outside Game mode the right stick scrolls nothing (${y0}, ${y1}, ${y2})" y0 EQUAL y1)
  endif()
endforeach()
