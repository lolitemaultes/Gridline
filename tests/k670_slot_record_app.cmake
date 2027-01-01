# Gridline - K-670: recording into a slot of the clip grid (Pads), in the app: the record button of an empty slot. K-534 had
# taken the step that launches the new clip and starts, grows and ends the recording: no note went in, and it never ended.
# A note lands in the clip and one undo removes the whole recording; the clip grows by bars and keeps whole bars; count-in, and
# Stop during it; the bar opened ahead goes at Stop and nothing played is cut; the pads' own layer recording and this one stop
# each other; the end by Stop, by another clip on the track and by closing the Pads window; two armed tracks; audio, also
# stopped before there is a take; a track deleted by someone else keeps an audio take on a track of its own.
#   cmake -DAPP=<gridline-app> -DDEMO=<test_song.gridline.json> -DWAV=<audio file> -DOUT=<dir> -P k670_slot_record_app.cmake
cmake_minimum_required(VERSION 3.19)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/home")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{HOME} "${OUT}/home")
file(READ "${DEMO}" song)
string(JSON slow SET "${song}" tempo 40)  # (a slow song: a busy machine's long frames stay well inside a bar)
file(WRITE "${OUT}/song.gridline.json" "${slow}")
string(JSON song SET "${song}" tracks 1 mode 1)
string(JSON mix GET "${song}" mixer 4 id)
string(JSON song SET "${song}" tracks 1 mixer ${mix})
string(JSON song SET "${song}" mixer 4 armed true)
string(JSON song SET "${song}" mixer 4 input 0)
string(JSON n LENGTH "${song}" playlist)
math(EXPR n "${n} - 1")
foreach(k RANGE ${n} 0 -1)  # (an audio track takes no pattern clips)
  string(JSON at GET "${song}" playlist ${k} track)
  if(at EQUAL 1)
    string(JSON song REMOVE "${song}" playlist ${k})
  endif()
endforeach()
file(WRITE "${OUT}/audio.gridline.json" "${song}")
set(bad "")

