# PH-09: Gridline as a plugin. Builds <build>/plugins/Gridline.clap,
# <build>/plugins/Gridline.vst3 and, on macOS, <build>/plugins/Gridline.component
# (Audio Unit v2; J-64). Each holds the instrument "Gridline" and the effect
# "Gridline FX", with the app icon and the assets folder inside the bundle.
# Nothing is installed by the build or the tests:
#   cmake --build <build> --target install-plugins   copies the bundles into the
#       user's plugin folders (~/Library/Audio/Plug-Ins/{CLAP,VST3,Components} on
#       macOS, ~/.clap and ~/.vst3 on Linux)
#   cmake --install <build> --component plugins      installs them under the prefix
#       (lib/clap, lib/vst3 on Linux; Library/Audio/Plug-Ins/... on macOS) for packages
# Included from CMakeLists.txt inside the SDL2 / OpenGL block (the interface
# sources need the SDL2 headers for their GL declarations; nothing links SDL2).
#
# J-131: the Gridline Suite. gridline_suite(<suite id> <bundle name> <bundle id>)
# builds <build>/plugins/<bundle name>.clap / .vst3 / .component (macOS): every
# built-in instrument and effect of the suite (core/PluginSuite.h) as its own
# plugin, in one file per format. K-484: these bundles are built for the test
# `suite` only and installed nowhere; what people get is every plugin as its own
# file (cmake/GridlineSingles.cmake), downloaded by Gridline or the installers.
set(GRIDLINE_PLUGIN_DIR ${CMAKE_BINARY_DIR}/plugins)

