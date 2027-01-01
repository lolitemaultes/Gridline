# Gridline K-473 S6: repeat crashes in its own process, and a plugin updated since it was moved there.
# The real app, hidden, with its config and HOME in this test's folder, SDL's dummy audio driver and the
# in-tree CLAP test gain (tests/clap/TestPlugin.cpp), which GRIDLINE_TEST_PLUGIN_FAULT=process makes crash
# whenever it processes audio.
#   1. In its own process it crashes; Gridline goes on. Each crash is recorded as one in its own process
#      (not as one that closed Gridline) and counted for the session. After two crashes nothing more is
#      offered; after the third the crashed panel also offers "Turn it off for now". Nothing is turned off
#      by itself; pressed, it is turned off (saved) and not loaded any more.
#   2. Moved to its own process at version 0.9.0, now installed at 1.0.0: the start asks once whether to
#      try it inside Gridline again. "Try it inside Gridline": a clean slate (neither moved nor kept inside).
#   3. "Keep it in its own process": nothing changes, and the next start does not ask again.
#   cmake -DAPP=<gridline-app> -DDEMO=<test_song.gridline.json> -DCLAP=<GridlineTest.clap> -DOUT=<dir> -P k473_repeat_app.cmake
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
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 240)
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
function(prefs cfg json)
  file(MAKE_DIRECTORY "${OUT}/${cfg}/gridline")
  file(WRITE "${OUT}/${cfg}/gridline/plugin-manager.json" "${json}")
endfunction()

set(T "clap:org.gridline.test.gain")
set(TYPE "clap:org\\.gridline\\.test\\.gain")
set(PICK "10 plugwin scan clap ${CLAP}
14 plugwin pick 3 0 ${T}
")

# Linux and macOS show a plugin's own window from its own process; the S6 panel is the same everywhere,
# but the sandbox crash path is exercised where the sandbox runs plugins by default.
if(WIN32 OR NOT (APPLE OR CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux"))
  message(STATUS "SKIP: the sandbox crash path is checked on Linux and macOS")
  return()
endif()

# 1. Repeat crashes in its own process.
prefs(cfg "{\"version\":1,\"sandbox\":[\"${T}\"]}")
set(ENV{GRIDLINE_TEST_PLUGIN_FAULT} "process")
run(repeat cfg "${PICK}60 pluginsafety health ${T}
62 plugwin fx 3 0
70 shot \"${OUT}/crashed_once.ppm\"
80 pluginsafety reload 3 0
140 pluginsafety health ${T}
150 pluginsafety reload 3 0
210 pluginsafety health ${T}
211 toasts list
212 plugwin fx 3 0
220 shot \"${OUT}/crashed_three.ppm\"
226 hostedparam fx 3 0
230 pluginsafety turnoff ${T}
240 pluginsafety health ${T}
244 pluginsafety prefs
260 hostedparam fx 3 0
270 quit discard
" --play)
unset(ENV{GRIDLINE_TEST_PLUGIN_FAULT})
must(repeat "${rc}" "^0$" "Gridline goes on: the crashes stay in the plugin's own process")
must(repeat "${out}" "pluginsafety frame 60: session 1 offer-off 0 events own-process 1 closed-gridline 0 disabled 0" "first crash: recorded in its own process, not as one that closed Gridline; nothing offered")
must(repeat "${out}" "pluginsafety frame 140: session 2 offer-off 0 events own-process 2 closed-gridline 0 disabled 0" "second crash after a reload: still nothing offered")
must(repeat "${out}" "pluginsafety frame 210: session 3 offer-off 1 events own-process 3 closed-gridline 0 disabled 0" "third crash: turning it off is offered, nothing is turned off by itself")
must(repeat "${out}" "toast error: Gridline Test Gain \\(CLAP\\) stopped again \\(3 times this session\\)\\. It is silenced: reload it, or turn it off for now, from its plugin window\\." "the third crash's message says it can be turned off")
must(repeat "${out}" "hostedparam frame 226: instance 1 sandboxed 1 crashed 1" "it is crashed and silenced, in its own process")
must(repeat "${out}" "pluginsafety frame 240: session 3 offer-off 1 events own-process 3 closed-gridline 0 disabled 1" "Turn it off for now: turned off")
must(repeat "${out}" "pluginsafety frame 244: auto \\| keep \\| off ${TYPE}\n" "turned off is saved")
must(repeat "${out}" "hostedparam frame 260: instance 0" "turned off: not loaded, its slot keeps a placeholder")
file(READ "${OUT}/cfg/gridline/plugin-health.json" healthJson)
must(repeat "${healthJson}" "\"kind\": *\"sandbox-crash\"" "the health record keeps the crashes in its own process")

# 2. Updated since it was moved: asked once; Try it inside Gridline.
set(HEALTH "{\"version\":1,\"plugins\":{\"${T}\":{\"name\":\"Gridline Test Gain (CLAP)\",\"events\":[],\"moved\":{\"since\":1765000000,\"version\":\"0.9.0\",\"what\":\"process\"}}},\"processed\":[]}")
foreach(c cfg_try cfg_keep)
  prefs(${c} "{\"version\":1,\"sandbox\":[],\"autoSandbox\":[\"${T}\"]}")
  file(WRITE "${OUT}/${c}/gridline/plugin-health.json" "${HEALTH}")
endforeach()
run(try cfg_try "2 pluginsafety state
${PICK}20 pluginsafety state
22 shot \"${OUT}/updated_notice.ppm\"
26 pluginsafety press 0
28 pluginsafety state
40 hostedparam fx 3 0
44 pluginsafety prefs
50 quit discard
")
must(try "${out}" "pluginsafety frame 2: notices 0" "nothing to ask before the plugin is known")
must(try "${out}" "pluginsafety frame 20: notices 1\n  notice updated[^\n]*Gridline Test Gain \\(CLAP\\) was updated\\. Try it inside Gridline again\\?" "the start asks whether to try the updated plugin inside Gridline")
must(try "${out}" "pluginsafety frame 28: notices 0" "the answer closes the notice")
must(try "${out}" "hostedparam frame 40: instance 1 sandboxed 0 crashed 0" "Try it inside Gridline: it runs inside")
must(try "${out}" "pluginsafety frame 44: auto \\| keep \\| off\n" "a clean slate: neither moved nor kept inside")

# 3. Keep it in its own process: nothing changes; asked once only.
run(keep cfg_keep "${PICK}20 pluginsafety state
26 pluginsafety press 1
40 hostedparam fx 3 0
44 pluginsafety prefs
50 quit discard
")
must(keep "${out}" "notice updated" "asked")
must(keep "${out}" "hostedparam frame 40: instance 1 sandboxed 1 crashed 0" "Keep it in its own process: it stays there")
must(keep "${out}" "pluginsafety frame 44: auto ${TYPE} \\| keep \\| off\n" "nothing changes")
run(keep2 cfg_keep "${PICK}20 pluginsafety state
24 quit discard
")
must(keep2 "${out}" "pluginsafety frame 20: notices 0" "the same version is not asked about again")
