# Gridline - K-524: Record and Play with nothing ready to record audio asks to set up a track, in the
# real app (hidden, isolated config and HOME, SDL's dummy audio driver: its input is silence, never a
# microphone; no input device chosen, as a new installation has it), in Studio and Tracker. The question is
# answered with real clicks on its buttons (and the Escape key):
#   setup    Record, then Play: the question shows with the transport stopped, back where Play started
#            it, nothing recording; "Set up and record" arms the next free mixer track with an input
#            (one undo step, named "Audio 1"), opens the
#            computer's default input, and the transport rolls recording; the take lands on that track.
#            Then Play, then Record with that track armed: no question.
#   without  Play, then Record: playback goes on while it asks, recording waits (nothing records);
#            "Record without audio" records from then on; asked no more for this project.
#   cancel   Cancel (a click) and Escape leave everything as it was: the record button off, the
#            transport where it was, no undo step; Play, then Record, then Cancel: playback goes on.
#   dontask  "Don't ask again" (a click) turns record.askArm off: no question; the switch on again
#            (as Settings changes it) brings the question back.
#   quiet    no question with the audio filter off, for an MCP start, with a track already armed; with
#            no audio input at all, one calm notice (once) and no question.
#   cmake -DAPP=<gridline-app> -DDEMO=<test_song.gridline.json> -DOUT=<dir> [-DSHOTS=<dir>] -P k524_record_setup_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")

set(failures 0)
set(passes 0)
macro(check cond msg)
  cmake_language(EVAL CODE "if(${cond})\n set(_ok 1)\nelse()\n set(_ok 0)\nendif()")
  if(_ok)
    math(EXPR passes "${passes} + 1")
  else()
    math(EXPR failures "${failures} + 1")
    message(STATUS "FAIL - ${lay}/${scen}: ${msg}")
  endif()
endmacro()

# The "recsetup state" line printed at a frame (empty when none).
function(state frame outv)
  string(REGEX MATCH "recsetup frame ${frame}: [^\n]*(\n  armed [^\n]*)*" m "${out}")
  set(${outv} "${m}" PARENT_SCOPE)
endfunction()

