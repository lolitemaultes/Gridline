# Gridline - K-472 V6: versions of a zipped project, in the real app (hidden, isolated config and HOME, dummy audio).
# A zip opens from its unpacked copy in the cache; a version points into that copy.
#   1. the version's store says where the project came from (origin zip, the zip's path);
#   2. the zip changed and its old copy gone: restoring the version finds its sample in the new copy (relinked);
#   3. the copies cleared while the project is open (Clear cache): restoring unpacks the zip again, the sample found;
#   4. the zip gone as well: the version opens as it was and the card lists its sample as missing;
#   5. a version is never written into the zip (the zip's bytes stay as they are).
#   cmake -DAPP=<gridline-app> -DDEMO=<song> -DOUT=<dir> -P k538_versions_zip_app.cmake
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
file(MAKE_DIRECTORY "${cfg}/gridline" "${cfg}/user-home")
file(WRITE "${cfg}/gridline/settings.json"
     "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true, \"ui.layout\": \"studio\", \"keys.profile\": \"studio\", \"ui.menuStyle\": \"studio\"}}\n")
set(ENV{GRIDLINE_CONFIG_HOME} "${cfg}")
set(ENV{HOME} "${cfg}/user-home")

# The zipped project: one channel plays Samples/tone.wav (by its relative name, as zips hold them).
function(makeZip zip extra)
  set(src "${OUT}/zipsrc")
  file(REMOVE_RECURSE "${src}")
  file(MAKE_DIRECTORY "${src}/Samples")
  file(WRITE "${src}/Samples/tone.wav" "RIFF-tone-sample-bytes")
  if(extra)
    file(WRITE "${src}/notes.txt" "${extra}")
  endif()
  file(READ "${DEMO}" t)
  string(REPLACE "\"type\": \"gl.clap\"" "\"type\": \"gl.sampler\", \"data\": \"Samples/tone.wav\"" t "${t}")
  file(WRITE "${src}/Tune.gridline" "${t}")
  file(REMOVE "${zip}")
  if(extra)
    execute_process(COMMAND ${CMAKE_COMMAND} -E tar cf "${zip}" --format=zip Tune.gridline Samples notes.txt WORKING_DIRECTORY "${src}")
  else()
    execute_process(COMMAND ${CMAKE_COMMAND} -E tar cf "${zip}" --format=zip Tune.gridline Samples WORKING_DIRECTORY "${src}")
  endif()
endfunction()

set(zip "${OUT}/music/Tune.zip")
file(MAKE_DIRECTORY "${OUT}/music")
makeZip("${zip}" "")
file(SHA256 "${zip}" zipSum0)

# Session 1: open the zip, change it, keep a version.
file(WRITE "${OUT}/a.txt" "5 tempo 133\n8 versions keep\n10 versions wait\n12 quit discard\n")
execute_process(COMMAND "${APP}" "${zip}" --hidden --no-ui-sounds --no-update-check --dev-input "${OUT}/a.txt"
                RESULT_VARIABLE rc1 OUTPUT_VARIABLE o1 ERROR_VARIABLE e1 TIMEOUT 300)
file(WRITE "${OUT}/a.log" "${o1}\n${e1}")
check("session 1 ran (${rc1})" rc1 EQUAL 0)
file(SHA256 "${zip}" zipSum1)
check("the zip is never written (its bytes as they were)" zipSum1 STREQUAL zipSum0)

file(GLOB stores LIST_DIRECTORIES true "${cfg}/gridline/versions/*")
set(zipStore "")
foreach(st ${stores})
  if(EXISTS "${st}/manifest.json")
    file(READ "${st}/manifest.json" mj)
    if(mj MATCHES "\"origin\": \"zip\"" AND mj MATCHES "Tune\\.zip")
      set(zipStore "${st}")
    endif()
  endif()
