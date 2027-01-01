# Gridline - K-321 (0.8.0): one way to write a time range in the Track Receipt window. Every range is
# receipt::rangeText (core/TrackReceipt.h, "0:01.0–0:12.0"); no page joins two times by hand
# (the results page wrote "0:01.0 - 0:12.0" while the compare page wrote "0:04.0–0:06.0").
#   cmake -DSRC=<gridline source dir> -P k321_range_format.cmake
cmake_minimum_required(VERSION 3.18)
file(GLOB files "${SRC}/src/app/TrackReceiptUi*.cpp")
set(found "")
foreach(f ${files})
  file(STRINGS "${f}" lines)
  foreach(l IN LISTS lines)
    # two times joined by hand: timeText(..) + "<sep>" + timeText(..), or "%s - %s" / "%s–%s" filled with timeText
    if(l MATCHES "timeText\\([^;]*\\) *\\+ *\"[^\"]*\" *\\+ *timeText\\(" OR l MATCHES "\"%s *(-|\\\\xE2\\\\x80\\\\x93) *%s\"[^;]*timeText\\(")
      get_filename_component(name "${f}" NAME)
      string(APPEND found "  ${name}: ${l}\n")
    endif()
  endforeach()
endforeach()
if(found)
  message(FATAL_ERROR "time ranges written by hand (use receipt::rangeText):\n${found}")
endif()
message(STATUS "ok - every Track Receipt range goes through receipt::rangeText")
