# Gridline - K-472 V4: the History window's Versions section in the real app (hidden, isolated config and HOME):
#   1. its rows, newest first: what kept each one (its icon), kept or not, what differs from the project now (worked
#      out on a worker), the last edit; this session's versions as marks on the scrubber at their undo positions;
#   2. the keep toggle; Delete asks first and never takes the newest version;
#   3. Preview (a separate unsaved project) cancelled at the unsaved-changes question writes nothing: the version of
#      the unsaved work is kept only once the open project is really left;
#   4. Restore is one undo step named after the version's time;
#   6. the checkpoint cards write their differences with the same arrow glyph;
#   7. no cut text with long names: the checkpoint card and session row wrap; the song's name shows whole (Studio, Tracker).
#   cmake -DAPP=<gridline-app> -DDEMO=<song> -DOUT=<dir> -P k538_versions_history_app.cmake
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

set(cfg "${OUT}/cfg")
file(MAKE_DIRECTORY "${cfg}/gridline" "${cfg}/home")
file(WRITE "${cfg}/gridline/settings.json"
     "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true, \"ui.layout\": \"studio\", \"keys.profile\": \"studio\", \"ui.menuStyle\": \"studio\"}}\n")
set(ENV{GRIDLINE_CONFIG_HOME} "${cfg}")
set(ENV{HOME} "${cfg}/home")
configure_file("${DEMO}" "${OUT}/song.gridline" COPYONLY)