# case(<name> <song> "<steps>" <what the steps' STATE lines show...>): steps one per frame; NOTE plays one, W<s> waits,
# B<n> waits until the recording clip has played n bars (its own position: a busy machine moves nothing over a bar line)
function(case name file steps)
  set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/${name}")
  file(MAKE_DIRECTORY "${OUT}/${name}/gridline")
  file(WRITE "${OUT}/${name}/gridline/settings.json" "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true}}\n")
  set(t "5 toasts clear\n7 openwin Live pads\n9 grid2state grid -\n")
  set(f 20)
  string(REPLACE "NOTE" "pads note on 60 100,W0.2,pads note off 60,W0.1" steps "${steps}")
  string(REPLACE "," ";" steps "${steps}")
  foreach(l IN LISTS steps)
    string(REGEX REPLACE "^W" "waitfor never " l "${l}")
    string(REGEX REPLACE "^B(.*)" "waitfor gridbar:\\1 60" l "${l}")
    if(l STREQUAL "STATE")
      set(l "grid2state")
    endif()
    string(APPEND t "${f} ${l}\n")
    math(EXPR f "${f} + 1")
  endforeach()
  file(WRITE "${OUT}/${name}.txt" "${t}${f} quit discard\n")
  execute_process(COMMAND "${APP}" "${OUT}/${file}.gridline.json" --hidden --no-ui-sounds --no-update-check --size 1440x900 --frames 400 --dev-input "${OUT}/${name}.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 240)
  file(WRITE "${OUT}/${name}.log" "${out}\n---- stderr ----\n${err}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "FAIL: ${name}: gridline-app failed (${rc}): ${err}")
  endif()
  string(REPLACE ";" "," out "${out}")
  string(REGEX MATCHALL "gridrec [^\n]*|gridclip 1 9 [^\n]*|gridclip 2 9 [^\n]*|gridaudio [^\n]*" lines "${out}")
  set(got "")
  set(clips "")
  foreach(l IN LISTS lines)
    if(l MATCHES "^gridrec on=([01]) track=-?[0-9]+ started=([01]) notes=[0-9]+ audio=([01]) audiotrack=-?[0-9]+ pending=([01]) playing=([01]) beside=([0-9]+) layer=([01])")
      list(APPEND got "rec ${CMAKE_MATCH_1}${CMAKE_MATCH_2} audio ${CMAKE_MATCH_3}${CMAKE_MATCH_4} playing ${CMAKE_MATCH_5} beside ${CMAKE_MATCH_6} layer ${CMAKE_MATCH_7}${clips}")
      set(clips "")
    else()
      string(REGEX REPLACE "gridclip ([12]) 9 notes ([0-9]+) bars ([0-9]+) last ends in bar ([0-9]+)" "\\1: \\2 notes to bar \\4 of \\3" l "${l}")
      string(APPEND clips " | ${l}")
    endif()
  endforeach()
  list(LENGTH ARGN want)
  list(LENGTH got have)
  math(EXPR from "${have} - ${want}")
  if(from GREATER_EQUAL 0)
    list(SUBLIST got ${from} ${want} got)  # (the first lines are from setting up)
  endif()
  if(NOT "${got}" STREQUAL "${ARGN}")
    list(JOIN got "\n    " got)
    list(JOIN ARGN "\n    " wanted)
    set(bad "${bad}  ${name}:\n    ${got}\n  instead of:\n    ${wanted}\n" PARENT_SCOPE)
  endif()
endfunction()

# "rec <on><started> audio <on><pending> playing <0/1> beside <other armed tracks playing from the same moment> layer <0/1>",
# then the new clips: "<track>: <notes> to bar <the last note's end> of <bars>"
set(start "grid2state slot 1 9,grid2state record 1 9")
# a bar is 6 s; a new clip grows half a bar before its end
case(note song "${start},B0.55,NOTE,STATE,B2.2,STATE,stopvia button,W0.3,STATE,undo,STATE"
     "rec 11 audio 00 playing 1 beside 0 layer 0 | 1: 1 notes to bar 1 of 2" "rec 11 audio 00 playing 1 beside 0 layer 0 | 1: 1 notes to bar 1 of 3" "rec 01 audio 00 playing 0 beside 0 layer 0 | 1: 1 notes to bar 1 of 3" "rec 01 audio 00 playing 0 beside 0 layer 0")
# an undo while it records takes back the last edit (a track put in above), not the bar the clip grew by since
case(undo_meanwhile song "${start},B0.2,grid2state insert 0,B0.7,undo,W0.2,STATE"
     "rec 11 audio 00 playing 1 beside 0 layer 0 | 2: 0 notes to bar 0 of 1" "rec 11 audio 00 playing 1 beside 0 layer 0 | 1: 0 notes to bar 0 of 2")
case(countin song "recopt countin 1,${start},W0.5,STATE,B0.55,NOTE,STATE"
     "rec 10 audio 00 playing 1 beside 0 layer 0 | 1: 0 notes to bar 0 of 1" "rec 11 audio 00 playing 1 beside 0 layer 0 | 1: 1 notes to bar 1 of 2")
case(countin_stopped song "recopt countin 1,${start},W0.5,stopvia button,W1,STATE" "rec 00 audio 00 playing 0 beside 0 layer 0 | 1: 0 notes to bar 0 of 1")
case(other_clip song "${start},B0.55,NOTE,STATE,grid2state launch 1 0,W4,STATE"
     "rec 11 audio 00 playing 1 beside 0 layer 0 | 1: 1 notes to bar 1 of 2" "rec 11 audio 00 playing 1 beside 0 layer 0 | 1: 1 notes to bar 1 of 2" "rec 01 audio 00 playing 1 beside 0 layer 0 | 1: 1 notes to bar 1 of 1")
case(window_closed song "${start},B0.55,NOTE,STATE,grid2state close -,W0.5,NOTE,STATE"
     "rec 11 audio 00 playing 1 beside 0 layer 0 | 1: 1 notes to bar 1 of 2" "rec 11 audio 00 playing 1 beside 0 layer 0 | 1: 1 notes to bar 1 of 2" "rec 01 audio 00 playing 1 beside 0 layer 0 | 1: 1 notes to bar 1 of 1")
# the bar opened ahead goes at Stop, played ones stay: a note in bar 2 and Stop in bar 2, let go or still held
case(stop_in_bar_2 song "${start},B1.6,NOTE,STATE,stopvia button,W0.3,STATE"
     "rec 11 audio 00 playing 1 beside 0 layer 0 | 1: 1 notes to bar 2 of 3" "rec 01 audio 00 playing 0 beside 0 layer 0 | 1: 1 notes to bar 2 of 2")
case(held_at_stop song "${start},B1.3,pads note on 60 100,B1.7,STATE,stopvia button,W0.3,STATE"
     "rec 11 audio 00 playing 1 beside 0 layer 0 | 1: 0 notes to bar 0 of 3" "rec 01 audio 00 playing 0 beside 0 layer 0 | 1: 1 notes to bar 2 of 2")
# two armed tracks: both clips play from the same moment
case(two_tracks song "grid2state arm 1,grid2state arm 2,${start},B0.55,NOTE,STATE"
     "rec 11 audio 00 playing 1 beside 1 layer 0 | 1: 1 notes to bar 1 of 2 | 2: 0 notes to bar 0 of 1")
# the second one plays its channel without being linked to it: it gets the notes too, and one undo takes both back
case(unlinked_armed_track song "grid2state arm 1,grid2state arm 2,${start},B0.55,NOTE,stopvia button,W0.3,STATE,undo,STATE"
     "rec 01 audio 00 playing 0 beside 0 layer 0 | 1: 1 notes to bar 1 of 1 | 2: 1 notes to bar 1 of 1" "rec 01 audio 00 playing 0 beside 0 layer 0")
# the pads' own layer recording and this one: starting one stops the other
case(layer_first song "grid2state layer 1 0,W0.5,STATE,${start},B0.55,NOTE,STATE"
     "rec 00 audio 00 playing 1 beside 0 layer 1" "rec 00 audio 00 playing 1 beside 0 layer 1" "rec 10 audio 00 playing 1 beside 0 layer 0 | 1: 0 notes to bar 0 of 1" "rec 11 audio 00 playing 1 beside 0 layer 0 | 1: 1 notes to bar 1 of 2")
case(layer_second song "${start},B1.6,NOTE,STATE,grid2state layer 1 9,W0.5,NOTE,STATE"
     "rec 11 audio 00 playing 1 beside 0 layer 0 | 1: 1 notes to bar 2 of 3" "rec 01 audio 00 playing 1 beside 0 layer 1 | 1: 1 notes to bar 2 of 2" "rec 01 audio 00 playing 1 beside 0 layer 1 | 1: 1 notes to bar 2 of 2")
set(ENV{GRIDLINE_TEST_INPUT} "${WAV}")
case(audio audio "${start},W1.5,STATE,stopvia button,W2.5,STATE,undo,STATE"
     "rec 00 audio 10 playing 1 beside 0 layer 0" "rec 00 audio 00 playing 0 beside 0 layer 0 | gridaudio 1 9" "rec 00 audio 00 playing 0 beside 0 layer 0")
case(audio_stopped_at_once audio "recopt countin 1,${start},W0.3,stopvia button,W1.5,STATE" "rec 00 audio 00 playing 0 beside 0 layer 0")
case(audio_partner audio "${start},W1.5,grid2state partner 1,W3,STATE" "rec 00 audio 00 playing 1 beside 0 layer 0 | gridaudio 4 9")

if(bad)
  message(FATAL_ERROR "FAIL:\n${bad}")
endif()
message(STATUS "k670_slot_record_app: ok")
