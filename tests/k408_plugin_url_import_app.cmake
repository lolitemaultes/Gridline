# Gridline — K-408 app integration test: Import from URL targeting audio-loading plugins
# directly (Sampler, Seltmann, Kerf, Platter, Scribe) with fake_media_tool (ZERO network).
# Verifies: WAV lands in <project>/Imported with .source.json sidecar, plugin state loads the
# WAV directly (no stray playlist clip added), undo reverts it, and collab shares the WAV.
cmake_minimum_required(VERSION 3.16)
set(ENV{GRIDLINE_DEV_SCRIBE} "1")  # Scribe is public in 0.8.0; kept so these runs still offer it if it is held again (src/core/HeldFeatures.h)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")
set(ENV{GRIDLINE_NO_UPDATE_CHECK} "1")
set(ENV{GRIDLINE_QUIET_WINDOWS} "1")
unset(ENV{XDG_DATA_HOME})
unset(ENV{XDG_CONFIG_HOME})
file(READ "${DEMO}" demo_json)
string(REPLACE "\"gl.kick\"" "\"gl.sampler\"" demo_json "${demo_json}")
string(REPLACE "\"gl.clap\"" "\"gl.seltmann\"" demo_json "${demo_json}")
string(REPLACE "\"gl.snare\"" "\"gl.scribe\"" demo_json "${demo_json}")  # channel 4 (id 24): Scribe, no audio yet
file(WRITE "${OUT}/fixture.gridline.json" "${demo_json}")

set(ENV{GRIDLINE_YTDLP} "${TOOL}")
set(ENV{GRIDLINE_FFMPEG} "${TOOL}")
unset(ENV{GRIDLINE_URLIMPORT_FAKE_NET})
set(ENV{GL_FAKE_SCENARIO} "ok")
set(link "https://example.com/watch?v=k408plug")

