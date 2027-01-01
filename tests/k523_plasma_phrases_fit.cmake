# Gridline - K-523: the text of Plasma's Phrases page (Play tab > Phrases) fits at every UI scale, in
# Dark and Light, with the keyboard unfolded and folded (Fold):
#  - no label runs past the left column into the roll's grid field, and no row label ("Transpose")
#    runs under its value field (text partly in another control's box, or past its card);
#  - no key label is cut by the next key painted over it (unfolded rows are 9 px tall);
#  - every key label sits inside its own key and on one ground: fully on the black key it names or
#    clear of it ("G#3" in Fold mode), never across another key; on a black key only when the key
#    leaves dark ground above and below it (Fold with many keys has 9 px rows: "+fill" gives a
#    chromatic phrase, and there the label sits on the white part of its row).
# Plasma's own layout check (GL_PLASMA_LAYOUT_CHECK) reports these as "PLASMA_OVERLAP" lines and
# counts the key labels it checked ("PLASMA_KEYS"); every run must check its labels and report none.
# Hidden app, isolated config, no Serum library.
#   cmake -DAPP=<gridline-app> -DOUT=<dir> -P k523_plasma_phrases_fit.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/cfg" "${OUT}/home" "${OUT}/no-library")
set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/cfg")
set(ENV{HOME} "${OUT}/home")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")
set(ENV{GL_PLASMA_SERUM_ROOTS} "${OUT}/no-library")
set(ENV{GL_PLASMA_LAYOUT_CHECK} "1")
set(ENV{GL_PLASMA_PAGE} "0")

# name | view | preset
set(views "empty|phrases|" "groove|phrases|Clip Groove" "fold|phrases+fold|Clip Groove" "fold-empty|phrases+fold|"
          "fold-fill|phrases+fold+fill|")
set(runs 0)
set(flaws 0)
set(report "")
foreach(theme dark light)
  set(themeArg "")
  if(theme STREQUAL "light")
    set(themeArg "--light")
  endif()
  foreach(scale 1 1.5)
    foreach(v ${views})
      string(REPLACE "|" ";" f "${v}")
      list(GET f 0 name)
      list(GET f 1 view)
      list(GET f 2 preset)
      set(tag "${name}-${theme}@${scale}")
      set(ENV{GL_PLASMA_VIEW} "${view}")
      set(ENV{GL_PLASMA_PRESET} "${preset}")
      set(ENV{GL_PLASMA_LAYOUT_TAG} "${tag}")
      set(shot "${OUT}/${name}_${theme}_${scale}.ppm")
      execute_process(COMMAND "${APP}" --hidden --no-ui-sounds --fixed-dt 16 ${themeArg} --ui-scale ${scale} --plugin gl.plasma
                              --size 1600x1100 --frames 12 --screenshot "${shot}"
                      RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
      if(NOT rc EQUAL 0 OR NOT EXISTS "${shot}")
        message(FATAL_ERROR "FAIL: ${tag}: gridline-app failed (${rc}) or wrote no frame:\n${out}\n${err}")
      endif()
      if(NOT err MATCHES "PLASMA_LAYOUT ${tag}: [0-9]+ items")
        message(FATAL_ERROR "FAIL: ${tag}: the editor did not draw (no layout report):\n${err}")
      endif()
      if(NOT err MATCHES "PLASMA_KEYS ${tag}: [1-9][0-9]* key labels")
        string(APPEND report "${tag}: the keyboard's key labels were not checked (no PLASMA_KEYS)\n")
        math(EXPR flaws "${flaws} + 1")
      endif()
      string(REGEX MATCHALL "PLASMA_OVERLAP [^\n]*" lines "${err}")
      list(LENGTH lines n)
      math(EXPR flaws "${flaws} + ${n}")
      foreach(l ${lines})
        string(APPEND report "${l}\n")
      endforeach()
      file(REMOVE "${shot}")
      math(EXPR runs "${runs} + 1")
    endforeach()
  endforeach()
endforeach()
if(flaws GREATER 0)
  message(FATAL_ERROR "FAIL: ${flaws} text fit flaws in ${runs} Phrases views:\n${report}")
endif()
message(STATUS "ok - ${runs} Phrases views (Dark / Light, 100 / 150 %, unfolded / Fold): every label fits")