# K-484: one section per function and per object on ELF systems (Linux, the BSDs), so the
# single-plugin links (--gc-sections, cmake/GridlineSingles.cmake) keep only the code they reach.
# Changes nothing in the programs: they are linked without --gc-sections.
if(NOT APPLE AND NOT WIN32 AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  foreach(t gridline_core gridline_ui imgui_core rtmidi gridline_icons gridline_wordmarks gridline_nanosvg gridline_lua gridline_rubberband
            gridline_stbimage gridline_juice gridline_plum gridline_monocypher gridline_ara_host)
    if(TARGET ${t})
      target_compile_options(${t} PRIVATE -ffunction-sections -fdata-sections)
    endif()
  endforeach()
  set(GRIDLINE_SECTION_FLAGS -ffunction-sections -fdata-sections)
endif()
# Clang 17 and later answers a dynamic_cast to a final class by comparing with that class's vtable. In hostedInstance()
# (src/host/HostedPlugins.cpp) that names the vtables of the hosted plugins' classes, and through them every single plugin
# kept the plugin hosting (the CLAP, VST3, VST2 and LV2 formats), which it never uses. The option came with that shortcut.
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  include(CheckCXXCompilerFlag)
  check_cxx_compiler_flag(-fno-assume-unique-vtables GRIDLINE_HAS_NO_ASSUME_UNIQUE_VTABLES)
  if(GRIDLINE_HAS_NO_ASSUME_UNIQUE_VTABLES)
    set_property(SOURCE ${CMAKE_SOURCE_DIR}/src/host/HostedPlugins.cpp APPEND PROPERTY COMPILE_OPTIONS -fno-assume-unique-vtables)
  endif()
endif()

# K-484: the MIDI device library a Gridline Suite plugin (a single or a one-bundle suite) links. A
# plugin never opens MIDI devices (its host sends it the notes; only the app's main makes a
# MidiManager), but the interface code it links still names RtMidi, and on Linux RtMidi's ALSA and JACK
# back ends would make every plugin file need libasound and libjack: it would not load on a system
# without JACK. RtMidi's own dummy back end there (k484_singles_alone checks every file).
set(GRIDLINE_SINGLE_RTMIDI rtmidi)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  add_library(gridline_rtmidi_none STATIC EXCLUDE_FROM_ALL third_party/rtmidi/RtMidi.cpp)
  set_target_properties(gridline_rtmidi_none PROPERTIES POSITION_INDEPENDENT_CODE ON)
  target_include_directories(gridline_rtmidi_none SYSTEM PUBLIC third_party/rtmidi)
  target_compile_options(gridline_rtmidi_none PRIVATE ${GL_NOWARN} ${GRIDLINE_SECTION_FLAGS})  # vendored code
  target_compile_definitions(gridline_rtmidi_none PRIVATE __RTMIDI_DUMMY__)
  set(GRIDLINE_SINGLE_RTMIDI gridline_rtmidi_none)
endif()

add_library(gridline_plugin_common OBJECT src/plugin/PluginCore.cpp src/plugin/PluginSingle.cpp src/plugin/PluginFrame.cpp src/plugin/HostedWindows.cpp)
target_link_libraries(gridline_plugin_common PRIVATE gridline_core imgui_core rtmidi gridline_sdl_headers)
gridline_wait_for_sdl_headers(gridline_plugin_common)
target_compile_options(gridline_plugin_common PRIVATE ${GL_WARN} ${GRIDLINE_SECTION_FLAGS})
if(GRIDLINE_DEV_ASSETS)
  target_compile_definitions(gridline_plugin_common PRIVATE GRIDLINE_SOURCE_ASSETS="${CMAKE_SOURCE_DIR}/assets")
endif()
set_target_properties(gridline_plugin_common PROPERTIES POSITION_INDEPENDENT_CODE ON)

# The editor: Cocoa on macOS, X11 (Xlib + GLX) where Xlib is installed,
# otherwise the plugins run without an editor.
if(APPLE)
  set(GRIDLINE_PLUGIN_VIEW_SRC src/plugin/PluginViewMac.mm)
elseif(WIN32)
  set(GRIDLINE_PLUGIN_VIEW_SRC src/plugin/PluginViewWin.cpp)
else()
  find_package(X11 QUIET)
  if(X11_FOUND)
    set(GRIDLINE_PLUGIN_VIEW_SRC src/plugin/PluginViewX11.cpp)
    include(cmake/GridlineX11.cmake)  # K-831: gridline_x11, libX11 by its name
    add_test(NAME k831_x11_name COMMAND ${CMAKE_COMMAND} -DWORK=${CMAKE_BINARY_DIR}/k831_x11_name -DCXX=${CMAKE_CXX_COMPILER}
             -P ${CMAKE_SOURCE_DIR}/tests/k831_x11_name/check.cmake)
  else()
    message(STATUS "Xlib headers not found: Gridline.clap / Gridline.vst3 are built without an editor (install libx11-dev)")
    set(GRIDLINE_PLUGIN_VIEW_SRC src/plugin/PluginViewNone.cpp)
  endif()
endif()

set(GRIDLINE_LINUX_ARCH ${GRIDLINE_VST3_ARCH})  # Contents/<arch> of the VST3 bundle (CMakeLists.txt)

# gridline_plugin(<target> <format: clap|vst3|au> <entry source> <Objective-C view class>
#                 [NAME <bundle name>] [SUITE <suite id> BUNDLE_ID <bundle identifier stem>])
function(gridline_plugin target format entry viewClass)
  cmake_parse_arguments(GP "" "NAME;SUITE;BUNDLE_ID" "" ${ARGN})
  if(NOT GP_NAME)
    set(GP_NAME Gridline)
  endif()
  set(name "${GP_NAME}")
  add_library(${target} MODULE ${entry} ${GRIDLINE_PLUGIN_VIEW_SRC} $<TARGET_OBJECTS:gridline_plugin_common> $<TARGET_OBJECTS:gridline_ui> ${GRIDLINE_ICON_OBJS})
  if(GP_SUITE)  # K-484: the suites, no MIDI device back end (above)
    target_link_libraries(${target} PRIVATE gridline_core imgui_core ${GRIDLINE_SINGLE_RTMIDI} ${CMAKE_DL_LIBS})
  else()
    target_link_libraries(${target} PRIVATE gridline_core imgui_core rtmidi ${CMAKE_DL_LIBS})
  endif()
  set_property(GLOBAL APPEND PROPERTY GRIDLINE_PLUGIN_MODULES ${target})  # plugin_no_sdl (tests below)
  if(NOT APPLE AND NOT WIN32 AND X11_FOUND)
    target_link_libraries(${target} PRIVATE gridline_x11)
  endif()
  target_compile_options(${target} PRIVATE ${GL_WARN})
  target_compile_definitions(${target} PRIVATE GRIDLINE_VERSION_STRING="${GRIDLINE_VERSION_FULL}")
  set_target_properties(${target} PROPERTIES PREFIX "" OUTPUT_NAME "${name}")
  set(auFactory GridlineAUFactory)
  if(GP_SUITE)
    set(auFactory GridlineSuiteAUFactory)
    # Objective-C classes are global in a host process: the suite's own names. The AU view
    # factory's ends in a tag the plugin downloads rewrite per bundle (package-plugins.py).
    target_compile_definitions(${target} PRIVATE GRIDLINE_SUITE="${GP_SUITE}" GRIDLINE_AU_FACTORY=${auFactory}
                               GRIDLINE_AU_FACTORY_CLASS=${viewClass}Factory_T0000000000000000)
  endif()
  if(format STREQUAL "clap")
    set(bundle "${GRIDLINE_PLUGIN_DIR}/${name}.clap")
    set(exports clap_entry)
  elseif(format STREQUAL "au")
    set(bundle "${GRIDLINE_PLUGIN_DIR}/${name}.component")
    set(exports ${auFactory})
  else()
    set(bundle "${GRIDLINE_PLUGIN_DIR}/${name}.vst3")
    if(APPLE)
      set(exports GetPluginFactory bundleEntry bundleExit)
    elseif(WIN32)
      set(exports GetPluginFactory InitDll ExitDll)
    else()
      set(exports GetPluginFactory ModuleEntry ModuleExit)
    endif()
  endif()
  if(APPLE)
    target_link_libraries(${target} PRIVATE objc "-framework Cocoa" "-framework OpenGL")
    set_target_properties(${target} PROPERTIES SUFFIX "" LIBRARY_OUTPUT_DIRECTORY "${bundle}/Contents/MacOS")
    set(components "")
    set(idStem org.gridline.Gridline)
    if(GP_SUITE)
      set(idStem ${GP_BUNDLE_ID})
    endif()
    math(EXPR auVersion "${PROJECT_VERSION_MAJOR} * 65536 + ${PROJECT_VERSION_MINOR} * 256 + ${PROJECT_VERSION_PATCH}")
    if(format STREQUAL "clap")
      set(id ${idStem}.clap)
    elseif(format STREQUAL "au" AND GP_SUITE)
      # The suite's components come from the catalogue: the command line tool writes the
      # Info.plist after the link (`gridline suite-info <suite> --plist`).
      set(id ${idStem}.component)
      add_dependencies(${target} gridline)
      add_custom_command(TARGET ${target} POST_BUILD
        COMMAND $<TARGET_FILE:gridline> suite-info ${GP_SUITE} --plist "${bundle}/Contents/Info.plist" --name "${name}" --id ${id}
                --exe "${name}" --version ${GRIDLINE_VERSION_NUMERIC} --min ${GL_MACOS_MIN} --factory ${auFactory} --au-version ${auVersion}
        COMMENT "Writing the Audio Unit components of ${name}"
        VERBATIM)
    elseif(format STREQUAL "au")
      set(id org.gridline.Gridline.component)
      # AUv2 components: version as 0xMMMMmmbb; codes manufacturer GrLn,
      # instrument aumu/GrIn, effect aufx/GrFx; factory GridlineAUFactory.
      set(components "<key>AudioComponents</key><array>\n")
      foreach(c "aumu;GrIn;Gridline;Synthesizer" "aufx;GrFx;Gridline FX;Effects")
        list(GET c 0 t)
        list(GET c 1 st)
        list(GET c 2 nm)
        list(GET c 3 tag)
        string(APPEND components "<dict><key>type</key><string>${t}</string><key>subtype</key><string>${st}</string><key>manufacturer</key><string>GrLn</string><key>name</key><string>Gridline: ${nm}</string><key>description</key><string>${nm}</string><key>version</key><integer>${auVersion}</integer><key>factoryFunction</key><string>GridlineAUFactory</string><key>tags</key><array><string>${tag}</string></array></dict>\n")
      endforeach()
      string(APPEND components "</array>\n")
    else()
      set(id ${idStem}.vst3)
    endif()
    # (A suite's Audio Unit gets its Info.plist from the step after the link, above: written here
    # too, a later configure would drop its components from a bundle that was not linked again.)
    if(NOT (format STREQUAL "au" AND GP_SUITE))
    file(WRITE "${bundle}/Contents/Info.plist"
         "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n<plist version=\"1.0\"><dict>\n<key>CFBundleDevelopmentRegion</key><string>English</string>\n<key>CFBundleName</key><string>${name}</string>\n<key>CFBundleDisplayName</key><string>${name}</string>\n<key>CFBundleExecutable</key><string>${name}</string>\n<key>CFBundleIdentifier</key><string>${id}</string>\n<key>CFBundleIconFile</key><string>Gridline</string>\n<key>CFBundleInfoDictionaryVersion</key><string>6.0</string>\n<key>CFBundlePackageType</key><string>BNDL</string>\n<key>CFBundleSignature</key><string>????</string>\n<key>CFBundleShortVersionString</key><string>${GRIDLINE_VERSION_NUMERIC}</string>\n<key>CFBundleVersion</key><string>${GRIDLINE_VERSION_NUMERIC}</string>\n<key>LSMinimumSystemVersion</key><string>${GL_MACOS_MIN}</string>\n<key>NSHighResolutionCapable</key><true/>\n${components}</dict></plist>\n")
    endif()
    file(WRITE "${bundle}/Contents/PkgInfo" "BNDL????")
    set(list "")
    foreach(sym ${exports})
      string(APPEND list "_${sym}\n")
    endforeach()
    file(WRITE ${CMAKE_BINARY_DIR}/generated/${target}.exports "${list}")
    target_link_options(${target} PRIVATE "LINKER:-exported_symbols_list,${CMAKE_BINARY_DIR}/generated/${target}.exports")
    add_custom_command(TARGET ${target} POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E make_directory "${bundle}/Contents/Resources"
      COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_SOURCE_DIR}/assets/icons/Gridline.icns "${bundle}/Contents/Resources/Gridline.icns"
      COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/assets "${bundle}/Contents/Resources/assets"
      COMMAND touch "${bundle}"
      COMMENT "Assembling ${bundle}"
      VERBATIM)
    if(GP_SUITE)  # the version the app compares before installing (core/SuiteInstall.h)
      add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_BINARY_DIR}/generated/suite-${GP_SUITE}.txt "${bundle}/Contents/Resources/gridline-suite.txt"
        VERBATIM)
    endif()
  elseif(WIN32)
    # Windows: Gridline.clap is one DLL with Gridline-assets beside it; Gridline.vst3 is a bundle
    # folder holding Contents/<arch>-win/Gridline.vst3 (the DLL) and Contents/Resources.
    if(format STREQUAL "clap")
      set_target_properties(${target} PROPERTIES SUFFIX ".clap" LIBRARY_OUTPUT_DIRECTORY ${GRIDLINE_PLUGIN_DIR})
      set(assetsDir "${GRIDLINE_PLUGIN_DIR}/${name}-assets")
      set(markerDir "${assetsDir}")
    else()
      set_target_properties(${target} PROPERTIES SUFFIX ".vst3" LIBRARY_OUTPUT_DIRECTORY "${bundle}/Contents/${GRIDLINE_LINUX_ARCH}")
      set(assetsDir "${bundle}/Contents/Resources/assets")
      set(markerDir "${bundle}/Contents/Resources")
    endif()
    set(def "EXPORTS\n")
    foreach(sym ${exports})
      string(APPEND def "    ${sym}\n")
    endforeach()
    file(WRITE ${CMAKE_BINARY_DIR}/generated/${target}.def "${def}")
    target_sources(${target} PRIVATE ${CMAKE_BINARY_DIR}/generated/${target}.def)
    target_link_libraries(${target} PRIVATE OpenGL::GL)
    add_custom_command(TARGET ${target} POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/assets "${assetsDir}"
      COMMENT "Assembling the ${format} plugin"
      VERBATIM)
  else()
    if(format STREQUAL "clap")  # a single file; its assets sit beside it in <name>-assets
      set_target_properties(${target} PROPERTIES SUFFIX ".clap" LIBRARY_OUTPUT_DIRECTORY ${GRIDLINE_PLUGIN_DIR})
      set(assetsDir "${GRIDLINE_PLUGIN_DIR}/${name}-assets")
      set(markerDir "${assetsDir}")
    else()
      set_target_properties(${target} PROPERTIES SUFFIX ".so" LIBRARY_OUTPUT_DIRECTORY "${bundle}/Contents/${GRIDLINE_LINUX_ARCH}")
      set(assetsDir "${bundle}/Contents/Resources/assets")
      set(markerDir "${bundle}/Contents/Resources")
    endif()
    set(list "{\n  global:\n")
    foreach(sym ${exports})
      string(APPEND list "    ${sym};\n")
    endforeach()
    string(APPEND list "  local: *;\n};\n")
    file(WRITE ${CMAKE_BINARY_DIR}/generated/${target}.map "${list}")
    target_link_options(${target} PRIVATE "LINKER:--version-script=${CMAKE_BINARY_DIR}/generated/${target}.map" "LINKER:-Bsymbolic")
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT CMAKE_CXX_FLAGS MATCHES "fsanitize")
      target_link_options(${target} PRIVATE "LINKER:-z,defs")  # a missing function fails here, not in a host that resolves all at load
    endif()
    target_link_libraries(${target} PRIVATE OpenGL::GL)
    add_custom_command(TARGET ${target} POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/assets "${assetsDir}"
      COMMENT "Assembling the ${format} plugin"
      VERBATIM)
  endif()
  if(GP_SUITE)  # K-560: a suite never shows the Score: no music font in its bundles
    if(APPLE)
      set(assetsDir "${bundle}/Contents/Resources/assets")
    endif()
    add_custom_command(TARGET ${target} POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E rm -f "${assetsDir}/fonts/Bravura.otf" "${assetsDir}/fonts/Bravura-OFL.txt"
      VERBATIM)
  endif()
  if(GP_SUITE AND NOT APPLE)  # the version the app compares before installing (core/SuiteInstall.h)
    add_custom_command(TARGET ${target} POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E make_directory "${markerDir}"
      COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_BINARY_DIR}/generated/suite-${GP_SUITE}.txt "${markerDir}/gridline-suite.txt"
      VERBATIM)
  endif()
