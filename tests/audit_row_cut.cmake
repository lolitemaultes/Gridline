# Gridline - K-538: is the text of one row of an align audit's <file>.texts.tsv (window, x, y, w, h, size, clipped, alpha,
# text) cut: marked clipped, or written with an ellipsis? Sets `out` to TRUE or FALSE.
# The clipped field goes into a variable at once: a later if(... MATCHES ...) that does not match empties CMAKE_MATCH_1.
cmake_minimum_required(VERSION 3.16)
function(audit_row_cut row out)
  string(REGEX MATCH "^[^\t]*\t[^\t]*\t[^\t]*\t[^\t]*\t[^\t]*\t[^\t]*\t([01])\t" _head "${row}")
  set(clipped "${CMAKE_MATCH_1}")
  set(${out} FALSE PARENT_SCOPE)
  if("${clipped}" STREQUAL "1" OR "${row}" MATCHES "…")
    set(${out} TRUE PARENT_SCOPE)
  endif()
endfunction()
