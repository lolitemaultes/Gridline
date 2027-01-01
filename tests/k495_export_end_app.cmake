# Gridline: K-495 (GitHub #96). A session killed outright while an export writes its file (as the system
# does for want of memory: SIGKILL, no handler runs) leaves an "ended" report that says so, and the next
# start's notice names the export instead of only "it ended".
#   kill    a hidden run starts an export; GRIDLINE_CRASH_TEST_FORCE=kill-at:export-write kills it the
#           moment the WAV is being written
#   next    the next start shows the pending report: the export, its file, the memory
# Hidden runs, config and HOME in the test's folder.
#   cmake -DAPP=<gridline-app> -DDEMO=<test_song.gridline.json> -DOUT=<dir> -P k495_export_end_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
configure_file("${DEMO}" "${OUT}/song.gridline.json" COPYONLY)
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/cfg")
set(ENV{HOME} "${OUT}/cfg")
file(MAKE_DIRECTORY "${OUT}/cfg")
file(MAKE_DIRECTORY "${OUT}/render")
set(failures 0)
macro(fail what)
  message(SEND_ERROR "FAIL: ${what}")
  math(EXPR failures "${failures} + 1")
endmacro()

# ---- kill: the export is killed while it writes its file ----
file(WRITE "${OUT}/kill.txt" "20 exportstart 1 ${OUT}/render\n")
set(ENV{GRIDLINE_CRASH_TEST_FORCE} "kill-at:export-write")
execute_process(COMMAND "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --no-update-check --size 800x600 --frames 900
                        --dev-input "${OUT}/kill.txt"
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 180)
unset(ENV{GRIDLINE_CRASH_TEST_FORCE})
file(WRITE "${OUT}/kill.log" "rc ${rc}\n${out}\n---\n${err}")
if(rc EQUAL 0)
  fail("kill: the run was not killed at the export's write (rc ${rc})")
endif()
file(GLOB wavs "${OUT}/render/*.wav")
if(wavs)
  fail("kill: a WAV was finished (${wavs}): the kill came too late")
endif()

# ---- next: the next start shows the report ----
execute_process(COMMAND "${APP}" --hidden --no-ui-sounds --no-update-check --size 1280x800 --frames 40 --screenshot "${OUT}/next.ppm"
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 180)
file(WRITE "${OUT}/next.log" "rc ${rc}\n${out}\n---\n${err}")
file(GLOB ended "${OUT}/cfg/gridline/crash-reports/ended-*.txt")
list(LENGTH ended n)
if(NOT n EQUAL 1)
  fail("next: ${n} ended reports")
else()
  file(READ "${ended}" text)
  foreach(want "\nkind: ended\n" "\nstage: export-write\n" "\nstage file: [^\n/]+\\.wav\n" "\nstage audio: [0-9]+\\.[0-9] s\n"
               "\nmemory peak: [0-9]+ MB\n" "\nmemory total: [0-9]+ MB\n" "export start")
    if(NOT text MATCHES "${want}")
      fail("next: the ended report lacks /${want}/:\n${text}")
    endif()
  endforeach()
  string(FIND "${text}" "${OUT}" at)
  if(NOT at EQUAL -1)
    fail("next: a folder got into the report")
  endif()
endif()
if(NOT err MATCHES "crash report lead: Gridline was (writing the file of|rendering) an? [^\n]*export \\([^)\n]+\\.wav\\) when it stopped\\.")
  fail("next: the notice does not name the export:\n${err}")
endif()
message(STATUS "next: the notice says what the session was doing when it was killed")
if(failures GREATER 0)
  message(FATAL_ERROR "${failures} failures")
endif()