endfunction()

# J-131: one plugin suite (core/PluginSuite.h kSuites): <name>.clap, <name>.vst3 and, on macOS,
# <name>.component, with targets gridline_suite_<id>_{clap,vst3,au}. A new suite is one line here.
set(GRIDLINE_SUITE_TARGETS "")
set(GRIDLINE_SUITE_BUNDLES "")
function(gridline_suite id name bundleId)
  file(WRITE ${CMAKE_BINARY_DIR}/generated/suite-${id}.txt "${name} ${GRIDLINE_VERSION_FULL} ${GRIDLINE_BUILD_ID}\n")
  string(REPLACE " " "" cls "${name}")
  gridline_plugin(gridline_suite_${id}_clap clap src/plugin/ClapEntry.cpp ${cls}ClapGLView NAME "${name}" SUITE ${id} BUNDLE_ID ${bundleId})
  gridline_plugin(gridline_suite_${id}_vst3 vst3 src/plugin/Vst3Entry.cpp ${cls}Vst3GLView NAME "${name}" SUITE ${id} BUNDLE_ID ${bundleId})
  set(targets gridline_suite_${id}_clap gridline_suite_${id}_vst3)
  set(bundles "${GRIDLINE_PLUGIN_DIR}/${name}.clap" "${GRIDLINE_PLUGIN_DIR}/${name}.vst3")
  if(APPLE)
    gridline_plugin(gridline_suite_${id}_au au src/plugin/AuEntry.mm ${cls}AuGLView NAME "${name}" SUITE ${id} BUNDLE_ID ${bundleId})
    target_link_libraries(gridline_suite_${id}_au PRIVATE "-framework AudioToolbox")
    list(APPEND targets gridline_suite_${id}_au)
    list(APPEND bundles "${GRIDLINE_PLUGIN_DIR}/${name}.component")
  endif()
  add_custom_target(gridline_suite_${id} ALL DEPENDS ${targets})
  # K-484: not installed. Gridline and its packages carry no plugins for other programs: the app
  # downloads the ticked plugins (one file each, built by gridline_singles), and the release's
  # Gridline Suite downloads carry those files. These one-file bundles stay for the test `suite`.
  set(GRIDLINE_SUITE_TARGETS ${GRIDLINE_SUITE_TARGETS} ${targets} PARENT_SCOPE)
  set(GRIDLINE_SUITE_BUNDLES ${GRIDLINE_SUITE_BUNDLES} ${bundles} PARENT_SCOPE)
