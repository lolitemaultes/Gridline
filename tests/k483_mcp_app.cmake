# Gridline - an assistant builds a song over MCP inside the app, in Studio and the Tracker.
#   For Studio and Tracker the app runs tool calls from its dev input and:
#     - the layout tool names the layout on screen;
#     - chord_lane sets a key and types chords, notes writes a to-do and makes a reference,
#       patch adds an LFO, moves the Pads crossfader, makes a clip grid area and names a scene,
#       add_channel loads an audio file of the project folder into a Sampler, arrangement and
#       stage_room add one each; save_project writes it all and the saved file holds every part;
#     - every palette row of that layout that would close, replace or reopen the project
#       (new, open, recent, revert, welcome screen, demo song, quit, close, DAWproject import)
#       is marked blocked by list_commands, and run_command refuses one;
#     - patch cannot give a plugin a file outside the allowed folders, set_setting cannot choose a folder;
#     - the layout tool switches to the other layout (Studio to the Tracker and back; K-534: Clips and
#       Smooth, Studio's next before, and their Beta marks left with those layouts).
#   cmake -DAPP=<gridline-app> -DDEMO=<song> -DSAMPLE=<wav> -DOUT=<dir> -P k483_mcp_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")

set(next_studio tracker)
set(next_tracker studio)
set(name_studio Studio)
set(name_tracker Tracker)

macro(reply tool n var)
  string(REGEX MATCHALL "MCP RESULT ${tool} [^\n]*" _all "${out}")
  list(LENGTH _all _len)
  if(_len LESS_EQUAL ${n})
    message(SEND_ERROR "FAIL ${L}: no reply ${n} from ${tool}")
    set(${var} "")
  else()
    list(GET _all ${n} ${var})
  endif()
endmacro()

macro(fine tool n)
  reply(${tool} ${n} _r)
  if(_r STREQUAL "" OR _r MATCHES "\"isError\": *true" OR _r MATCHES "\"error\": *{")
    message(SEND_ERROR "FAIL ${L}: ${tool} call ${n} failed: ${_r}")
  endif()
endmacro()

