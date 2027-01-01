# Gridline - K-472 V5: a shared project's versions in their own store (hidden, isolated config and HOME, dummy audio):
#   1. a saved project keeps a version in its own store (keyed by the id in its file);
#   2. shared (File > Share...: collab new), its versions go to a store keyed by the collaboration's id, origin "collab",
#      and never into the saved project's store, which keeps only its own version;
#   3. the shared project opened again (a later session) finds its versions again;
#   4. leaving the shared project (keep) first keeps a version "collab-leave" in the shared store, and the project kept
#      on this computer goes on with those versions.
#   cmake -DAPP=<gridline-app> -DDEMO=<song> -DOUT=<dir> -P k538_versions_collab_store_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_DEV_DISK_FREE_GB} "500")  # the versions and spill floors read 500 GB free, whatever the disk has
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")
file(MAKE_DIRECTORY "${OUT}/sentinel")
set(ENV{GRIDLINE_CRASH_TEST_SENTINEL} "${OUT}/sentinel")
set(failures 0)
set(passes 0)
macro(check msg)
  if(${ARGN})
    math(EXPR passes "${passes} + 1")
    message(STATUS "ok - ${msg}")
  else()
    math(EXPR failures "${failures} + 1")
    message(STATUS "FAIL - ${msg}")
  endif()
endmacro()

set(cfg "${OUT}/cfg")
file(MAKE_DIRECTORY "${cfg}/gridline" "${cfg}/home")
file(WRITE "${cfg}/gridline/settings.json"
     "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true, \"ui.layout\": \"studio\", \"keys.profile\": \"studio\", \"ui.menuStyle\": \"studio\"}}\n")
set(ENV{GRIDLINE_CONFIG_HOME} "${cfg}")
set(ENV{HOME} "${cfg}/home")
configure_file("${DEMO}" "${OUT}/song.gridline" COPYONLY)
file(WRITE "${OUT}/s.txt" "5 tempo 133
8 save \"${OUT}/song.gridline\"
10 tempo 134
12 versions keep
14 collab profile Alex
16 collab new \"${OUT}/Shared/Song\"
18 waitfor never 3
20 tempo 140
22 versions keep
24 versions list
26 versions wait
28 quit discard
")
execute_process(COMMAND "${APP}" "${OUT}/song.gridline" --hidden --no-ui-sounds --no-update-check --dev-input "${OUT}/s.txt"
                RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE e TIMEOUT 300)
file(WRITE "${OUT}/s.log" "${o}\n${e}")
check("the app ran (${rc})" rc EQUAL 0)

# While shared (the first session quit in it), the session's store says so: origin collab.
set(collabOrigin 0)
file(GLOB stores0 LIST_DIRECTORIES true "${cfg}/gridline/versions/*")
foreach(st ${stores0})
  if(EXISTS "${st}/manifest.json")
    file(READ "${st}/manifest.json" mj)
    if(mj MATCHES "\"origin\": \"collab\"")
      set(collabOrigin 1)
    endif()
  endif()
endforeach()
check("the session's versions are in a store of origin collab" collabOrigin EQUAL 1)

# The shared project opened again (a later session): its versions are found again, then leaving it keeps one more.
file(WRITE "${OUT}/r.txt" "5 collab open \"${OUT}/Shared/Song\"
8 waitfor never 3
10 versions list
12 tempo 145
14 collab leave keep
16 waitfor collab-left 60
18 versions wait
19 versions list
20 quit discard
")
execute_process(COMMAND "${APP}" --hidden --no-ui-sounds --no-update-check --dev-input "${OUT}/r.txt"
                RESULT_VARIABLE rc2 OUTPUT_VARIABLE o2 ERROR_VARIABLE e2 TIMEOUT 300)
file(WRITE "${OUT}/r.log" "${o2}\n${e2}")
check("the second session ran (${rc2})" rc2 EQUAL 0)
string(REGEX MATCH "versions list: ([0-9]+)" _l "${o}")
set(nFirst "${CMAKE_MATCH_1}")
string(REGEX MATCH "versions list: ([0-9]+)" _l2 "${o2}")
set(nAgain "${CMAKE_MATCH_1}")
check("the shared project opened again finds its versions (${nAgain} of ${nFirst})" nFirst GREATER 0 AND nAgain EQUAL nFirst)
string(REGEX MATCHALL "versions list: ([0-9]+)" lists2 "${o2}")
list(LENGTH lists2 nl2)
set(nAfterLeave -1)
if(nl2 EQUAL 2)
  list(GET lists2 1 l2)
  string(REGEX REPLACE "versions list: " "" nAfterLeave "${l2}")
endif()
math(EXPR nExpect "${nAgain} + 1")
check("the project kept after leaving goes on with the shared project's versions, the one before leaving added (${nAfterLeave} of ${nExpect})" nAfterLeave EQUAL nExpect)

file(READ "${OUT}/song.gridline" saved)
string(REGEX MATCH "\"uid\": \"([0-9a-f]+)\"" _m "${saved}")
set(uid "${CMAKE_MATCH_1}")
check("the saved file carries its id (${uid})" uid MATCHES "^[0-9a-f]+$")
file(GLOB stores LIST_DIRECTORIES true "${cfg}/gridline/versions/*")
set(shared "")
# (the shared project's store: the one the session's versions went to; after leaving, the kept project goes on in it)
foreach(st ${stores})
  file(GLOB metas "${st}/v/*.meta.json")
  foreach(m ${metas})
    file(READ "${m}" mt)
    if(mt MATCHES "\"reason\": \"collab-leave\"")
      set(shared "${st}")
    endif()
  endforeach()
endforeach()
check("a store holds the shared project's versions (${shared})" shared MATCHES ".")
get_filename_component(sharedKey "${shared}" NAME)
check("the shared store is not the saved project's (${sharedKey} vs ${uid})" NOT sharedKey STREQUAL uid)
function(reasons dir outv)
  file(GLOB metas "${dir}/v/*.meta.json")
  set(r "")
  foreach(m ${metas})
    file(READ "${m}" mt)
    string(REGEX MATCH "\"reason\": \"([a-z-]+)\"" _r "${mt}")
    list(APPEND r "${CMAKE_MATCH_1}")
  endforeach()
  list(SORT r)
  string(JOIN "," r ${r})
  set(${outv} "${r}" PARENT_SCOPE)
endfunction()
reasons("${cfg}/gridline/versions/${uid}" localReasons)
check("the saved project's store keeps only its own versions, none from the session (${localReasons})" NOT localReasons MATCHES "collab-leave" AND localReasons MATCHES "manual")
string(REGEX MATCHALL "manual" nManual "${localReasons}")
list(LENGTH nManual nm)
check("the saved project's store holds its one kept version (${nm})" nm EQUAL 1)
if(shared)
  reasons("${shared}" sharedReasons)
  check("the shared store holds the session's kept version (${sharedReasons})" sharedReasons MATCHES "manual")
  check("leaving kept a version first (${sharedReasons})" sharedReasons MATCHES "collab-leave")
endif()

message(STATUS "${passes} passed, ${failures} failed")
if(failures GREATER 0)
  message(FATAL_ERROR "k538_versions_collab_store_app: ${failures} failed")
endif()
