# Gridline - K-472 V2: versions in a shared project, two hidden apps over the app's real network path
# (isolated config and home each, SDL's dummy audio):
#   1. the admin (Alex) keeps a version, changes the tempo, then restores the version for everyone: Sam's
#      song matches Alex's (song digests) and the tempo is back on both;
#   2. Sam (not the admin) may not restore: the page's Restore is disabled (mayRestore 0) and a restore is
#      refused, leaving the shared song as it was;
#   1b. K-472 V4: the confirmation of Alex's "Restore for everyone" names the collaborators (Sam), and the restore puts
#       a line in the shared chat that Sam sees;
#   1c. K-472 V5: each computer keeps timed versions of the session in its own store of the shared project;
#   3. Sam's "Open as new project" opens his version apart from the session and never changes the shared
#      song (Alex's digest stays the same).
#   cmake -DAPP=<gridline-app> -DDEMO=<test_song.gridline.json> -DOUT=<dir> -P c080_versions_collab_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_DEV_DISK_FREE_GB} "500")  # the versions and spill floors read 500 GB free, whatever the disk has
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")

set(failures 0)
set(passes 0)
macro(check cond msg)
  cmake_language(EVAL CODE "if(${cond})\n set(_ok 1)\nelse()\n set(_ok 0)\nendif()")
  if(_ok)
    math(EXPR passes "${passes} + 1")
    message(STATUS "ok - ${msg}")
  else()
    math(EXPR failures "${failures} + 1")
    message(STATUS "FAIL - ${msg}")
  endif()
endmacro()

foreach(who A B)
  file(MAKE_DIRECTORY "${OUT}/cfg${who}/gridline" "${OUT}/cfg${who}/home" "${OUT}/sentinel${who}")
  file(WRITE "${OUT}/cfg${who}/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true, \"ui.layout\": \"studio\", \"keys.profile\": \"studio\", \"ui.menuStyle\": \"studio\", \"versions.minutes\": 0.25}}\n")
endforeach()

