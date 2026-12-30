# Channel Rack group bus routing, Option 2 (layered sends): members keep their master
# send and also send to the group bus; switching back to Bus removes the master send.

if(NOT DEFINED APP)
  message(FATAL_ERROR "APP is required")
endif()
if(NOT DEFINED DEMO)
  message(FATAL_ERROR "DEMO is required")
endif()
if(NOT DEFINED OUT)
  message(FATAL_ERROR "OUT is required")
endif()

set(HOME "${OUT}/home")
set(LOG "${OUT}/run.log")
set(SAVED "${OUT}/saved.json")
set(SAVED2 "${OUT}/saved2.json")
set(INPUT "${OUT}/input.txt")
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${HOME}")

file(WRITE "${INPUT}"
"2 rack\n"
"3 move 536 177\n"
"3 down 0\n"
"3 up 0\n"
"5 atitem \"Add to group\"\n"
"5 down 0\n"
"5 up 0\n"
"8 text DRUMS\n"
"9 atitem \"Create*\"\n"
"9 down 0\n"
"9 up 0\n"
"12 rack\n"
"13 menu click groupfolder0\n"
"15 mod ctrl 1\n"
"15 key l\n"
"15 mod ctrl 0\n"
"18 groupmode 0 send\n"
"20 rack\n"
"21 quit discard\n"
)

execute_process(
  COMMAND "${APP}" "${DEMO}"
    --hidden --no-ui-sounds --fixed-dt 16 --frames 22 --rack 1440x900
    --dev-input "${INPUT}" --save-at-exit "${SAVED}"
  WORKING_DIRECTORY "${HOME}"
  OUTPUT_VARIABLE RUN_OUT
  ERROR_VARIABLE RUN_ERR
  RESULT_VARIABLE RUN_RES
  TIMEOUT 120
)
file(WRITE "${LOG}" "${RUN_OUT}\n${RUN_ERR}\n")
if(NOT RUN_RES EQUAL 0)
  message(FATAL_ERROR "group bus send run failed (${RUN_RES})\n${RUN_OUT}\n${RUN_ERR}")
endif()
file(READ "${SAVED}" SAVED_TEXT)

string(JSON G0_BUS GET "${SAVED_TEXT}" channelGroups 0 mixerBus)
string(JSON G0_MODE GET "${SAVED_TEXT}" channelGroups 0 routeMode)
if(NOT G0_MODE STREQUAL "send")
  message(FATAL_ERROR "expected routeMode send, got ${G0_MODE}\n${SAVED_TEXT}")
endif()

string(JSON CH0_MIX GET "${SAVED_TEXT}" channels 0 mixerTrack)
string(JSON MIX_LEN LENGTH "${SAVED_TEXT}" mixer)
set(KICK_HAS_BUS 0)
set(KICK_HAS_MASTER 0)
set(BUS_TO -1)
math(EXPR MIX_LAST "${MIX_LEN} - 1")
foreach(i RANGE ${MIX_LAST})
  string(JSON MID GET "${SAVED_TEXT}" mixer ${i} id)
  if(MID EQUAL G0_BUS)
    string(JSON SENDS_LEN LENGTH "${SAVED_TEXT}" mixer ${i} sends)
    if(SENDS_LEN GREATER 0)
      string(JSON BUS_TO GET "${SAVED_TEXT}" mixer ${i} sends 0 to)
    endif()
  endif()
  if(MID EQUAL CH0_MIX)
    string(JSON SENDS_LEN LENGTH "${SAVED_TEXT}" mixer ${i} sends)
    math(EXPR SLAST "${SENDS_LEN} - 1")
    foreach(j RANGE ${SLAST})
      string(JSON STO GET "${SAVED_TEXT}" mixer ${i} sends ${j} to)
      if(STO EQUAL G0_BUS)
        set(KICK_HAS_BUS 1)
      endif()
      if(STO EQUAL 2)
        set(KICK_HAS_MASTER 1)
      endif()
    endforeach()
  endif()
endforeach()
if(NOT BUS_TO EQUAL 2)
  message(FATAL_ERROR "group bus should send to master (2), got ${BUS_TO}\n${SAVED_TEXT}")
endif()
if(NOT KICK_HAS_BUS EQUAL 1 OR NOT KICK_HAS_MASTER EQUAL 1)
  message(FATAL_ERROR "layered mode should keep both master+bus sends (bus=${KICK_HAS_BUS} master=${KICK_HAS_MASTER})\n${SAVED_TEXT}")
endif()

# Switch back to Bus mode and verify master send is removed.
file(WRITE "${INPUT}"
"2 rack\n"
"3 move 536 177\n"
"3 down 0\n"
"3 up 0\n"
"5 atitem \"Add to group\"\n"
"5 down 0\n"
"5 up 0\n"
"8 text DRUMS\n"
"9 atitem \"Create*\"\n"
"9 down 0\n"
"9 up 0\n"
"12 rack\n"
"13 menu click groupfolder0\n"
"15 mod ctrl 1\n"
"15 key l\n"
"15 mod ctrl 0\n"
"18 groupmode 0 send\n"
"19 groupmode 0 bus\n"
"20 rack\n"
"21 quit discard\n"
)
execute_process(
  COMMAND "${APP}" "${DEMO}"
    --hidden --no-ui-sounds --fixed-dt 16 --frames 22 --rack 1440x900
    --dev-input "${INPUT}" --save-at-exit "${SAVED2}"
  WORKING_DIRECTORY "${HOME}"
  OUTPUT_VARIABLE RUN_OUT2
  ERROR_VARIABLE RUN_ERR2
  RESULT_VARIABLE RUN_RES2
  TIMEOUT 120
)
file(WRITE "${LOG}" "${RUN_OUT}\n${RUN_ERR}\n---\n${RUN_OUT2}\n${RUN_ERR2}\n")
if(NOT RUN_RES2 EQUAL 0)
  message(FATAL_ERROR "group bus send->bus run failed (${RUN_RES2})\n${RUN_OUT2}\n${RUN_ERR2}")
endif()
file(READ "${SAVED2}" SAVED2_TEXT)
# routeMode defaults to bus and is omitted when bus.
set(KICK_HAS_BUS2 0)
set(KICK_HAS_MASTER2 0)
foreach(i RANGE ${MIX_LAST})
  string(JSON MID GET "${SAVED2_TEXT}" mixer ${i} id)
  if(MID EQUAL CH0_MIX)
    string(JSON SENDS_LEN LENGTH "${SAVED2_TEXT}" mixer ${i} sends)
    math(EXPR SLAST "${SENDS_LEN} - 1")
    foreach(j RANGE ${SLAST})
      string(JSON STO GET "${SAVED2_TEXT}" mixer ${i} sends ${j} to)
      if(STO EQUAL G0_BUS)
        set(KICK_HAS_BUS2 1)
      endif()
      if(STO EQUAL 2)
        set(KICK_HAS_MASTER2 1)
      endif()
    endforeach()
  endif()
endforeach()
if(NOT KICK_HAS_BUS2 EQUAL 1 OR NOT KICK_HAS_MASTER2 EQUAL 0)
  message(FATAL_ERROR "bus mode should route through bus only (bus=${KICK_HAS_BUS2} master=${KICK_HAS_MASTER2})\n${SAVED2_TEXT}")
endif()

message(STATUS "ok - group bus layered send mode + switch back")