function(run lay scen script)
  set(dir "${OUT}/${lay}_${scen}")
  file(MAKE_DIRECTORY "${dir}/cfg/gridline" "${dir}/home")
  set(ENV{SDL_AUDIODRIVER} "dummy")
  set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
  set(ENV{GRIDLINE_CONFIG_HOME} "${dir}/cfg")
  set(ENV{HOME} "${dir}/home")
  file(WRITE "${dir}/cfg/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true, \"ui.layout\": \"${lay}\", \"record.window\": 2}}\n")
  configure_file("${DEMO}" "${dir}/song.gridline.json" COPYONLY)
  foreach(part IN LISTS ARGN)  # (the script comes in several pieces)
    string(APPEND script "${part}")
  endforeach()
  file(WRITE "${dir}/input.txt" "${script}")
  execute_process(COMMAND "${APP}" "${dir}/song.gridline.json" --hidden --no-ui-sounds --no-update-check --size 1440x900 --layout ${lay}
                          --dev-input "${dir}/input.txt" --fixed-dt 16 --frames 600
                  RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE e TIMEOUT 300)
  file(WRITE "${dir}/run.log" "${o}\n---- stderr ----\n${e}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "FAIL: ${lay}/${scen}: gridline-app failed (${rc})\n${o}\n${e}")
  endif()
  set(out "${o}" PARENT_SCOPE)
endfunction()

foreach(lay studio tracker)
  set(shot "")
  set(shotw "")
  if(DEFINED SHOTS)
    set(shot "21 shot \"${SHOTS}/k524_${lay}_question.ppm\"\n")
    set(shotw "41 shot \"${SHOTS}/k524_${lay}_waiting.ppm\"\n")
  endif()
  # Record, then Play.
  set(recplay "10 recopt arm 1\n12 recopt play\n")

  # The Tracker: the label watch while it asks (every bevel button, check row and value of the question).
  set(lw "")
  if(lay STREQUAL "tracker")
    set(lw "18 tracker labels on\n22 tracker labels\n23 tracker labels off\n")
  endif()

  # ---------------------------------------------------------------- setup
  set(scen setup)
  run(${lay} setup "5 toasts clear\n6 recsetup enable\n7 playmode song\n8 seekbeat 4 seek\n9 recsetup state\n9 recmore clips\n${recplay}"
      "${lw}20 recsetup state\n${shot}24 atitem \"Set up and record\"\n25 down 0\n26 up 0\n"
      "40 recsetup state\n44 recsetup state\n"
      "120 recopt stop\n121 waitfor never 1.5\n130 recsetup state\n131 recmore clips\n132 armstate\n"
      "140 recopt play\n142 recopt arm 1\n150 recsetup state\n160 recopt stop\n170 quit discard\n")
  state(9 s0)
  state(20 s1)
  state(44 s2)
  state(130 s3)
  state(150 s4)
  check("s0 MATCHES \"asking 0 .* asks 0 \"" "nothing asked before Record")
  check("s1 MATCHES \"asking 1 stopped 1 asks 1 \"" "Record then Play asks (Record then Play: the transport stopped for it): ${s1}")
  check("s1 MATCHES \" playing 0 record 1 \"" "while it asks the transport is stopped and the record button on: ${s1}")
  string(REGEX MATCH " pos ([0-9]+) " _p "${s0}")
  set(p0 "${CMAKE_MATCH_1}")
  check("s1 MATCHES \" pos ${p0} recording 0 session 0 \"" "back where Play started it (beat 4, ${p0}), nothing recording: ${s1}")
  check("NOT s1 MATCHES \"\n  armed \"" "nothing armed before the answer")
  # The look: the Tracker's classic dialog in the Tracker, the app's form in Studio.
  if(lay STREQUAL "tracker")
    check("s1 MATCHES \" look tracker \"" "the Tracker shows the question as its classic dialog: ${s1}")
    string(REGEX MATCH "tracker labels frame 22: drawn ([0-9]+) clipped ([0-9]+) tight [0-9]+[^\n]*" lr "${out}")
    set(ldrawn "${CMAKE_MATCH_1}")
    set(lclip "${CMAKE_MATCH_2}")
    check("ldrawn GREATER 0 AND lclip EQUAL 0" "no label cut short in the Tracker while it asks: ${lr}")
    foreach(l "Cancel" "Record without audio" "Set up and record" "Don.t ask again" "Insert" "In 1 - In 2")
      check("NOT lr MATCHES \"(clip|tight) [a-z]+ .${l}\"" "the question's label ${l} has room: ${lr}")
    endforeach()
  else()
    check("s1 MATCHES \" look form \"" "the other layouts keep the form question: ${s1}")
  endif()
  string(REGEX MATCH "choice \\[([^]]*)\\] input \\[([^]]*)\\]" _c "${s1}")
  set(ch "${CMAKE_MATCH_1}")
  set(inp "${CMAKE_MATCH_2}")
  check("NOT ch STREQUAL \"\" AND inp STREQUAL \"In 1 - In 2\"" "the question offers a track (${ch}) and the first input pair (${inp})")
  check("s2 MATCHES \"asking 0 .* last setup playing 1 record 1 \"" "Set up and record: the transport rolls with Record on: ${s2}")
  check("s2 MATCHES \"recording 1 session 1 \"" "Set up and record: the armed track records: ${s2}")
  check("s2 MATCHES \"undo .Set up a track for recording.\"" "the set-up is one undo step: ${s2}")
  check("s2 MATCHES \"\n  armed [0-9]+ .[^\n]+. armed 1 input 0 stereo 1 track [0-9]+\"" "a mixer track armed with In 1 - In 2: ${s2}")
  check("s2 MATCHES \"\n  armed [0-9]+ .Audio 1. armed 1\"" "the free insert is named Audio 1: ${s2}")
  string(REGEX MATCH "armstate frame 132: [^\n]*" as "${out}")
  check("NOT as MATCHES \"device [[][]]\"" "the computer's default input opened (GitHub #89): ${as}")
  string(REGEX MATCH "recmore frame 9: track -1 clips ([0-9]+)" c0 "${out}")
  set(n0 "${CMAKE_MATCH_1}")
  string(REGEX MATCH "recmore frame 131: track -1 clips ([0-9]+)" c1 "${out}")
  set(n1 "${CMAKE_MATCH_1}")
  check("n1 GREATER n0" "the take was recorded (audio clips ${n0} -> ${n1})")
  string(REGEX MATCH "\n  armed [0-9]+ [^\n]* track ([0-9]+)" t2 "${s2}")
  set(tk "${CMAKE_MATCH_1}")
  string(REGEX MATCH "recmore frame 131: [^\n]*" cl "${out}")
  check("cl MATCHES \"[[]t${tk} \"" "the take landed on the set-up track's playlist track (${tk}): ${cl}")
  check("s4 MATCHES \"asking 0 .* asks 1 \" AND s4 MATCHES \"recording 1\"" "Play then Record with the track armed: no question, recording: ${s4}")

  # ---------------------------------------------------------------- without
  set(scen without)
  run(${lay} without "5 toasts clear\n6 recsetup enable\n7 playmode song\n8 seekbeat 4 seek\n10 recopt play\n20 recopt arm 1\n30 recsetup state\n${shotw}"
      "50 recsetup state\n54 atitem \"Record without audio\"\n55 down 0\n56 up 0\n64 recsetup state\n"
      "80 recopt stop\n82 recopt arm 0\n90 recopt arm 1\n92 recopt play\n100 recsetup state\n110 recopt stop\n120 quit discard\n")
  state(30 s1)
  state(50 s1b)
  state(64 s2)
  state(100 s3)
  check("s1 MATCHES \"asking 1 stopped 0 asks 1 .* playing 1 record 0 \"" "Play then Record asks; playback goes on, recording waits: ${s1}")
  check("s1b MATCHES \"playing 1 record 0 pos [0-9]+ recording 0 session 0 \"" "nothing records while it asks: ${s1b}")
  string(REGEX MATCH "pos ([0-9]+)" _p1 "${s1}")
  set(p1 "${CMAKE_MATCH_1}")
  string(REGEX MATCH "pos ([0-9]+)" _p2 "${s1b}")
  set(p2 "${CMAKE_MATCH_1}")
  check("p2 GREATER p1" "the playhead moves on while it asks (${p1} -> ${p2})")
  check("s2 MATCHES \"asking 0 .* last without playing 1 record 1 .* recording 1 session 0 \"" "Record without audio: notes and automation record from then on, no audio: ${s2}")
  check("NOT s2 MATCHES \"\n  armed \"" "Record without audio arms nothing: ${s2}")
  check("s3 MATCHES \"asking 0 .* asks 1 .* playing 1 record 1 \"" "not asked again for this project: ${s3}")

  # ---------------------------------------------------------------- cancel
  set(scen cancel)
  run(${lay} cancel "5 toasts clear\n6 recsetup enable\n7 playmode song\n8 seekbeat 4 seek\n9 recsetup state\n${recplay}"
      "20 recsetup state\n24 atitem \"Cancel\"\n25 down 0\n26 up 0\n34 recsetup state\n"
      "40 recopt arm 1\n42 recopt play\n50 recsetup state\n52 key escape\n60 recsetup state\n"
      "70 recopt play\n80 recopt arm 1\n90 recsetup state\n94 atitem \"Cancel\"\n95 down 0\n96 up 0\n104 recsetup state\n110 recopt stop\n120 quit discard\n")
  state(9 s0)
  state(20 s1)
  state(34 s2)
  state(50 s3)
  state(60 s4)
  state(90 s5)
  state(104 s6)
  string(REGEX MATCH "undo \"([^\"]*)\"" _u "${s0}")
  set(u0 "${CMAKE_MATCH_1}")
  string(REGEX MATCH "undo \"([^\"]*)\"" _u "${s2}")
  set(u2 "${CMAKE_MATCH_1}")
  string(REGEX MATCH "undo \"([^\"]*)\"" _u "${s4}")
  set(u4 "${CMAKE_MATCH_1}")
  string(REGEX MATCH " pos ([0-9]+) " _p "${s0}")
  set(p0 "${CMAKE_MATCH_1}")
  check("s1 MATCHES \"asking 1 stopped 1 asks 1 \"" "asked: ${s1}")
  check("s2 MATCHES \"asking 0 .* last cancel playing 0 record 0 pos ${p0} recording 0 \"" "Cancel: the record button off, the transport stopped where it was: ${s2}")
  check("u2 STREQUAL u0 AND NOT s2 MATCHES \"\n  armed \"" "Cancel changes nothing (no undo step, nothing armed): ${s2}")
  check("s3 MATCHES \"asking 1 stopped 1 asks 2 \"" "asked again: ${s3}")
  check("s4 MATCHES \"asking 0 .* last cancel playing 0 record 0 pos ${p0} \" AND u4 STREQUAL u0" "Escape means Cancel: ${s4}")
  check("s5 MATCHES \"asking 1 stopped 0 asks 3 .* playing 1 record 0 \"" "Play, then Record asks with playback going on: ${s5}")
  check("s6 MATCHES \"asking 0 .* last cancel playing 1 record 0 \"" "Cancel while playing: playback goes on, the record button off: ${s6}")

  # ---------------------------------------------------------------- dontask
  set(scen dontask)
  run(${lay} dontask "5 toasts clear\n6 recsetup enable\n7 playmode song\n${recplay}"
      "20 recsetup state\n22 atitem \"Don't ask again\"\n23 down 0\n24 up 0\n28 atitem \"Set up and record\"\n29 down 0\n30 up 0\n40 recsetup state\n"
      "50 recopt stop\n51 waitfor never 1.2\n52 recsetup disarm\n60 recopt arm 1\n62 recopt play\n70 recsetup state\n"
      "72 recopt stop\n74 recopt arm 0\n76 setting record.askArm on\n80 recopt arm 1\n82 recopt play\n90 recsetup state\n92 key escape\n100 quit discard\n")
  state(20 s1)
  state(40 s2)
  state(70 s3)
  state(90 s4)
  check("s1 MATCHES \"asking 1 .* askArm 1 \"" "asked, the setting on: ${s1}")
  check("s2 MATCHES \"asking 0 .* last setup .* askArm 0 \"" "Don't ask again turned record.askArm off: ${s2}")
  check("s3 MATCHES \"asking 0 .* asks 1 .* playing 1 record 1 \" AND NOT s3 MATCHES \"\n  armed [^\n]* armed 1\"" "with it off, nothing armed: no question: ${s3}")
  check("s4 MATCHES \"asking 1 .* asks 2 .* askArm 1 \"" "the switch on again: the question is back: ${s4}")

  # ---------------------------------------------------------------- quiet
  set(scen quiet)
  run(${lay} quiet "5 toasts clear\n6 recsetup enable\n7 playmode song\n"
      "10 recopt audio 0\n12 recopt arm 1\n14 recopt play\n20 recsetup state\n22 recopt stop\n24 recopt arm 0\n26 recopt audio 1\n"
      "30 recopt arm 1\n32 mcp call transport {'action':'play'}\n40 recsetup state\n42 recopt stop\n44 recopt arm 0\n"
      "50 liverec arm 1\n52 recopt arm 1\n54 recopt play\n60 recsetup state\n62 recopt stop\n64 recopt arm 0\n66 recsetup disarm\n"
      "70 recsetup noinput on\n72 recopt arm 1\n74 recopt play\n80 recsetup state\n81 toastlist\n82 recopt stop\n84 recopt arm 0\n86 recopt arm 1\n88 recopt play\n96 recsetup state\n98 recopt stop\n100 quit discard\n")
  state(20 s1)
  state(40 s2)
  state(60 s3)
  state(80 s4)
  state(96 s5)
  check("s1 MATCHES \"asking 0 .* asks 0 .* playing 1 record 1 \"" "the audio filter off: no question: ${s1}")
  check("s2 MATCHES \"asking 0 .* asks 0 .* playing 1 record 1 \"" "an MCP start: no question: ${s2}")
  check("out MATCHES \"MCP RESULT transport [^\n]*playing\"" "the MCP transport call ran")
  check("s3 MATCHES \"asking 0 .* asks 0 .* playing 1 record 1 .* recording 1 session 1 \"" "a track armed already: no question, it records: ${s3}")
  check("s4 MATCHES \"asking 0 .* asks 0 notices 1 .* playing 1 record 1 \"" "no audio input: no question, one notice: ${s4}")
  string(REGEX MATCH "toastlist frame 81: [^\n]*(\n  toast [^\n]*)*" tl "${out}")
  if(NOT lay STREQUAL "tracker")  # (the Tracker shows notices on its status line, not as cards)
    check("tl MATCHES \"No audio input found\"" "the notice says what to do: ${tl}")
  endif()
  check("s5 MATCHES \"asking 0 .* notices 1 \"" "the notice shows once a session: ${s5}")
endforeach()

message(STATUS "k524_record_setup_app: ${passes} passed, ${failures} failed")
if(failures GREATER 0)
  message(FATAL_ERROR "FAIL: ${failures} K-524 check(s) failed")
endif()
file(REMOVE_RECURSE "${OUT}")
