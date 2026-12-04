# Gridline: K-465, ARA 2 with a real installed ARA plug-in (Melodyne 5, VST3) in the running app. Skips
# ("SKIP: ") where it is not installed (CI): the SDK test plug-in covers ARA there (k91_ara).
# Hidden runs (isolated config and HOME, SDL's dummy audio driver, no plugin scan): the app knows only that
# plug-in, from a plugin cache the test binary writes by scanning it through a symlink in the run folder.
# The song: a sampler channel (60) playing a synthetic sung phrase as an audio clip (70); the clip's menu
# pinned open (--menu arrclip).
#   1. In every layout (Studio, Clips, Smooth, Tracker): the clip menu offers "Edit in ARA plug-in" with the
#      plug-in; clicking "Edit in <plug-in>" links the clip, the document gets ready, the clip plays through
#      the plug-in and its window opens by itself.
#   2. Studio, the whole round: play and stop while it analyses; close the window, open it again; a layout
#      switch keeps it; the archive is captured; save; Print edits to audio, undo; Remove edits, undo; the
#      clip deleted while the window is open (the window goes), undo; Close project with the window open.
#   3. The saved project reopened: the archive restores, the clip plays through the plug-in, same archive.
#   4. The same project where the plug-in is not installed (an empty plugin cache), and where it was removed
#      after the last scan (the symlink renamed): the clip plays unedited, the archive is saved untouched.
#   5. Only with GL_ARA_REAL_EDIT=1 (it shows the plug-in's window on screen, briefly, so ctest leaves it off):
#      a real edit in the plug-in's own window, VST3 and Audio Unit (in-process mouse events, no system
#      input): the first detected note dragged up 2 semitones, a later one moved in time; the edit is one
#      undo step (undo and redo restore the archive); then the test binary's --check-edit proves it is heard
#      (pitch measured), saved, exported, undone, shared, printed and removed. The pixel positions fit
#      Melodyne 5's default view of this phrase.
#   cmake -DAPP=<gridline-app> -DTESTBIN=<gridline_tests_k465_ara_real> -DDEMO=<test_song.gridline.json> -DOUT=<dir> -P k465_ara_real_app.cmake
cmake_minimum_required(VERSION 3.19)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(failures 0)
function(fail msg)
  message(SEND_ERROR "FAIL: ${msg}")
  math(EXPR f "${failures} + 1")
  set(failures ${f} PARENT_SCOPE)
endfunction()

if(DEFINED ENV{GL_ARA_REAL_EDIT})
  set(ENV{GL_ARA_REAL_CACHE_AU} "1")  # the Audio Unit in the cache too
endif()
execute_process(COMMAND "${TESTBIN}" --write-cache "${OUT}/cache/plugin-cache.json" "${OUT}/plugins" RESULT_VARIABLE crc OUTPUT_VARIABLE cout)
if(crc EQUAL 77)
  message(STATUS "SKIP: no real ARA plug-in installed")
  return()
endif()
if(NOT crc EQUAL 0)
  message(FATAL_ERROR "could not scan the real ARA plug-in (${crc}): ${cout}")
endif()
string(REGEX MATCH "cache [^\n]*: ([^\n]*) (vst3:[0-9A-Fa-f]+) ara 1" _m "${cout}")
set(plugName "${CMAKE_MATCH_1}")
set(plugType "${CMAKE_MATCH_2}")
if(plugName STREQUAL "")
  message(FATAL_ERROR "the scan did not flag the plug-in as ARA capable: ${cout}")
endif()
execute_process(COMMAND "${TESTBIN}" --write-voice "${OUT}/Voice.wav" 6 RESULT_VARIABLE vrc)
if(NOT vrc EQUAL 0)
  message(FATAL_ERROR "could not write the test voice")
endif()

