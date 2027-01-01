# Gridline - K-472 V6: what changed since a version, in the real app (hidden, isolated config and HOME, dummy audio):
#   a project whose channels play two sample files keeps a version; one file is then deleted and the other rewritten.
#   1. Restore checks the version's file list against the disk on a worker and says so on a card: "2 samples changed or
#      missing since this version", naming the missing file and the changed one; its button opens the missing-samples
#      window with the missing file;
#   1b. with the samples on a (fake) network drive, no file is read on the interface thread;
#   2. Preview (Open as a separate project) says the same;
#   3. with nothing changed, no card;
#   4. at the narrowest window (480 x 400) with long file names, the card's text is whole: wrapped, nothing cut.
#   cmake -DAPP=<gridline-app> -DDEMO=<song> -DOUT=<dir> -P k538_versions_files_app.cmake
cmake_minimum_required(VERSION 3.16)
include("${CMAKE_CURRENT_LIST_DIR}/audit_row_cut.cmake")
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_DEV_DISK_FREE_GB} "500")  # the versions and spill floors read 500 GB free, whatever the disk has
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")
file(MAKE_DIRECTORY "${OUT}/sentinel")
set(ENV{GRIDLINE_CRASH_TEST_SENTINEL} "${OUT}/sentinel")
set(failures 0)
set(passes 0)
macro(check msg)
  if(${ARGN})
    math(EXPR passes "${passes} + 1")
    message(STATUS "ok - ${msg}")
  else()
    math(EXPR failures "${failures} + 1")
    message(STATUS "FAIL - ${msg}")
  endif()
endmacro()

function(prepare tag)
  set(d "${OUT}/${tag}")
  file(MAKE_DIRECTORY "${d}/cfg/gridline" "${d}/cfg/home" "${d}/samples")
  file(WRITE "${d}/cfg/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true, \"ui.layout\": \"studio\", \"keys.profile\": \"studio\", \"ui.menuStyle\": \"studio\"}}\n")
  file(WRITE "${d}/samples/Clap take.wav" "RIFF-not-really-audio-1")
  file(WRITE "${d}/samples/Hat loop.wav" "RIFF-not-really-audio-2")
  file(READ "${DEMO}" t)
  string(REPLACE "\"type\": \"gl.clap\"" "\"type\": \"gl.sampler\", \"data\": \"${d}/samples/Clap take.wav\"" t "${t}")
  string(REPLACE "\"type\": \"gl.snare\"" "\"type\": \"gl.sampler\", \"data\": \"${d}/samples/Hat loop.wav\"" t "${t}")
  file(WRITE "${d}/song.gridline" "${t}")
endfunction()

# run(tag script-before script-after): keep a version, change the files, then run the second part.
function(run tag change after)
  prepare(${tag})
  set(d "${OUT}/${tag}")
  set(ENV{GRIDLINE_CONFIG_HOME} "${d}/cfg")
  set(ENV{HOME} "${d}/cfg/home")
  file(WRITE "${d}/a.txt" "5 tempo 133\n8 save \"${d}/song.gridline\"\n10 versions keep\n12 versions wait\n14 quit discard\n")
  execute_process(COMMAND "${APP}" "${d}/song.gridline" --hidden --no-ui-sounds --no-update-check --dev-input "${d}/a.txt"
                  RESULT_VARIABLE rc1 OUTPUT_VARIABLE o1 ERROR_VARIABLE e1 TIMEOUT 300)
  if(change)
    file(REMOVE "${d}/samples/Clap take.wav")
    file(WRITE "${d}/samples/Hat loop.wav" "RIFF-rewritten-with-other-length")
  endif()
  file(WRITE "${d}/b.txt" "${after}")
  execute_process(COMMAND "${APP}" "${d}/song.gridline" --hidden --no-ui-sounds --no-update-check --dev-input "${d}/b.txt"
                  RESULT_VARIABLE rc2 OUTPUT_VARIABLE o2 ERROR_VARIABLE e2 TIMEOUT 300)
  file(WRITE "${d}/run.log" "${o1}\n${e1}\n----\n${o2}\n${e2}")
  set(${tag}_rc "${rc1}|${rc2}" PARENT_SCOPE)
  set(${tag}_out "${o2}\n${e2}" PARENT_SCOPE)