endfunction()

gridline_plugin(gridline_clap clap src/plugin/ClapEntry.cpp GridlineClapGLView)
gridline_plugin(gridline_vst3 vst3 src/plugin/Vst3Entry.cpp GridlineVst3GLView)
set(GRIDLINE_CLAP_BUNDLE ${GRIDLINE_PLUGIN_DIR}/Gridline.clap)
set(GRIDLINE_VST3_BUNDLE ${GRIDLINE_PLUGIN_DIR}/Gridline.vst3)
if(APPLE)  # Audio Unit v2 (instrument aumu/GrIn, effect aufx/GrFx, manufacturer GrLn)
  gridline_plugin(gridline_au au src/plugin/AuEntry.mm GridlineAuGLView)
  target_link_libraries(gridline_au PRIVATE "-framework AudioToolbox")
  set(GRIDLINE_AU_BUNDLE ${GRIDLINE_PLUGIN_DIR}/Gridline.component)
endif()

# J-131: the plugin suites (one line each; ids, names and bundle ids as in core/PluginSuite.cpp kSuites).
gridline_suite(gridline "Gridline Suite" org.gridline.GridlineSuite)
gridline_suite(mini "Gridline Suite Mini" org.gridline.GridlineSuiteMini)

# ---- installing (never done by the build or the tests) ----
# The plugins are installed with `--component plugins` only, unless GRIDLINE_INSTALL_PLUGINS is
# on (packages: .deb / .rpm / .tar.gz put them in lib/vst3 and lib/clap).
option(GRIDLINE_INSTALL_PLUGINS "Install Gridline.vst3 / Gridline.clap with the programs" OFF)
if(GRIDLINE_INSTALL_PLUGINS)
  set(GL_PLUGINS_EXCLUDE "")