set(script
"5 tempo 133
8 save \"${OUT}/song.gridline\"
12 tempo 150
14 versions keep
16 tempo 160
18 versions rows
20 versions pin 1
22 versions delete 0
24 versions delete 1
27 key enter
30 versions rows
32 versions open 0
35 key escape
38 versions list
40 versions restore 0
43 history
46 palette run cmd:file.versions
54 versions rows
58 quit discard
")
file(WRITE "${OUT}/s.txt" "${script}")
execute_process(COMMAND "${APP}" "${OUT}/song.gridline" --hidden --no-ui-sounds --no-update-check --size 1280x800 --frames 300 --dev-input "${OUT}/s.txt"
                RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE err TIMEOUT 300)
file(WRITE "${OUT}/s.log" "${o}\n${err}")
check("the app ran (${rc})" rc EQUAL 0)

# 1. Rows: the kept-by-hand version (newest), the save, the old-format file (pinned before the upgrade).
string(REGEX MATCHALL "versions rows: [0-9]+ [^\n]* window [01]" heads "${o}")
string(JOIN "|" heads ${heads})
check("rows were printed; File > Versions... and the palette's Project versions open the History window on Versions (${heads})" heads MATCHES "^versions rows: 3 .* window 0[|]versions rows: 2 .* window 0[|]versions rows: [0-9]+ .* window 1$")
string(REGEX MATCH "  row 0 flag manual kept 1 diff \"([^\"]*)\"" _r0 "${o}")
set(diff0 "${CMAKE_MATCH_1}")
check("row 0: kept by hand, a flag, and kept (its keep toggle on) (${_r0})" _r0 MATCHES ".")
check("row 0: what differs from now, from the worker (${diff0})" diff0 MATCHES "." AND NOT diff0 STREQUAL "No differences")
string(FIND "${diff0}" "tempo 150 → 160" tempoAt)
check("row 0: the tempo differs, with an arrow glyph (${diff0})" tempoAt GREATER -1)
string(REGEX MATCH "  row 1 save save kept 0" _r1 "${o}")
check("row 1: the save, a save glyph" _r1 MATCHES ".")
string(REGEX MATCH "  row 2 shield pre-upgrade kept 1" _r2 "${o}")
check("row 2: the file before the upgrade, a shield, kept" _r2 MATCHES ".")
string(REGEX MATCH "versions marks: ([0-9]+)\n  mark ([0-9]+) save\n  mark ([0-9]+) flag" _m "${o}")
set(saveAt "${CMAKE_MATCH_2}")
set(keptAt "${CMAKE_MATCH_3}")
check("this session's save and kept version are scrubber marks (${_m})" _m MATCHES ".")
if(_m MATCHES ".")
  check("the marks sit at their undo positions (${saveAt} < ${keptAt})" saveAt LESS keptAt)
endif()

# 2. Keep toggle, Delete.
string(FIND "${o}" "versions delete: refused newest" refused)
check("Delete never takes the newest version" refused GREATER -1)
string(FIND "${o}" "versions delete: asking" asking)
check("Delete asks first" asking GREATER -1)
string(REGEX MATCH "versions rows: 2 [^\n]*\n  row 0 flag manual[^\n]*\n  row 1 shield pre-upgrade kept 1" _after "${o}")
check("the save (kept by the toggle, then deleted after the confirmation) is gone; the rest stay" _after MATCHES ".")

# 3. Preview cancelled at the unsaved-changes question: no version written.
string(REGEX MATCH "versions list: ([0-9]+)" _l "${o}")
set(nAfter "${CMAKE_MATCH_1}")
check("Preview cancelled wrote no version (${nAfter})" nAfter EQUAL 2)

# 4. Restore: one undo step named after the version.
string(REGEX MATCH "versions restore: ok" _ok "${o}")
check("the restore was done" _ok MATCHES ".")
string(REGEX MATCH "Restore version of [0-9]+:[0-9]+" _lbl "${o}")
check("its undo step is \"Restore version of <time>\" (${_lbl})" _lbl MATCHES ".")

# The proof that a cut text fails this test: three planted rows, clipped, with an ellipsis, and whole.
audit_row_cut("W\t1\t2\t30\t12\t13\t1\t1.00\tKeptbyhand" cutClipped)
audit_row_cut("W\t1\t2\t30\t12\t13\t0\t1.00\tKeptby…" cutEllipsis)
audit_row_cut("W\t1\t2\t30\t12\t13\t0\t1.00\tKeptbyhand" cutWhole)
check("a planted cut row is found (${cutClipped}, ${cutEllipsis}), a whole one is not (${cutWhole})" cutClipped AND cutEllipsis AND NOT cutWhole)

# 5. No cut text (the audit writes text runs without spaces): the align audit's text runs of the History window (Versions chip), at its default size and at its
#    minimum width, with the long label of the file kept before the format upgrade: no ellipsis, nothing clipped.
foreach(sz "default" "480 760")
  string(REPLACE " " "x" tag "audit_${sz}")
  set(win "palette run menu:File/Versions...")  # File > Versions...
  if(NOT sz STREQUAL "default")
    set(win "versions window ${sz}")
  endif()
  file(REMOVE_RECURSE "${OUT}/${tag}")
  file(MAKE_DIRECTORY "${OUT}/${tag}")
  configure_file("${DEMO}" "${OUT}/${tag}/song.gridline" COPYONLY)
  file(WRITE "${OUT}/${tag}.txt" "5 save \"${OUT}/${tag}/song.gridline\"\n8 tempo 150\n10 versions keep\n12 versions wait\n14 ${win}\n16 versions rows\n")
  execute_process(COMMAND "${APP}" "${OUT}/${tag}/song.gridline" --hidden --no-ui-sounds --no-update-check --fixed-dt 16 --size 1280x900 --frames 40
                          --dev-input "${OUT}/${tag}.txt" --align-audit "${OUT}/${tag}.tsv" --screenshot "${OUT}/${tag}.ppm"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE ao ERROR_VARIABLE ae TIMEOUT 300)
  file(WRITE "${OUT}/${tag}.log" "${ao}\n${ae}")
  check("${tag}: the app ran (${rc})" rc EQUAL 0)
  set(texts "")
  if(EXISTS "${OUT}/${tag}.tsv.texts.tsv")
    file(STRINGS "${OUT}/${tag}.tsv.texts.tsv" texts ENCODING UTF-8)
  endif()
  set(seen 0)
  set(cut "")
  foreach(t IN LISTS texts)
    if(t MATCHES "^Project history timeline")
      if(t MATCHES "beforesaving|newformat|→")
        math(EXPR seen "${seen} + 1")
      endif()
      audit_row_cut("${t}" isCut)
      if(t MATCHES "…" OR (isCut AND t MATCHES "beforesaving|newformat|→|keptbyhand"))
        string(APPEND cut "${t} | ")
      endif()
    endif()
  endforeach()
  string(FIND "${ao}" " window 1" onv)
  check("${tag}: the window is open on Versions" onv GREATER -1)
  check("${tag}: the long label and the differences were drawn (${seen} runs)" seen GREATER 1)
  check("${tag}: no text cut (${cut})" NOT cut MATCHES ".")
endforeach()

# 6. The checkpoint cards write their differences with the same arrow glyph as the versions (the demo's checkpoints).
file(REMOVE_RECURSE "${OUT}/cards")
file(MAKE_DIRECTORY "${OUT}/cards")
execute_process(COMMAND "${APP}" --hidden --no-ui-sounds --no-update-check --fixed-dt 16 --size 1280x900 --frames 30 --show history-timeline-demo
                        --align-audit "${OUT}/cards.tsv" --screenshot "${OUT}/cards.ppm"
                RESULT_VARIABLE rc OUTPUT_VARIABLE co ERROR_VARIABLE ce TIMEOUT 300)
check("cards: the app ran (${rc})" rc EQUAL 0)
set(texts "")
if(EXISTS "${OUT}/cards.tsv.texts.tsv")
  file(STRINGS "${OUT}/cards.tsv.texts.tsv" texts ENCODING UTF-8)
endif()
set(arrows 0)
set(ascii "")
foreach(t IN LISTS texts)
  if(t MATCHES "vscurrent:")
    if(t MATCHES "→")
      math(EXPR arrows "${arrows} + 1")
    endif()
    if(t MATCHES "->")
      string(APPEND ascii "${t} | ")
    endif()
  endif()
endforeach()
check("cards: their differences use the arrow glyph (${arrows} cards)" arrows GREATER 0)
check("cards: no \"->\" left (${ascii})" NOT ascii MATCHES ".")

# 7. No cut text with long names (K-538): a 40-character song name and file name, a checkpoint with a long name, in Studio
#    and the Tracker at 100 % and 200 %, the History window on All at its default size and at its minimum width: no ellipsis
#    in the History window, the checkpoint's name and its session row whole (wrapped), the song's file name whole in
#    Studio's status line and its name whole in the Tracker's header band (beside the protection glyph).
set(longName "Midnight Drive at the Harbour (rough mix)")
set(longFile "Midnight Drive at the Harbour rough mix 3")
file(READ "${DEMO}" demoText)
string(REPLACE "\"title\": \"Gridline Demo\"" "\"title\": \"${longName}\"" demoText "${demoText}")
foreach(lay studio tracker)
  foreach(sc 1 2)
    foreach(sz "default" "480 760")
      string(REPLACE " " "x" tag "long_${lay}_${sc}_${sz}")
      set(d "${OUT}/${tag}")
      file(REMOVE_RECURSE "${d}")
      file(MAKE_DIRECTORY "${d}/cfg/gridline" "${d}/cfg/home")
      file(WRITE "${d}/cfg/gridline/settings.json"
           "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true, \"ui.layout\": \"${lay}\", \"keys.profile\": \"${lay}\", \"ui.menuStyle\": \"${lay}\", \"ui.scale\": ${sc}}}\n")
      file(WRITE "${d}/${longFile}.gridline" "${demoText}")
      set(win "versions window all")
      if(NOT sz STREQUAL "default")
        set(win "versions window all ${sz}")
      endif()
      file(WRITE "${d}/s.txt" "5 tempo 140\n8 versions keep\n10 versions checkpoint Second chorus with the new string arrangement and the doubled vocal\n12 tempo 141\n14 ${win}\n16 sdlmove 2 2\n")
      math(EXPR w "1280 * ${sc}")
      math(EXPR h "800 * ${sc}")
      set(ENV{GRIDLINE_CONFIG_HOME} "${d}/cfg")
      set(ENV{HOME} "${d}/cfg/home")
      execute_process(COMMAND "${APP}" "${d}/${longFile}.gridline" --hidden --no-ui-sounds --no-update-check --fixed-dt 16 --size ${w}x${h} --frames 40
                              --dev-input "${d}/s.txt" --align-audit "${d}/a.tsv" --screenshot "${d}/s.ppm"
                      RESULT_VARIABLE rc OUTPUT_VARIABLE lo ERROR_VARIABLE le TIMEOUT 300)
      check("${tag}: the app ran (${rc})" rc EQUAL 0)
      set(texts "")
      if(EXISTS "${d}/a.tsv.texts.tsv")
        file(STRINGS "${d}/a.tsv.texts.tsv" texts ENCODING UTF-8)
      endif()
      set(cut "")
      set(vocal 0)
      set(nameWhole 0)
      foreach(t IN LISTS texts)
        if(t MATCHES "^Project history timeline")
          if(t MATCHES "…")
            string(APPEND cut "${t} | ")
          endif()
          if(t MATCHES "doubledvocal")
            math(EXPR vocal "${vocal} + 1")
          endif()
        endif()
        if(lay STREQUAL "studio" AND t MATCHES "^##status\t.*\tMidnightDriveattheHarbourroughmix3\\.gridline$")
          set(nameWhole 1)
        endif()
        if(lay STREQUAL "tracker" AND t MATCHES "^Order list[^\t]*\t.*\tMidnightDriveattheHarbour\\(roughmix\\)$")
          set(nameWhole 1)
        endif()
      endforeach()
      check("${tag}: no text cut in the History window (${cut})" NOT cut MATCHES ".")
      check("${tag}: the checkpoint's long name ends whole on its card and in its session row (${vocal} runs)" vocal GREATER_EQUAL 2)
      check("${tag}: the song's long name is shown whole" nameWhole EQUAL 1)
      set(counts "")
      set(keptRow "")
      foreach(t IN LISTS texts)
        if(t MATCHES "^Project history timeline[^\t]*\t.*\t([0-9]+edits?·[0-9]+checkpoints?)$")
          set(counts "${CMAKE_MATCH_1}")
        endif()
        if(t MATCHES "^Project history timeline[^\t]*\t.*\t([Kk]eptbyhand)$")
          set(keptRow "${CMAKE_MATCH_1}")
        endif()
      endforeach()
      check("${tag}: the toolbar counts in singular and plural (${counts})" counts STREQUAL "3edits·1checkpoint")
      check("${tag}: the VERSIONS row writes Kept by hand as the other lists do (${keptRow})" keptRow STREQUAL "Keptbyhand")
    endforeach()
  endforeach()
endforeach()

message(STATUS "${passes} passed, ${failures} failed")
if(failures GREATER 0)
  message(FATAL_ERROR "k538_versions_history_app: ${failures} failed")
endif()
