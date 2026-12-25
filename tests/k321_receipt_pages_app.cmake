# Gridline - K-321o acceptance: every Track Receipt page fits its text. Each page (Files, with a match and
# without; Calculate at step 1 and 2; the results at the top, at the areas, at a part's detail and with samples
# not measured; the Versions and Save as menus; the compare page; the results after Measure what is heard) in
# one layout (Studio or Tracker) at one scale (100 % or 200 %), Dark and Light, English and German: four tests.
# On the last frame the alignment audit (--align-audit) lists overlapping, cut and covered text. In the Track
# Receipt window and its menus there must be none, but for a row the scrolling list cuts at its top or bottom
# edge. `receipt geom` must report the page and menu that was drawn (and its scroll, the match or the heard
# result where that is the page's point), so a page that never opened fails.
# Screenshots: <OUT>/<tag>.ppm.
#   cmake -DAPP=<gridline-app> -DFIXTURE=<gridline_track_receipt_fixture> -DOUT=<dir> -DLAYOUT=studio|tracker
#         -DSCALE=1|2 [-DONLY=<regular expression of page names>] -P k321_receipt_pages_app.cmake
cmake_minimum_required(VERSION 3.18)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_NO_NETWORK} "1")
set(ENV{GL_AUDIT_COVERED} "1")
foreach(kind entered areas compare heard unmeasured)
  execute_process(COMMAND "${FIXTURE}" "${OUT}/proj" ${kind} "${OUT}/fixcfg" RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE err)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "fixture ${kind} failed (${rc}): ${err}${o}")
  endif()
endforeach()
execute_process(COMMAND "${FIXTURE}" "${OUT}/listen" listen RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE err)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "fixture listen failed (${rc}): ${err}${o}")
endif()

if(SCALE EQUAL 2)
  set(size 2880x2400)
else()
  set(size 1440x1200)
endif()
function(app tag project mode frames script theme lang)
  set(cfg "${OUT}/cfg_${tag}")
  file(MAKE_DIRECTORY "${cfg}/gridline" "${cfg}/home")
  file(COPY "${OUT}/fixcfg/plugin-cache.json" DESTINATION "${cfg}/gridline")
  file(WRITE "${cfg}/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layout\": \"${LAYOUT}\", \"receipt.listenForLicensed\": true, \"receipt.licensedFolder\": \"${OUT}/listen/licensed\"}}\n")
  set(ENV{GRIDLINE_CONFIG_HOME} "${cfg}")
  set(ENV{HOME} "${cfg}/home")
  set(ENV{GRIDLINE_TRACK_RECEIPT_DEMO} "${mode}")
  math(EXPR g "${frames} - 2")
  file(WRITE "${cfg}/in.txt" "5 toasts clear\n${script}${g} receipt geom\n")
  set(args "${OUT}/${project}.json" --hidden --no-ui-sounds --no-update-check --size ${size} --ui-scale ${SCALE} --layout ${LAYOUT} --frames ${frames}
           --lang ${lang} --dev-input "${cfg}/in.txt" --align-audit "${OUT}/${tag}.tsv" --screenshot "${OUT}/${tag}.ppm")
  if(theme STREQUAL "light")
    list(APPEND args --light)
  endif()
  execute_process(COMMAND "${APP}" ${args} RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE err TIMEOUT 300)
  file(WRITE "${OUT}/${tag}.log" "${o}\n---- stderr ----\n${err}")
  set(rc "${rc}" PARENT_SCOPE)
  set(out "${o}" PARENT_SCOPE)
endfunction()

# The compare page compares the "compare" project with a version saved from "entered" (Save as .json).
app(save proj/entered results 40 "30 receipt saveas 3\n" dark en)
if(NOT EXISTS "${OUT}/proj/entered_trackreceipt.json")
  message(FATAL_ERROR "no saved version to compare with (${rc})")
endif()

