# Gridline - K-479 P2: the played log's feeders in the real app (hidden runs, isolated config, a stand-in MIDI
# keyboard: GRIDLINE_TEST_MIDI=fake). "played dump" lists the log.
#   1. a note from the MIDI keyboard is logged once (by its driver thread) and marked by the interface with the
#      channel it played; a note played inside Gridline (the Pads view's keys) is logged by the interface:
#      four events, two notes, nothing twice;
#   2. notes sent while a project loads (J-167: the interface takes no input then) are in the log afterwards,
#      unmarked (they go to the selected channel, heard while stopped);
#   3. with "Listen to what I play" off (capture.enabled) nothing is logged; the log is sized from
#      capture.keepMinutes at start (2 minutes: a quarter of the ring).
#   cmake -DAPP=<gridline-app> -DDEMO=<demo.gridline.json> -DSOUNDS=<assets/sounds> -DOUT=<dir> -P k479_played_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")
set(ENV{GRIDLINE_TEST_MIDI} "fake")

# The slow project (as J-167's): the demo plus sampler channels that each take a frame to start.
file(READ "${DEMO}" demo)
file(GLOB wavs "${SOUNDS}/classic/*.wav")
list(SORT wavs)
list(SUBLIST wavs 0 10 wavs)
set(chans "")
set(id 9001)
set(n 0)
foreach(w IN LISTS wavs)
  math(EXPR n "${n} + 1")
  string(APPEND chans "{\"id\": ${id}, \"name\": \"Load ${n}\", \"mixerTrack\": 3, \"gain\": 0.7, \"plugin\": {\"type\": \"gl.sampler\", \"data\": \"${w}\"}}, ")
  math(EXPR id "${id} + 1")
endforeach()
string(REPLACE "\"channels\": [" "\"channels\": [${chans}" slow "${demo}")
string(REGEX REPLACE "\"nextId\": *[0-9]+" "\"nextId\": ${id}" slow "${slow}")
file(WRITE "${OUT}/slow project.gridline.json" "${slow}")

function(fail what)
  message(FATAL_ERROR "FAIL: ${what}\n(the run logs: ${OUT}/*.log)")
endfunction()