else()
  set(GL_PLUGINS_EXCLUDE EXCLUDE_FROM_ALL)
endif()
if(APPLE)
  set(GRIDLINE_USER_CLAP "$ENV{HOME}/Library/Audio/Plug-Ins/CLAP")
  set(GRIDLINE_USER_VST3 "$ENV{HOME}/Library/Audio/Plug-Ins/VST3")
  set(GRIDLINE_USER_AU "$ENV{HOME}/Library/Audio/Plug-Ins/Components")
  install(DIRECTORY ${GRIDLINE_CLAP_BUNDLE} DESTINATION Library/Audio/Plug-Ins/CLAP COMPONENT plugins ${GL_PLUGINS_EXCLUDE} USE_SOURCE_PERMISSIONS)
  install(DIRECTORY ${GRIDLINE_VST3_BUNDLE} DESTINATION Library/Audio/Plug-Ins/VST3 COMPONENT plugins ${GL_PLUGINS_EXCLUDE} USE_SOURCE_PERMISSIONS)
  install(DIRECTORY ${GRIDLINE_AU_BUNDLE} DESTINATION Library/Audio/Plug-Ins/Components COMPONENT plugins ${GL_PLUGINS_EXCLUDE} USE_SOURCE_PERMISSIONS)
  add_custom_target(install-plugins
    COMMAND ${CMAKE_COMMAND} -E make_directory ${GRIDLINE_USER_CLAP} ${GRIDLINE_USER_VST3} ${GRIDLINE_USER_AU}
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${GRIDLINE_CLAP_BUNDLE} ${GRIDLINE_USER_CLAP}/Gridline.clap
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${GRIDLINE_VST3_BUNDLE} ${GRIDLINE_USER_VST3}/Gridline.vst3
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${GRIDLINE_AU_BUNDLE} ${GRIDLINE_USER_AU}/Gridline.component
    DEPENDS gridline_clap gridline_vst3 gridline_au
    COMMENT "Installing Gridline.clap, Gridline.vst3 and Gridline.component into the user's plug-in folders"
    VERBATIM)
elseif(WIN32)
  # Per-user folders (no administrator rights needed); the installer offers the system-wide
  # Common Files\CLAP and Common Files\VST3.
  file(TO_CMAKE_PATH "$ENV{LOCALAPPDATA}/Programs/Common/CLAP" GRIDLINE_USER_CLAP)
  file(TO_CMAKE_PATH "$ENV{LOCALAPPDATA}/Programs/Common/VST3" GRIDLINE_USER_VST3)
  install(FILES ${GRIDLINE_CLAP_BUNDLE} DESTINATION plugins/CLAP COMPONENT plugins ${GL_PLUGINS_EXCLUDE})
  install(DIRECTORY ${GRIDLINE_PLUGIN_DIR}/Gridline-assets DESTINATION plugins/CLAP COMPONENT plugins ${GL_PLUGINS_EXCLUDE})
  install(DIRECTORY ${GRIDLINE_VST3_BUNDLE} DESTINATION plugins/VST3 COMPONENT plugins ${GL_PLUGINS_EXCLUDE})
  add_custom_target(install-plugins
    COMMAND ${CMAKE_COMMAND} -E make_directory ${GRIDLINE_USER_CLAP} ${GRIDLINE_USER_VST3}
    COMMAND ${CMAKE_COMMAND} -E copy ${GRIDLINE_CLAP_BUNDLE} ${GRIDLINE_USER_CLAP}/Gridline.clap
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${GRIDLINE_PLUGIN_DIR}/Gridline-assets ${GRIDLINE_USER_CLAP}/Gridline-assets
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${GRIDLINE_VST3_BUNDLE} ${GRIDLINE_USER_VST3}/Gridline.vst3
    DEPENDS gridline_clap gridline_vst3
    COMMENT "Installing Gridline.clap and Gridline.vst3 into ${GRIDLINE_USER_CLAP} and ${GRIDLINE_USER_VST3}"
    VERBATIM)