# name ~ project ~ demo mode ~ frames ~ what the app must report (a regular expression) ~ script ("|" for a new line)
set(pages
    "files~proj/entered~picker~40~page 0 menu -~"
    "matches~listen/listen~picker~300~receipt match frame .*page 0 menu -~8 receipt index|60 receipt calculate|290 receipt page 0|295 receipt matches|"
    "calc1~proj/entered~progress~40~page 1 menu -~"
    "calc2~proj/entered~progress~40~page 1 menu -~30 receipt progress 2 60|"
    "results~proj/entered~results~45~scroll 0 of [^\n]* page 2 menu -~"
    "changed~proj/entered~results~45~receipt changed frame [0-9]+: 1.*scroll 0 of [^\n]* page 2 menu -~20 receipt later 4|30 receipt changed|"
    "unmeasured~proj/unmeasured~results~45~page 2 menu -~"
    "areas~proj/areas~areas~45~scroll [1-9][0-9]* of [^\n]* page 2 menu -~"
    "detail~proj/entered~detail~45~scroll [1-9][0-9]* of [^\n]* page 2 menu -~"
    "versions~proj/entered~results~45~page 2 menu versions~30 receipt keep|32 receipt menu versions|"
    "saveas~proj/entered~results~45~page 2 menu saveas~32 receipt menu saveas|"
    "compare~proj/compare~results~45~receipt compare song .*page 3 menu -~30 receipt compare ${OUT}/proj/entered_trackreceipt.json|"
    "heard~proj/heard~results~170~heardstate [^\n]* ran 1 .*page 2 menu -~22 receipt heard|150 receipt basis heard|160 receipt scroll 0|165 receipt heardstate|")
set(failures "")
set(runs 0)
set(found 0)
foreach(theme dark light)
  foreach(lang en de)
    foreach(p IN LISTS pages)
      string(REGEX MATCH "^([^~]*)~([^~]*)~([^~]*)~([^~]*)~([^~]*)~(.*)$" _ "${p}")
      set(name "${CMAKE_MATCH_1}")
      set(project "${CMAKE_MATCH_2}")
      set(mode "${CMAKE_MATCH_3}")
      set(frames "${CMAKE_MATCH_4}")
      set(expected "${CMAKE_MATCH_5}")
      string(REPLACE "|" "\n" script "${CMAKE_MATCH_6}")
      if(ONLY AND NOT name MATCHES "${ONLY}")
        continue()
      endif()
      set(tag "${name}_${LAYOUT}_${SCALE}x_${theme}_${lang}")
      app(${tag} ${project} ${mode} ${frames} "${script}" ${theme} ${lang})
      math(EXPR runs "${runs} + 1")
      if(NOT EXISTS "${OUT}/${tag}.tsv" OR NOT "${out}" MATCHES "receipt geom")
        list(APPEND failures "${tag}: no audit or no Track Receipt window (exit ${rc})")
        continue()
      endif()
      string(REGEX MATCH "receipt geom[^\n]*" shown "${out}")
      if(NOT "${out}" MATCHES "${expected} *\n")
        list(APPEND failures "${tag}: another page is shown (not \"${expected}\"): ${shown}")
      endif()
      # K-591: the accent as text (the step, the times, the links) reads at 4.5:1 on the window
      if(NOT shown MATCHES " accent-text ([0-9.]+)" OR CMAKE_MATCH_1 LESS 4.5)
        list(APPEND failures "${tag}: the accent text's contrast is under 4.5:1: ${shown}")
      endif()
      file(STRINGS "${OUT}/${tag}.tsv" rows)
      foreach(r IN LISTS rows)
        # (the window's name is kept first: read inside a group, or after a second match, it is empty: cmake_match_groups)
        if(r MATCHES "^([^\t]*)\t(overlap|clip|covered)\t")
          set(window "${CMAKE_MATCH_1}")
          if(window MATCHES "trackreceipt|^##(Popup|Menu)")
            math(EXPR found "${found} + 1")
            list(APPEND failures "${tag}: ${r}")
          endif()
        elseif(r MATCHES "trackreceipt\tbaseline\t" AND r MATCHES "'(Thesonghaschangedsincethiswasmeasured.|Heardinthemix|Measurewhatisheard|Licencebasedon|Floor)' baseline")
          # K-591: the label and what stands beside it, on one line (a rounding of half a pixel apart is none)
          if(NOT r MATCHES "\tbaseline\t-?0\\.")
            math(EXPR found "${found} + 1")
            list(APPEND failures "${tag}: ${r}")
          endif()
        endif()
      endforeach()
      # K-591: no buttons crowded beside each other: a choice of one is one joined bar.
      file(STRINGS "${OUT}/${tag}.tsv.crowd.tsv" rows)
      foreach(r IN LISTS rows)
        if(r MATCHES "trackreceipt\tcrowd\t")
          math(EXPR found "${found} + 1")
          list(APPEND failures "${tag}: ${r}")
        endif()
      endforeach()
    endforeach()
  endforeach()
endforeach()
list(LENGTH failures nf)
message(STATUS "${runs} page renders, ${found} textfit finding(s)")
if(nf GREATER 0)
  list(JOIN failures "\n  " msg)
  message(FATAL_ERROR "Track Receipt pages: text that does not fit:\n  ${msg}")
endif()
message(STATUS "ok - every Track Receipt page fits its text (${LAYOUT}, ${SCALE}x, Dark and Light, English and German)")
