# Gridline K-473: a plugin that closed Gridline runs in its own process from the next start (T-A1, T-B3).
# The real app, hidden, with its config and HOME in this test's folder, SDL's dummy audio driver and the
# in-tree CLAP test gain (tests/clap/TestPlugin.cpp) made to crash with GRIDLINE_TEST_PLUGIN_FAULT.
#   1. it crashes while processing audio on mixer track 3: the report names it ("during process"), once on
#      the audio thread and once on an audio helper thread (each made to happen on purpose);
#   2. the next start says it now runs in its own process (OK): the setting is saved, the plugin loads in
#      its own process and works there;
#   3. "Keep it inside Gridline" instead: back inside, kept inside;
#   4. a freeze report naming it: Gridline asks; "Don't load it for now": it is not loaded (placeholder).
#   cmake -DAPP=<gridline-app> -DDEMO=<test_song.gridline.json> -DCLAP=<GridlineTest.clap> -DOUT=<dir> -P k473_autosandbox_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
configure_file("${DEMO}" "${OUT}/song.gridline.json" COPYONLY)
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_CRASH_TEST_SENTINEL} "${OUT}/sentinel")
file(MAKE_DIRECTORY "${OUT}/sentinel")

function(run tag cfg script)
  file(MAKE_DIRECTORY "${OUT}/${cfg}")
  set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/${cfg}")
  set(ENV{HOME} "${OUT}/${cfg}")
  file(WRITE "${OUT}/${tag}.txt" "${script}")
  execute_process(COMMAND "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --no-update-check --size 1280x800
                          --dev-input "${OUT}/${tag}.txt" ${ARGN}
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 180)
  file(WRITE "${OUT}/${tag}.log" "rc ${rc}\n${out}\n${err}")
  set(rc "${rc}" PARENT_SCOPE)
  set(out "${out}\n${err}" PARENT_SCOPE)
endfunction()
function(must tag text regex what)
  if(NOT text MATCHES "${regex}")
    message(FATAL_ERROR "FAIL (${tag}): ${what}\n${text}")
  endif()
  message(STATUS "ok - ${what}")
endfunction()
function(mustnot tag text regex what)
  if(text MATCHES "${regex}")
    message(FATAL_ERROR "FAIL (${tag}): ${what}\n${text}")
  endif()
  message(STATUS "ok - ${what}")
endfunction()
# The user dealt with the crash pop-up (its own process): the report is seen, the next start does not show it.
function(seen cfg)
  file(GLOB rs "${OUT}/${cfg}/gridline/crash-reports/*.txt")
  foreach(r IN LISTS rs)
    file(WRITE "${r}.seen" "seen\n")
  endforeach()
endfunction()

