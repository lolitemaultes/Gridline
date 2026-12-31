# Gridline - K-472 V4: the protection glyph in the real app (hidden, isolated config and HOME, SDL's dummy audio):
#   1. Studio: hidden while the project is untouched; once edited and kept, a dim shield left of the changed dot whose
#      tooltip says when the last version was kept; a click opens the History window on Versions;
#   1b. the tooltip is in front of a notification card it overlaps (the first second's "Opened ..." card);
#   2. a version that cannot be written (the free-space floor above the disk's free space): the shield turns hot, its
#      tooltip gives the reason, and a click opens Settings > Versions and recovery;
#   3. the Tracker: the shield in the header band beside the song name, its click opening the History window on Versions;
#   4. the Tracker's Files screen lists the project's versions under its Versions kind, every text whole;
#   5. in a shared project "Restore for everyone" asks first, naming the collaborators, its button's label whole.
#   cmake -DAPP=<gridline-app> -DDEMO=<song> -DOUT=<dir> -P k538_versions_guard_app.cmake
cmake_minimum_required(VERSION 3.16)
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

# run(<tag> <layout> <extra settings json> <script>): the app on a copy of the fixture; its output in ${tag}_out.
function(run tag layout extra script)
  set(cfg "${OUT}/${tag}/cfg")
  file(MAKE_DIRECTORY "${cfg}/gridline" "${cfg}/home")
  file(WRITE "${cfg}/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true, \"ui.layout\": \"${layout}\", \"keys.profile\": \"${layout}\", \"ui.menuStyle\": \"${layout}\"${extra}}}\n")
  set(ENV{GRIDLINE_CONFIG_HOME} "${cfg}")
  set(ENV{HOME} "${cfg}/home")
  configure_file("${DEMO}" "${OUT}/${tag}/song.gridline" COPYONLY)
  file(WRITE "${OUT}/${tag}.txt" "${script}")
  execute_process(COMMAND "${APP}" "${OUT}/${tag}/song.gridline" --hidden --no-ui-sounds --no-update-check --fixed-dt 16 --size 1280x800 --frames 120
                          --dev-input "${OUT}/${tag}.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE e TIMEOUT 300)
  file(WRITE "${OUT}/${tag}.log" "${o}\n${e}")
  set(${tag}_rc "${rc}" PARENT_SCOPE)
  set(${tag}_out "${o}" PARENT_SCOPE)
endfunction()

# guards(<out> <var>): the "versions guard" lines, in order, as "state|settings|history|tip".
function(guards out var)
  string(REGEX MATCHALL "versions guard: [a-z]+ at [-0-9.]+ [-0-9.]+ [-0-9.]+ [-0-9.]+ settings [01] tab [-0-9]+ history [01] tip \"[^\"]*\"" lines "${out}")
  set(${var} "${lines}" PARENT_SCOPE)
endfunction()

# last(<list var> <out var>): its last item, "" when empty.
macro(last lst outv)
  set(${outv} "")
  list(LENGTH ${lst} _n)
  if(_n GREATER 0)
    list(GET ${lst} -1 ${outv})
  endif()
endmacro()

# The glyph's centre from a guard line: x + w/2, y + h/2.
macro(centre line)
  set(cx 0)
  set(cy 0)
  string(REGEX MATCH "at ([-0-9.]+) ([-0-9.]+) ([-0-9.]+) ([-0-9.]+)" _c "${line}")
  if(_c STREQUAL "")
    set(CMAKE_MATCH_1 0)
    set(CMAKE_MATCH_2 0)
    set(CMAKE_MATCH_3 0)
    set(CMAKE_MATCH_4 0)
  endif()
  math(EXPR cx "${CMAKE_MATCH_1} + ${CMAKE_MATCH_3} / 2")
  math(EXPR cy "${CMAKE_MATCH_2} + ${CMAKE_MATCH_4} / 2")
endmacro()

# 1. Studio. A first run finds where the glyph is drawn, the second clicks it there.
set(base "5 versions guard\n8 tempo 140\n10 versions keep\n14 versions guard\n")
run(studio studio "" "${base}20 quit discard\n")
guards("${studio_out}" g)
list(LENGTH g ng)
check("studio: the glyph was reported twice (${ng})" ng EQUAL 2)
if(ng EQUAL 2)
  list(GET g 0 g0)
  list(GET g 1 g1)
  check("studio: hidden while the project is untouched (${g0})" g0 MATCHES "^versions guard: hidden ")
  check("studio: protected once edited, drawn (${g1})" g1 MATCHES "^versions guard: protected at [0-9.]+ [0-9.]+ [1-9][0-9.]* [1-9]")
  check("studio: its tooltip says when the last version was kept (${g1})" g1 MATCHES "tip \"Last version [0-9]+:[0-9]+")
  check("studio: in the status line, at the bottom (${g1})" g1 MATCHES "at [0-9.]+ 7[6-9][0-9]")
  centre("${g1}")
  run(studioclick studio "" "${base}16 sdlmove ${cx} ${cy}\n18 sdldown ${cx} ${cy}\n19 sdlup ${cx} ${cy}\n22 versions guard\n26 quit discard\n")
  guards("${studioclick_out}" gc)
  last(gc gl)
  check("studio: a click opens the History window on Versions (${gl})" gl MATCHES " history 1 ")
endif()

# 1b. The glyph's tooltip while a notification card is up (an "Opened ..." card, held up: the app's own lasts a few
#     seconds, which a loaded machine spends before frame 12, as the 6 s stall at frame 7 does): the tooltip is in front
#     of the cards (a tooltip is never covered by one).
run(studiotoast studio "" "5 tempo 140\n6 versions keep\n7 notify plain Opened song.gridline\n7 stall 6000\n8 sdlmove ${cx} ${cy}\n9 sdlmove ${cx} ${cy}\n12 versions guard\n14 quit discard\n")
string(REGEX MATCH "versions layers: [^\n]*" layers "${studiotoast_out}")
check("toast: the tooltip and a card were both up, overlapping (${layers})" layers MATCHES "tip [0-9]+ .* cards [0-9]+ .* overlap 1 ")
check("toast: the tooltip is in front of the cards, which draw in their window (not over every window) (${layers})" layers MATCHES "tipFront 1 cardsInWindow 1$")

# 2. A failed version: the free-space floor far above any disk's free space.
run(failed studio ", \"versions.freeFloorGB\": 9999" "${base}20 quit discard\n")
guards("${failed_out}" g)
last(g gf)
check("failed: the glyph shows the failure (${gf})" gf MATCHES "^versions guard: failed ")
check("failed: its tooltip gives the reason and where to fix it (${gf})" gf MATCHES "less than 9999 GB free.*Settings > Versions and recovery")
centre("${gf}")
run(failedclick studio ", \"versions.freeFloorGB\": 9999" "${base}16 sdlmove ${cx} ${cy}\n18 sdldown ${cx} ${cy}\n19 sdlup ${cx} ${cy}\n22 versions guard\n26 quit discard\n")
guards("${failedclick_out}" gc)
last(gc gl)
check("failed: a click opens Settings (${gl})" gl MATCHES " settings 1 ")

# 3. The Tracker's header band.
run(tracker tracker "" "${base}20 quit discard\n")
guards("${tracker_out}" g)
last(g gt)
check("tracker: protected once edited, drawn (${gt})" gt MATCHES "^versions guard: protected at [0-9.]+ [0-9.]+ [1-9]")
check("tracker: in the header band, not the status line (${gt})" NOT gt MATCHES "at [0-9.]+ 7[6-9][0-9]")
centre("${gt}")
run(trackerclick tracker "" "${base}16 sdlmove ${cx} ${cy}\n18 sdldown ${cx} ${cy}\n19 sdlup ${cx} ${cy}\n22 versions guard\n26 quit discard\n")
guards("${trackerclick_out}" gc)
last(gc gl)
check("tracker: a click opens the History window on Versions (${gl})" gl MATCHES " history 1 ")

# 4. The Tracker's Files screen, Versions: the project's versions listed (newest first), every text whole.
set(cfg "${OUT}/trackerfiles/cfg")
run(trackerfiles tracker "" "${base}16 palette run cmd:view.files\n20 tracker editors menu at files Versions\n22 sdldown 0\n23 sdlup 0\n")
# (run once more with the audit on its last frame)
file(WRITE "${OUT}/trackerfiles2.txt" "${base}16 palette run cmd:view.files\n20 tracker editors menu at files Versions\n22 sdldown 0\n23 sdlup 0\n26 tracker editors menu at version 0\n28 sdldown 0\n29 sdlup 0\n")
set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/trackerfiles/cfg")
set(ENV{HOME} "${OUT}/trackerfiles/cfg/home")
execute_process(COMMAND "${APP}" "${OUT}/trackerfiles/song.gridline" --hidden --no-ui-sounds --no-update-check --fixed-dt 16 --size 1280x800 --frames 40
                        --dev-input "${OUT}/trackerfiles2.txt" --align-audit "${OUT}/trackerfiles.tsv" --screenshot "${OUT}/trackerfiles.ppm"
                RESULT_VARIABLE trackerfiles2_rc OUTPUT_VARIABLE tf ERROR_VARIABLE tfe TIMEOUT 300)
file(WRITE "${OUT}/trackerfiles2.log" "${tf}\n${tfe}")
set(texts "")
if(EXISTS "${OUT}/trackerfiles.tsv.texts.tsv")
  file(STRINGS "${OUT}/trackerfiles.tsv.texts.tsv" texts ENCODING UTF-8)
endif()
set(kept 0)
set(differs 0)
set(cut "")
foreach(t IN LISTS texts)
  if(t MATCHES "Keptbyhand")
    math(EXPR kept "${kept} + 1")
  endif()
  if(t MATCHES "^[^\t]*\t[0-9.]+\t[0-9.]+\t.*(Parameterorpropertyedits|tempo[0-9]+→|Sameasnow)")
    set(differs 1)
  endif()
  if(t MATCHES "Keptbyhand|Saved|Beforetheformatupgrade|tempo" AND t MATCHES "…")
    string(APPEND cut "${t} | ")
  endif()
endforeach()
check("trackerfiles: the versions are listed (the kept-by-hand one: ${kept} runs)" kept GREATER 0)
check("trackerfiles: no version text cut (${cut})" NOT cut MATCHES ".")
check("trackerfiles: the picked version's differences are shown" differs EQUAL 1)

# 5. A shared project (the simulated collaborator, Sam): "Restore for everyone" asks first, naming Sam, its button whole.
file(MAKE_DIRECTORY "${OUT}/confirm/cfg/gridline" "${OUT}/confirm/cfg/home")
file(WRITE "${OUT}/confirm/cfg/gridline/settings.json"
     "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true, \"ui.layout\": \"studio\", \"keys.profile\": \"studio\", \"ui.menuStyle\": \"studio\"}}\n")
configure_file("${DEMO}" "${OUT}/confirm/song.gridline" COPYONLY)
file(WRITE "${OUT}/confirm.txt" "20 tempo 140\n24 versions keep\n26 tempo 150\n32 versions ask 0 show\n")
set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/confirm/cfg")
set(ENV{HOME} "${OUT}/confirm/cfg/home")
execute_process(COMMAND "${APP}" "${OUT}/confirm/song.gridline" --hidden --no-ui-sounds --no-update-check --fixed-dt 16 --show collab-demo --size 1280x800
                        --frames 40 --dev-input "${OUT}/confirm.txt" --align-audit "${OUT}/confirm.tsv" --screenshot "${OUT}/confirm.ppm"
                RESULT_VARIABLE confirm_rc OUTPUT_VARIABLE co ERROR_VARIABLE ce TIMEOUT 300)
file(WRITE "${OUT}/confirm.log" "${co}\n${ce}")
check("confirm: Restore for everyone names the collaborator" co MATCHES "versions ask: Restore the version of [0-9:]+ for everyone[?] [|] The shared project is replaced for you and Sam")
set(texts "")
if(EXISTS "${OUT}/confirm.tsv.texts.tsv")
  file(STRINGS "${OUT}/confirm.tsv.texts.tsv" texts ENCODING UTF-8)
endif()
set(okRun "")
foreach(t IN LISTS texts)
  if(t MATCHES "\tRestoreforeveryone$")
    set(okRun "${t}")
  endif()
endforeach()
check("confirm: its button's label is drawn (${okRun})" okRun MATCHES ".")
check("confirm: its button's label is whole, not clipped (${okRun})" okRun MATCHES "\t0\t[0-9.]+\tRestoreforeveryone$")

foreach(t studio studioclick studiotoast failed failedclick tracker trackerclick trackerfiles trackerfiles2 confirm)
  check("${t}: the app ran (${${t}_rc})" ${t}_rc EQUAL 0)
endforeach()
message(STATUS "${passes} passed, ${failures} failed")
if(failures GREATER 0)
  message(FATAL_ERROR "k538_versions_guard_app: ${failures} failed")
endif()
