# K-484: single-plugin files stay lean. For each file given:
#  - it holds its own plugin's code (a symbol of its own pack or group) and none of the workstation
#    (playlist, mixer, piano roll, collaboration, FL Studio export, project import, the demo song,
#    the launcher, the assistant's tools, ARA) nor another pack's plugins (their factories and
#    editors: the registry groups of src/packs/RegistryGroups.h);
#  - its binary, stripped, stays under its budget (MB; 0 = only reported) on this system.
# Arguments: -DNM=<nm> -DSTRIP=<strip> -DWORK=<scratch dir>
#            "-DCHECKS=<file>|<own symbol>|<budget MB>|<packs it must not hold, comma list>|<other code it must not hold, comma list>@..."
# (C++ names as nm -C prints them.)
cmake_minimum_required(VERSION 3.16)

set(forbidden
  "gl::drawPlaylist("
  "gl::drawPianoRoll("
  "gl::drawMixer("
  "gl::drawChannelRack("
  "gl::collab::Session::Session("
  "gl::collab::Hub::Hub("
  "gl::flpexport::start("
  "gl::importFlpBytes("
  "gl::demoSongJson("
  "gl::launcherui::"
  "gl::mcp::findTool("
  "gl::host::ara::Session::"
  # it drives no controller keyboard and runs no device script
  "gl::flkey::"
  "gl::script::ControllerScript::")

set(failed 0)
file(MAKE_DIRECTORY "${WORK}")
string(REPLACE "@" ";" CHECKS "${CHECKS}")
foreach(check IN LISTS CHECKS)
  string(REPLACE "|" ";" f "${check}")
  list(GET f 0 bin)
  list(GET f 1 own)
  list(GET f 2 budget)
  list(GET f 3 others)
  list(GET f 4 code)
  get_filename_component(name "${bin}" NAME)
  if(NOT EXISTS "${bin}")
    message(SEND_ERROR "${name}: not built (${bin})")
    set(failed 1)
    continue()
  endif()
  execute_process(COMMAND "${NM}" -C "${bin}" OUTPUT_VARIABLE syms RESULT_VARIABLE rc ERROR_QUIET)
  if(NOT rc EQUAL 0)
    message(SEND_ERROR "${name}: nm failed")
    set(failed 1)
    continue()
  endif()
  string(FIND "${syms}" "${own}" at)
  if(at LESS 0)
    message(SEND_ERROR "${name}: its own code (${own}) is missing")
    set(failed 1)
  endif()
  set(bad ${forbidden})
  if(NOT others STREQUAL "-")
    string(REPLACE "," ";" o "${others}")
    foreach(p ${o})
      list(APPEND bad "gl::packs::${p}::createGenerator(" "gl::packs::${p}::createEffect(" "gl::packs::${p}::drawEditor(")
    endforeach()
  endif()
  if(NOT code STREQUAL "-")
    string(REPLACE "," ";" o "${code}")
    list(APPEND bad ${o})
  endif()
  foreach(pat ${bad})
    string(FIND "${syms}" "${pat}" at)
    if(at GREATER -1)
      message(SEND_ERROR "${name}: holds ${pat} (the workstation or another plugin's code)")
      set(failed 1)
    endif()
  endforeach()
  set(stripped "${WORK}/${name}.stripped")
  execute_process(COMMAND "${STRIP}" -o "${stripped}" "${bin}" RESULT_VARIABLE rc)
  if(rc EQUAL 0)
    file(SIZE "${stripped}" bytes)
    file(REMOVE "${stripped}")
    math(EXPR kb "${bytes} / 1024")
    string(REPLACE "." ";" bparts "${budget}.0")  # whole and tenths of a MB
    list(GET bparts 0 bwhole)
    list(GET bparts 1 btenth)
    string(SUBSTRING "${btenth}" 0 1 btenth)
    math(EXPR limit "${bwhole} * 1024 + ${btenth} * 1024 / 10")
    message(STATUS "${name}: ${kb} KB stripped (budget ${budget} MB)")
    if(limit GREATER 0 AND kb GREATER limit)
      message(SEND_ERROR "${name}: ${kb} KB stripped, over its budget of ${budget} MB")
      set(failed 1)
    endif()
  else()
    message(SEND_ERROR "${name}: strip failed")
    set(failed 1)
  endif()
endforeach()
if(failed)
  message(FATAL_ERROR "single-plugin files: not lean")
endif()