file(READ "${DEMO}" demo)
string(JSON nch LENGTH "${demo}" channels)
string(JSON demo SET "${demo}" channels ${nch} "{\"color\": 5219296, \"id\": 60, \"mixerTrack\": 0, \"name\": \"Voice\", \"audioClip\": true, \"plugin\": {\"type\": \"gl.sampler\", \"data\": \"${OUT}/Voice.wav\", \"params\": []}}")
string(JSON ncl LENGTH "${demo}" playlist)
string(JSON demo SET "${demo}" playlist ${ncl} "{\"id\": 70, \"kind\": \"audio\", \"source\": 60, \"track\": 7, \"start\": 384, \"length\": 1152, \"pattern\": 0, \"gain\": 0.8}")
string(REGEX REPLACE "\"nextId\": *[0-9]+" "\"nextId\": 100" demo "${demo}")

# run(<tag> <layout> <song> <cache: yes|no> <script> [extra args]): one hidden app run; sets <tag>_out.
function(run tag lay song cache script)
  set(dir "${OUT}/${tag}")
  file(MAKE_DIRECTORY "${dir}/cfg/gridline" "${dir}/home")
  if(cache)
    file(COPY "${OUT}/cache/plugin-cache.json" DESTINATION "${dir}/cfg/gridline")
  endif()
  file(WRITE "${dir}/cfg/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layout\": \"${lay}\", \"keys.profile\": \"${lay}\", \"ui.menuStyle\": \"${lay}\"}}\n")
  file(WRITE "${dir}/script.txt" "${script}")
  set(ENV{GRIDLINE_CONFIG_HOME} "${dir}/cfg")
  set(ENV{HOME} "${dir}/home")
  set(ENV{SDL_AUDIODRIVER} "dummy")
  set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
  set(ENV{GRIDLINE_CRASH_TEST_SENTINEL} "${dir}")  # a crash dialog renders hidden into the run's folder
  execute_process(COMMAND "${APP}" "${song}" --hidden --no-ui-sounds --no-update-check --fixed-dt 16 --size 1440x900 --dev-input "${dir}/script.txt" ${ARGN}
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 240)
  file(WRITE "${dir}/run.log" "${out}\n---- stderr ----\n${err}")
  if(NOT rc EQUAL 0)
    fail("${tag}: gridline-app failed or crashed (${rc}); see ${dir}/run.log")
  endif()
  set(${tag}_out "${out}" PARENT_SCOPE)
  set(failures ${failures} PARENT_SCOPE)
endfunction()

# report(<var> <out> <tag>): the "ara state <tag>" report.
function(report var out tag)
  # (CMake's regex is greedy: cut at the first "ara end" after the tag's header)
  set(b "")
  string(FIND "${out}" "ara state ${tag}\n" at)
  if(at GREATER -1)
    string(SUBSTRING "${out}" ${at} -1 rest)
    string(FIND "${rest}" "ara end" e)
    if(e GREATER -1)
      string(SUBSTRING "${rest}" 0 ${e} b)
      set(b "${b}ara end")
    endif()
  endif()
  set(${var} "${b}" PARENT_SCOPE)
endfunction()