endfunction()

# 1. Restore.
run(restore TRUE "5 tempo 140\n8 versions restore manual\n12 waitfor never 2\n14 toastlist\n16 toastaction 0\n18 waitfor never 1\n20 quit discard\n")
check("restore: the apps ran (${restore_rc})" restore_rc STREQUAL "0|0")
string(REGEX MATCH "versions files: ([0-9]+) missing ([0-9]+) changed" _f "${restore_out}")
check("restore: the worker found 1 missing and 1 changed (${_f})" CMAKE_MATCH_1 EQUAL 1 AND CMAKE_MATCH_2 EQUAL 1)
string(FIND "${restore_out}" "2 samples changed or missing since this version." at1)
check("restore: the card says how many changed or went missing" at1 GREATER -1)
string(FIND "${restore_out}" "Missing: Clap take.wav." at2)
check("restore: it names the missing file" at2 GREATER -1)
string(FIND "${restore_out}" "Changed: Hat loop.wav." at3)
check("restore: and the changed one" at3 GREATER -1)
string(FIND "${restore_out}" "Locate missing samples..." at4)
check("restore: its button opens the missing-samples window" at4 GREATER -1)

# 1b. The samples on a network drive (a fake one): the files are never read on the interface thread.
set(ENV{GRIDLINE_DEV_REMOTE_PATHS} "${OUT}/remote/samples")
run(remote TRUE "5 tempo 140\n8 versions restore manual\n12 waitfor never 2\n14 quit discard\n")
unset(ENV{GRIDLINE_DEV_REMOTE_PATHS})
string(REGEX MATCH "versions files: ([0-9]+) missing ([0-9]+) changed ui-stats ([0-9]+)" _r "${remote_out}")
check("remote: the check ran and found the changes (${_r})" CMAKE_MATCH_1 EQUAL 1 AND CMAKE_MATCH_2 EQUAL 1)
check("remote: no file was read on the interface thread (${_r})" _r MATCHES "ui-stats 0$")

# 2. Preview (Open as a separate project).
run(preview TRUE "5 versions open manual\n8 waitfor never 2\n10 toastlist\n12 quit discard\n")
check("preview: the apps ran (${preview_rc})" preview_rc STREQUAL "0|0")
string(FIND "${preview_out}" "2 samples changed or missing since this version." at5)
check("preview: the same card" at5 GREATER -1)

# 3. Nothing changed: no card.
run(same FALSE "5 tempo 140\n8 versions restore manual\n12 waitfor never 2\n14 toastlist\n16 quit discard\n")
string(REGEX MATCH "versions files: ([0-9]+) missing ([0-9]+) changed" _g "${same_out}")
check("same: checked, nothing changed (${_g})" CMAKE_MATCH_1 EQUAL 0 AND CMAKE_MATCH_2 EQUAL 0)
string(FIND "${same_out}" "changed or missing since this version" at6)
check("same: no card" at6 EQUAL -1)

# The proof that a cut text fails this test: three planted rows, clipped, with an ellipsis, and whole.
audit_row_cut("W\t1\t2\t30\t12\t13\t1\t1.00\tKeptbyhand" cutClipped)
audit_row_cut("W\t1\t2\t30\t12\t13\t0\t1.00\tKeptby…" cutEllipsis)
audit_row_cut("W\t1\t2\t30\t12\t13\t0\t1.00\tKeptbyhand" cutWhole)
check("a planted cut row is found (${cutClipped}, ${cutEllipsis}), a whole one is not (${cutWhole})" cutClipped AND cutEllipsis AND NOT cutWhole)