else()
  set(GRIDLINE_USER_CLAP "$ENV{HOME}/.clap")
  set(GRIDLINE_USER_VST3 "$ENV{HOME}/.vst3")
  install(PROGRAMS ${GRIDLINE_CLAP_BUNDLE} DESTINATION lib/clap COMPONENT plugins ${GL_PLUGINS_EXCLUDE})
  install(DIRECTORY ${GRIDLINE_PLUGIN_DIR}/Gridline-assets DESTINATION lib/clap COMPONENT plugins ${GL_PLUGINS_EXCLUDE})
  install(DIRECTORY ${GRIDLINE_VST3_BUNDLE} DESTINATION lib/vst3 COMPONENT plugins ${GL_PLUGINS_EXCLUDE} USE_SOURCE_PERMISSIONS)
  add_custom_target(install-plugins
    COMMAND ${CMAKE_COMMAND} -E make_directory ${GRIDLINE_USER_CLAP} ${GRIDLINE_USER_VST3}
    COMMAND ${CMAKE_COMMAND} -E copy ${GRIDLINE_CLAP_BUNDLE} ${GRIDLINE_USER_CLAP}/Gridline.clap
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${GRIDLINE_PLUGIN_DIR}/Gridline-assets ${GRIDLINE_USER_CLAP}/Gridline-assets
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${GRIDLINE_VST3_BUNDLE} ${GRIDLINE_USER_VST3}/Gridline.vst3
    DEPENDS gridline_clap gridline_vst3
    COMMENT "Installing Gridline.clap and Gridline.vst3 into ${GRIDLINE_USER_CLAP} and ${GRIDLINE_USER_VST3}"
    VERBATIM)
endif()

# ---- tests: the bundles loaded by Gridline's own plugin host ----
if(GL_TESTS)
add_executable(gridline_tests_plugin_build tests/test_plugin_build.cpp)
target_link_libraries(gridline_tests_plugin_build PRIVATE gridline_core)
target_include_directories(gridline_tests_plugin_build PRIVATE tests)
target_compile_options(gridline_tests_plugin_build PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_plugin_build PRIVATE GRIDLINE_PLUGIN_CLAP="${GRIDLINE_CLAP_BUNDLE}"
                           GRIDLINE_PLUGIN_VST3="${GRIDLINE_VST3_BUNDLE}" GRIDLINE_CLI_EXE="$<TARGET_FILE:gridline>"
                           GRIDLINE_TESTPLUG_BUNDLE="${GRIDLINE_TESTPLUG_BUNDLE}" GRIDLINE_CLAP_TESTPLUG="${GRIDLINE_CLAP_TESTPLUG}"
                           GRIDLINE_LV2_BUNDLE="${GRIDLINE_LV2_BUNDLE}")
add_dependencies(gridline_tests_plugin_build gridline_clap gridline_vst3 gridline gridline_vst3_testplug gridline_clap_testplug
                 gridline_lv2_testplug gridline_lv2_testui)
if(APPLE)
  target_compile_definitions(gridline_tests_plugin_build PRIVATE GRIDLINE_PLUGIN_AU="${GRIDLINE_AU_BUNDLE}")
  add_dependencies(gridline_tests_plugin_build gridline_au)
