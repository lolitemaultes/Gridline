# Gridline - K-487 phase 1: the Speech window as it is, measured, in the real app (hidden, isolated config and HOME): Studio and
# the Tracker, Dark and Light, 100 % and 200 % on a 1440 x 900 point screen, in English; and in German and the long pseudo
# language in Studio. Each with a short text, a long one, one with a wrong pitch mark (its line adds height) and none.
#   The dialog lies inside the work area with Close and Add channel visible, and no text needs more room than it has.
#   What is known to be wrong today is listed (KNOWN) and may only shrink.
#   cmake -DAPP=<gridline-app> -DOUT=<dir> -P k487_speech_dialog_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")
# What is known to be wrong, kind by kind: this list may only shrink, and the new window (phase 6) emptied it.
set(KNOWN "")
string(REPEAT "Several words that go on for a while, " 40 long)
set(failures "")
set(checked 0)
set(found "")
foreach(spec "en|studio|dark|1" "en|studio|dark|2" "en|studio|light|1" "en|studio|light|2" "en|tracker|dark|1" "en|tracker|dark|2" "en|tracker|light|1"
             "en|tracker|light|2" "de|studio|dark|1" "de|studio|dark|2" "pseudo|studio|dark|1" "pseudo|studio|dark|2")
  string(REPLACE "|" ";" f "${spec}")
  list(GET f 0 lang)
  list(GET f 1 lay)
  list(GET f 2 th)
  list(GET f 3 sc)
  set(ENV{GRIDLINE_LANG} "${lang}")  # (the setting alone gives English while too little of a language is translated)
  set(size 1440x900)
  if(sc EQUAL 2)
    set(size 2880x1800)  # (in a smaller window the app holds the scale to what fits)
  endif()
  set(D "${OUT}/${lang}-${lay}-${th}-${sc}")
  file(MAKE_DIRECTORY "${D}/cfg/gridline" "${D}/home")
  set(ENV{GRIDLINE_CONFIG_HOME} "${D}/cfg")
  set(ENV{HOME} "${D}/home")
  file(WRITE "${D}/cfg/gridline/settings.json" "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"theme.mode\": \"${th}\", \"general.language\": \"${lang}\"}}\n")
  file(WRITE "${D}/in.txt" "5 toasts clear
20 speech natural \"Hello, I am Gridline.\" preview
40 speech fit
40 dialogfit \"Close\" \"Add channel\"
50 speech natural \"${long}\"
60 speech fit
60 dialogfit \"Close\" \"Add channel\"
70 speech sing \"Up(3) and wrong(99)\"
80 speech fit
80 dialogfit \"Close\" \"Add channel\"
90 speech clear
100 speech fit
100 dialogfit \"Close\" \"Add channel\"
")
  execute_process(COMMAND "${APP}" --hidden --no-ui-sounds --no-update-check --no-draw --layout ${lay} --size ${size} --ui-scale ${sc} --frames 106 --dev-input "${D}/in.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 120)
  file(WRITE "${D}/run.log" "${out}\n---- stderr ----\n${err}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "FAIL (${spec}): gridline-app exited with ${rc}:\n${err}")
  endif()
  foreach(st "40|short" "60|long" "80|wrong mark" "100|no text")
    string(REPLACE "|" ";" st "${st}")
    list(GET st 0 fr)
    list(GET st 1 state)
    math(EXPR checked "${checked} + 1")
    if(NOT out MATCHES "speechfit frame ${fr}: shown 1 texts ([0-9]+) cut ([0-9]+) [^\n]*\n((  cut [^\n]*\n)*)")
      string(APPEND failures "${spec} ${state}: the dialog is not shown\n")
      continue()
    endif()
    string(REGEX MATCHALL "cut \"[^\n]*" cuts "${CMAKE_MATCH_3}")
    if(cuts)
      list(APPEND found "${spec} text cut")
    endif()
    foreach(c ${cuts})
      string(APPEND failures "${spec} ${state}: ${c}\n")
    endforeach()
    if(NOT out MATCHES "dialogfit frame ${fr}: [^\n]*\n(dialogfit window [^\n]*\n)*dialogfit window \"[^\"]*speech\" [^\n]* inside 1")
      list(APPEND found "${spec} off area")
      string(REGEX MATCH "dialogfit window \"[^\"]*speech\" [^\n]*" w "${out}")
      string(APPEND failures "${spec} ${state}: not inside the work area: ${w}\n")
    endif()
    if(lang STREQUAL "en")
      string(REGEX MATCH "dialogfit frame ${fr}: [^\n]*\n(dialogfit [wi][^\n]*\n)*" block "${out}")
      foreach(b "Close" "Add channel")
        if(NOT block MATCHES "dialogfit item \"${b}\" [^\n]*visible 1")
          string(REGEX MATCH "dialogfit item \"${b}\" [^\n]*" w "${block}")
          if(w MATCHES " clipped 1 ")
            list(APPEND found "${spec} buttons cut")
          elseif(NOT w MATCHES " shown 1 clipped 0 .* covered 0 ")
            list(APPEND found "${spec} buttons gone")
          endif()
          string(APPEND failures "${spec} ${state}: button not whole on screen: ${w}\n")
        endif()
      endforeach()
    endif()
  endforeach()
endforeach()
list(REMOVE_DUPLICATES found)
file(WRITE "${OUT}/found.txt" "${failures}")
set(bad "")
foreach(f ${found})
  if(NOT f IN_LIST KNOWN)
    string(APPEND bad "new: ${f}\n")
  endif()
endforeach()
foreach(k ${KNOWN})
  if(NOT k IN_LIST found)
    string(APPEND bad "no longer there, take it off KNOWN: ${k}\n")
  endif()
endforeach()
if(NOT bad STREQUAL "" OR NOT checked EQUAL 48)
  message(FATAL_ERROR "FAIL: the Speech dialog (${checked} of 48 states looked at):\n${bad}\nall that was found:\n${failures}")
endif()
message(STATUS "k487: ${checked} states of the Speech dialog, nothing wrong beyond the known list")