set(A "5 collab profile Alex
10 collab new \"${OUT}/Alex/Song\"
20 collab invite \"${OUT}/invite.txt\"
21 waitfor collab-invite-ready 30
30 waitfor collab-connected 120
31 waitfor collab-synced 60
32 waitfor never 3
33 collab report \"${OUT}/a0.json\"
34 versions keep
35 tempo 151
36 waitfor collab-synced 60
37 waitfor never 3
38 collab report \"${OUT}/a1.json\"
39 waitfor \"file:${OUT}/b1.json\" 150
40 versions list
40 versions ask manual
41 versions restore manual
42 waitfor collab-synced 60
43 waitfor never 3
44 tempo
45 collab report \"${OUT}/a2.json\"
46 waitfor \"file:${OUT}/b2.json\" 150
47 waitfor \"file:${OUT}/b3.json\" 150
48 waitfor never 3
49 collab report \"${OUT}/a3.json\"
55 quit discard
")
set(B "5 collab profile Sam
6 waitfor never 3
10 collab join \"${OUT}/invite.txt\" \"${OUT}/Sam/Song\"
11 waitfor collab-joined 120
20 waitfor \"file:${OUT}/a1.json\" 300
21 waitfor never 3
22 versions keep
23 versions list
24 versions restore manual
25 waitfor never 2
26 collab report \"${OUT}/b1.json\"
30 waitfor \"file:${OUT}/a2.json\" 150
31 waitfor never 3
32 tempo
32 versions chat
33 collab report \"${OUT}/b2.json\"
34 waitfor never 18
35 versions list
36 versions open manual
37 waitfor never 3
38 tempo
39 docstate
40 collab report \"${OUT}/b3.json\"
45 quit discard
")
file(WRITE "${OUT}/a.txt" "${A}")
file(WRITE "${OUT}/b.txt" "${B}")
execute_process(
  COMMAND ${CMAKE_COMMAND} -E env GRIDLINE_CONFIG_HOME=${OUT}/cfgB HOME=${OUT}/cfgB/home GRIDLINE_CRASH_TEST_SENTINEL=${OUT}/sentinelB
          sh -c "exec \"$0\" --hidden --no-ui-sounds --no-update-check --dev-input \"$1\" > \"$2\" 2>&1" "${APP}" "${OUT}/b.txt" "${OUT}/sam.out"
  COMMAND ${CMAKE_COMMAND} -E env GRIDLINE_CONFIG_HOME=${OUT}/cfgA HOME=${OUT}/cfgA/home GRIDLINE_CRASH_TEST_SENTINEL=${OUT}/sentinelA
          "${APP}" --hidden --no-ui-sounds --no-update-check --dev-input "${OUT}/a.txt"
  RESULTS_VARIABLE rcs OUTPUT_FILE "${OUT}/collab.out" ERROR_FILE "${OUT}/collab.err" TIMEOUT 600)
function(digest name outv)
  if(NOT EXISTS "${OUT}/${name}.json")
    set(${outv} "missing ${name}" PARENT_SCOPE)
    return()
  endif()
  file(READ "${OUT}/${name}.json" j)
  string(JSON s ERROR_VARIABLE e GET "${j}" song)
  set(${outv} "${s}" PARENT_SCOPE)
endfunction()
foreach(n a0 a1 a2 a3 b1 b2 b3)
  string(TOUPPER "${n}" N)
  digest(${n} ${N})
endforeach()
# (two commands in one execute_process are piped: Sam's output goes to its own file)
file(READ "${OUT}/collab.out" aout)
set(bout "")
if(EXISTS "${OUT}/sam.out")
  file(READ "${OUT}/sam.out" bout)
endif()
set(out "${aout}\n${bout}")

check("NOT A0 MATCHES \"^missing\" AND NOT A1 MATCHES \"^missing\" AND NOT A1 STREQUAL A0" "the tempo change made a new shared song")
check("B1 STREQUAL A1" "Sam has Alex's song before the restore, and his refused restore changed nothing")
check("aout MATCHES \"versions list: [1-9][0-9]* mayRestore 1 everyone 1\"" "Alex (the admin) may restore for everyone")
check("bout MATCHES \"versions list: [1-9][0-9]* mayRestore 0 everyone 0\"" "Sam's Restore is disabled (not the admin), with his own version listed")
check("bout MATCHES \"versions restore: refused In a shared project only its admin\"" "Sam's restore is refused with the reason")
check("aout MATCHES \"versions restore: ok\"" "Alex's restore went through")
check("aout MATCHES \"versions ask: Restore the version of [0-9:]+ for everyone[?] [|] The shared project is replaced for you and Sam[.]\"" "Alex's confirmation names Sam")
check("bout MATCHES \"chat Alex: Restored the version of [0-9:]+ for everyone\"" "Sam sees the restore's line in the chat, from Alex")
check("A2 STREQUAL A0" "the restore brought back the kept version for everyone (song digest as before the change)")
check("B2 STREQUAL A2" "Sam has the restored song (matching digests)")
string(REGEX MATCHALL "tempo frame [0-9]+: [0-9.]+" tempos "${out}")
set(t151 0)
set(tOther 0)
foreach(t ${tempos})
  if(t MATCHES ": 151\\.000$")
    math(EXPR t151 "${t151} + 1")
  else()
    math(EXPR tOther "${tOther} + 1")
  endif()
endforeach()
check("tOther GREATER_EQUAL 2" "the tempo is back on both computers after the restore (${tempos})")
check("bout MATCHES \"versions open: done\" AND t151 GREATER_EQUAL 1" "Sam opened his own version (tempo 151) as a new project")
check("A3 STREQUAL A2" "Sam's Open as new project left the shared song alone")
# K-472 V5: in a session the timed versions follow the shared song's revisions (the document is marked saved every
# frame there): each computer keeps timed versions of its own, in a store of the shared project (origin collab).
foreach(who A B)
  set(timed${who} 0)
  set(collab${who} 0)
  file(GLOB stores LIST_DIRECTORIES true "${OUT}/cfg${who}/gridline/versions/*")
  foreach(st ${stores})
    if(EXISTS "${st}/manifest.json")
      file(READ "${st}/manifest.json" mj)
      if(mj MATCHES "\"origin\": \"collab\"")
        set(collab${who} 1)
        file(GLOB metas "${st}/v/*.meta.json")
        foreach(m ${metas})
          file(READ "${m}" mt)
          if(mt MATCHES "\"reason\": \"timed\"")
            math(EXPR timed${who} "${timed${who}} + 1")
          endif()
        endforeach()
      endif()
    endif()
  endforeach()
endforeach()
check("collabA EQUAL 1 AND collabB EQUAL 1" "each computer keeps the shared project's versions in a store of its own (origin collab)")
check("timedA GREATER 0" "Alex's computer kept timed versions in the session (${timedA})")
check("timedB GREATER 0" "Sam's computer kept timed versions in the session (${timedB}), from the changes that reached it")
check("rcs STREQUAL \"0;0\"" "both apps quit cleanly (${rcs})")

message(STATUS "c080_versions_collab_app: ${passes} passed, ${failures} failed")
if(failures GREATER 0)
  message(FATAL_ERROR "c080_versions_collab_app: ${failures} failed")
endif()
file(REMOVE_RECURSE "${OUT}")
