# Gridline - GitHub #117: Search settings in the Settings window, in the real app (hidden, isolated
# config, SDL's dummy audio driver, 1440x900):
#   1. a click on the field and typing lists matching settings of every page, best first;
#   2. Enter opens the selected one's page, lights its row and empties the field; so does a click;
#   3. Down and Up move the selection;
#   4. Esc empties the field and the window stays, also when the field has lost the keyboard;
#   5. nothing found: an empty list, Enter does nothing and the command palette's shortcut opens it;
#   6. a click on a tab, a page opened from elsewhere and closing the window end the search, and the next
#      one reads the pages again;
#   7. the Shortcuts page is found though its rows are not listed;
#   8. what is typed reaches no global shortcut;
#   9. the Tracker layout has it, and the English names are found in another language.
#   cmake -DAPP=<gridline-app> -DDEMO=<demo.gridline.json> -DOUT=<dir> -P settings_search_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
configure_file("${DEMO}" "${OUT}/song.gridline.json" COPYONLY)

function(run tag script)
  file(MAKE_DIRECTORY "${OUT}/${tag}/home")
  set(ENV{HOME} "${OUT}/${tag}/home")
  set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/${tag}/home")
  file(WRITE "${OUT}/${tag}.txt" "${script}")
  execute_process(COMMAND "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --size 1440x900 --frames 100
                          --dev-input "${OUT}/${tag}.txt" ${ARGN}
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 120)
  file(WRITE "${OUT}/${tag}.out" "${out}\n${err}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${tag}: gridline-app failed (${rc}): ${err}\n${out}")
  endif()
  set(${tag}_out "${out}" PARENT_SCOPE)
endfunction()
# The state line asked for at <frame> matches <regex>.
function(state tag frame msg regex)
  string(REGEX MATCH "settings search frame ${frame}:[^\n]*" line "${${tag}_out}")
  if(NOT line MATCHES "${regex}")
    message(FATAL_ERROR "FAIL: ${msg}\n  wanted ${regex}\n  got    ${line}\n(output in ${OUT}/${tag}.out)")
  endif()
  message(STATUS "ok - ${msg}")
endfunction()
function(palette tag frame msg regex)
  string(REGEX MATCH "palette frame ${frame}:[^\n]*" line "${${tag}_out}")
  if(NOT line MATCHES "${regex}")
    message(FATAL_ERROR "FAIL: ${msg}\n  wanted ${regex}\n  got    ${line}\n(output in ${OUT}/${tag}.out)")
  endif()
  message(STATUS "ok - ${msg}")
endfunction()

# Where the field, the second row and the Theme tab are.
run(where "8 layout open Settings\n14 settingssearch focus\n18 text wheel\n26 settingssearch state\n")
if(NOT where_out MATCHES "settings search frame 26:[^\n]* field ([0-9]+),([0-9]+) clear ([0-9]+),([0-9]+) row2 ([0-9]+),([0-9]+)")
  message(FATAL_ERROR "FAIL: no Search settings field in the Settings window\n(output in ${OUT}/where.out)")
endif()
set(field "${CMAKE_MATCH_1} ${CMAKE_MATCH_2}")
set(clear "${CMAKE_MATCH_3} ${CMAKE_MATCH_4}")
set(row2 "${CMAKE_MATCH_5} ${CMAKE_MATCH_6}")
math(EXPR tabY "${CMAKE_MATCH_2} + 36")

run(find "8 layout open Settings\n12 move ${field}\n14 down 0\n16 up 0\n20 text latency\n28 settingssearch state\n30 key enter\n38 settingssearch state\n39 palette state\n")
state(find 28 "typing lists matching settings" "query \\[latency\\] active 1 page Audio count [0-9]+ row 0 sel set:Audio/(Low|Output) latency ")
state(find 38 "Enter opens the page and empties the field" "query \\[\\] active 0 page Audio count 0 ")
palette(find 39 "Enter lights the setting" "settings 1 highlight \\[(Low|Output) latency\\]")

run(reader "8 layout open Settings\n12 settingssearch focus\n16 text latency\n" --frames 30 --a11y-dump "${OUT}/reader.tsv")
file(READ "${OUT}/reader.tsv" tree)
if(NOT tree MATCHES "\tlistItem\t(Low|Output) latency\tAudio\t[^\t\n]*selected")
  message(FATAL_ERROR "FAIL: a screen reader gets each result's name and page, and which one is selected\n(tree in ${OUT}/reader.tsv)")
endif()
message(STATUS "ok - a screen reader gets each result's name and page, and which one is selected")

run(move "8 layout open Settings\n12 settingssearch focus\n16 text wheel\n24 settingssearch state\n26 key down\n30 settingssearch state\n32 key up\n36 settingssearch state\n38 move ${row2}\n42 down 0\n44 up 0\n50 settingssearch state\n51 palette state\n")
state(move 24 "the best match is selected first" "row 0 sel set:Interface/Wheel over controls ")
state(move 30 "Down selects the next one" "row 1 ")
state(move 36 "Up goes back" "row 0 ")
state(move 50 "a click opens a setting" "query \\[\\] active 0 page [A-Za-z]+ count 0 ")
palette(move 51 "a click lights it" "highlight \\[[^]]+\\]")

