# Gridline: a saved project's text with its project id blanked, to compare two saves of one song.
# The project id ("info": "uid") names the project's versions. A save to another file while the first
# file still holds the same id makes a copy, and a copy gets its own id (the versions store's copy rule),
# so two saves of one song at two paths may differ in that id and nowhere else.
#   include(project_id_lib.cmake)
#   song_text(<var> <file>): the file's text with its id blanked. The id must be there, 16 hex digits,
#   exactly once; otherwise the test fails (SEND_ERROR) and the text is left as it is.
cmake_minimum_required(VERSION 3.16)
function(song_text var file)
  file(READ "${file}" t)
  string(REPEAT "[0-9a-f]" 16 hex16)
  set(idLine "\n    \"uid\": \"${hex16}\",\n    \"url\": ")
  string(REGEX MATCHALL "${idLine}" found "${t}")
  list(LENGTH found n)
  if(NOT n EQUAL 1)
    message(SEND_ERROR "FAIL: ${file} holds ${n} project ids (one of 16 hex digits expected)")
    set(${var} "${t}" PARENT_SCOPE)
    return()
  endif()
  string(REGEX REPLACE "${idLine}" "\n    \"uid\": \"\",\n    \"url\": " t "${t}")
  set(${var} "${t}" PARENT_SCOPE)
endfunction()