string(REPLACE "+" "\\+" typeRe "${plugType}")
set(kLayouts "studio;live;logic;tracker")
set(kNames "Studio;Clips;Smooth;Tracker")
foreach(li RANGE 3)
  list(GET kLayouts ${li} lay)
  list(GET kNames ${li} layName)
  set(song "${OUT}/${lay}.gridline.json")
  file(WRITE "${song}" "${demo}")
  set(dir "${OUT}/${lay}")
  set(script "6 shot \"${dir}/menu.ppm\"
7 atitem \"Edit in ARA plug-in\"
11 shot \"${dir}/submenu.ppm\"
12 atitem \"Edit in ${plugName}*\"
14 down 0
16 up 0
18 waitfor ara-ready:70 120
20 waitfor ara-window 30
22 ara state linked
")
  if(lay STREQUAL "studio")
    string(APPEND script "24 key space
30 key space
32 ara state played
34 ara close
36 waitfor ara-nowindow 10
38 ara state closed
40 ara open 70
42 waitfor ara-window 10
44 ara state reopened
70 ara state switched
72 ara capture
74 save \"${OUT}/saved.gridline.json\"
76 ara state saved
78 ara print 70
82 ara state printed
84 undo
88 waitfor ara-window 1
90 ara state print-undone
92 ara remove 70
96 ara state removed
98 undo
102 ara state remove-undone
104 ara open 70
106 waitfor ara-window 10
108 ara delete 70
112 ara state deleted
114 undo
118 ara open 70
120 waitfor ara-window 30
122 ara state delete-undone
123 ara click 596 334
123 ara drag 750 200 760 205
124 launcher close
128 ara state closed-project
130 quit discard
")
    run(${lay} ${lay} "${song}" yes "${script}" --menu arrclip --switch-layout live@50 --switch-layout studio@60)
  else()
    string(APPEND script "26 quit discard\n")
    run(${lay} ${lay} "${song}" yes "${script}" --menu arrclip)
  endif()
  set(out "${${lay}_out}")
  report(linked "${out}" linked)
  if(NOT linked MATCHES "ara doc ${typeRe} name [^\n]* state ready clips 1 " OR NOT linked MATCHES "ara clip 70 plays-ara 1 state ready")
    fail("${layName}: Edit in ${plugName} did not link the clip and play it through the plug-in:\n${linked}")
  endif()
  if(NOT linked MATCHES "ara window ${typeRe} editor 1 ")
    fail("${layName}: the plug-in's window did not open:\n${linked}")
  endif()
  if(NOT EXISTS "${dir}/menu.ppm" OR NOT EXISTS "${dir}/submenu.ppm")
    fail("${layName}: no pictures of the clip menu")
  endif()
  if(failures EQUAL 0)
    message(STATUS "ok - ${layName}: the clip menu's Edit in ${plugName} links the clip, the document is ready, the window opens")
  endif()
endforeach()

# ---- 2. Studio, the whole round ----
set(out "${studio_out}")
foreach(t played closed reopened switched saved printed print-undone removed remove-undone deleted delete-undone closed-project)
  report(b_${t} "${out}" ${t})
  if(b_${t} STREQUAL "")
    fail("Studio: no report '${t}'")
  endif()
endforeach()
if(NOT b_played MATCHES "ara clip 70 plays-ara 1")
  fail("Studio: play and stop while it analyses lost the link:\n${b_played}")
endif()
if(b_closed MATCHES "ara window " OR NOT b_reopened MATCHES "ara window ${typeRe} editor 1 ")
  fail("Studio: the window does not close and open again:\n${b_closed}\n${b_reopened}")
endif()
if(NOT b_switched MATCHES "ara window ${typeRe} editor 1 " OR NOT b_switched MATCHES "plays-ara 1")
  fail("Studio: a layout switch (Clips and back) lost the window or the link:\n${b_switched}")
endif()
string(REGEX MATCH "archive ([0-9]+) hash ([0-9a-f]+)" _a "${b_saved}")
set(savedHash "${CMAKE_MATCH_2}")
if(CMAKE_MATCH_1 STREQUAL "" OR CMAKE_MATCH_1 EQUAL 0)
  fail("Studio: no archive captured into the song before the save:\n${b_saved}")
endif()
if(b_printed MATCHES "ara doc " OR NOT b_printed MATCHES "ara audio clip [0-9]+ linked 0")
  fail("Studio: Print edits to audio did not leave a plain audio clip:\n${b_printed}")
endif()
if(NOT b_print-undone MATCHES "ara clip 70 plays-ara 1")
  fail("Studio: undo of Print did not bring the edited clip back:\n${b_print-undone}")
endif()
if(b_removed MATCHES "ara doc " OR NOT b_remove-undone MATCHES "ara clip 70 plays-ara 1")
  fail("Studio: Remove edits / its undo:\n${b_removed}\n${b_remove-undone}")
endif()
if(b_deleted MATCHES "ara window " OR b_deleted MATCHES "plays-ara 1")
  fail("Studio: the clip deleted while its window was open: the window and its playback should go:\n${b_deleted}")
endif()
if(NOT b_delete-undone MATCHES "ara clip 70 plays-ara 1" OR NOT b_delete-undone MATCHES "ara window ${typeRe} editor 1 ")
  fail("Studio: undo of the delete did not bring the clip and its editing back:\n${b_delete-undone}")
endif()
if(NOT out MATCHES "ara click: 1" OR NOT out MATCHES "ara drag: 1")
  fail("Studio: a click and a drag in the plug-in's window (K-465: a press sent straight to the window waited forever in the plug-in's own mouse loop)")
endif()
if(b_closed-project MATCHES "ara window " OR b_closed-project MATCHES "ara doc ")
  fail("Studio: Close project with the window open left a window or document:\n${b_closed-project}")
endif()
if(failures EQUAL 0)
  message(STATUS "ok - Studio: play/stop while analysing, window close and reopen, layout switch, save, Print + undo, Remove + undo, delete with the window open + undo, Close project with the window open")
endif()

# ---- 3. reopened ----
if(EXISTS "${OUT}/saved.gridline.json")
  run(reopen studio "${OUT}/saved.gridline.json" yes "4 waitfor ara-ready:70 120\n8 ara state reopened\n10 quit discard\n")
  report(b "${reopen_out}" reopened)
  if(NOT b MATCHES "ara clip 70 plays-ara 1 state ready" OR NOT b MATCHES "hash ${savedHash}")
    fail("reopened: the archive did not restore (or changed on load):\n${b}")
  else()
    message(STATUS "ok - the saved project reopens: the plug-in restores its archive, the clip plays through it")
  endif()
  # ---- 4. not installed here / removed since the last scan ----
  run(missing studio "${OUT}/saved.gridline.json" no "4 ara state missing\n6 save \"${OUT}/missing.gridline.json\"\n8 quit discard\n")
  report(b "${missing_out}" missing)
  if(NOT b MATCHES "state not installed" OR NOT b MATCHES "ara clip 70 plays-ara 0" OR NOT b MATCHES "hash ${savedHash}")
    fail("not installed: the clip should play unedited and keep the archive:\n${b}")
  endif()
  file(READ "${OUT}/missing.gridline.json" mj)
  file(READ "${OUT}/saved.gridline.json" sj)
  string(JSON ma GET "${mj}" ara 0 archive)
  string(JSON sa GET "${sj}" ara 0 archive)
  if(NOT ma STREQUAL sa)
    fail("not installed: the save changed the plug-in's archive")
  endif()
  file(RENAME "${OUT}/plugins/Melodyne.vst3" "${OUT}/plugins/Melodyne-moved.vst3")
  run(removed studio "${OUT}/saved.gridline.json" yes "4 ara state gone\n6 quit discard\n")
  file(RENAME "${OUT}/plugins/Melodyne-moved.vst3" "${OUT}/plugins/Melodyne.vst3")
  report(b "${removed_out}" gone)
  if(NOT b MATCHES "ara clip 70 plays-ara 0" OR NOT b MATCHES "hash ${savedHash}")
    fail("removed since the last scan: the clip should play unedited and keep the archive:\n${b}")
  endif()
  if(failures EQUAL 0)
    message(STATUS "ok - where the plug-in is missing the clip plays unedited and the archive is kept untouched")
  endif()
endif()
# ---- 5. a real edit in the plug-in's window (opt in: the window shows on screen) ----
if(DEFINED ENV{GL_ARA_REAL_EDIT})
  string(REGEX MATCH "(au:[^ \n]+) ara 1" _u "${cout}")
  set(auType "${CMAKE_MATCH_1}")
  foreach(fmt vst3 au)
    if(fmt STREQUAL "vst3")
      set(t "${plugType}")
    else()
      set(t "${auType}")
    endif()
    if(t STREQUAL "")
      fail("edit ${fmt}: the plug-in is not in the cache")
      continue()
    endif()
    set(dir "${OUT}/edit-${fmt}")
    file(MAKE_DIRECTORY "${dir}/cfg/gridline" "${dir}/home")
    file(COPY "${OUT}/cache/plugin-cache.json" DESTINATION "${dir}/cfg/gridline")
    # 596 334: the plug-in's welcome panel's Close (shown at every start by default; elsewhere it is an
    # empty spot); 165 528: the first note (C 4), dragged to D 4; 400 388: a G 4, moved later in time.
    file(WRITE "${dir}/script.txt" "10 ara link 70 ${t}
12 waitfor ara-ready:70 120
14 waitfor ara-window 30
120 ara click 596 334
150 ara capture
152 save \"${dir}/before.gridline.json\"
154 ara state before
156 ara shot \"${dir}/before.ppm\"
160 ara drag 165 528 165 488
200 ara drag 400 388 504 389
260 ara capture
262 ara shot \"${dir}/after.ppm\"
264 ara state edited
266 save \"${dir}/edited.gridline.json\"
270 undo
300 ara state undone
302 redo
330 ara state redone
332 quit discard
")
    set(ENV{GRIDLINE_CONFIG_HOME} "${dir}/cfg")
    set(ENV{HOME} "${dir}/home")
    set(ENV{SDL_AUDIODRIVER} "dummy")
    set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
    set(ENV{GRIDLINE_CRASH_TEST_SENTINEL} "${dir}")
    execute_process(COMMAND "${APP}" "${OUT}/studio.gridline.json" --no-ui-sounds --no-update-check --fixed-dt 16 --size 1280x800 --dev-input "${dir}/script.txt"
                    RESULT_VARIABLE rc OUTPUT_VARIABLE eout ERROR_VARIABLE eerr TIMEOUT 240)
    file(WRITE "${dir}/run.log" "${eout}\n---- stderr ----\n${eerr}")
    if(NOT rc EQUAL 0)
      fail("edit ${fmt}: gridline-app failed (${rc}); see ${dir}/run.log")
      continue()
    endif()
    foreach(tag before edited undone redone)
      report(e_${tag} "${eout}" ${tag})
      string(REGEX MATCH "hash ([0-9a-f]+)" _h "${e_${tag}}")
      set(h_${tag} "${CMAKE_MATCH_1}")
    endforeach()
    if(h_before STREQUAL "" OR h_before STREQUAL h_edited OR NOT h_undone STREQUAL h_before OR NOT h_redone STREQUAL h_edited)
      fail("edit ${fmt}: the edit did not change the archive, or undo / redo did not restore it: ${h_before} ${h_edited} ${h_undone} ${h_redone}")
    endif()
    set(ENV{GL_ARA_EDIT_TIMING} "1")
    execute_process(COMMAND "${TESTBIN}" --check-edit ${fmt} "${dir}/before.gridline.json" "${dir}/edited.gridline.json"
                    RESULT_VARIABLE crc2 OUTPUT_VARIABLE cout2 ERROR_VARIABLE cerr2 TIMEOUT 900)
    file(WRITE "${dir}/check.log" "${cout2}\n${cerr2}")
    if(NOT crc2 EQUAL 0)
      fail("edit ${fmt}: the edit checks failed; see ${dir}/check.log")
    else()
      message(STATUS "ok - edit ${fmt}: a pitch and a timing edit in the plug-in's window: one undo step, heard, saved, exported, shared, printed, removed")
    endif()
  endforeach()
endif()
if(failures GREATER 0)
  message(FATAL_ERROR "${failures} failure(s)")
endif()
