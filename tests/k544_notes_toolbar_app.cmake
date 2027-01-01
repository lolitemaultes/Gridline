# Gridline - K-544 batch 4: the Notes toolbar (shared NoteEdit) clicked in both places it is drawn, the Notes
# plugin's editor and the Notes panel (docked so it is wide enough for its toolbar): Bold, Bullet list and the
# highlight colour menu (Green), each by a click on its cell, and the page saved afterwards carries all three.
# Coverage for the toolbar's hit cells (one track per group since batch 4); it also proves a toolbar edit is saved
# without typing afterwards (fail-first 12-18: the page dropped a toolbar edit until the next keystroke).
# Coordinates are window pixels at 1440x900, 100%.
#   cmake -DAPP=<gridline-app> -DDEMO=<song> -DOUT=<dir> -P k544_notes_toolbar_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(fails 0)
function(check text regex what)
  if(text MATCHES "${regex}")
    message(STATUS "PASS ${what}")
  else()
    message(STATUS "FAIL ${what}")
    math(EXPR f "${fails} + 1")
    set(fails ${f} PARENT_SCOPE)
  endif()
endfunction()
function(run name extra)
  file(MAKE_DIRECTORY "${OUT}/${name}/cfg/gridline" "${OUT}/${name}/home")
  file(WRITE "${OUT}/${name}/cfg/gridline/settings.json" "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true}}\n")
  set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/${name}/cfg")
  set(ENV{HOME} "${OUT}/${name}/home")
  execute_process(COMMAND "${APP}" ${extra} --hidden --no-ui-sounds --no-update-check --size 1440x900 --dev-input "${OUT}/${name}.txt"
                          --fixed-dt 16 --frames 80 --screenshot "${OUT}/${name}.ppm"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 180)
  file(WRITE "${OUT}/${name}.log" "${out}\n---- stderr ----\n${err}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "FAIL: gridline-app failed (${rc}) in ${name}")
  endif()
endfunction()
file(MAKE_DIRECTORY "${OUT}")
file(WRITE "${OUT}/page.txt" "first line here\nsecond line\n")

# 1. the Notes plugin's editor (toolbar row at y 155): Bold 563, Bullet list 649, highlight menu 755 -> Green
file(WRITE "${OUT}/plugin.txt" "6 notesed set \"${OUT}/page.txt\"
10 notesed focus
12 notesed caret 0 0
18 move 563 155
20 down 0
22 up 0
28 move 649 155
30 down 0
32 up 0
38 move 755 155
40 down 0
42 up 0
46 move 825 190
48 down 0
50 up 0
60 notesed dump \"${OUT}/plugin_after.txt\"
")
run(plugin "--plugin;gl.notes")
file(READ "${OUT}/plugin_after.txt" got)
string(REGEX MATCH "^[^\n]*" first "${got}")
message(STATUS "plugin page, first line: [${first}]")
check("${first}" "^- " "plugin: Bullet list (a click on its cell) is saved")
check("${first}" "[*][*]first[*][*]" "plugin: Bold (a click on its cell) is saved")
check("${first}" "==[{]green[}]" "plugin: the highlight menu's Green is saved")

# 2. the Notes panel, docked in the main area (toolbar row at y 651): Bold 350, Bullet list 436, highlight menu 542
configure_file("${DEMO}" "${OUT}/song.gridline.json" COPYONLY)
file(WRITE "${OUT}/panel.txt" "5 toasts clear
6 parts notes set \"${OUT}/page.txt\"
8 layout open Notes
10 layout dockinto Notes|studio.main:bottom:0.42
14 parts notes focus
18 move 350 651
20 down 0
22 up 0
28 move 436 651
30 down 0
32 up 0
38 move 542 651
40 down 0
42 up 0
46 move 612 686
48 down 0
50 up 0
56 parts notes blur
62 parts notes dump \"${OUT}/panel_after.txt\"
")
run(panel "${OUT}/song.gridline.json")
file(READ "${OUT}/panel_after.txt" got)
string(REGEX MATCH "^[^\n]*" first "${got}")
message(STATUS "panel page, first line: [${first}]")
check("${first}" "^- " "panel: Bullet list (a click on its cell) is saved")
check("${first}" "[*][*]" "panel: Bold (a click on its cell) is saved")
check("${first}" "==[{]green[}]" "panel: the highlight menu's Green is saved")

if(fails GREATER 0)
  message(FATAL_ERROR "FAIL: ${fails} Notes toolbar checks failed")
endif()
