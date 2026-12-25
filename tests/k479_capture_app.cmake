# Gridline - K-479 P3: Capture what I just played in the real app (hidden runs, isolated config, a stand-in MIDI
# keyboard: GRIDLINE_TEST_MIDI=fake), in Studio and in the Tracker. Two notes played while stopped, then Capture
# (Studio: its key Ctrl+Alt+R; the Tracker: a pin added by hand (none there as designed); the bar part and the pin checked):
#   - the dot: nothing new before, something new after playing, gone after the capture;
#   - the two notes in the pattern (Studio: a new pattern when the current one has notes; the Tracker: the
#     current pattern from the cursor row), one undo step "Capture 2 notes";
#   - Capture again: already captured, nothing changes;
#   - undo: the notes go, the dot comes back; Capture again works.
#   cmake -DAPP=<gridline-app> -DDEMO=<demo.gridline.json> -DOUT=<dir> -P k479_capture_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")
set(ENV{GRIDLINE_TEST_MIDI} "fake")

function(fail what)
  message(FATAL_ERROR "FAIL: ${what}\n(the run logs: ${OUT}/*.log)")
endfunction()

function(run tag values extra script)
  file(MAKE_DIRECTORY "${OUT}/${tag}/cfg/gridline" "${OUT}/${tag}/home")
  set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/${tag}/cfg")
  set(ENV{HOME} "${OUT}/${tag}/home")
  file(WRITE "${OUT}/${tag}/cfg/gridline/settings.json" "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true${values}}}\n")
  if(DEFINED run_midi)  # (a section's own MIDI settings: run_midi set before the run)
    file(WRITE "${OUT}/${tag}/cfg/gridline/midi.json" "${run_midi}")
  else()
    file(WRITE "${OUT}/${tag}/cfg/gridline/midi.json"
         "{\"inputs\": [{\"name\": \"K479 Keys\", \"enabled\": 1, \"port\": 0, \"controller\": \"\", \"notes\": 1}]}\n")
  endif()
  if(DEFINED run_song)  # (a section's own song: run_song set before the run)
    configure_file("${run_song}" "${OUT}/${tag}/song.gridline.json" COPYONLY)
  else()
    configure_file("${DEMO}" "${OUT}/${tag}/song.gridline.json" COPYONLY)
  endif()
  file(WRITE "${OUT}/${tag}/input.txt" "${script}")
  execute_process(COMMAND "${APP}" "${OUT}/${tag}/song.gridline.json" --hidden --no-ui-sounds --no-update-check --size 1440x900 ${extra}
                          --dev-input "${OUT}/${tag}/input.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE e TIMEOUT 240)
  file(WRITE "${OUT}/${tag}.log" "${o}\n---- stderr ----\n${e}")
  if(NOT rc EQUAL 0)
    fail("gridline-app failed in run ${tag} (${rc}): ${e}")
  endif()
  set(out "${o}" PARENT_SCOPE)
endfunction()

function(line var prefix frame)
  string(REGEX MATCH "${prefix} frame ${frame}: [^\n]*" l "${out}")
  if(l STREQUAL "")
    fail("no \"${prefix}\" line at frame ${frame}")
  endif()
  set(${var} "${l}" PARENT_SCOPE)
endfunction()

function(expect what text re)
  if(NOT text MATCHES "${re}")
    fail("${what} (wanted /${re}/ in: ${text})")
  endif()
  message(STATUS "ok - ${what}")
endfunction()

# Capture: Studio by its key (Ctrl+Alt+R), the Tracker by a header pin the person adds (it has neither a key
# nor a pin there as designed: a pin takes the header a button column).
function(script_for lay var)
  if(lay STREQUAL "tracker")
    set(cap "toolbar run 0")
    set(pin "\n@ toolbar pin cmd:transport.capture Capture")
  else()
    set(cap "sdlkey r down ctrl+alt\n@ sdlkey r up ctrl+alt")
    set(pin "")
  endif()
  set(s "4 waitfor midi-settled 5
5 toolbar dump${pin}
6 midifake in add \"K479 Keys\"
7 waitfor \"midi-open:K479 Keys\" 10
8 capture state
9 recopt list
10 midifake send \"K479 Keys\" 0x90 60 100
14 midifake send \"K479 Keys\" 0x80 60 0
16 midifake send \"K479 Keys\" 0x90 64 90
20 midifake send \"K479 Keys\" 0x80 64 0
22 capture state
24 ${cap}
26 recopt list
28 capture state
30 ${cap}
32 recopt list
34 undo
36 capture state
38 recopt list
40 ${cap}
42 recopt list
44 quit discard
")
  # (an "@" line runs on the same frame as the line before it)
  string(REGEX REPLACE "([0-9]+) ([^\n]*)\n@ " "\\1 \\2\n\\1 " s "${s}")
  set(${var} "${s}" PARENT_SCOPE)
endfunction()

foreach(lay studio tracker)
  script_for(${lay} script)
  if(lay STREQUAL "tracker")
    run(${lay} ", \"ui.layout\": \"tracker\", \"keys.profile\": \"tracker\", \"ui.menuStyle\": \"tracker\"" "--layout;tracker" "${script}")
    expect("tracker: no pins as designed" "${out}" "TOOLBAR tracker own 0/0 parts pins pins\n")
    expect("tracker: Capture pinned by hand" "${out}" "TOOLBAR pin cmd:transport.capture ok")
  else()
    run(${lay} "" "" "${script}")
    expect("studio: the bar has Capture right after the transport" "${out}" "TOOLBAR studio [^\n]* transport capture ")
  endif()
  line(s8 "capture" 8)
  line(s22 "capture" 22)
  line(s28 "capture" 28)
  line(s36 "capture" 36)
  expect("${lay}: nothing new before playing (no dot)" "${s8}" " new 0 kept 0 ")
  expect("${lay}: two notes played while stopped: the dot" "${s22}" " new 1 kept 2 ")
  line(n26 "recnotes" 26)
  expect("${lay}: Capture (its key / its pin): the two notes, one undo step" "${n26}" " 60@0\\+[0-9]+ 64@[0-9]+\\+[0-9]+ undo \"Capture 2 notes\"")
  expect("${lay}: captured: the dot goes out" "${s28}" " new 0 kept 0 ")
  line(n32 "recnotes" 32)
  string(REGEX REPLACE "recnotes frame [0-9]+:" "" a26 "${n26}")
  string(REGEX REPLACE "recnotes frame [0-9]+:" "" a32 "${n32}")
  if(NOT a26 STREQUAL a32)
    fail("${lay}: the second Capture changed something\n${n26}\n${n32}")
  endif()
  message(STATUS "ok - ${lay}: Capture again: already captured, nothing changes")
  expect("${lay}: undo brings the dot back" "${s36}" " new 1 kept 2 ")
  line(n9 "recnotes" 9)
  line(n38 "recnotes" 38)
  string(REGEX REPLACE "recnotes frame [0-9]+: pattern [0-9-]+ \"[^\"]*\"" "" b9 "${n9}")
  string(REGEX REPLACE " undo [^\n]*" "" b9 "${b9}")
  string(REGEX REPLACE "recnotes frame [0-9]+: pattern [0-9-]+ \"[^\"]*\"" "" b38 "${n38}")
  string(REGEX REPLACE " undo [^\n]*" "" b38 "${b38}")
  if(lay STREQUAL "tracker" AND NOT b9 STREQUAL b38)
    fail("${lay}: undo did not take the notes back\n${n9}\n${n38}")
  endif()
  message(STATUS "ok - ${lay}: undo takes the notes back")
  line(n42 "recnotes" 42)
  expect("${lay}: after undo, Capture takes them again" "${n42}" " 60@0\\+[0-9]+ 64@[0-9]+\\+[0-9]+ undo \"Capture 2 notes\"")
endforeach()

# ---- R16: a log over 50,000 events is worked out on a worker; the notes come in a later frame, all of them ----
run(large "" "" "4 waitfor midi-settled 5
6 midifake in add \"K479 Keys\"
7 waitfor \"midi-open:K479 Keys\" 10
10 midifake burst 17000 \"K479 Keys\"
12 waitfor never 3
14 played summary
16 capture
18 waitfor never 1
20 capture state
22 recopt list
24 quit discard
")
line(p14 "played" 14)
expect("R16: 51,000 events kept" "${p14}" "events 51000 notes 17000 ")
line(c16 "capture" 16)
expect("R16: Capture hands a large log to a worker (nothing written in that frame)" "${c16}" "notes 0 where 0 ")
line(s20 "capture" 20)
expect("R16: then done, everything taken" "${s20}" " new 0 kept 0 working 0")
line(n22 "recnotes" 22)
expect("R16: 17,000 notes in one pattern, one undo step" "${n22}" "\"Captured 1\" recording 0 notes 17000:[^\n]* undo \"Capture 17000 notes\"")

# ---- P4: played at 92 BPM while stopped (16 8ths, accented on the beats, sent on their own clock): the project has
# music, so its tempo stays; the capture says it was played at about 92 BPM; "Use 92 BPM" sets it, one undo step ----
set(sends "")
foreach(i RANGE 0 15)
  math(EXPR on "1000 + ${i} * 326")
  math(EXPR off "${on} + 120")
  math(EXPR beat "${i} % 2")
  if(beat EQUAL 0)
    set(v 110)
  else()
    set(v 60)
  endif()
  string(APPEND sends "10 midifake later ${on} \"K479 Keys\" 0x90 60 ${v}\n10 midifake later ${off} \"K479 Keys\" 0x80 60 0\n")
endforeach()
run(tempo "" "" "4 waitfor midi-settled 5
6 midifake in add \"K479 Keys\"
7 waitfor \"midi-open:K479 Keys\" 10
${sends}12 waitfor never 7.5
14 played summary
16 capture
18 capture usetempo
20 quit discard
")
line(p14 "played" 14)
expect("P4: the 16 notes arrived" "${p14}" "notes 16 ")
line(c16 "capture" 16)
string(REGEX MATCH "guess ([0-9.]+) tempo-set ([01]) tempo ([0-9.]+)" m "${c16}")
set(g ${CMAKE_MATCH_1})
set(ts ${CMAKE_MATCH_2})
if(g STREQUAL "" OR g LESS 91 OR g GREATER 93 OR NOT ts EQUAL 0)
  fail("P4: the guess was not about 92 BPM with the tempo kept (${c16})")
endif()
message(STATUS "ok - P4: played at about ${g} BPM; the project with music keeps its tempo")
line(u18 "capture" 18)
expect("P4: Use 92 BPM for the song, one undo step" "${u18}" "tempo 9[123]\\.[0-9]+ undo \"Use 9[123] BPM\"")

# ---- The Tracker: Capture has no key of its own, but a key the person gives it (Settings > Keys) runs it ----
# (No --layout here: a dev run with --layout keeps the saved keys out; the settings choose the Tracker.)
run(trackerkey ", \"ui.layout\": \"tracker\", \"keys.profile\": \"tracker\", \"ui.menuStyle\": \"tracker\", \"keys.bindings.tracker\": \"{\\\"transport.capture\\\": [\\\"Ctrl+Alt+Shift+Y\\\"]}\"" "" "4 waitfor midi-settled 5
6 midifake in add \"K479 Keys\"
7 waitfor \"midi-open:K479 Keys\" 10
10 midifake send \"K479 Keys\" 0x90 60 100
14 midifake send \"K479 Keys\" 0x80 60 0
18 sdlkey y down ctrl+alt+shift
18 sdlkey y up ctrl+alt+shift
22 recopt list
24 capture state
26 quit discard
")
line(k22 "recnotes" 22)
expect("tracker: the person's own key (Ctrl+Alt+Shift+Y) runs Capture" "${k22}" " 60@0\\+[0-9]+ undo \"Capture 1 note\"")
line(k24 "capture" 24)
expect("tracker: ... and the dot goes out" "${k24}" " new 0 kept 0 ")

# ---- The Tracker: Capture pinned by hand takes the header a button column; taken off, the header is whole again
# (the instrument list's bank strip reads 01-0B at 1440x900 without pins, 01-06 with the pin column) ----
run(pinlayout ", \"ui.layout\": \"tracker\", \"keys.profile\": \"tracker\", \"ui.menuStyle\": \"tracker\"" "--layout;tracker" "4 waitfor midi-settled 5
6 midifake in add \"K479 Keys\"
7 waitfor \"midi-open:K479 Keys\" 10
8 atitem \"01-0B\"
8 atitem \"01-06\"
10 toolbar pin cmd:transport.capture Capture
12 midifake send \"K479 Keys\" 0x90 60 100
14 midifake send \"K479 Keys\" 0x80 60 0
16 atitem \"01-0B\"
16 atitem \"01-06\"
18 toolbar run 0
22 recopt list
24 toolbar unpin cmd:transport.capture
26 toolbar dump
28 atitem \"01-0B\"
28 atitem \"01-06\"
30 quit discard
")
foreach(f 8 28)
  if(out MATCHES "atitem frame ${f}: \"01-0B\" not shown" OR NOT out MATCHES "atitem frame ${f}: \"01-06\" not shown")
    fail("tracker: no pins: the instrument list's rows 01-0B (frame ${f})")
  endif()
endforeach()
message(STATUS "ok - tracker: no pins: the header whole (the instrument list shows 01-0B), before pinning and after unpinning")
if(NOT out MATCHES "atitem frame 16: \"01-0B\" not shown" OR out MATCHES "atitem frame 16: \"01-06\" not shown")
  fail("tracker: Capture pinned: its column (the list 01-06)")
endif()
message(STATUS "ok - tracker: Capture pinned by hand: a pin column (the list 01-06)")
line(p22 "recnotes" 22)
expect("tracker: the hand-made pin runs Capture" "${p22}" " 60@0\\+[0-9]+ undo \"Capture 1 note\"")
expect("tracker: unpinned: no pins again" "${out}" "TOOLBAR tracker own 0/0 parts pins pins\n")

# ---- P6: a linked control (CC 21 -> the Kick's volume) moved while the notes played, while stopped: the capture
# writes the moves as the pattern's automation, as a recording records them; in the same undo step ----
file(READ "${DEMO}" song)
string(REPLACE "\"links\": []," "\"links\": [{\"cc\": 21, \"owner\": 20, \"index\": 0}]," song "${song}")
if(NOT song MATCHES "\"cc\": 21")
  fail("P6: the song has the link")
endif()
file(WRITE "${OUT}/linked_song.gridline.json" "${song}")
set(run_song "${OUT}/linked_song.gridline.json")
run(linked "" "" "4 waitfor midi-settled 5
6 midifake in add \"K479 Keys\"
7 waitfor \"midi-open:K479 Keys\" 10
10 midifake send \"K479 Keys\" 0x90 60 100
11 midifake send \"K479 Keys\" 0xB0 21 32
12 midifake send \"K479 Keys\" 0xB0 21 96
14 midifake send \"K479 Keys\" 0x80 60 0
18 capture
20 quit discard
")
unset(run_song)
line(l18 "capture" 18)
expect("P6: the linked moves are replayed with the note, one undo step" "${l18}" "notes 1 .* controls 2 clips 0 undo \"Capture 1 note\"")

# ---- P6b: live recording keeps MIDI 2.0 per-note data (as Capture does, one reading: perNoteExpression): a UMP note
# with a per-note pitch bend (+12 semitones at a 48 range) and a registered per-note timbre (0.75; 0.5 is the centre a lane leaves out), recorded in pattern
# mode: the recorded note's bend and timbre lanes hold them ----
run(midi2live "" "" "4 waitfor midi-settled 5
6 midifake in add \"K479 Keys\"
7 waitfor \"midi-open:K479 Keys\" 10
8 sdlkey l down
9 sdlkey l up
10 recopt arm 1
11 sdlkey space down
12 sdlkey space up
14 midifake ump \"K479 Keys\" 40903C00 C0000000
16 midifake ump \"K479 Keys\" 40603C00 A0000000
18 midifake ump \"K479 Keys\" 40003C01 C0000000
20 midifake ump \"K479 Keys\" 40803C00 00000000
22 sdlkey space down
23 sdlkey space up
24 recopt arm 0
26 notes
28 quit discard
")
string(REGEX MATCH "note [0-9]+ start [0-9]+ len [0-9]+ pitch 60 [^\n]*" n60 "${out}")
if(n60 STREQUAL "")
  fail("P6b: the UMP note was recorded (${out})")
endif()
expect("P6b: live recording keeps the per-note pitch bend (12 semitones)" "${n60}" "bend [1-9][0-9]* [^\n]*:12\\.00")
expect("P6b: ... and the per-note timbre (0.75, kept as 0.25 off the lane's centre)" "${n60}" "timbre [1-9][0-9]*:0\\.25")

# ---- P6b: song mode, two inputs on MIDI channels 1 and 2 routed to two rack channels (Kick, Clap) while the song
# plays: a capture makes two takes (a pattern and clip each) on two tracks from the same bar, in one undo step; undo
# takes both away ----
set(run_midi "{\"inputs\": [{\"name\": \"K479 Keys\", \"enabled\": 1, \"port\": 0, \"controller\": \"\", \"notes\": 1}, {\"name\": \"K479 Pads\", \"enabled\": 1, \"port\": 0, \"controller\": \"\", \"notes\": 1}], \"byChannel\": 1, \"route\": [0, 1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1]}\n")
run(songsplit "" "" "4 waitfor midi-settled 5
6 midifake in add \"K479 Keys\"
6 midifake in add \"K479 Pads\"
7 waitfor \"midi-open:K479 Keys|K479 Pads\" 10
8 transport
9 sdlkey space down
10 sdlkey space up
12 midifake send \"K479 Keys\" 0x90 60 100
13 midifake send \"K479 Pads\" 0x91 40 100
14 waitfor never 0.3
15 midifake send \"K479 Keys\" 0x80 60 0
15 midifake send \"K479 Pads\" 0x81 40 0
16 transport
17 sdlkey space down
18 sdlkey space up
20 capture
22 capture state
24 undo
26 capture state
28 quit discard
")
unset(run_midi)
line(t8 "transport" 8)
expect("P6b: the song plays in song mode" "${t8}" " mode 1")
line(c20 "capture" 20)
expect("P6b: song mode, two channels: two takes, one undo step" "${c20}" "notes 2 where 3 [^\n]* clips 2 undo \"Capture 2 notes\"")
string(REGEX MATCHALL "capture take frame 20: track ([0-9]+) start ([0-9]+)" takes "${out}")
list(LENGTH takes nt)
string(REGEX MATCH "capture take frame 20: track ([0-9]+) start ([0-9]+) pattern \"([^\"]*)\"[^\n]*\ncapture take frame 20: track ([0-9]+) start ([0-9]+) pattern \"([^\"]*)\"" _ "${out}")
if(NOT nt EQUAL 2 OR CMAKE_MATCH_1 STREQUAL CMAKE_MATCH_4 OR NOT CMAKE_MATCH_2 STREQUAL CMAKE_MATCH_5 OR CMAKE_MATCH_3 STREQUAL CMAKE_MATCH_6)
  fail("P6b: the takes: two tracks, one bar, a pattern each (${takes} | ${CMAKE_MATCH_3} / ${CMAKE_MATCH_6})")
endif()
message(STATUS "ok - P6b: the takes on tracks ${CMAKE_MATCH_1} and ${CMAKE_MATCH_4}, both from tick ${CMAKE_MATCH_2} (${CMAKE_MATCH_3}, ${CMAKE_MATCH_6})")
line(s22 "capture" 22)
expect("P6b: both takes there" "${s22}" "takes-alive 2")
line(s26 "capture" 26)
expect("P6b: one undo takes both away" "${s26}" "takes-alive 0")

# ---- P6b: the assistants' tools in the app (AppBridge::capture): capture_state counts what was played (never the
# notes), capture_played captures it in one undo step "AI: ..."; listen true is refused, listen false switches it off ----
run(mcp "" "" "4 waitfor midi-settled 5
6 midifake in add \"K479 Keys\"
7 waitfor \"midi-open:K479 Keys\" 10
10 midifake send \"K479 Keys\" 0x90 60 100
12 midifake send \"K479 Keys\" 0x80 60 0
13 midifake send \"K479 Keys\" 0x90 64 90
15 midifake send \"K479 Keys\" 0x80 64 0
18 mcp call capture_state {}
20 mcp call capture_played {'take': 'phrase', 'quantise_starts': true}
22 recopt list
24 mcp call capture_state {'listen': true}
26 mcp call capture_state {'listen': false}
28 quit discard
")
string(REGEX MATCHALL "MCP RESULT capture_state [^\n]*" st "${out}")
string(REGEX MATCH "MCP RESULT capture_played [^\n]*" cp "${out}")
list(LENGTH st nst)
if(NOT nst EQUAL 3)
  fail("P6b mcp: three capture_state replies (${nst})")
endif()
list(GET st 0 st0)
list(GET st 1 st1)
list(GET st 2 st2)
expect("P6b mcp: capture_state counts the two notes, their input" "${st0}" "newNotes[^,]*2.*K479 Keys")
if(st0 MATCHES "\"pitch\"|\"events\"")
  fail("P6b mcp: capture_state never returns the notes (${st0})")
endif()
expect("P6b mcp: capture_played takes them" "${cp}" "notes[^,]*2")
line(r22 "recnotes" 22)
expect("P6b mcp: ... in one undo step \"AI: ...\"" "${r22}" "undo \"AI: ")
expect("P6b mcp: listen true is the user's" "${st1}" "isError[^,]*true")
expect("P6b mcp: listen false is taken" "${st2}" "listening[^,]*false")
