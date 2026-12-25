# Gridline - after a forced crash with GRIDLINE_CRASH_TEST_SENTINEL set, a crash window of its own opens (hidden, six
# frames, then dialog.ppm). While it is up the report is marked as shown there (<report>.showing), and a Gridline
# started meanwhile rightly leaves the report to it: no pop-up. A test that expects the pop-up at the next start waits
# here until that window has closed.
#   crash_window_closed(<sentinel folder> <config folder> <result variable>): 1 closed, 0 it never came or stayed up
cmake_minimum_required(VERSION 3.16)
function(crash_window_closed sentinel config result)
  set(${result} 0 PARENT_SCOPE)
  foreach(i RANGE 600)  # (a minute at most)
    file(GLOB up "${config}/gridline/crash-reports/*.showing")
    if(EXISTS "${sentinel}/dialog.ppm" AND NOT up)
      file(REMOVE "${sentinel}/dialog.ppm")  # (the next crash writes its own)
      set(${result} 1 PARENT_SCOPE)
      return()
    endif()
    execute_process(COMMAND "${CMAKE_COMMAND}" -E sleep 0.1)
  endforeach()
endfunction()