function(run tag frames script)
  file(REMOVE_RECURSE "${OUT}/cfg_${tag}")
  file(MAKE_DIRECTORY "${OUT}/cfg_${tag}")
  set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/cfg_${tag}")
  set(ENV{HOME} "${OUT}/cfg_${tag}")
  set(ENV{USERPROFILE} "${OUT}/cfg_${tag}")
  file(WRITE "${OUT}/${tag}.txt" "${script}")
  execute_process(COMMAND "${APP}" "${OUT}/fixture.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size 1280x800 --show playlist
                          --frames ${frames} --screenshot "${OUT}/${tag}.ppm" --dev-input "${OUT}/${tag}.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 180)
  file(WRITE "${OUT}/${tag}.out" "${out}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${tag}: gridline-app failed (${rc}): ${err}\n${out}")
  endif()
  set(out "${out}" PARENT_SCOPE)
endfunction()

function(check msg)
  if(NOT (${ARGN}))
    message(FATAL_ERROR "FAIL: ${msg}\nOutput:\n${out}")
  endif()
  message(STATUS "ok - ${msg}")
endfunction()

# ---- Sampler channel (channel 0 in test_song) targeted via urlimport forplugin 0 ----
run(sampler 80 "4 dump
5 channels
6 urlimport forplugin 0 0
8 urlimport url ${link}
9 urlimport fetch
10 waitfor urlimport-preview 60
14 urlimport import
15 waitfor urlimport-done 60
20 dump
21 channels
22 undo
25 channels
")
string(REGEX MATCH "dump frame 4: ([0-9]+) clips, [0-9]+ selected, undo ([0-9]+)" _ "${out}")
set(clips_before "${CMAKE_MATCH_1}")
set(undo_before "${CMAKE_MATCH_2}")
string(REGEX MATCH "dump frame 20: ([0-9]+) clips, [0-9]+ selected, undo ([0-9]+)" _ "${out}")
set(clips_after "${CMAKE_MATCH_1}")
set(undo_after "${CMAKE_MATCH_2}")
check("no stray playlist clip added when loading into Sampler (${clips_before} -> ${clips_after})" clips_after EQUAL clips_before)
math(EXPR want_undo "${undo_before} + 1")
check("one undo step recorded (${undo_before} -> ${undo_after})" undo_after EQUAL want_undo)
check("imported WAV saved to project Imported folder" EXISTS "${OUT}/Imported/Fake Song Take One.wav")
check("source sidecar JSON written beside WAV" EXISTS "${OUT}/Imported/Fake Song Take One.wav.source.json")
check("Sampler channel data updated to imported WAV" "${out}" MATCHES "Fake Song Take One\\.wav")
file(REMOVE_RECURSE "${OUT}/Imported")

# ---- Collab: importing into plugin shares WAV into CollabSong/Audio/ ----
run(collab_plug 85 "5 collab profile Alex
8 collab new \"${OUT}/CollabPlug\"
12 urlimport forplugin 0 0
13 urlimport url ${link}
14 urlimport fetch
15 waitfor urlimport-preview 60
19 urlimport import
20 waitfor urlimport-done 60
25 channels
28 quit
")
string(REGEX MATCH "channel [0-9]+ [^\n]* data ([0-9a-f]+\\.wav)" _ "${out}")
set(sharedWav "${CMAKE_MATCH_1}")
check("collab plugin import uses shared copy (${sharedWav})" sharedWav MATCHES "\\.wav$")
check("shared WAV copied into CollabPlug/Audio" EXISTS "${OUT}/CollabPlug/Audio/${sharedWav}")
file(REMOVE_RECURSE "${OUT}/CollabPlug" "${OUT}/Imported")

# ---- Scribe (channel 4, id 24): the URL import goes through Scribe's own load (scribe::loadAudioIntoPlugin,
# one "Import from URL: Scribe" undo step), its notes are found in the imported audio (not an undo step),
# "URL source" / Replace from URL read the audio back, and undo leaves Scribe without audio again ----
run(scribe 120 "4 dump
5 scribe state
6 urlimport forplugin 4 0
8 urlimport url ${link}
9 urlimport fetch
10 waitfor urlimport-preview 60
14 urlimport import
15 waitfor urlimport-done 60
20 dump
21 urlimport has 4 Fake
22 urlimport audiopath 4
23 waitfor scribe-plugin-seeded:24 600
26 scribe state
27 dump
28 undo
30 scribe state
31 urlimport audiopath 4
")
string(REGEX MATCH "dump frame 4: ([0-9]+) clips, [0-9]+ selected, undo ([0-9]+)" _ "${out}")
set(clips_before "${CMAKE_MATCH_1}")
set(undo_before "${CMAKE_MATCH_2}")
string(REGEX MATCH "dump frame 20: ([0-9]+) clips, [0-9]+ selected, undo ([0-9]+)" _ "${out}")
set(clips_after "${CMAKE_MATCH_1}")
set(undo_after "${CMAKE_MATCH_2}")
string(REGEX MATCH "dump frame 27: [0-9]+ clips, [0-9]+ selected, undo ([0-9]+)" _ "${out}")
set(undo_found "${CMAKE_MATCH_1}")
# "scribe state" prints Scribe's line three times: before the import, with the notes found, after undo
string(REGEX MATCHALL "scribe plugin 24 notes [0-9]+ phase [a-z]+ audio [^\n]*" scribe_lines "${out}")
list(LENGTH scribe_lines n_scribe)
check("Scribe's state printed before, after and on undo (${n_scribe})" n_scribe EQUAL 3)
list(GET scribe_lines 0 scribe_before)
list(GET scribe_lines 1 scribe_found)
list(GET scribe_lines 2 scribe_undone)
check("Scribe starts without audio (${scribe_before})" "${scribe_before}" MATCHES "notes 0 phase [a-z]+ audio \\(none\\)$")
check("no stray playlist clip added when loading into Scribe (${clips_before} -> ${clips_after})" clips_after EQUAL clips_before)
math(EXPR want_undo "${undo_before} + 1")
check("one undo step recorded for Scribe (${undo_before} -> ${undo_after})" undo_after EQUAL want_undo)
check("the imported audio is Scribe's, one Import from URL step" "${out}" MATCHES "urlimport has 4: 1 type gl.scribe undo [0-9]+ \"Import from URL: Scribe\"")
check("imported WAV saved to project Imported folder" EXISTS "${OUT}/Imported/Fake Song Take One.wav")
check("Replace from URL / URL source find Scribe's audio" "${out}" MATCHES "urlimport audiopath 4: [^\n]*Imported/Fake Song Take One\\.wav")
string(REGEX MATCH "notes ([0-9]+) phase ready audio [^\n]*Imported/Fake Song Take One\\.wav$" _found "${scribe_found}")
set(notes_found "${CMAKE_MATCH_1}")
check("Scribe found notes in the imported audio (${notes_found} notes)" notes_found GREATER 0)
check("finding the notes is not an undo step (${undo_after} -> ${undo_found})" undo_found EQUAL undo_after)
check("undo leaves Scribe without audio or notes (${scribe_undone})" "${scribe_undone}" MATCHES "notes 0 phase [a-z]+ audio \\(none\\)$")
check("undo: no audio for URL source" "${out}" MATCHES "urlimport audiopath 4: \n")
file(REMOVE_RECURSE "${OUT}/Imported")