# 4. The narrowest window (480 x 400) with long file names: the card shows all its text, wrapped, nothing cut.
set(d "${OUT}/narrow")
file(MAKE_DIRECTORY "${d}/cfg/gridline" "${d}/cfg/home" "${d}/samples")
file(WRITE "${d}/cfg/gridline/settings.json"
     "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true, \"ui.layout\": \"studio\", \"keys.profile\": \"studio\", \"ui.menuStyle\": \"studio\"}}\n")
set(n1 "Midnight Harbour Strings Ensemble Take 3.wav")
set(n2 "Warm Analog Pad Long Release Loop 120 BPM.wav")
file(WRITE "${d}/samples/${n1}" "RIFF-1")
file(WRITE "${d}/samples/${n2}" "RIFF-2")
file(READ "${DEMO}" t)
string(REPLACE "\"type\": \"gl.clap\"" "\"type\": \"gl.sampler\", \"data\": \"${d}/samples/${n1}\"" t "${t}")
string(REPLACE "\"type\": \"gl.snare\"" "\"type\": \"gl.sampler\", \"data\": \"${d}/samples/${n2}\"" t "${t}")
file(WRITE "${d}/song.gridline" "${t}")
set(ENV{GRIDLINE_CONFIG_HOME} "${d}/cfg")
set(ENV{HOME} "${d}/cfg/home")
file(WRITE "${d}/a.txt" "5 tempo 133\n8 save \"${d}/song.gridline\"\n10 versions keep\n12 versions wait\n14 quit discard\n")
execute_process(COMMAND "${APP}" "${d}/song.gridline" --hidden --no-ui-sounds --no-update-check --dev-input "${d}/a.txt" RESULT_VARIABLE rcn1 OUTPUT_QUIET ERROR_QUIET TIMEOUT 300)
file(REMOVE "${d}/samples/${n1}")
file(WRITE "${d}/samples/${n2}" "RIFF-rewritten-with-other-length")
file(WRITE "${d}/b.txt" "300 tempo 140\n302 versions restore manual\n310 sdlmove 4 200\n")
execute_process(COMMAND "${APP}" "${d}/song.gridline" --hidden --no-ui-sounds --no-update-check --fixed-dt 16 --size 480x400 --frames 340
                        --dev-input "${d}/b.txt" --align-audit "${d}/a.tsv" --screenshot "${d}/s.ppm"
                RESULT_VARIABLE rcn2 OUTPUT_VARIABLE on ERROR_VARIABLE en TIMEOUT 300)
check("narrow: the app ran (${rcn2})" rcn2 EQUAL 0)
set(texts "")
if(EXISTS "${d}/a.tsv.texts.tsv")
  file(STRINGS "${d}/a.tsv.texts.tsv" texts ENCODING UTF-8)
endif()
set(card "")
set(cut "")
foreach(t IN LISTS texts)
  if(t MATCHES "^##notifications")
    string(REGEX REPLACE "^[^\t]*\t[^\t]*\t[^\t]*\t[^\t]*\t[^\t]*\t[^\t]*\t[^\t]*\t[^\t]*\t" "" txt "${t}")
    string(APPEND card "${txt}")
    audit_row_cut("${t}" isCut)
    if(isCut)
      string(APPEND cut "${t} | ")
    endif()
  endif()
endforeach()
check("narrow: the card's text is all there (${card})" card MATCHES "2sampleschangedormissingsincethisversion\\." AND card MATCHES "MidnightHarbourStringsEnsembleTake3\\.wav" AND card MATCHES "WarmAnalogPadLongReleaseLoop120BPM\\.wav")
check("narrow: nothing of it cut (${cut})" NOT cut MATCHES ".")

message(STATUS "${passes} passed, ${failures} failed")
if(failures GREATER 0)
  message(FATAL_ERROR "k538_versions_files_app: ${failures} failed")
endif()