function(run tag script values)
  file(MAKE_DIRECTORY "${OUT}/${tag}/cfg/gridline" "${OUT}/${tag}/home")
  set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/${tag}/cfg")
  set(ENV{HOME} "${OUT}/${tag}/home")
  file(WRITE "${OUT}/${tag}/cfg/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true${values}}}\n")
  file(WRITE "${OUT}/${tag}/cfg/gridline/midi.json"
       "{\"inputs\": [{\"name\": \"K479 Keys\", \"enabled\": 1, \"port\": 0, \"controller\": \"\", \"notes\": 1}]}\n")
  configure_file("${DEMO}" "${OUT}/${tag}/song.gridline.json" COPYONLY)
  file(WRITE "${OUT}/${tag}/input.txt" "${script}")
  set(ENV{GRIDLINE_DEV_SLOW_LOAD_MS} "150")
  execute_process(COMMAND "${APP}" "${OUT}/${tag}/song.gridline.json" --hidden --no-ui-sounds --no-update-check --size 1280x800
                          --dev-input "${OUT}/${tag}/input.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE e TIMEOUT 240)
  file(WRITE "${OUT}/${tag}.log" "${o}\n---- stderr ----\n${e}")
  if(NOT rc EQUAL 0)
    fail("gridline-app failed in run ${tag} (${rc}): ${e}")
  endif()
  set(out "${o}" PARENT_SCOPE)
endfunction()

# The "played frame <frame>:" block (its summary line and the lines under it).
function(dump var frame)
  string(REGEX MATCH "played frame ${frame}: [^\n]*\n(  [^\n]*\n)*" block "${out}")
  if(block STREQUAL "")
    fail("no played dump at frame ${frame}")
  endif()
  set(${var} "${block}" PARENT_SCOPE)
endfunction()

function(expect what block re)
  if(NOT block MATCHES "${re}")
    fail("${what} (wanted /${re}/ in:\n${block})")
  endif()
  message(STATUS "ok - ${what}")
endfunction()

function(count var block re)
  string(REGEX MATCHALL "${re}" all "${block}")
  list(LENGTH all n)
  set(${var} ${n} PARENT_SCOPE)
endfunction()

# ---- 1 and 2 ----
run(feed "2 loadhold off
4 waitfor midi-settled 5
6 midifake in add \"K479 Keys\"
7 waitfor \"midi-open:K479 Keys\" 10
10 midifake send \"K479 Keys\" 0x90 60 100
14 midifake send \"K479 Keys\" 0x80 60 0
16 pads note on 72 90
20 pads note off 72
22 played dump
24 played clear
26 dialogopen \"${OUT}/slow project.gridline.json\"
27 waitfor project-load-preparing 120
28 midifake send \"K479 Keys\" 0x90 64 80
29 midifake send \"K479 Keys\" 0x80 64 0
30 loadstate
40 waitfor project-loaded 120
42 played dump
44 quit discard
" "")

dump(d1 22)
expect("1: four events, two notes (the keyboard's note and one played inside Gridline)" "${d1}" "played frame 22: events 4 notes 2 ")
count(k "${d1}" "  ev \"K479 Keys\" ")
count(g "${d1}" "  ev \"\\(gridline\\)\" ")
if(NOT k EQUAL 2 OR NOT g EQUAL 2)
  fail("1: the keyboard's note-on and note-off once each, the Pads view's two (${k} and ${g}):\n${d1}")
endif()
message(STATUS "ok - 1: nothing kept twice: the keyboard's 2 events from its driver, the Pads view's 2 from the interface")
expect("1: the keyboard's note-on is marked with the channel it played, not as a control" "${d1}" "  ev \"K479 Keys\" 90 60 100 flags 0 mark [1-9][0-9]* 60 0 0\n")
expect("1: the Pads view's note is logged inside Gridline, marked" "${d1}" "  ev \"\\(gridline\\)\" 90 72 90 flags 2 mark [1-9][0-9]* 72 0 0\n")
expect("1: the two notes, marked, let go" "${d1}" "  note [1-9][0-9]* 60 100 [0-9]+ marked 1 held 0 rec 0\n  note [1-9][0-9]* 72 90 [0-9]+ marked 1 held 0 rec 0\n")

if(NOT out MATCHES "loadstate frame 30: [^\n]*phase preparing")
  string(REGEX MATCH "loadstate frame 30: [^\n]*" ls "${out}")
  fail("2: the notes were not sent while the project loaded (${ls})")
endif()
message(STATUS "ok - 2: the notes went out while the project loaded")
dump(d2 42)
expect("2: the notes sent during the load are in the log afterwards" "${d2}" "played frame 42: events 2 notes 1 ")
expect("2: unmarked (the interface took no input then)" "${d2}" "  ev \"K479 Keys\" 90 64 80 flags 0 mark none\n")
expect("2: as a note on the selected channel" "${d2}" "  note [1-9][0-9]* 64 80 [0-9]+ marked 0 held 0 rec 0\n")

# ---- 3 ----
run(off "4 waitfor midi-settled 5
6 midifake in add \"K479 Keys\"
7 waitfor \"midi-open:K479 Keys\" 10
10 midifake send \"K479 Keys\" 0x90 60 100
12 pads note on 72 90
14 midifake send \"K479 Keys\" 0x80 60 0
16 pads note off 72
20 played dump
22 quit discard
" ", \"capture.enabled\": false, \"capture.keepMinutes\": 2")
dump(d3 20)
expect("3: listening off: nothing is logged" "${d3}" "played frame 20: events 0 notes 0 written 0 capacity 65536 keep 120 listening 0 ")
message(STATUS "ok - 3: a 2-minute keep sized the ring at a quarter (65536 events)")

# ---- R1: the driver threads append while the interface reads and marks (a burst from a thread of its own) ----
run(burst "4 waitfor midi-settled 5
6 midifake in add \"K479 Keys\"
7 waitfor \"midi-open:K479 Keys\" 10
10 midifake burst 20000 \"K479 Keys\"
11 played summary 600
12 played summary 600
20 waitfor k479-burst-settles 4
22 played summary 600
24 quit discard
" "")
string(FIND "${out}" "midifake burst-done: 60000 sent" doneAt)
string(FIND "${out}" "played frame 22:" dumpAt)
if(doneAt LESS 0 OR dumpAt LESS doneAt)
  fail("R1: the burst did not finish before the last dump")
endif()
dump(d4 22)
# 20000 note-ons and note-offs are kept, the bends thinned (one per 4 ms per stream), nothing lost or doubled.
string(REGEX MATCH "played frame 22: events ([0-9]+) notes ([0-9]+) written ([0-9]+)" m "${d4}")
set(ev ${CMAKE_MATCH_1})
set(nn ${CMAKE_MATCH_2})
if(NOT nn EQUAL 20000 OR ev LESS 40000)
  fail("R1: the burst's 20000 notes were not all kept (events ${ev}, notes ${nn})")
endif()
message(STATUS "ok - R1: 60000 messages from a thread of their own while the interface ran: ${nn} notes, ${ev} events (each bend is the last value before a note-off: kept)")

# ---- a control surface (a stand-in Launchpad Pro [MK3] DAW port): its buttons and its Session page's pads are
# controls, never logged; on its Keys page a pad plays a note: logged as that note, flagged as a surface's pad ----
run(surface "4 waitfor midi-settled 5
6 midifake in add \"LPProMK3 DAW\"
7 waitfor \"midi-open:LPProMK3 DAW\" 10
12 surface
14 midifake send \"LPProMK3 DAW\" 0x90 83 100
14 midifake send \"LPProMK3 DAW\" 0x80 83 0
15 midifake send \"LPProMK3 DAW\" 0xB0 104 127
15 midifake send \"LPProMK3 DAW\" 0xB0 104 0
17 played dump
19 midifake send \"LPProMK3 DAW\" 0xB0 94 127
19 midifake send \"LPProMK3 DAW\" 0xB0 94 0
22 surface
24 midifake send \"LPProMK3 DAW\" 0x90 11 100
26 midifake send \"LPProMK3 DAW\" 0x80 11 0
28 played dump
30 quit discard
" "")
if(NOT out MATCHES "surface frame 12: \"LPProMK3 DAW\" type launchpad-pro-mk3" OR NOT out MATCHES "surface frame 22: [^\n]* page Keys")
  fail("surface: the stand-in Launchpad did not run (or reach its Keys page)")
endif()
dump(d5 17)
expect("surface: its buttons and its Session pads are controls: nothing logged" "${d5}" "played frame 17: events 0 notes 0 ")
dump(d6 28)
expect("surface: a pad on its Keys page is logged as the note it played, flagged a surface's pad" "${d6}"
       "played frame 28: events 2 notes 1 [^\n]*\n  ev \"LPProMK3 DAW\" 90 [0-9]+ [0-9]+ flags 4 mark [^\n]*\n  ev \"LPProMK3 DAW\" 90 [0-9]+ 0 flags 4 ")