endforeach()
check("the version's store says it came from the zip (origin zip, its path)" zipStore MATCHES ".")
set(oldCopy "")
if(zipStore)
  file(GLOB vfiles "${zipStore}/v/*.gridline")
  foreach(vf ${vfiles})
    file(READ "${vf}" vt)
    string(REGEX MATCH "\"([^\"]*unpacked/[^\"/]+)/Samples/tone\\.wav\"" _c "${vt}")
    if(_c)
      set(oldCopy "${CMAKE_MATCH_1}")
    endif()
  endforeach()
endif()
check("the version points into the unpacked copy (${oldCopy})" oldCopy MATCHES ".")

# The zip changes (another copy name next time) and its old copy goes (as Clear cache or the size limit would).
makeZip("${zip}" "second edition")
if(oldCopy)
  file(REMOVE_RECURSE "${oldCopy}")
endif()

# Session 2: open the (changed) zip again, restore the version: its references follow the new copy, nothing missing.
file(WRITE "${OUT}/b.txt" "5 tempo 140\n8 versions restore manual\n10 waitfor never 3\n12 tempo\n14 quit discard\n")
execute_process(COMMAND "${APP}" "${zip}" --hidden --no-ui-sounds --no-update-check --dev-input "${OUT}/b.txt"
                RESULT_VARIABLE rc2 OUTPUT_VARIABLE o2 ERROR_VARIABLE e2 TIMEOUT 300)
file(WRITE "${OUT}/b.log" "${o2}\n${e2}")
check("session 2 ran (${rc2})" rc2 EQUAL 0)
string(REGEX MATCH "tempo frame [0-9]+: ([0-9.]+)" _t "${o2}")
check("the version was restored (tempo ${CMAKE_MATCH_1})" CMAKE_MATCH_1 STREQUAL "133.000")
string(REGEX MATCH "versions files: ([0-9]+) missing ([0-9]+) changed" _f "${e2}")
check("its sample is found in the new copy: nothing missing (${_f})" _f MATCHES "versions files: 0 missing")

# Sessions 3 and 4: the copies cleared while the project is open (a parallel process deletes them, as Clear cache would
# for copies no version protects), then the version restored.
set(cacheDir "${cfg}/user-home/.cache/gridline/unpacked")
function(session tag alsoZip outv)
  file(REMOVE "${OUT}/gone-${tag}")
  file(WRITE "${OUT}/${tag}.txt" "5 tempo 140\n6 waitfor \"file:${OUT}/gone-${tag}\" 60\n8 versions restore manual\n10 waitfor never 3\n12 toastlist\n14 quit discard\n")
  execute_process(
    COMMAND "${APP}" "${zip}" --hidden --no-ui-sounds --no-update-check --dev-input "${OUT}/${tag}.txt"
    COMMAND sh -c "sleep 4; if [ \"$3\" = 1 ]; then rm -f \"$0\"; fi; rm -rf \"$1\"/*; touch \"$2\"; cat" "${zip}" "${cacheDir}" "${OUT}/gone-${tag}" "${alsoZip}"
    RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE e TIMEOUT 300)
  file(WRITE "${OUT}/${tag}.log" "${o}\n${e}")
  set(${outv} "${o}\n${e}" PARENT_SCOPE)
endfunction()

# 3. The zip still there: unpacked again, the sample found.
session(cleared 0 o3)
string(FIND "${o3}" "versions zip: unpacked again" atZip)
check("cache cleared: the restore unpacked the zip again" atZip GREATER -1)
string(REGEX MATCH "versions files: ([0-9]+) missing" _f3 "${o3}")
check("cache cleared: the sample is found again (${_f3})" _f3 MATCHES "versions files: 0 missing")

# 4. The zip gone as well: the version opens as it was, the card lists its sample.
session(gone 1 o4)
string(REGEX MATCH "versions files: ([0-9]+) missing" _g "${o4}")
check("the zip gone too: its sample is listed missing (${_g})" CMAKE_MATCH_1 GREATER 0)
string(FIND "${o4}" "Locate missing samples..." atLoc)
check("the card offers the missing-samples window" atLoc GREATER -1)

message(STATUS "${passes} passed, ${failures} failed")
if(failures GREATER 0)
  message(FATAL_ERROR "k538_versions_zip_app: ${failures} failed")
endif()
