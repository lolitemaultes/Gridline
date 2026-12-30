# Channel Rack group bus routing (opt-in): creating a group does not create a bus,
# Ctrl+L auto-routes the focused group through a new mixer bus (member tracks keep
# their own inserts; their master send becomes a send to the bus, bus sends to master),
# and the mixer can expand the bus to show nested member tracks.

if(NOT DEFINED APP)
  message(FATAL_ERROR "APP is required")
endif()
if(NOT DEFINED DEMO)
  message(FATAL_ERROR "DEMO is required")
endif()
if(NOT DEFINED OUT)
  message(FATAL_ERROR "OUT is required")
endif()

set(CFG "${OUT}/cfg")
set(HOME "${OUT}/home")
set(LOG "${OUT}/run.log")
set(SAVED "${OUT}/saved.json")
set(INPUT "${OUT}/input.txt")
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${CFG}")
file(MAKE_DIRECTORY "${HOME}")

# Same selection/group flow as rack_groups_app (selects Kick row by click, then creates
# DRUMS group). Then focus the group, Ctrl+L to auto-route, dump rack/mixer, expand bus.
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
"18 rack\n"
"19 mixer\n"
"20 menu click busfold 28\n"
"21 mixer\n"
"22 quit discard\n"
)

execute_process(
  COMMAND "${APP}" "${DEMO}"
    --hidden --no-ui-sounds --fixed-dt 16 --frames 23 --rack 1440x900
    --dev-input "${INPUT}" --save-at-exit "${SAVED}"
  WORKING_DIRECTORY "${HOME}"
  OUTPUT_VARIABLE RUN_OUT
  ERROR_VARIABLE RUN_ERR
  RESULT_VARIABLE RUN_RES
  TIMEOUT 120
)

file(WRITE "${LOG}" "${RUN_OUT}\n${RUN_ERR}\n")
if(NOT RUN_RES EQUAL 0)
  message(FATAL_ERROR "group bus run failed (${RUN_RES})\n${RUN_OUT}\n${RUN_ERR}")
endif()
if(NOT EXISTS "${SAVED}")
  message(FATAL_ERROR "missing saved project ${SAVED}\n${RUN_OUT}\n${RUN_ERR}")
endif()

file(READ "${LOG}" LOG_TEXT)
file(READ "${SAVED}" SAVED_TEXT)

# Group exists and is routed to a bus.
string(REGEX MATCHALL "groupbus 0 ([^\n]+)" _all "${LOG_TEXT}")
set(BUS_INDEX "-1")
foreach(_line ${_all})
  if(_line MATCHES "groupbus 0 ([0-9-]+)")
    if(NOT CMAKE_MATCH_1 STREQUAL "-1")
      set(BUS_INDEX "${CMAKE_MATCH_1}")
    endif()
  endif()
endforeach()
if(BUS_INDEX STREQUAL "-1")
  message(FATAL_ERROR "group 0 was not routed to a mixer bus\n${LOG_TEXT}")
endif()
string(JSON GROUPS_LEN LENGTH "${SAVED_TEXT}" channelGroups)
if(NOT GROUPS_LEN EQUAL 1)
  message(FATAL_ERROR "expected 1 channel group, got ${GROUPS_LEN}\n${SAVED_TEXT}")
endif()
string(JSON G0_BUS GET "${SAVED_TEXT}" channelGroups 0 mixerBus)
string(JSON G0_NAME GET "${SAVED_TEXT}" channelGroups 0 name)
if(NOT G0_NAME STREQUAL "DRUMS")
  message(FATAL_ERROR "group name mismatch: ${G0_NAME}\n${SAVED_TEXT}")
endif()

# Kick (channel 0) is in the group and keeps its own mixer track but routes through bus.
string(JSON CH0_GROUP GET "${SAVED_TEXT}" channels 0 group)
string(JSON CH0_MIX GET "${SAVED_TEXT}" channels 0 mixerTrack)
if(NOT CH0_GROUP EQUAL 0)
  message(FATAL_ERROR "Kick not in group 0: ${CH0_GROUP}\n${SAVED_TEXT}")
endif()

string(JSON MIX_LEN LENGTH "${SAVED_TEXT}" mixer)
set(BUS_POS -1)
set(BUS_TO -1)
set(KICK_HAS_BUS 0)
set(KICK_HAS_MASTER 0)
math(EXPR MIX_LAST "${MIX_LEN} - 1")
foreach(i RANGE ${MIX_LAST})
  string(JSON MID GET "${SAVED_TEXT}" mixer ${i} id)
  if(MID EQUAL G0_BUS)
    set(BUS_POS ${i})
    string(JSON SENDS_LEN LENGTH "${SAVED_TEXT}" mixer ${i} sends)
    if(SENDS_LEN GREATER 0)
      string(JSON BUS_TO GET "${SAVED_TEXT}" mixer ${i} sends 0 to)
    endif()
  endif()
  if(MID EQUAL CH0_MIX)
    string(JSON SENDS_LEN LENGTH "${SAVED_TEXT}" mixer ${i} sends)
    if(SENDS_LEN GREATER 0)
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
  endif()
endforeach()
if(BUS_POS EQUAL -1)
  message(FATAL_ERROR "bus mixer track ${G0_BUS} not found in project\n${SAVED_TEXT}")
endif()
if(NOT BUS_TO EQUAL 2)
  message(FATAL_ERROR "group bus should send to master (2), got ${BUS_TO}\n${SAVED_TEXT}")
endif()
if(NOT KICK_HAS_BUS EQUAL 1)
  message(FATAL_ERROR "kick not routed to bus (kickHasBus=${KICK_HAS_BUS})\n${SAVED_TEXT}")
endif()
if(KICK_HAS_MASTER EQUAL 1)
  message(FATAL_ERROR "kick still sends directly to master after bus routing\n${SAVED_TEXT}")
endif()

# Mixer expansion shows nested member.
string(FIND "${LOG_TEXT}" "expandedbuses ${BUS_INDEX}" EXPANDED_POS)
if(EXPANDED_POS EQUAL -1)
  message(FATAL_ERROR "mixer did not report expanded bus ${BUS_INDEX}\n${LOG_TEXT}")
endif()
string(REGEX MATCH "nested ([0-9 ]*)" _ "${LOG_TEXT}")
if(NOT CMAKE_MATCH_1 MATCHES "(^| )1( |$)")
  message(FATAL_ERROR "expanded bus did not nest member track 1: '${CMAKE_MATCH_1}'\n${LOG_TEXT}")
endif()

message(STATUS "ok - group bus routing (bus index ${BUS_INDEX}, bus id ${G0_BUS})")