set(TYPE "clap:org\\.gridline\\.test\\.gain")
set(PICK "10 plugwin scan clap ${CLAP}
14 plugwin pick 3 0 clap:org.gridline.test.gain
")

# 1. The crash, on the audio thread itself (a busy computer can hand the effect to a helper thread: left
# alone there, it crashes in a later block).
set(ENV{GRIDLINE_TEST_PLUGIN_FAULT} "process-audio")
run(crash cfg "${PICK}400 quit discard
" --play)
unset(ENV{GRIDLINE_TEST_PLUGIN_FAULT})
if(rc EQUAL 0)
  message(FATAL_ERROR "FAIL (crash): the run did not crash\n${out}")
endif()
file(GLOB reports "${OUT}/cfg/gridline/crash-reports/crash-*.txt")
list(LENGTH reports n)
if(NOT n EQUAL 1)
  message(FATAL_ERROR "FAIL (crash): ${n} crash reports\n${out}")
endif()
file(READ "${reports}" report)
# (K-482 report lines about the interface, "ui ...:", can come between the thread and the plugin.)
must(crash "${report}" "\nthread: audio[^\n]*\n(ui [^\n]*\n)*plugin: ${TYPE} \\(Gridline Test Gain \\(CLAP\\)\\) during process\n" "the report names the plugin, on the audio thread, while processing")
must(crash "${report}" "\nplugin module: ${TYPE} \\(GridlineTest[^)]*\\)\n" "the report's stack starts in the plugin's module")
# The same on an audio helper thread: two of them on two tracks, each slow enough that the engine shares
# them out. (Elsewhere a report gives a thread's role only, not its name: core/CrashPosix describeThread.)
if(APPLE OR CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
  set(ENV{GRIDLINE_TEST_PLUGIN_FAULT} "process-pool")
  run(pool cfg_pool "${PICK}18 plugwin pick 4 0 clap:org.gridline.test.gain
400 quit discard
" --play)
  unset(ENV{GRIDLINE_TEST_PLUGIN_FAULT})
  if(rc EQUAL 0)
    message(FATAL_ERROR "FAIL (pool): the run did not crash on a helper thread\n${out}")
  endif()
  file(GLOB poolReports "${OUT}/cfg_pool/gridline/crash-reports/crash-*.txt")
  list(LENGTH poolReports n)
  if(NOT n EQUAL 1)
    message(FATAL_ERROR "FAIL (pool): ${n} crash reports\n${out}")
  endif()
  file(READ "${poolReports}" poolReport)
  must(pool "${poolReport}" "\nthread: worker \\(gl-audio-pool\\)\n(ui [^\n]*\n)*plugin: ${TYPE} \\(Gridline Test Gain \\(CLAP\\)\\) during process\n" "the report names the plugin on an audio helper thread too")
  must(pool "${poolReport}" "\nplugin module: ${TYPE} \\(GridlineTest[^)]*\\)\n" "and its module")
endif()
foreach(c cfg_keep cfg_off)
  file(MAKE_DIRECTORY "${OUT}/${c}/gridline/crash-reports")
endforeach()
file(COPY ${reports} DESTINATION "${OUT}/cfg_keep/gridline/crash-reports")
seen(cfg)
seen(cfg_keep)

# Windows and the BSDs cannot show a plugin's own window from its own process yet: asked, never moved.
if(WIN32 OR NOT (APPLE OR CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux"))
  run(asked cfg "2 pluginsafety state
6 pluginsafety press 1
44 pluginsafety prefs
50 quit discard
")
  must(asked "${out}" "notice ask crash why 5 types 1 first ${TYPE}" "this system asks first (no own window from another process)")
  must(asked "${out}" "pluginsafety frame 44: auto \\| keep \\| off\n" "Leave it as it is: nothing changes")
  return()
endif()

# 2. The next start: moved, said so, OK.
run(moved cfg "2 pluginsafety state
3 shot \"${OUT}/moved_notice.ppm\"
6 pluginsafety press 0
8 pluginsafety state
${PICK}40 hostedparam fx 3 0
44 pluginsafety prefs
50 quit discard
")
must(moved "${out}" "pluginsafety frame 2: notices 1\n  notice moved crash why 0 types 1 first ${TYPE}" "the start tells that the plugin was moved")
must(moved "${out}" "pluginsafety frame 8: notices 0" "OK closes the notice")
must(moved "${out}" "hostedparam frame 40: instance 1 sandboxed 1 crashed 0" "the plugin loads in its own process and runs there")
must(moved "${out}" "pluginsafety frame 44: auto clap:org.gridline.test.gain \\| keep \\| off\n" "the move is saved")
file(READ "${OUT}/cfg/gridline/plugin-health.json" healthJson)
must(moved "${healthJson}" "\"what\": *\"process\"" "the health record keeps what it was doing")
# Started once more: nothing more to tell, still in its own process.
run(again cfg "2 pluginsafety state
${PICK}40 hostedparam fx 3 0
50 quit discard
")
must(again "${out}" "pluginsafety frame 2: notices 0" "a report is told about once")
must(again "${out}" "hostedparam frame 40: instance 1 sandboxed 1 crashed 0" "it stays in its own process")

# 3. Keep it inside Gridline instead.
run(keep cfg_keep "2 pluginsafety state
6 pluginsafety press 1
${PICK}40 hostedparam fx 3 0
44 pluginsafety prefs
50 quit discard
")
must(keep "${out}" "notice moved crash" "the notice is given")
must(keep "${out}" "hostedparam frame 40: instance 1 sandboxed 0 crashed 0" "kept inside Gridline")
must(keep "${out}" "pluginsafety frame 44: auto \\| keep clap:org.gridline.test.gain \\| off\n" "kept inside is saved (a later crash asks)")

# 4. A freeze report naming it: asked; Don't load it for now.
file(MAKE_DIRECTORY "${OUT}/cfg_off/gridline/crash-reports")
file(WRITE "${OUT}/cfg_off/gridline/crash-reports/freeze-20261207-120000-99999999.txt"
     "GRIDLINE CRASH CODE 1\nid: GL-00000001\nkind: freeze\ncause: the interface stopped answering\nthread: ui\n"
     "inside: a plugin opening its window: Gridline Test Gain (CLAP) (31 s)\n"
     "plugin: clap:org.gridline.test.gain (Gridline Test Gain (CLAP)) during editor-open\n"
     "time: 2026-12-07T12:00:00Z\nversion: 0.8.0\nstack:\n  0 gridline-app+0x10\nmodules:\nrecent actions:\nEND GRIDLINE CRASH CODE\n")
seen(cfg_off)
run(off cfg_off "2 pluginsafety state
3 shot \"${OUT}/ask_notice.ppm\"
6 pluginsafety press 2
${PICK}40 hostedparam fx 3 0
44 pluginsafety prefs
50 quit discard
")
must(off "${out}" "notice ask freeze why 1 types 1 first ${TYPE}" "a freeze asks first")
must(off "${out}" "hostedparam frame 40: instance 0" "turned off: not loaded, its slot keeps a placeholder")
must(off "${out}" "pluginsafety frame 44: auto \\| keep \\| off clap:org.gridline.test.gain\n" "turned off is saved")
mustnot(off "${out}" "notice moved" "nothing was moved")