run(esc "8 layout open Settings\n12 settingssearch focus\n16 text wheel\n24 key escape\n28 settingssearch state\n29 palette state\n30 text backup\n36 move 700 640\n38 down 0\n40 up 0\n44 settingssearch state\n46 key escape\n50 settingssearch state\n51 palette state\n54 key escape\n60 palette state\n")
state(esc 28 "Esc empties the field, which keeps the keyboard" "query \\[\\] active 1 ")
palette(esc 29 "the window stays" "settings 1 ")
state(esc 44 "a click beside the results keeps them" "query \\[backup\\] active 0 ")
state(esc 50 "Esc empties a field without the keyboard" "query \\[\\] ")
palette(esc 51 "the window stays then too" "settings 1 ")
palette(esc 60 "Esc with nothing typed closes the window" "settings 0 ")

run(none "8 layout open Settings\n12 settingssearch focus\n16 text qqxxzz\n24 settingssearch state\n26 key enter\n32 settingssearch state\n")
state(none 24 "nothing found" "query \\[qqxxzz\\] active 1 page Audio count 0 row 0 sel - ")
state(none 32 "Enter with nothing found keeps the field" "query \\[qqxxzz\\] active 1 page Audio count 0 ")

run(clear "8 layout open Settings\n12 settingssearch focus\n16 text wheel\n24 move ${clear}\n28 down 0\n30 up 0\n36 settingssearch state\n")
state(clear 36 "the cross empties the field, which keeps the keyboard" "query \\[\\] active 1 ")

run(tab "8 layout open Settings\n12 settingssearch focus\n16 text wheel\n24 move 420 ${tabY}\n28 down 0\n30 up 0\n36 settingssearch state\n38 settingssearch focus\n42 text wheel\n48 layout close Settings\n54 layout open Settings\n60 settingssearch state\n")
state(tab 36 "a click on a tab ends the search on that page" "query \\[\\] active 0 page (MIDI|Project) count 0 ")
state(tab 60 "the window opens with an empty field" "query \\[\\] active 0 ")

run(elsewhere "8 layout open Settings\n12 settingssearch focus\n16 text wheel\n24 show settings:9\n30 settingssearch state\n")
state(elsewhere 30 "a page opened from elsewhere ends the search" "query \\[\\] active 0 page Theme count 0 ")

run(again "8 layout open Settings\n12 settingssearch focus\n16 text wheel\n24 settingssearch state\n26 key escape\n30 text wheel\n38 settingssearch state\n")
state(again 24 "the pages are read when something is typed" " read 1$")
state(again 38 "and again for the next search" "query \\[wheel\\] active 1 page Audio count [1-9].* read 2$")

run(palette "8 layout open Settings\n12 settingssearch focus\n16 text qqxxzz\n24 mod ctrl 1\n25 key k\n26 mod ctrl 0\n34 palette state\n")
palette(palette 34 "the command palette's shortcut works in the field" "open 1 ")

run(keys "8 layout open Settings\n12 settingssearch focus\n16 text shortcut\n20 key space\n24 key m\n28 settingssearch state\n29 palette state\n30 key enter\n38 settingssearch state\n")
state(keys 28 "the Shortcuts page is found" "count [1-9][0-9]* row 0 sel set:Shortcuts/")
palette(keys 29 "typing starts nothing" "metronome 0 mixer 1 settings 1 highlight \\[\\] position 0 ")
state(keys 38 "Enter opens the Shortcuts page" "query \\[\\] active 0 page Shortcuts ")

foreach(l tracker)
  run(${l} "8 layout open Settings\n14 settingssearch focus\n18 text latency\n26 settingssearch state\n28 key enter\n36 settingssearch state\n37 palette state\n" --layout ${l})
  state(${l} 26 "${l}: the field lists settings" "query \\[latency\\] active 1 page [A-Za-z]+ count [0-9]+ row 0 sel set:Audio/")
  state(${l} 36 "${l}: Enter opens the page" "query \\[\\] active 0 page Audio ")
  palette(${l} 37 "${l}: Enter lights the setting" "highlight \\[(Low|Output) latency\\]")
endforeach()

set(german_home "${OUT}/german/home")
file(MAKE_DIRECTORY "${german_home}/gridline")
file(WRITE "${german_home}/gridline/settings.json" "{\"format\": \"gridline-settings\", \"values\": {\"general.language\": \"de\"}}")
run(german "8 layout open Settings\n14 settingssearch focus\n18 text latency\n26 settingssearch state\n")
state(german 26 "German: English names are found" "count [0-9]+ row 0 sel set:Audio/(Low|Output) latency ")
