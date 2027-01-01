# Gridline - K-094 / K-666: two people in one song (two hidden Gridline windows, each with its own config, over real ICE). Sam has a
# slot selected, a track armed for MIDI and a clip playing over the arrangement. Alex puts a track in above, then moves it
# below them, then deletes a track Sam records into: on Sam's computer all of that stays with its tracks, and the recording
# stops without a clip in the neighbour's slot.
#   cmake -DAPP=<gridline-app> -DDEMO=<test_song.gridline.json> -DOUT=<dir> -P k094_tracks_place_collab_app.cmake
cmake_minimum_required(VERSION 3.19)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/homeA" "${OUT}/homeB")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
file(COPY_FILE "${DEMO}" "${OUT}/song.gridline.json")
file(WRITE "${OUT}/a.txt" "5 collab profile Alex
6 grid2state grid -
10 collab new \"${OUT}/Alex/Song\"
20 collab invite \"${OUT}/invite.txt\"
21 waitfor collab-invite-ready 30
30 waitfor collab-connected 120
31 waitfor collab-synced 60
40 waitfor collab-channel:Ready 90
41 grid2state insert 0
42 collab edit Inserted
50 waitfor collab-channel:Seen1 90
51 grid2state move 0 4
52 collab edit Moved
60 waitfor collab-channel:Recording 90
61 grid2state partner 1
62 collab edit Deleted
70 waitfor collab-channel:Seen3 90
71 waitfor collab-synced 60
72 collab report \"${OUT}/a.json\"
73 waitfor never 3
90 quit
")
file(WRITE "${OUT}/b.txt" "5 collab profile Sam
10 collab join \"${OUT}/invite.txt\" \"${OUT}/Sam/Song\"
11 waitfor collab-joined 120
12 waitfor collab-synced 60
20 openwin Live pads
22 grid2state slot 1 3
23 grid2state arm 2
24 grid2state launch 1 0
25 waitfor never 3
26 grid2state
27 livestate
28 collab edit Ready
30 waitfor collab-channel:Inserted 90
31 waitfor never 1
32 grid2state
33 livestate
34 collab edit Seen1
40 waitfor collab-channel:Moved 90
41 waitfor never 1
42 grid2state
43 livestate
44 grid2state slot 1 9
45 grid2state record 1 9
46 waitfor never 3
47 grid2state
48 collab edit Recording
50 waitfor collab-channel:Deleted 90
51 waitfor never 2
52 grid2state
53 livestate
54 collab edit Seen3
55 waitfor collab-synced 60
56 waitfor never 2
57 collab report \"${OUT}/b.json\"
90 quit
")
execute_process(
  COMMAND ${CMAKE_COMMAND} -E env GRIDLINE_CONFIG_HOME=${OUT}/cfgA HOME=${OUT}/homeA
          "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --no-update-check --layout studio --dev-input "${OUT}/a.txt"
  COMMAND ${CMAKE_COMMAND} -E env GRIDLINE_CONFIG_HOME=${OUT}/cfgB HOME=${OUT}/homeB
          "${APP}" --hidden --no-ui-sounds --no-update-check --layout studio --dev-input "${OUT}/b.txt"
  RESULTS_VARIABLE rcs OUTPUT_FILE "${OUT}/b.out" ERROR_FILE "${OUT}/run.err" TIMEOUT 420)
if(NOT rcs STREQUAL "0;0")
  message(FATAL_ERROR "FAIL: exit codes ${rcs}")
endif()
file(STRINGS "${OUT}/b.out" out REGEX "^( +(selslot|armedmidi|gridclip|gridrec|live) |livestate )")
list(JOIN out "\n" out)
string(PREPEND out "\n")
set(bad "")
# expect(<frame of Sam's livestate> <the state's lines before it, a pattern> <the track the clip plays on>)
function(expect frame state playing)
  string(REGEX MATCH "\n([^:]*)\nlivestate frame ${frame}: ([^\n]*)((\n +live [^\n]*)*)" m "${out}")
  set(before "${CMAKE_MATCH_1}")
  set(lives "${CMAKE_MATCH_3}")
  string(REGEX MATCHALL "live [0-9]+ active [1-9][0-9]* queued 0 off 1" on "${lives}")
  if(NOT before MATCHES "${state}" OR NOT on MATCHES "^live ${playing} active [0-9]+ queued 0 off 1$")
    set(bad "${bad}  frame ${frame}: expected ${state} and track ${playing} playing:\n${before}\n  ${on}\n" PARENT_SCOPE)
  endif()
endfunction()
expect(27 "selslot 1 3\n  armedmidi 2\n  gridrec on=0 [^\n]*$" 1)                 # as Sam set it
expect(33 "selslot 2 3\n  armedmidi 3\n  gridrec on=0 [^\n]*$" 2)                 # Alex put a track in above
expect(43 "selslot 1 3\n  armedmidi 2\n  gridrec on=0 [^\n]*$" 1)                 # and moved it below
# Alex deleted track 1 (Sam recorded into it): track 2 is now 1, with its own new clip, which plays on; nothing records
expect(53 "selslot 1 9\n  armedmidi 1\n  gridclip 1 9 [^\n]*\n  gridrec on=0 [^\n]*$" 1)
if(NOT out MATCHES "gridrec on=1 track=1 started=1 ")
  string(APPEND bad "  Sam's recording had not started when Alex deleted its track\n")
endif()
file(READ "${OUT}/a.json" a)
file(READ "${OUT}/b.json" b)
string(JSON a GET "${a}" song)
string(JSON b GET "${b}" song)
if(NOT a STREQUAL b)
  string(APPEND bad "  the two songs differ\n")
endif()
if(bad)
  message(FATAL_ERROR "FAIL:\n${bad}")
endif()
message(STATUS "k094_tracks_place_collab_app: ok")
