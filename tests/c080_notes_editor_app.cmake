# Gridline - c080: the Notes plugin's rich page editor, driven by typing in the app.
#  1. 20 KB of multi-byte notes: one character typed at the start; the page saved is that character
#     followed by the old page, byte for byte (old notes stay byte-identical).
#  2. Markdown-style typing on an empty page: "- " makes a bullet, Enter continues the list, "[ ] " at
#     the start of an item makes a task, Enter on an empty item ends the list.
#  3. The To-dos view lists the tasks of every page.
#  4. References (track, channel, scene) get ids on first use, keep them, and resolve live.
#  5. Chord, marker, piano roll note range and workspace references resolve.
#   cmake -DAPP=<gridline-app> -DOUT=<dir> -P c080_notes_editor_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/cfg/gridline" "${OUT}/home")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/cfg")
set(ENV{HOME} "${OUT}/home")
file(WRITE "${OUT}/cfg/gridline/settings.json" "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true}}\n")

function(run name frames)
  execute_process(COMMAND "${APP}" --hidden --no-ui-sounds --plugin gl.notes --size 1440x900 --dev-input "${OUT}/${name}.txt"
                          --fixed-dt 16 --frames ${frames} --screenshot "${OUT}/${name}.ppm"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 180)
  file(WRITE "${OUT}/${name}.log" "${out}\n---- stderr ----\n${err}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "FAIL: gridline-app failed in ${name} (${rc})")
  endif()
endfunction()

# 1. typing keeps old notes whole
string(REPEAT "Grüße, Ünïcödé 漢字かな 🎹🎛 **not bold** [x] line\n" 400 notes)
file(WRITE "${OUT}/notes.txt" "${notes}")
file(WRITE "${OUT}/keep.txt" "5 toasts clear
8 notesed set \"${OUT}/notes.txt\"
12 notesed caret 0 0
16 text X
22 notesed dump \"${OUT}/after.txt\"
")
run(keep 26)
file(READ "${OUT}/after.txt" after HEX)
file(READ "${OUT}/notes.txt" before HEX)
if(NOT after STREQUAL "58${before}")
  message(FATAL_ERROR "FAIL: the notes changed beyond the typed character")
endif()
message(STATUS "ok - old notes stay byte-identical after typing one character")

# 2. markdown-style typing
file(WRITE "${OUT}/empty.txt" "")
file(WRITE "${OUT}/type.txt" "5 toasts clear
8 notesed set \"${OUT}/empty.txt\"
12 notesed focus
14 text - item
24 key enter
30 text [ ] task
42 key enter
48 key enter
54 text done
64 notesed dump \"${OUT}/typed.txt\"
")
run(type 68)
file(READ "${OUT}/typed.txt" typed)
if(NOT typed STREQUAL "- item\n[ ] task\ndone")
  message(FATAL_ERROR "FAIL: markdown-style typing gave [${typed}]")
endif()
message(STATUS "ok - typed list, task and list end as note text")

# 3. the To-dos view gathers the tasks of every page (open and ticked)
file(WRITE "${OUT}/p1.txt" "[ ] first\n[x] done one\nplain line")
file(WRITE "${OUT}/p3.txt" "# Mix\n  [ ] nested task")
file(WRITE "${OUT}/todo.txt" "5 toasts clear
8 notesed set \"${OUT}/p1.txt\" 1
10 notesed set \"${OUT}/p3.txt\" 3
14 notesed todos on
")
run(todo 20)
file(READ "${OUT}/todo.log" todolog)
if(NOT todolog MATCHES "notesed: todos 3 open 2")
  message(FATAL_ERROR "FAIL: the To-dos view did not list 3 tasks, 2 open")
endif()
message(STATUS "ok - the To-dos view lists every page's tasks")

# 4. references: a playlist track, a channel and a Clips scene get ids on first use and resolve live
file(WRITE "${OUT}/refs.txt" "5 toasts clear
8 notesed set \"${OUT}/empty.txt\"
10 notesed ref track 1
12 notesed ref channel 0
14 notesed ref scene 2
16 notesed ref track 1
18 notesed chips
19 notesed resettrack 1
21 notesed chips
")
run(refs 24)
file(READ "${OUT}/refs.log" refslog)
if(NOT refslog MATCHES "notesed: ref gl:track/[0-9]+\n" OR NOT refslog MATCHES "notesed: ref gl:scene/[0-9]+\n" OR NOT refslog MATCHES "notesed: ref gl:ch/[0-9]+\n")
  message(FATAL_ERROR "FAIL: references did not get ids: ${refslog}")
endif()
string(REGEX MATCHALL "notesed: ref gl:track/[0-9]+" trk "${refslog}")
list(LENGTH trk ntrk)
list(GET trk 0 t0)
list(GET trk 1 t1)
if(NOT ntrk EQUAL 2 OR NOT t0 STREQUAL t1)
  message(FATAL_ERROR "FAIL: the second reference to the same track got another id (${t0} / ${t1})")
endif()
if(refslog MATCHES "gone 1" OR NOT refslog MATCHES "notesed: chip gl:track/[0-9]+ \\[Track 2\\] gone 0")
  message(FATAL_ERROR "FAIL: references do not resolve: ${refslog}")
endif()
string(REGEX MATCHALL "notesed: chip gl:track/[0-9]+ \\[Track 2\\] gone 0" live "${refslog}")
list(LENGTH live nlive)
if(NOT nlive EQUAL 4)  # two track chips before the reset, the same two after it
  message(FATAL_ERROR "FAIL: a reset track's chip no longer resolves: ${refslog}")
endif()
message(STATUS "ok - references get stable ids, resolve live, and survive a track reset")

# 5. the other kinds: a chord of the chord lane, a marker (id on first use), a piano roll note range, a workspace
file(WRITE "${OUT}/refs2.txt" "5 toasts clear
8 notesed set \"${OUT}/empty.txt\"
10 notesed fixture
12 notesed ref chord 0
14 notesed ref marker 0
16 notesed ref region 960
18 notesed ref workspace 0
20 notesed chips
")
run(refs2 24)
file(READ "${OUT}/refs2.log" refs2log)
foreach(want "notesed: chip gl:chord/[0-9]+ \\[Am7\\] gone 0" "notesed: chip gl:marker/[0-9]+ \\[Drop\\] gone 0" "notesed: chip gl:region/[0-9]+/[0-9]+/0/960 \\[[^]]*\\] gone 0"
             "notesed: chip gl:ws/[^ ]+ \\[[^]]+\\] gone 0")
  if(NOT refs2log MATCHES "${want}")
    message(FATAL_ERROR "FAIL: no live chip matching ${want}: ${refs2log}")
  endif()
endforeach()
message(STATUS "ok - chord, marker, note range and workspace references resolve")
