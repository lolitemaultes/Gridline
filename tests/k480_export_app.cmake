# Gridline K-480 S7: the Export audio dialog with surround (the real app; hidden, isolated config and
# HOME, dummy audio driver).
#   1. a 5.1 song: the dialog's Surround row offers its speakers (6 channels), Headphones and the
#      stereo fold-down; the dump says the planes and Listen on each choice renders with;
#   2. exported with its speakers: a 6-channel WAVE_FORMAT_EXTENSIBLE file (mask 0x60F);
#      exported as the fold-down: a plain stereo WAV;
#   3. the same song with surround off: no Surround row, the stereo render as before.
#   cmake -DAPP=<gridline-app> -DDEMO=<test_song.gridline.json> -DOUT=<dir> -P k480_export_app.cmake
cmake_minimum_required(VERSION 3.19)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_AUDIODRIVER} "dummy")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")

file(READ "${DEMO}" demo)  # copies: the demo song is never opened (or saved over) in place
file(WRITE "${OUT}/stereo.gridline.json" "${demo}")
string(JSON surr SET "${demo}" surround "{\"layout\": \"5.1\"}")
string(JSON nmix LENGTH "${surr}" mixer)
math(EXPR last "${nmix} - 1")
foreach(i RANGE 1 ${last})
  math(EXPR az "-150 + ((${i} - 1) % 11) * 30")
  string(JSON surr SET "${surr}" mixer ${i} az "${az}")
endforeach()
file(WRITE "${OUT}/surround.gridline.json" "${surr}")

function(expect_line out what regex)
  if(NOT out MATCHES "${regex}")
    message(FATAL_ERROR "FAIL: ${what} (see the log)")
  endif()
endfunction()

function(run tag song script)
  set(cfg "${OUT}/cfg_${tag}")
  file(MAKE_DIRECTORY "${cfg}/gridline" "${cfg}/home")
  file(WRITE "${cfg}/gridline/settings.json"
       "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layoutDev\": true, \"ui.layout\": \"studio\", \"keys.profile\": \"studio\", \"ui.menuStyle\": \"studio\"}}\n")
  file(WRITE "${cfg}/input.txt" "${script}")
  set(ENV{GRIDLINE_CONFIG_HOME} "${cfg}")
  set(ENV{HOME} "${cfg}/home")
  execute_process(COMMAND "${APP}" "${OUT}/${song}.gridline.json" --hidden --no-ui-sounds --size 1440x900 --frames 900 --dev-input "${cfg}/input.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 600)
  file(WRITE "${OUT}/${tag}.log" "${out}\n---- stderr ----\n${err}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "FAIL: ${tag}: gridline-app failed (${rc}): ${err}")
  endif()
  set(out "${out}" PARENT_SCOPE)
endfunction()

# The bytes of a WAV file's fmt chunk as hex (byte n at character 2n).
function(wav_head dir var)
  file(GLOB wavs "${dir}/*.wav")
  list(LENGTH wavs n)
  if(NOT n EQUAL 1)
    message(FATAL_ERROR "FAIL: one WAV file in ${dir} (found ${n})")
  endif()
  file(READ "${wavs}" hex LIMIT 64 HEX)
  set(${var} "${hex}" PARENT_SCOPE)
endfunction()

# 1-2. the 5.1 song
set(s "5 toasts clear\n8 exportdlg open\n14 exportdlg dump\n")
string(APPEND s "16 exportdlg surround headphones\n20 exportdlg dump\n22 exportdlg surround fold\n26 exportdlg dump\n28 exportdlg surround speakers\n32 exportdlg dump\n")
string(APPEND s "34 exportstart 1 \"${OUT}/bed\"\n300 waitfor render-finished 240\n302 exportdlg surround fold\n304 exportstart 1 \"${OUT}/fold\"\n")
string(APPEND s "600 waitfor render-finished 240\n602 toastlist\n610 quit discard\n")
run(surround surround "${s}")
expect_line("${out}" "5.1: the dialog opens with its speakers chosen" "exportdlg frame 14: [^\n]*\n[^\n]*\n[^\n]*\n[^\n]*\n[^\n]*\n[^\n]*\n[^\n]*\n  surround on choice 0 channels 6 listen speakers\n")
expect_line("${out}" "5.1: Headphones renders two ears" "exportdlg frame 20: (.*\n)*  surround on choice 1 channels 2 listen headphones\n")
expect_line("${out}" "5.1: the fold-down renders two planes" "exportdlg frame 26: (.*\n)*  surround on choice 2 channels 2 listen fold\n")
expect_line("${out}" "5.1: back to its speakers" "exportdlg frame 32: (.*\n)*  surround on choice 0 channels 6 listen speakers\n")
wav_head("${OUT}/bed" bed)
string(SUBSTRING "${bed}" 32 16 fmt)    # fmt size, tag, channels, (rate)
string(SUBSTRING "${bed}" 80 8 mask)
if(NOT fmt MATCHES "^28000000feff0600")
  message(FATAL_ERROR "FAIL: 5.1 speakers: a 6-channel WAVE_FORMAT_EXTENSIBLE file (fmt ${fmt})")
endif()
if(NOT mask STREQUAL "0f060000")
  message(FATAL_ERROR "FAIL: 5.1 speakers: the channel mask 0x60F (${mask})")
endif()
wav_head("${OUT}/fold" fold)
string(SUBSTRING "${fold}" 32 16 fmt)
if(NOT fmt MATCHES "^1000000001000200")
  message(FATAL_ERROR "FAIL: the fold-down: a plain stereo WAV (fmt ${fmt})")
endif()

# 3. surround off
run(stereo stereo "5 toasts clear\n8 exportdlg open\n14 exportdlg dump\n20 quit discard\n")
expect_line("${out}" "surround off: the stereo render" "exportdlg frame 14: (.*\n)*  surround off choice 0 channels 2 listen speakers\n")
message(STATUS "k480_export_app: all checks passed")
