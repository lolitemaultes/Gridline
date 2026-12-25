# Gridline K-473: a crash or freeze report names the plugin that caused it.
#  - inside a call into a plugin (crash and freeze): "plugin: <type> (<name>) during <what>", the innermost call;
#  - in Gridline's own code, or after the plugin call ended: no plugin named;
#  - the CLAP test gain loaded through Gridline's hosting, crashing while processing or taking its state:
#    named with what it was doing; crashing on a thread of its own (no call of Gridline's): named by its module.
#   cmake -DPROBE=<k473_probe> -DCLAP=<GridlineTest.clap> -DOUT=<dir> -P k473_attribution.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{HOME} "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")

function(probe dir)
  execute_process(COMMAND "${PROBE}" "${OUT}/${dir}" ${ARGN} RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 90)
  file(WRITE "${OUT}/${dir}.log" "rc ${rc}\n${out}\n${err}")
  set(rc "${rc}" PARENT_SCOPE)
endfunction()

function(the_report dir kind outVar)
  file(GLOB files "${OUT}/${dir}/crash-reports/${kind}-*.txt")
  list(LENGTH files n)
  if(NOT n EQUAL 1)
    file(READ "${OUT}/${dir}.log" log)
    message(FATAL_ERROR "${dir}: ${n} ${kind} reports\n${log}")
  endif()
  file(READ "${files}" text)
  set(${outVar} "${text}" PARENT_SCOPE)
endfunction()

function(must dir text what)
  if(NOT text MATCHES "${what}")
    message(FATAL_ERROR "${dir}: the report lacks /${what}/:\n${text}")
  endif()
  message(STATUS "ok - ${dir}: /${what}/")
endfunction()
function(mustnot dir text what)
  if(text MATCHES "${what}")
    message(FATAL_ERROR "${dir}: the report has /${what}/:\n${text}")
  endif()
  message(STATUS "ok - ${dir}: no /${what}/")
endfunction()

# ---- PluginScope ----
probe(scope scope-crash)
the_report(scope crash text)
must(scope "${text}" "\nplugin: clap:org\\.example\\.probe \\(Probe Synth \\(CLAP\\)\\) during process ara\n")
mustnot(scope "${text}" "vst3:5A1B2C3D")  # (the outer call: only the innermost is named)
mustnot(scope "${text}" "plugin module:")

probe(gridline gridline-crash)
the_report(gridline crash text)
mustnot(gridline "${text}" "\nplugin")

probe(left left-crash)
the_report(left crash text)
mustnot(left "${text}" "\nplugin")

probe(freeze scope-freeze)
the_report(freeze freeze text)
must(freeze "${text}" "\nplugin: vst3:ABCDEF0123456789 \\(Probe Editor\\) during editor-open\n")

# ---- through Gridline's hosting (the CLAP test gain) ----
if(NOT CLAP)
  return()
endif()
foreach(f process state)
  probe(hosted_${f} hosted "${CLAP}" ${f})
  if(rc EQUAL 0)
    message(FATAL_ERROR "hosted ${f}: the probe did not crash")
  endif()
  the_report(hosted_${f} crash text)
endforeach()
the_report(hosted_process crash text)
must(hosted_process "${text}" "\nplugin: clap:org\\.gridline\\.test\\.gain \\(Gridline Test Gain \\(CLAP\\)\\) during process\n")
must(hosted_process "${text}" "\nplugin module: clap:org\\.gridline\\.test\\.gain \\(GridlineTest[^)]*\\)\n")
must(hosted_process "${text}" "plugin load Gridline Test Gain")
the_report(hosted_state crash text)
must(hosted_state "${text}" "\nplugin: clap:org\\.gridline\\.test\\.gain \\(Gridline Test Gain \\(CLAP\\)\\) during set-state\n")
# Its own thread: no call of Gridline's is under way, the module says whose code it was.
probe(hosted_thread hosted "${CLAP}" thread)
if(rc EQUAL 0)
  message(FATAL_ERROR "hosted thread: the probe did not crash")
endif()
the_report(hosted_thread crash text)
mustnot(hosted_thread "${text}" "\nplugin: ")
must(hosted_thread "${text}" "\nplugin module: clap:org\\.gridline\\.test\\.gain \\(GridlineTest[^)]*\\)\n")