endif()
add_test(NAME plugin_build COMMAND gridline_tests_plugin_build WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-594: an installed plugin's own interface inside Gridline.clap and Gridline.vst3 gets its timer (the test's own Xvfb).
if(NOT APPLE AND NOT WIN32 AND X11_FOUND AND GRIDLINE_GUI_TESTS)
  add_executable(gridline_tests_nested_interface tests/test_nested_interface.cpp)
  target_link_libraries(gridline_tests_nested_interface PRIVATE gridline_core X11::X11)
  target_include_directories(gridline_tests_nested_interface PRIVATE tests)
  target_compile_options(gridline_tests_nested_interface PRIVATE ${GL_WARN})
  target_compile_definitions(gridline_tests_nested_interface PRIVATE GRIDLINE_PLUGIN_CLAP="${GRIDLINE_CLAP_BUNDLE}"
                             GRIDLINE_PLUGIN_VST3="${GRIDLINE_VST3_BUNDLE}" GRIDLINE_CLAP_TESTPLUG="${GRIDLINE_CLAP_TESTPLUG}")
  add_dependencies(gridline_tests_nested_interface gridline_clap gridline_vst3 gridline_clap_testplug)
  add_test(NAME nested_interface COMMAND gridline_tests_nested_interface WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  set_tests_properties(nested_interface PROPERTIES TIMEOUT 300 SKIP_RETURN_CODE 77 LABELS gui ENVIRONMENT "GRIDLINE_NO_UPDATE_CHECK=1")
  # K-667: what lies in front of a docked interface is cut out of it (its own Xvfb), and the way without the shape extension.
  # (Xext has a development package of its own, which not every system installs with X11's: without it, no such test)
  if(TARGET X11::Xext)
    add_executable(gridline_tests_docked_holes tests/test_docked_holes.cpp)
    target_link_libraries(gridline_tests_docked_holes PRIVATE gridline_core X11::X11 X11::Xext OpenGL::GL)
    target_include_directories(gridline_tests_docked_holes PRIVATE src tests)
    target_compile_options(gridline_tests_docked_holes PRIVATE ${GL_WARN})
    add_test(NAME docked_holes COMMAND gridline_tests_docked_holes)
    add_test(NAME docked_holes_none COMMAND gridline_tests_docked_holes none)
    set_tests_properties(docked_holes docked_holes_none PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77 LABELS gui)
  endif()
endif()

# K-620, K-621: the plugin window's own frame in its real view, driven with pointer events.
# (plugin_window, K-810: the tests that open a plugin's window on the shared screen run one at a time: side by side the
# windows lie over each other, and a picture read from the screen shows the other one)
if(NOT APPLE AND NOT WIN32 AND X11_FOUND)
  add_executable(gridline_tests_plugin_frame tests/test_k621_plugin_frame.cpp ${GRIDLINE_PLUGIN_VIEW_SRC} $<TARGET_OBJECTS:gridline_plugin_common>
                 $<TARGET_OBJECTS:gridline_ui> ${GRIDLINE_ICON_OBJS})
  target_link_libraries(gridline_tests_plugin_frame PRIVATE gridline_core imgui_core rtmidi ${CMAKE_DL_LIBS} X11::X11 OpenGL::GL)
  # (as in the plugins: code only the application links is reached from code that is never used here)
  target_link_options(gridline_tests_plugin_frame PRIVATE -Wl,--gc-sections)
  target_include_directories(gridline_tests_plugin_frame PRIVATE src tests)
  target_compile_options(gridline_tests_plugin_frame PRIVATE ${GL_WARN})
  target_compile_definitions(gridline_tests_plugin_frame PRIVATE GRIDLINE_I18N_DIR="${CMAKE_SOURCE_DIR}/assets/i18n")
  add_test(NAME k621_plugin_frame COMMAND gridline_tests_plugin_frame WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  add_test(NAME k621_plugin_frame_2 COMMAND gridline_tests_plugin_frame 2 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  set_tests_properties(k621_plugin_frame k621_plugin_frame_2 PROPERTIES LABELS "gui" TIMEOUT 300 SKIP_RETURN_CODE 77 PROCESSORS 3 RESOURCE_LOCK plugin_window ENVIRONMENT "GRIDLINE_NO_UPDATE_CHECK=1")
  add_test(NAME single_plugin_menu COMMAND gridline_tests_plugin_frame menu WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  set_tests_properties(single_plugin_menu PROPERTIES LABELS "gui" TIMEOUT 300 RESOURCE_LOCK plugin_window ENVIRONMENT "GRIDLINE_NO_UPDATE_CHECK=1")
  # K-621: the first size a host hears for a single plugin is its editor's (src/plugin/SingleSizes.inc).
  add_executable(gridline_tests_single_sizes tests/test_k621_single_sizes.cpp ${GRIDLINE_PLUGIN_VIEW_SRC} $<TARGET_OBJECTS:gridline_plugin_common>
                 $<TARGET_OBJECTS:gridline_ui> ${GRIDLINE_ICON_OBJS})
  target_link_libraries(gridline_tests_single_sizes PRIVATE gridline_core imgui_core rtmidi ${CMAKE_DL_LIBS} X11::X11 OpenGL::GL)
  target_link_options(gridline_tests_single_sizes PRIVATE -Wl,--gc-sections)
  target_include_directories(gridline_tests_single_sizes PRIVATE src tests)
  target_compile_options(gridline_tests_single_sizes PRIVATE ${GL_WARN})
  target_compile_definitions(gridline_tests_single_sizes PRIVATE GRIDLINE_SINGLE_SIZES="${CMAKE_CURRENT_SOURCE_DIR}/src/plugin/SingleSizes.inc")
  add_test(NAME k621_single_sizes COMMAND gridline_tests_single_sizes WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  set_tests_properties(k621_single_sizes PROPERTIES LABELS "gui" TIMEOUT 600 SKIP_RETURN_CODE 77 RESOURCE_LOCK plugin_window ENVIRONMENT "GRIDLINE_NO_UPDATE_CHECK=1")
  # K-689: sounds that load slowly play with the window closed (the VST3 and CLAP entries inside the test: it holds the decoder back).
  add_executable(gridline_tests_k689_closed_window tests/test_k689_closed_window.cpp tests/k689/SuiteVst3Entry.cpp src/plugin/Vst3Entry.cpp
                 src/plugin/ClapEntry.cpp ${GRIDLINE_PLUGIN_VIEW_SRC} $<TARGET_OBJECTS:gridline_plugin_common> $<TARGET_OBJECTS:gridline_ui> ${GRIDLINE_ICON_OBJS})
  target_link_libraries(gridline_tests_k689_closed_window PRIVATE gridline_core imgui_core rtmidi ${CMAKE_DL_LIBS} X11::X11 OpenGL::GL)
  target_link_options(gridline_tests_k689_closed_window PRIVATE -Wl,--gc-sections)
  target_include_directories(gridline_tests_k689_closed_window PRIVATE src tests)
  target_compile_definitions(gridline_tests_k689_closed_window PRIVATE GRIDLINE_VERSION_STRING="${GRIDLINE_VERSION_FULL}")
  target_compile_options(gridline_tests_k689_closed_window PRIVATE ${GL_WARN})
  add_test(NAME k689_closed_window COMMAND gridline_tests_k689_closed_window WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  set_tests_properties(k689_closed_window PROPERTIES TIMEOUT 300 ENVIRONMENT "GRIDLINE_NO_UPDATE_CHECK=1")
endif()

# K-621: what the application does once a frame, the plugin window does too, or a reason is written down.
if(Python3_EXECUTABLE)
  add_test(NAME k621_frame_calls_self COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/plugin_frame_calls.py --self-test)
  add_test(NAME k621_frame_calls COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/plugin_frame_calls.py ${CMAKE_SOURCE_DIR})
endif()

# K-560: the Score in the plugin's own window, with, without and with a damaged music font; none in the suites.
if(UNIX AND NOT APPLE AND GRIDLINE_GUI_TESTS AND X11_FOUND AND Python3_Interpreter_FOUND)
  add_executable(gridline_tests_k560_plugin tests/test_k560_plugin.cpp)
  target_link_libraries(gridline_tests_k560_plugin PRIVATE gridline_core vst3_pluginterfaces X11::X11)
  target_include_directories(gridline_tests_k560_plugin PRIVATE src tests)
  target_compile_options(gridline_tests_k560_plugin PRIVATE ${GL_WARN})
  add_dependencies(gridline_tests_k560_plugin gridline_clap gridline_vst3 gridline_suite_gridline gridline_suite_mini)
  add_test(NAME k560_plugin_app COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/k560_plugin_app.py $<TARGET_FILE:gridline_tests_k560_plugin>
           ${GRIDLINE_PLUGIN_DIR} ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k560_plugin_app)
  set_tests_properties(k560_plugin_app PROPERTIES TIMEOUT 300 LABELS gui RESOURCE_LOCK plugin_window)
endif()

# Every plugin bundle links the interface without SDL (SDL code lives in the program-only
# sources, e.g. src/app/AraWindowSdl.cpp): no bundle binary has an undefined SDL symbol.
if(NOT WIN32 AND CMAKE_NM)
  get_property(gl_plugin_modules GLOBAL PROPERTY GRIDLINE_PLUGIN_MODULES)
  set(gl_plugin_files "")
  foreach(t IN LISTS gl_plugin_modules)
    list(APPEND gl_plugin_files "$<TARGET_FILE:${t}>")
  endforeach()
  string(JOIN "|" gl_plugin_files ${gl_plugin_files})  # one argument through ctest
  add_test(NAME plugin_no_sdl COMMAND ${CMAKE_COMMAND} -DNM=${CMAKE_NM} "-DMODULES=${gl_plugin_files}"
           -P ${CMAKE_SOURCE_DIR}/tests/plugin_no_sdl.cmake)
endif()

# J-131: the Gridline Suite through Gridline's own plugin host.
add_executable(gridline_tests_suite tests/test_suite.cpp)
target_link_libraries(gridline_tests_suite PRIVATE gridline_core)
target_include_directories(gridline_tests_suite PRIVATE tests)
target_compile_options(gridline_tests_suite PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_suite PRIVATE GRIDLINE_SUITE_CLAP="${GRIDLINE_PLUGIN_DIR}/Gridline Suite.clap"
                           GRIDLINE_SUITE_VST3="${GRIDLINE_PLUGIN_DIR}/Gridline Suite.vst3"
                           GRIDLINE_MINI_CLAP="${GRIDLINE_PLUGIN_DIR}/Gridline Suite Mini.clap"
                           GRIDLINE_MINI_VST3="${GRIDLINE_PLUGIN_DIR}/Gridline Suite Mini.vst3")
add_dependencies(gridline_tests_suite gridline_suite_gridline gridline_suite_mini)
if(APPLE)
  target_compile_definitions(gridline_tests_suite PRIVATE GRIDLINE_SUITE_AU="${GRIDLINE_PLUGIN_DIR}/Gridline Suite.component"
                             GRIDLINE_MINI_AU="${GRIDLINE_PLUGIN_DIR}/Gridline Suite Mini.component")
endif()
add_test(NAME suite COMMAND gridline_tests_suite WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-308: the plugins' daily update check stays off in tests (no request, no state file written).
set_property(TEST suite APPEND PROPERTY ENVIRONMENT "GRIDLINE_NO_UPDATE_CHECK=1")
# K-567 b: chokes and note-offs for one or every key, sent to the suite's instruments as a CLAP host sends them.
if(UNIX)
  add_executable(gridline_tests_k567b tests/test_k567b_choke.cpp)
  target_link_libraries(gridline_tests_k567b PRIVATE gridline_core ${CMAKE_DL_LIBS})
  target_compile_options(gridline_tests_k567b PRIVATE ${GL_WARN})
  target_compile_definitions(gridline_tests_k567b PRIVATE GRIDLINE_SUITE_CLAP="${GRIDLINE_PLUGIN_DIR}/Gridline Suite.clap")
  add_dependencies(gridline_tests_k567b gridline_suite_gridline)
  add_test(NAME k567b_choke COMMAND gridline_tests_k567b WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  set_tests_properties(k567b_choke PROPERTIES TIMEOUT 600 ENVIRONMENT "GRIDLINE_NO_UPDATE_CHECK=1")
endif()

endif()  # GL_TESTS

# K-484: every Suite and Suite Mini plugin as its own file per format.
include(${CMAKE_CURRENT_LIST_DIR}/GridlineSingles.cmake)

# K-309: the real .pkg of both suites from the plugin files this build made (built and taken apart,
# its finish step run on a scratch Plug-Ins folder, every bundle it placed signed and verified).
if(GL_TESTS AND APPLE AND Python3_Interpreter_FOUND)
  foreach(sid gridline mini)
    add_test(NAME k309_real_installers_${sid} COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tools/release/suite-installer.py
             --real-test ${sid} ${GRIDLINE_SINGLES_DIR} $<TARGET_FILE:gridline> WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k309_real_installers_${sid} PROPERTIES TIMEOUT 900)
  endforeach()
endif()
