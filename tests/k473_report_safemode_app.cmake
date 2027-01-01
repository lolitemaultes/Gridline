# Gridline K-473: the plugin report (S4) and safe mode (S5) in the real app, hidden, with its config and
# HOME in this test's folder, SDL's dummy audio driver and the in-tree CLAP test gain.
#   S4: the Performance window's Plugins tab lists every plugin with where it runs, CPU and latency; the
#       MCP tool plugin_report gives the same; a slow plugin shows its CPU.
#   S5: --safe-mode: the strip says so, third-party plugins are not loaded (their slots keep placeholders),
#       the project saves their settings byte for byte; Gridline's own plugins still run.
#   cmake -DAPP=<gridline-app> -DDEMO=<test_song.gridline.json> -DCLAP=<GridlineTest.clap> -DOUT=<dir> -P k473_report_safemode_app.cmake
cmake_minimum_required(VERSION 3.19)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/cfg" "${OUT}/sentinel")
configure_file("${DEMO}" "${OUT}/song.gridline.json" COPYONLY)
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_CRASH_TEST_SENTINEL} "${OUT}/sentinel")
set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/cfg")
set(ENV{HOME} "${OUT}/cfg")

function(run tag project script)
  file(WRITE "${OUT}/${tag}.txt" "${script}")
  execute_process(COMMAND "${APP}" "${project}" --hidden --no-ui-sounds --no-update-check --size 1280x800 --dev-input "${OUT}/${tag}.txt" ${ARGN}
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 180)
  file(WRITE "${OUT}/${tag}.log" "rc ${rc}\n${out}\n${err}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "FAIL (${tag}): exit ${rc}\n${out}\n${err}")
  endif()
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

set(GAIN "clap:org\\.gridline\\.test\\.gain")
set(PICK "10 plugwin scan clap ${CLAP}
14 plugwin pick 3 0 clap:org.gridline.test.gain
")

# ---- S4: the report, live ----
set(ENV{GRIDLINE_TEST_PLUGIN_FAULT} "slow:2500")
run(report "${OUT}/song.gridline.json" "${PICK}20 pluginsafety plugins
150 pluginsafety report
152 shot \"${OUT}/plugins_tab.ppm\"
154 mcp call plugin_report {}
156 hostedparam fx 3 0 0 0.37
160 save \"${OUT}/p1.gridline.json\"
170 quit discard
" --play)
unset(ENV{GRIDLINE_TEST_PLUGIN_FAULT})
must(report "${out}" "pluginreport frame 150: rows [1-9]" "the report lists the project's plugins")
must(report "${out}" "\n  ${GAIN} \\| [^|]+ slot 1 \\| CLAP \\| Inside Gridline \\| cpu [0-9]+\\.[0-9]+ peak [0-9]+\\.[0-9]+ \\| lat [0-9]+ \\| \n" "the test plugin: where, format, runs inside, CPU and latency")
string(REGEX MATCH "\n  ${GAIN} [^\n]*cpu ([0-9]+\\.[0-9]+)" m "${out}")  # (a slow machine: above one core)
if(NOT CMAKE_MATCH_1 GREATER 0.1)
  message(FATAL_ERROR "FAIL (report): a plugin taking 2.5 ms of each block shows its CPU (${CMAKE_MATCH_1})\n${out}")
endif()
message(STATUS "ok - a slow plugin's CPU shows (${CMAKE_MATCH_1})")
must(report "${out}" "\n  gl\\.[a-z0-9_.]+ \\| [^|]+ \\| Gridline \\| Inside Gridline \\| cpu " "Gridline's own plugins are listed too")
must(report "${out}" "MCP RESULT plugin_report [^\n]*org\\.gridline\\.test\\.gain[^\n]*cpuAverage" "the MCP tool gives the report with live CPU")
must(report "${out}" "save frame 160: saved" "saved the project with the plugin")

# ---- S5: safe mode ----
# (scanned so the plugin is known on this computer; the slot is not picked again: it is the saved one)
run(safe "${OUT}/p1.gridline.json" "2 pluginsafety safemode
4 shot \"${OUT}/safe_mode.ppm\"
10 plugwin scan clap ${CLAP}
40 hostedparam fx 3 0
42 pluginsafety report
44 save \"${OUT}/p2.gridline.json\"
50 quit discard
" --safe-mode --play)
must(safe "${out}" "pluginsafety frame 2: safemode 1" "--safe-mode starts safe mode")
must(safe "${out}" "hostedparam frame 40: instance 0" "a third-party plugin is not loaded in safe mode")
must(safe "${out}" "pluginreport frame 42: rows [1-9]" "the report still lists the plugins")
must(safe "${out}" "\n  gl\\.[a-z0-9_.]+ \\| [^|]+ \\| Gridline \\| Inside Gridline \\| " "Gridline's own plugins still run")
must(safe "${out}" "\n  ${GAIN} \\| [^|]+ \\| CLAP \\| Not loaded \\| [^\n]*\\| Off in safe mode\n" "the report says the plugin is off in safe mode")
file(READ "${OUT}/p1.gridline.json" p1)
file(READ "${OUT}/p2.gridline.json" p2)
string(JSON a GET "${p1}" mixer 3 slots 0 plugin)
must(safe "${a}" "org\\.gridline\\.test\\.gain" "the saved plugin is the test plugin")
string(JSON a0 GET "${p1}" mixer 3 slots 0 plugin params 0)
if(NOT a0 MATCHES "^0\\.37")
  message(FATAL_ERROR "FAIL (report): the plugin's parameter was not saved (${a0})")
endif()
# The raw text of the slot's plugin, byte for byte (the whole file when nothing else changed).
file(SHA256 "${OUT}/p1.gridline.json" h1)
file(SHA256 "${OUT}/p2.gridline.json" h2)
string(FIND "${p1}" "org.gridline.test.gain" at1)
string(FIND "${p2}" "org.gridline.test.gain" at2)
string(SUBSTRING "${p1}" ${at1} 600 raw1)
string(SUBSTRING "${p2}" ${at2} 600 raw2)
if(NOT raw1 STREQUAL raw2)
  message(FATAL_ERROR "FAIL (safe): the plugin's settings changed in safe mode\nbefore ${raw1}\nafter ${raw2}")
endif()
if(NOT h1 STREQUAL h2)
  message(FATAL_ERROR "FAIL (safe): opened and saved in safe mode, the project file changed (${h1} / ${h2})")
endif()
message(STATUS "ok - opened and saved in safe mode, the whole project file is byte for byte the same (${h1})")

# A normal start after it: the plugin loads again.
run(normal "${OUT}/p2.gridline.json" "2 pluginsafety safemode
${PICK}40 hostedparam fx 3 0
50 quit discard
")
must(normal "${out}" "pluginsafety frame 2: safemode 0" "a normal start is not in safe mode")
must(normal "${out}" "hostedparam frame 40: instance 1" "the plugin loads again")