foreach(L studio tracker)
  set(D "${OUT}/${L}")
  file(MAKE_DIRECTORY "${D}/cfg/gridline" "${D}/cfg/home" "${D}/proj/Samples")
  set(ENV{SDL_AUDIODRIVER} "dummy")
  set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
  set(ENV{GRIDLINE_CONFIG_HOME} "${D}/cfg")
  set(ENV{HOME} "${D}/cfg/home")
  set(ENV{GRIDLINE_CRASH_TEST_SENTINEL} "${D}/sentinel")
  file(WRITE "${D}/cfg/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layout\": \"${L}\", \"ui.menuStyle\": \"${L}\", \"keys.profile\": \"${L}\"}}\n")
  configure_file("${DEMO}" "${D}/proj/song.gridline.json" COPYONLY)
  configure_file("${SAMPLE}" "${D}/proj/Samples/hit.wav" COPYONLY)
  configure_file("${SAMPLE}" "${D}/private/memo.wav" COPYONLY)
  set(N ${next_${L}})
  file(WRITE "${D}/input.txt"
       "5 toasts clear\n"
       "7 palette dump\n"
       "9 mcp call layout {}\n"
       "10 mcp call list_commands {'limit': 500}\n"
       "11 mcp call list_commands {'limit': 500, 'offset': 500}\n"
       "12 mcp call list_commands {'limit': 500, 'offset': 1000}\n"
       "13 mcp call chord_lane {'action': 'set_key', 'key': 'D minor'}\n"
       "14 mcp call chord_lane {'action': 'type', 'text': 'Dm Bb F C', 'start': 0}\n"
       "15 mcp call chord_lane {'action': 'to_pattern', 'pattern': 1, 'channel': 1, 'to': 16, 'octave': 4}\n"
       "16 mcp call notes {'action': 'append', 'text': '[ ] mix the drop'}\n"
       "17 mcp call notes {'action': 'reference', 'path': 'chord/2'}\n"
       "18 mcp call patch {'path': 'song', 'set': {'lfos': [{'name': 'Sweep', 'shape': 1}]}}\n"
       "19 mcp call patch {'path': 'song', 'set': {'perform': {'xfade': 0.3}}}\n"
       "20 mcp call patch {'path': 'song', 'set': {'live': {'areaEnd': 3072, 'sceneLen': 1536}}}\n"
       "21 mcp call patch {'path': 'scene/1', 'set': {'name': 'Verse'}}\n"
       "22 mcp call add_channel {'sample': 'Samples/hit.wav'}\n"
       "23 mcp call arrangement {'action': 'add', 'name': 'Radio', 'copyCurrent': true}\n"
       "24 mcp call stage_room {'action': 'add', 'name': 'Hall'}\n"
       "25 mcp call run_command {'id': 'menu:Help/Load demo song'}\n"
       "25 mcp call patch {'path': 'channel/1', 'set': {'plugin': {'type': 'gl.sampler', 'data': '${D}/private/memo.wav'}}}\n"
       "25 mcp call set_setting {'key': 'export.clipsDir', 'value': '${D}/private'}\n"
       "25 mcp call run_command {'id': 'menu:Help/Restart in safe mode...'}\n"
       "25 mcp call run_command {'id': 'menu:Tools/Audio logger/Keep the last minutes of audio'}\n"
       "25 mcp call set_setting {'key': 'capture.enabled', 'value': false}\n"
       "25 mcp call get_settings {'prefix': 'logger.enabled'}\n"
       "26 mcp call save_project {}\n"
       "28 mcp call layout {'switch': '${N}'}\n"
       "34 mcp call layout {}\n"
       "36 quit discard\n")
  execute_process(COMMAND "${APP}" "${D}/proj/song.gridline.json" --hidden --no-ui-sounds --size 1440x900 --dev-input "${D}/input.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 240)
  file(WRITE "${D}/app.log" "${out}\n---- stderr ----\n${err}")
  string(REPLACE ";" "," out "${out}")  # replies are cut into lists below
  if(NOT rc EQUAL 0)
    message(SEND_ERROR "FAIL ${L}: gridline-app failed (${rc}), see ${D}/app.log")
    continue()
  endif()

  # The layout on screen.
  reply(layout 0 lay)
  if(NOT lay MATCHES "\"active\": *\"${L}\"")
    message(SEND_ERROR "FAIL ${L}: layout does not name the layout on screen: ${lay}")
  endif()

  # The song the assistant built.
  foreach(t IN ITEMS chord_lane:0 chord_lane:1 chord_lane:2 notes:0 notes:1 patch:0 patch:1 patch:2 patch:3 add_channel:0 arrangement:0 stage_room:0 save_project:0)
    string(REPLACE ":" ";" tn "${t}")
    list(GET tn 0 tool)
    list(GET tn 1 n)
    fine(${tool} ${n})
  endforeach()
  reply(notes 1 ref)
  if(NOT ref MATCHES "gl:chord/")
    message(SEND_ERROR "FAIL ${L}: notes reference: ${ref}")
  endif()
  file(READ "${D}/proj/song.gridline.json" saved)
  foreach(part IN ITEMS "\"harmony\"" "\"Bb\"" "\"lfos\"" "\"Sweep\"" "\"perform\"" "\"Verse\"" "hit.wav" "\"Radio\"" "\"Hall\"" "mix the drop" "\"gl.sampler\"")
    string(FIND "${saved}" "${part}" at)
    if(at EQUAL -1)
      message(SEND_ERROR "FAIL ${L}: the saved song lacks ${part}")
    endif()
  endforeach()

  # A file outside the project, the export folder and the library never becomes a plugin's, and folders stay the user's choice.
  reply(patch 4 leak)
  if(NOT leak MATCHES "\"isError\": *true" OR NOT leak MATCHES "outside the folders" OR saved MATCHES "private/memo")
    message(SEND_ERROR "FAIL ${L}: a plugin was given a file outside the allowed folders: ${leak}")
  endif()
  reply(set_setting 0 folder)
  if(NOT folder MATCHES "\"isError\": *true")
    message(SEND_ERROR "FAIL ${L}: an assistant chose a folder: ${folder}")
  endif()

  # A restart closes Gridline, and what listens to the user's playing or keeps their audio is theirs to switch.
  foreach(n IN ITEMS 1 2)
    reply(run_command ${n} ran)
    if(NOT ran MATCHES "\"isError\": *true" OR ran MATCHES "no command")
      message(SEND_ERROR "FAIL ${L}: run_command ran what is the user's: ${ran}")
    endif()
  endforeach()
  reply(set_setting 1 listen)
  if(NOT listen MATCHES "\"isError\": *true")
    message(SEND_ERROR "FAIL ${L}: an assistant switched listening: ${listen}")
  endif()
  reply(get_settings 0 logging)
  if(NOT logging MATCHES "\"value\": *false")
    message(SEND_ERROR "FAIL ${L}: the audio logger is on: ${logging}")
  endif()

  # What would close, replace or reopen the project is blocked in this layout's menus.
  reply(list_commands 0 lc1)
  reply(list_commands 1 lc2)
  reply(list_commands 2 lc3)
  set(listed "${lc1}${lc2}${lc3}")
  string(REPLACE "\": \"" "\":\"" listed "${listed}")
  string(REPLACE "\": true" "\":true" listed "${listed}")
  string(REGEX MATCHALL "ROW\t[^\n]*" rows "${out}")
  set(blocked 0)
  set(rx "^(cmd:file\\.(new|open|quit|close|revert)|menu:(.*/)?(New|New project[^/]*|New from[^/]*|New collaborative[^/]*|Open\\.\\.\\.|Open recent[^/]*|Open collaborative[^/]*|Open project[^/]*|Revert[^/]*|Join collaborative[^/]*|Welcome screen[^/]*|Quit[^/]*|Exit|Restart [^/]*|Close project[^/]*|Load demo song[^/]*|DAWproject file\\.\\.\\.|Recent projects[^/]*)(/.*)?)$")
  foreach(r IN LISTS rows)
    string(REGEX REPLACE "^ROW\t[^\t]*\t([^\t]*)\t.*" "\\1" id "${r}")
    if(NOT id MATCHES "${rx}")
      continue()
    endif()
    math(EXPR blocked "${blocked} + 1")
    string(FIND "${listed}" "\"id\":\"${id}\"" at)
    if(at EQUAL -1)
      if(L STREQUAL "tracker")
        # Tracker's menus shorten words on screen (Mixer -> Mix); a template row drawn that way in the
        # palette is listed by its full name: the listed ids are checked on their own below.
        message(STATUS "tracker: palette row shown with shortened words: ${id}")
      else()
        message(SEND_ERROR "FAIL ${L}: palette row not listed: ${id}")
      endif()
      continue()
    endif()
    # The command's object (its keys are sorted, so "blocked" comes before "id").
    string(SUBSTRING "${listed}" 0 ${at} pre)
    string(FIND "${pre}" "{" open REVERSE)
    string(SUBSTRING "${listed}" ${open} 1600 chunk)
    string(FIND "${chunk}" "}" end)
    string(SUBSTRING "${chunk}" 0 ${end} chunk)
    if(NOT chunk MATCHES "\"blocked\":true")
      message(SEND_ERROR "FAIL ${L}: run_command would run ${id}")
    endif()
  endforeach()
  # Every listed command that would close, replace or reopen the project is blocked too.
  string(REGEX MATCHALL "{[^{}]*\"id\":\"[^\"]*\"[^{}]*}" objs "${listed}")
  set(lblocked 0)
  foreach(o IN LISTS objs)
    string(REGEX REPLACE ".*\"id\":\"([^\"]*)\".*" "\\1" id "${o}")
    if(id MATCHES "${rx}")
      math(EXPR lblocked "${lblocked} + 1")
      if(NOT o MATCHES "\"blocked\":true")
        message(SEND_ERROR "FAIL ${L}: list_commands offers ${id} unblocked")
      endif()
    endif()
  endforeach()
  if(lblocked LESS blocked)
    message(SEND_ERROR "FAIL ${L}: list_commands has ${lblocked} project commands, the palette ${blocked}")
  endif()
  if(blocked LESS 4)
    message(SEND_ERROR "FAIL ${L}: only ${blocked} project rows found in the palette")
  endif()
  reply(run_command 0 rcmd)
  if(NOT rcmd MATCHES "\"isError\": *true" OR NOT rcmd MATCHES "ask the user")
    message(SEND_ERROR "FAIL ${L}: run_command did not refuse the demo song: ${rcmd}")
  endif()

  # Switching the layout.
  reply(layout 1 sw)
  reply(layout 2 now)
  if(NOT sw MATCHES "\"active\": *\"${N}\"" OR NOT now MATCHES "\"active\": *\"${N}\"")
    message(SEND_ERROR "FAIL ${L}: layout did not switch to ${N}: ${sw} / ${now}")
  endif()
  message(STATUS "${name_${L}}: ${blocked} project rows blocked, switched to ${name_${N}}")
endforeach()
