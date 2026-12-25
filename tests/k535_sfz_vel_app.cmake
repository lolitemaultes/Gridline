# Gridline - K-535: Multisampler with an SFZ instrument loaded, in the real app (hidden, isolated config and
# HOME, SDL's dummy audio, fixed frame time): the SFZ sets its own velocity response, so the VEL wheel is
# greyed: a 30 px drag leaves Velocity where it was, and its hint says the SFZ sets velocity.
#   cmake -DAPP=<gridline-app> -DDEMO=<test song> -DOUT=<dir> -P k535_sfz_vel_app.cmake
cmake_minimum_required(VERSION 3.19)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")

# The song: channel 1 (id 20) a Multisampler playing a one-region SFZ (a built-in sine).
file(WRITE "${OUT}/one.sfz" "<region> sample=*sine\n")
file(READ "${DEMO}" song)
string(JSON song SET "${song}" channels 0 plugin "{\"type\": \"gl.multisampler\", \"params\": [], \"data\": \"#gl-zones 1\\nsfz 0 | ${OUT}/one.sfz\\n\"}")
file(WRITE "${OUT}/song.gridline.json" "${song}")

function(run tag script)
  file(REMOVE_RECURSE "${OUT}/cfg_${tag}")
  file(MAKE_DIRECTORY "${OUT}/cfg_${tag}")
  set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/cfg_${tag}")
  set(ENV{HOME} "${OUT}/cfg_${tag}")
  file(WRITE "${OUT}/${tag}.txt" "${script}")
  execute_process(COMMAND "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size 1440x900 ${ARGN}
                          --dev-input "${OUT}/${tag}.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE err TIMEOUT 300)
  file(WRITE "${OUT}/${tag}.log" "${o}\n${err}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${tag}: gridline-app failed (${rc}): ${err}")
  endif()
  set(${tag}_out "${o}" PARENT_SCOPE)
endfunction()

set(fails "")

# ---- 1. Multisampler, SFZ view: the VEL wheel
set(vel "channelSettings[#channel:20]/params/velocity")
set(s "30 atpath ${vel}\n32 hint\n34 down 0\n")
foreach(i RANGE 1 30)
  math(EXPR f "34 + ${i}")
  math(EXPR dy "0 - ${i}")
  string(APPEND s "${f} atpath ${vel} 0 ${dy}\n")
endforeach()
string(APPEND s "68 up 0\n72 knobs\n74 quit discard\n")
run(ms "${s}" --chan 0)
string(REGEX MATCH "hint frame 32: [^\n]*" h "${ms_out}")
if(NOT h MATCHES "set by the SFZ")
  list(APPEND fails "SFZ VEL wheel: the hint does not say the SFZ sets velocity (${h})")
endif()
string(REGEX MATCH "id \"p20\\.107\" name \"Velocity\" value [^ ]+ norm ([-0-9.]+)" m "${ms_out}")
if(NOT m)
  list(APPEND fails "SFZ VEL wheel: no Velocity knob in the report")
elseif(NOT CMAKE_MATCH_1 STREQUAL "0.700000")
  list(APPEND fails "SFZ VEL wheel: a 30 px drag moved Velocity to ${CMAKE_MATCH_1} (it is greyed: the SFZ sets velocity)")
endif()
message(STATUS "SFZ VEL wheel: ${h}; ${m}")

if(fails)
  string(REPLACE ";" "\n  " f "${fails}")
  message(FATAL_ERROR "FAIL:\n  ${f}")
endif()
message(STATUS "PASS: the SFZ view's VEL wheel is greyed, with its hint")
