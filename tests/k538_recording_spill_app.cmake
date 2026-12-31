# Gridline - K-472 V7: a recording in progress spills to the disk, so a crash keeps it (the real app, hidden, isolated
# config and home, SDL's dummy audio driver; the input is GRIDLINE_SYNTH_INPUT's generated square wave, two armed tracks:
# insert 1 stereo, insert 2 mono).
#   1. A crash 10 spills (about 10 s) into the recording, the project untouched before it: the session still has a
#      recovery copy, one spill file per take (mono kept mono) and a pointer naming them.
#   2. The next start recovers the project; its banner says a recording was in progress and offers Recover recording,
#      which places both takes where they were recorded (track, start), sample-exact up to a spill at or after the
#      tenth (the take's frames and hash equal what was fed by then), as one undo step.
#      Follow-up: the takes stay (spill and pointer) when the recovered project is saved without Recover recording, and
#      when "Delete all versions" runs; the Options menu and File > Versions offer Recover / Discard recording with
#      the take count; Recover from the menu works; recovered takes undone before a save keep the spill; Discard removes
#      it; recovered takes saved in the project remove it.
#   3. A normal Stop leaves no spill file, folder or pointer, and the takes are in the project's Recorded folder;
#      "Delete all versions" while it records leaves the spill as it is.
#   4. A full disk mid-take (GRIDLINE_DEV_WRITE_FAIL): the spill stops once, one card says so, the recording goes on and
#      Stop places the whole take.
#   cmake -DAPP=<gridline-app> -DOUT=<dir> -P k538_recording_spill_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_DEV_DISK_FREE_GB} "500")  # the versions and spill floors read 500 GB free, whatever the disk has
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")
set(ENV{GRIDLINE_SYNTH_INPUT} "1")
set(ENV{GRIDLINE_NO_UI_SOUNDS} "1")
set(ENV{GRIDLINE_DEV_SPILL_TRACE} "1")
if(NOT FAIL_AT)
  set(FAIL_AT 8)  # the synced write from which every one fails (the spill's pointer, info and create come first)
endif()
set(failures 0)
macro(check msg)
  if(${ARGN})
    message(STATUS "ok - ${msg}")
  else()
    math(EXPR failures "${failures} + 1")
    message(STATUS "FAIL - ${msg}")
  endif()
endmacro()

function(setup tag)
  set(cfg "${OUT}/${tag}/cfg")
  file(MAKE_DIRECTORY "${cfg}/gridline" "${cfg}/user-home" "${OUT}/${tag}/sentinel")
  file(WRITE "${cfg}/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layout\": \"studio\", \"keys.profile\": \"studio\", \"ui.menuStyle\": \"studio\", \"audio.recordBits\": 32}}\n")
  set(ENV{GRIDLINE_CONFIG_HOME} "${cfg}")
  set(ENV{HOME} "${cfg}/user-home")
  set(ENV{GRIDLINE_CRASH_TEST_SENTINEL} "${OUT}/${tag}/sentinel")
  set(cfg "${cfg}" PARENT_SCOPE)
endfunction()

function(run tag frames script)
  file(WRITE "${OUT}/${tag}.txt" "${script}")
  execute_process(COMMAND "${APP}" --hidden --no-ui-sounds --no-update-check --show playlist --size 1280x800 --frames ${frames}
                          --dev-input "${OUT}/${tag}.txt" ${ARGN}
                  RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE err TIMEOUT 300)
  file(WRITE "${OUT}/${tag}.log" "rc ${rc}\n${o}\n--- stderr ---\n${err}")
  set(${tag}_rc "${rc}" PARENT_SCOPE)
  set(${tag}_out "${o}\n${err}" PARENT_SCOPE)
endfunction()

