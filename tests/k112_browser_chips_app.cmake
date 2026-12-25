# Gridline - K-112c: the browser's filter rows, in the real app (hidden, isolated config and
# HOME, a folder of samples added to the browser): Studio's All tab draws no tag chips on its first look;
# K-218: its Sounds tab shows them. K-478 L3 (Q7, user 12-18): the All tab shows the filter row (Type, Key,
# Tempo, Length, Tone, Fits this song), and a search typed in the field lights its chip.
# Screenshot: <OUT>/studio.ppm.
#   cmake -DAPP=<gridline-app> -DDEMO=<demo.gridline.json> -DOUT=<dir> -P k112_browser_chips_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/lib" "${OUT}/hm" "${OUT}/nofl")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{HOME} "${OUT}/hm")
set(ENV{GRIDLINE_FL_DATA} "${OUT}/nofl")  # no factory content: the index holds this folder and Gridline's own folders only
get_filename_component(src "${DEMO}" DIRECTORY)
set(wav "${src}/../../assets/sounds/classic/open.wav")
foreach(n "Kick 1" "Kick 2" "Snare 1")
  configure_file("${wav}" "${OUT}/lib/${n}.wav" COPYONLY)
endforeach()
configure_file("${DEMO}" "${OUT}/fixture.gridline.json" COPYONLY)

function(run tag layout script)
  set(cfg "${OUT}/cfg_${tag}")
  file(REMOVE_RECURSE "${cfg}")
  file(MAKE_DIRECTORY "${cfg}/gridline")
  file(WRITE "${cfg}/gridline/browser-folders.txt" "${OUT}/lib\n")
  file(WRITE "${cfg}/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true, \"ui.layout\": \"${layout}\", \"keys.profile\": \"${layout}\", \"ui.menuStyle\": \"${layout}\"}}\n")
  set(ENV{GRIDLINE_CONFIG_HOME} "${cfg}")
  file(WRITE "${OUT}/${tag}.txt" "${script}")
  execute_process(COMMAND "${APP}" "${OUT}/fixture.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size 1440x900
                          --frames 90 --screenshot "${OUT}/${tag}.ppm" --dev-input "${OUT}/${tag}.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 120)
  file(WRITE "${OUT}/${tag}.out" "${out}\n---- stderr ----\n${err}")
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
function(chips_at var frame)
  string(REGEX MATCH "browserchips frame ${frame}: chips ([0-9]+) search \"([^\"]*)\"([^\n]*)" m "${out}")
  if(m STREQUAL "")
    message(FATAL_ERROR "FAIL: no browserchips line at frame ${frame}\nOutput:\n${out}")
  endif()
  set(${var}_n "${CMAKE_MATCH_1}" PARENT_SCOPE)
  set(${var}_q "${CMAKE_MATCH_2}" PARENT_SCOPE)
  set(${var}_tags "${CMAKE_MATCH_3}" PARENT_SCOPE)
endfunction()

function(filterrow_at var frame)
  string(REGEX MATCH "browserfilterrow frame ${frame}: chips ([0-9]+) search \"([^\"]*)\" labels \"([^\"]*)\"" m "${out}")
  if(m STREQUAL "")
    message(FATAL_ERROR "FAIL: no browserfilterrow line at frame ${frame}\nOutput:\n${out}")
  endif()
  set(${var}_n "${CMAKE_MATCH_1}" PARENT_SCOPE)
  set(${var}_labels "${CMAKE_MATCH_3}" PARENT_SCOPE)
  set(${var}_missing "" PARENT_SCOPE)
  set(${var}_inside "" PARENT_SCOPE)
  string(REGEX MATCH "browserfilterrow frame ${frame}: [^\n]* missing ([0-9]+) inside ([0-9]+)" m2 "${out}")
  if(NOT m2 STREQUAL "")
    set(${var}_missing "${CMAKE_MATCH_1}" PARENT_SCOPE)
    set(${var}_inside "${CMAKE_MATCH_2}" PARENT_SCOPE)
  endif()
endfunction()

# ---- Studio: no tag chips on its first look (All tab); K-218: on the Sounds tab they show.
# K-478 L3 (Q7, user 12-18): the All tab now shows the filter row. The check before it read:
#   check("studio: no chips on the All tab (${s0_n})" s0_n EQUAL 0)
# under the heading "Studio: no filter rows on its first look (All tab)". The tag chips are still none
# there (the same check below); the filter row is new and checked beside it.
run(studio studio "6 browser tab 0\n40 browser chips\n41 browser filterrow\n42 browser tab 3\n80 browser chips\n82 browser search key:am\n86 browser filterrow\n")
chips_at(s0 40)
check("studio: no tag chips on the All tab (${s0_n})" s0_n EQUAL 0)
filterrow_at(f0 41)
check("studio: the All tab shows the filter row (${f0_n}: ${f0_labels})" f0_n EQUAL 6)
string(FIND "${f0_labels}" "Key" f0_key)
check("studio: the filter row has a Key chip" NOT f0_key EQUAL -1)
# Coordinator zoom check (12-18): every chip drawn whole inside the panel at 1440x900 (the row wraps rather
# than cutting Tone / Fits this song at the edge), and no label character the font lacks (the drop
# arrow drew as "?").
check("studio: no chip label character missing from the font (${f0_missing})" f0_missing STREQUAL "0")
check("studio: all six chips inside the panel (${f0_inside})" f0_inside STREQUAL "6")
filterrow_at(f1 86)
string(FIND "${f1_labels}" "Key: A min" f1_key)
check("studio: typing key:am lights the Key chip (${f1_labels})" NOT f1_key EQUAL -1)
chips_at(s1 80)
check("studio: chips on the Sounds tab (${s1_n})" s1_n GREATER 1)
