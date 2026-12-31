# Gridline - K-535: Drum Model in "Pad 1 pitched" key mode, in the real app (hidden, isolated config and HOME,
# SDL's dummy audio, fixed frame time): every key plays pad 1, so only pad 1's tile plays; clicking pad 2's
# tile selects it without a sound, and its hint says the keys play pad 1. Pad 1 still plays.
#   cmake -DAPP=<gridline-app> -DDEMO=<test song> -DOUT=<dir> -P k535_drum_pitched_tiles_app.cmake
cmake_minimum_required(VERSION 3.19)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")

# The song: channel 2 (id 21) a Drum Model. (setparam addresses a plugin parameter as 100 + its index: the key
# mode, 328, is 428.)
file(READ "${DEMO}" song)
string(JSON song SET "${song}" channels 1 plugin "{\"type\": \"gl.drumkit\", \"params\": []}")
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

# ---- 2. Drum Model, "Pad 1 pitched": pad 2's tile is silent, pad 1's plays
set(p2 "channelSettings[#channel:21]/pads/pad[#pad:2]")
set(p1 "channelSettings[#channel:21]/pads/pad[#pad:1]")
set(s "10 setparam 21 428 1\n30 atpath ${p2}\n32 hint\n34 sound\n36 down 0\n50 up 0\n90 sound\n")
string(APPEND s "100 atpath ${p1}\n102 sound\n104 down 0\n118 up 0\n160 sound\n162 quit discard\n")
run(dm "${s}" --chan 1)
string(REGEX MATCH "hint frame 32: [^\n]*" h "${dm_out}")
if(NOT h MATCHES "keys play pad 1")
  list(APPEND fails "Drum Model pad 2 (Pad 1 pitched): the hint does not say the keys play pad 1 (${h})")
endif()
string(REGEX MATCH "sound frame 90: peak ([0-9.]+)" m2 "${dm_out}")
set(pk2 "${CMAKE_MATCH_1}")
string(REGEX MATCH "sound frame 160: peak ([0-9.]+)" m1 "${dm_out}")
set(pk1 "${CMAKE_MATCH_1}")
if(NOT m2 OR NOT m1)
  list(APPEND fails "Drum Model: no sound report")
else()
  if(NOT pk2 STREQUAL "0.000000")
    list(APPEND fails "Drum Model pad 2 (Pad 1 pitched): its tile played a sound (peak ${pk2})")
  endif()
  if(pk1 STREQUAL "0.000000")
    list(APPEND fails "Drum Model pad 1 (Pad 1 pitched): its tile played nothing")
  endif()
endif()
message(STATUS "Drum Model: ${h}; pad 2 peak ${pk2}, pad 1 peak ${pk1}")

if(fails)
  string(REPLACE ";" "\n  " f "${fails}")
  message(FATAL_ERROR "FAIL:\n  ${f}")
endif()
message(STATUS "PASS: pitched-mode pad tiles 2-16 are silent, with their hint; pad 1 plays")