# ---------------------------------------------------------------- 1. the crash, 10 spills in
setup(crash)
set(ENV{GRIDLINE_CRASH_TEST_COPY_SECONDS} "1")
set(ENV{GRIDLINE_CRASH_TEST_NO_RESCUE} "1")
set(ENV{GRIDLINE_CRASH_TEST_FORCE} "segv@spill:10")
run(crash 100000 "1 liverec name 1 Lead vocal for the long first verse take with the room mic
2 liverec name 2 Acoustic guitar double tracked through the old valve preamp
3 liverec arm 1
4 liverec arm 2 mono
6 liverec start
")
unset(ENV{GRIDLINE_CRASH_TEST_FORCE})
unset(ENV{GRIDLINE_CRASH_TEST_NO_RESCUE})
unset(ENV{GRIDLINE_CRASH_TEST_COPY_SECONDS})
check("the session crashed (${crash_rc})" NOT crash_rc EQUAL 0)
check("its recording spilled" crash_out MATCHES "recspill start: on [^\n]*/recording/")
string(REGEX MATCHALL "recspill batch [0-9]+ take [0-9]+ frames [0-9]+ hash [0-9a-f]+" batches "${crash_out}")
list(LENGTH batches nbatches)
check("spills fed for both takes (${nbatches} lines)" nbatches GREATER 19)
check("take 0 is stereo" crash_out MATCHES "recspill take 0 mixer [0-9]+ pass 0 channels 2 tick")
check("take 1 is mono, as Stop writes it" crash_out MATCHES "recspill take 1 mixer [0-9]+ pass 0 channels 1 tick")
file(GLOB_RECURSE spillwavs "${cfg}/gridline/versions/*/recording/*.wav")
list(LENGTH spillwavs nspill)
check("one spill file per take (${nspill})" nspill EQUAL 2)
file(GLOB pointers "${cfg}/gridline/recovery/*.recording")
list(LENGTH pointers nptr)
check("a pointer names them (${nptr})" nptr EQUAL 1)
file(GLOB copies "${cfg}/gridline/recovery/*.gridline")
list(LENGTH copies ncopies)
check("the untouched project has a recovery copy while it records (${ncopies})" ncopies EQUAL 1)

# ---------------------------------------------------------------- 2. Recover recording
file(GLOB reports "${cfg}/gridline/crash-reports/crash-*.txt")
list(LENGTH reports nrep)
check("a crash report (${nrep})" nrep EQUAL 1)
if(nrep EQUAL 1)
  # (V9: each run that opens the recovered project waits for it: a loaded machine opens it after frame 40)
  run(recover 400 "38 waitfor project-loaded 120
40 toastlist
42 toastaction 0
43 waitfor recspill-recovered 60
45 liverec clips
47 undo
49 liverec clips
50 toastlist
" --crash-recover "${reports}")
  string(REGEX MATCH "recovery banner: [^\n]*A recording was in progress: 2 takes were kept up to the crash [(]\"Lead vocal for the long first verse take with the room mic rec\", \"Acoustic guitar double tracked through the old valve preamp rec\"[)][.] Check them, then save to keep them[.]\n" said "${recover_out}")
  check("the banner says a recording was in progress, naming the takes in quotes as the playlist does" said)
  string(REGEX MATCH "recovery banner: [^\n]*(Takes: |Check it, then save to keep it)" twice "${recover_out}")
  check("in one sentence (no second Takes: list, no second Check line)" NOT twice)
  check("and offers Recover recording first" recover_out MATCHES "[[]Recover recording[]] [[]Open versions[]]")
  check("Recover recording placed both takes" recover_out MATCHES "recspill recovered 2 takes into 2 clips\n")
  foreach(t 0 1)
    string(REGEX MATCH "recspill recovered take ${t} mixer ([0-9]+) pass 0 tick ([0-9.]+) track ([0-9]+) start ([0-9]+) length [0-9]+ lane -?[0-9]+ frames ([0-9]+) hash ([0-9a-f]+) new-track -1"
           line "${recover_out}")
    set(mixer "${CMAKE_MATCH_1}")
    set(tick "${CMAKE_MATCH_2}")
    set(track "${CMAKE_MATCH_3}")
    set(frames "${CMAKE_MATCH_5}")
    set(hash "${CMAKE_MATCH_6}")
    check("take ${t} recovered (${line})" line)
    string(REGEX MATCH "recspill take ${t} mixer ([0-9]+) pass 0 channels [12] tick ([0-9.]+)" live "${crash_out}")
    check("take ${t} on its own mixer track (${mixer} = ${CMAKE_MATCH_1}), where it was recorded (tick ${tick} = ${CMAKE_MATCH_2})"
          mixer STREQUAL CMAKE_MATCH_1 AND tick STREQUAL CMAKE_MATCH_2)
    math(EXPR want_track "${t}")
    check("take ${t} on playlist track ${want_track} as Stop places it (${track})" track EQUAL want_track)
    string(REGEX MATCH "recspill batch ([0-9]+) take ${t} frames ${frames} hash ${hash}" fed "${crash_out}")
    set(batch "${CMAKE_MATCH_1}")
    check("take ${t} is sample-exact: its ${frames} frames hash as fed by spill ${batch}" fed)
    if(NOT fed STREQUAL "")
      check("a spill at or after the tenth (${batch})" batch GREATER_EQUAL 10)
    endif()
  endforeach()
  string(REGEX MATCHALL "clippeaks frame [0-9]+:\n(  clip [^\n]*\n)*" lists "${recover_out}")
  list(LENGTH lists nlists)
  check("two clip listings (${nlists})" nlists EQUAL 2)
  if(nlists EQUAL 2)
    list(GET lists 0 before)
    list(GET lists 1 after)
    string(REGEX MATCHALL "  clip " cb "${before}")
    string(REGEX MATCHALL "  clip " ca "${after}")
    list(LENGTH cb ncb)
    list(LENGTH ca nca)
    check("two recovered clips, one undo step removes both (${ncb} -> ${nca})" ncb EQUAL 2 AND nca EQUAL 0)
  endif()
  # The guitar's insert is deleted before Recover recording: its take goes onto a new audio track below the used ones.
  run(recover2 400 "38 waitfor project-loaded 120
40 liverec remove 2
42 toastaction 0
43 waitfor recspill-recovered 60
45 liverec clips
" --crash-recover "${reports}")
  check("the vocal take on its track (0)" recover2_out MATCHES "recspill recovered take 0 mixer [0-9]+ pass 0 tick [0-9.]+ track 0 [^\n]* new-track -1\n")
  check("the guitar's take, its insert gone, on a new track (1)" recover2_out MATCHES "recspill recovered take 1 mixer [0-9]+ pass 0 tick [0-9.]+ track 1 [^\n]* new-track 1\n")
  file(GLOB_RECURSE left "${cfg}/gridline/versions/*/recording/*.wav")
  list(LENGTH left nleft)
  check("recovered but not saved: the spill stays (${nleft})" nleft EQUAL 2)

  # ---------------------------------------------------------------- 2b. saved without Recover recording; Delete all versions
  run(savenorec 300 "38 waitfor project-loaded 120
40 recspill pending
41 versions deleteall
42 recspill pending
44 save \"${OUT}/saved.gridline\"
46 waitfor never-s 1
48 recspill pending
50 quit discard
" --crash-recover "${reports}")
  string(REGEX MATCH "recspill pending: 1\n  pending 0 [0-9]+-[0-9]+ takes 2 in-store 1 [|]" inStore "${savenorec_out}")
  check("the recovered project's versions store holds the crash's recording" inStore)
  check("Delete all versions ran" savenorec_out MATCHES "versions deleteall: 0 left")
  string(REGEX MATCHALL "recspill pending: 1\n" stillPending "${savenorec_out}")
  list(LENGTH stillPending nStill)
  check("the recording is still pending after Delete all versions and after the save (${nStill} of 3)" nStill EQUAL 3)
  check("the project was saved" savenorec_out MATCHES "saved [^\n]*saved[.]gridline")
  file(GLOB_RECURSE left "${cfg}/gridline/versions/*/recording/*.wav")
  list(LENGTH left nleft)
  file(GLOB pointers "${cfg}/gridline/recovery/*.recording")
  list(LENGTH pointers nptr)
  check("saved without Recover recording: the takes and their pointer stay (${nleft} ${nptr})" nleft EQUAL 2 AND nptr EQUAL 1)

  # ---------------------------------------------------------------- 2c. the menus offer it; Recover from the menu; Discard
  set(spilldir "")
  if(nptr EQUAL 1)
    file(STRINGS "${pointers}" dirline REGEX "^dir=")
    string(REGEX REPLACE "^dir=" "" spilldir "${dirline}")
    file(REMOVE_RECURSE "${OUT}/backup")
    file(COPY "${spilldir}" DESTINATION "${OUT}/backup")
    file(COPY "${pointers}" DESTINATION "${OUT}/backup")
  endif()
  run(menu 400 "19 recspill names 3
19 recspill names 5
20 recspill pending
22 menutree dump
23 menutree dump tracker
24 versions window
28 palette run menu:Options/Recover recording (2 takes)
29 waitfor recspill-recovered 60
31 liverec clips
33 undo
35 save \"${OUT}/b.gridline\"
37 waitfor never-m 1
39 recspill pending
41 recspill discard 0
43 recspill confirm
45 recspill pending
47 quit discard
")
  string(REGEX MATCH "recspill names 3: [(]\"Take 1\", \"Take 2\", \"Take 3\"[)]\n" n3 "${menu_out}")
  string(REGEX MATCH "recspill names 5: [(]\"Take 1\", \"Take 2\" and 3 more[)]\n" n5 "${menu_out}")
  check("three takes are named; over three, the first two and a count" n3 AND n5)
  check("Options lists Recover recording with the take count" menu_out MATCHES "\nOptions > Recover recording [(]2 takes[)]\t")
  check("and Discard recording" menu_out MATCHES "\nOptions > Discard recording [(]2 takes[)][.][.][.]\t")
  check("the Tracker's menus list it under Recording and metronome"
        menu_out MATCHES "\nOptions > Recording and metronome > Recover recording [(]2 takes[)]\t")
  string(FIND "${menu_out}" "MENUTREE END" firstEnd)
  string(SUBSTRING "${menu_out}" 0 ${firstEnd} firstDump)
  string(REGEX MATCHALL "> Recover recording [(]2 takes[)]\t" offered "${firstDump}")
  list(LENGTH offered noffered)
  check("once in Studio's menu bar (${noffered})" noffered EQUAL 1)
  check("File > Versions shows it too" menu_out MATCHES "recspill versions card: 1 [|] Recover recording [(]2 takes[)]")
  check("Recover recording from the menu placed both takes" menu_out MATCHES "recspill recovered 2 takes into 2 clips\n")
  string(REGEX MATCHALL "recspill pending: 1\n" stillPending "${menu_out}")
  list(LENGTH stillPending nStill)
  check("recovered, undone, then saved: still pending (${nStill} of 2)" nStill EQUAL 2)
  string(REGEX MATCH "recspill discard: Discard the recording[?] [|] 2 takes kept after Gridline closed unexpectedly [(]\"Lead vocal[^\n]* rec\", \"Acoustic guitar[^\n]* rec\"[)] are deleted from this computer[.] [|] Discard\n" asked "${menu_out}")
  check("Discard asks first, naming the takes" asked)
  check("Discard removed it" menu_out MATCHES "recspill discarded [0-9]+-[0-9]+\n")
  check("nothing pending after" menu_out MATCHES "recspill pending: 0\n")
  file(GLOB_RECURSE left "${cfg}/gridline/versions/*/recording/*")
  list(LENGTH left nleft)
  file(GLOB pointers "${cfg}/gridline/recovery/*.recording")
  list(LENGTH pointers nptr)
  check("no spill file or pointer is left (${nleft} ${nptr})" nleft EQUAL 0 AND nptr EQUAL 0)

  # ---------------------------------------------------------------- 2c. one take cannot be written (a full disk): the project
  # saved with the other one does not give up the safety copy
  file(GLOB_RECURSE second "${cfg}/gridline/Recorded/Clap*.wav")  # (named after the track of the song that is open)
  list(LENGTH second nsecond)
  check("the second take's file from the recoveries before (${nsecond})" nsecond GREATER 0)
  if(spilldir AND EXISTS "${OUT}/backup" AND nsecond GREATER 0)
    get_filename_component(sname "${spilldir}" NAME)
    get_filename_component(sparent "${spilldir}" DIRECTORY)
    file(COPY "${OUT}/backup/${sname}" DESTINATION "${sparent}")
    file(GLOB bptr "${OUT}/backup/*.recording")
    file(COPY ${bptr} DESTINATION "${cfg}/gridline/recovery")
    foreach(f IN LISTS second)  # (a folder of its name: the file cannot be written)
      file(RENAME "${f}" "${f}.away")
      file(MAKE_DIRECTORY "${f}/in-the-way")
    endforeach()
    run(partial 300 "20 recspill pending
21 recspill recover 0
22 waitfor recspill-recovered 60
24 save \"${OUT}/d.gridline\"
26 waitfor never-r 1
28 recspill pending
30 quit discard
")
    check("only one take could be recovered" partial_out MATCHES "recspill recovered 2 takes into 1 clips: cannot write ")
    check("the safety copy stays after the project is saved" partial_out MATCHES "recspill pending: 1\n.*recspill pending: 1\n" AND NOT partial_out MATCHES "recspill removed ")
    foreach(f IN LISTS second)
      file(REMOVE_RECURSE "${f}")
      file(RENAME "${f}.away" "${f}")
    endforeach()
  endif()

  # ---------------------------------------------------------------- 2d. recovered takes saved in the project: the spill goes
  if(spilldir AND EXISTS "${OUT}/backup")
    get_filename_component(sname "${spilldir}" NAME)
    get_filename_component(sparent "${spilldir}" DIRECTORY)
    file(COPY "${OUT}/backup/${sname}" DESTINATION "${sparent}")
    file(GLOB bptr "${OUT}/backup/*.recording")
    file(COPY ${bptr} DESTINATION "${cfg}/gridline/recovery")
  endif()
  run(saverec 300 "20 recspill pending
21 recspill recover 0
22 waitfor recspill-recovered 60
24 save \"${OUT}/c.gridline\"
26 waitfor never-r 1
28 recspill pending
30 quit discard
")
  check("restored for this part (a pending recording)" saverec_out MATCHES "recspill pending: 1\n")
  check("recovered" saverec_out MATCHES "recspill recovered 2 takes into 2 clips\n")
  check("saved with the takes: the spill goes" saverec_out MATCHES "recspill removed [0-9]+-[0-9]+: its recovered takes are saved\n")
  check("nothing pending after the save" saverec_out MATCHES "recspill pending: 0\n")
  file(GLOB_RECURSE left "${cfg}/gridline/versions/*/recording/*")
  list(LENGTH left nleft)
  file(GLOB pointers "${cfg}/gridline/recovery/*.recording")
  list(LENGTH pointers nptr)
  check("no spill file or pointer is left (${nleft} ${nptr})" nleft EQUAL 0 AND nptr EQUAL 0)
endif()

# ---------------------------------------------------------------- 3. a normal Stop leaves no spill
setup(stop)
run(stop 100000 "3 liverec arm 1
4 liverec arm 2 mono
6 liverec start
7 waitfor never-a 2
8 recspill active
9 versions deleteall
10 recspill active
11 waitfor never-c 1.5
12 recspill active
13 liverec stop
14 waitfor never-b 2.5
15 liverec clips
17 quit discard
")
string(REGEX MATCHALL "recspill active: on files 4 in-store 1\n" act "${stop_out}")
list(LENGTH act nact)
check("Delete all versions while it records: the spill (in this project's store) stays whole (${nact} of 3)" nact EQUAL 3 AND stop_out MATCHES "versions deleteall: ")
check("and goes on spilling" NOT stop_out MATCHES "recspill stopped")
check("the recording spilled" stop_out MATCHES "recspill start: on ")
string(REGEX MATCH "recspill end: removed after ([0-9]+) spills" e "${stop_out}")
check("Stop removed the spill (${e})" e AND CMAKE_MATCH_1 GREATER 1)
string(REGEX MATCHALL "  clip [0-9]+ track [01] start [0-9]+ length [0-9]+ muted 0 take -?[0-9]+ frames [0-9]+" placed "${stop_out}")
list(LENGTH placed nplaced)
check("Stop placed both takes (${nplaced})" nplaced EQUAL 2)
file(GLOB_RECURSE recorded "${cfg}/gridline/Recorded/*.wav" "${cfg}/user-home/*.wav")
list(LENGTH recorded nrecorded)
check("in the recording folder (${nrecorded} files)" nrecorded EQUAL 2)
file(GLOB_RECURSE spillwavs "${cfg}/gridline/versions/*/recording/*")
list(LENGTH spillwavs nspill)
file(GLOB recdirs "${cfg}/gridline/versions/*/recording")
list(LENGTH recdirs nrecdirs)
file(GLOB pointers "${cfg}/gridline/recovery/*.recording")
list(LENGTH pointers nptr)
check("no spill file, folder or pointer is left (${nspill} ${nrecdirs} ${nptr})" nspill EQUAL 0 AND nrecdirs EQUAL 0 AND nptr EQUAL 0)

# ---------------------------------------------------------------- 4. the disk fills mid-take
setup(full)
set(ENV{GRIDLINE_DEV_WRITE_FAIL} "enospc@${FAIL_AT}x100000")
run(full 100000 "3 liverec arm 1
6 liverec start
7 waitfor never-a 5
8 toastlist
9 liverec stop
10 waitfor never-b 2.5
11 liverec clips
12 toastlist
14 quit discard
")
unset(ENV{GRIDLINE_DEV_WRITE_FAIL})
string(REGEX MATCHALL "recspill stopped: errno 28 [^\n]*" stops "${full_out}")
list(LENGTH stops nstops)
check("the spill stopped once on the full disk (${stops})" nstops EQUAL 1)
string(REGEX MATCHALL "Recording protection paused" cards "${full_out}")
list(LENGTH cards ncards)
check("one card says so (shown in both listings: ${ncards})" ncards GREATER 0)
check("the recording went on: Stop placed the take" full_out MATCHES "Recorded 1 audio clip ")
string(REGEX MATCH "  clip [0-9]+ track 0 start [0-9]+ length [0-9]+ muted 0 take -?[0-9]+ frames ([0-9]+)" c "${full_out}")
check("the whole take, about 5 s (${CMAKE_MATCH_1} frames)" CMAKE_MATCH_1 GREATER 150000)
check("its spill was removed at Stop" full_out MATCHES "recspill end: removed")

if(failures GREATER 0)
  message(FATAL_ERROR "${failures} check(s) failed")
endif()
