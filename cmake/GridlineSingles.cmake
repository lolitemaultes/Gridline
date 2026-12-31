# K-484: every plugin of Gridline Suite and Suite Mini as its own file per format
# (Plasma.clap, Plasma.vst3 and, on macOS, Plasma.component), with the same plugin ids as the
# one-bundle suites of cmake/GridlinePlugins.cmake. src/packs/singles.manifest lists them: type,
# suite, the registry group whose code makes the plugin, the file name, and the groups of the
# plugins it creates itself. Included from cmake/GridlinePlugins.cmake.
#
# Output, laid out as the plug-in folders want them (a folder per suite inside each format folder):
#   <build>/plugins/singles/CLAP/<suite name>/<File>.clap        (macOS: a bundle folder)
#   <build>/plugins/singles/VST3/<suite name>/<File>.vst3        (bundle folder)
#   <build>/plugins/singles/Components/<suite name>/<File>.component   (macOS)
# Targets: gridline_single_<suite>_<File> (every format of one plugin), gridline_singles (all of
# them) and gridline_singles_sample (the few the default build and the tests make). None of them
# is part of the default build except the sample.
#
# How a single stays small: its registry (src/packs/Registry.cpp, RegistryUi.cpp) is compiled with
# only its groups (src/packs/RegistryGroups.h), the plugin code in single mode (GRIDLINE_SINGLE:
# no workstation frame, no hosting), the interface linked as a static archive, and the linker drops
# every function nothing reaches (--gc-sections; -dead_strip on macOS; /OPT:REF on Windows).

set(GRIDLINE_SINGLES_MANIFEST ${CMAKE_SOURCE_DIR}/src/packs/singles.manifest)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${GRIDLINE_SINGLES_MANIFEST})
set(GRIDLINE_SINGLES_DIR ${GRIDLINE_PLUGIN_DIR}/singles)
# The plugins the default build makes as singles (tests/test_k484_singles.cpp loads them): a pack
# instrument, a pack effect, a built-in instrument and effect, a plugin that hosts others, a Suite
# Mini effect, and a pack instrument that plays the "builtin:" drum samples (Folio).
set(GRIDLINE_SINGLES_SAMPLE gl.plasma gl.mute gl.sampler gl.reverb gl.patcherfx gl.minitrim gl.waveprogram CACHE STRING
    "K-484: plugin types built as single files by the default build (the tests load them)")

# Checked for what they still open (k484_single_parts_<File>): the stand-ins for a missing Serum, Kickstart and
# Kilohearts effect, a plugin that is none, and one that hosts every built-in.
set(GRIDLINE_SINGLES_PARTS gl.plasma gl.tideline gl.minitrim gl.mute gl.patcherfx)

if(GL_TESTS)
# The manifest matches the catalogue and the registry groups.
add_executable(gridline_tests_k484_singles_manifest tests/test_k484_singles_manifest.cpp)
target_link_libraries(gridline_tests_k484_singles_manifest PRIVATE gridline_core)
target_include_directories(gridline_tests_k484_singles_manifest PRIVATE tests)
target_compile_options(gridline_tests_k484_singles_manifest PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_k484_singles_manifest PRIVATE GRIDLINE_SINGLES_MANIFEST="${GRIDLINE_SINGLES_MANIFEST}")
add_test(NAME k484_singles_manifest COMMAND gridline_tests_k484_singles_manifest WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

# The FL preset decoders each single keeps (src/packs/singles.decoders) match the decoders and the manifest.
set(GRIDLINE_SINGLES_FLP ${CMAKE_SOURCE_DIR}/src/packs/singles.decoders)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${GRIDLINE_SINGLES_FLP})
add_executable(gridline_tests_k484_singles_flp tests/test_k484_singles_flp.cpp)
target_link_libraries(gridline_tests_k484_singles_flp PRIVATE gridline_core)
target_include_directories(gridline_tests_k484_singles_flp PRIVATE tests)
target_compile_options(gridline_tests_k484_singles_flp PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_k484_singles_flp PRIVATE GRIDLINE_SINGLES_MANIFEST="${GRIDLINE_SINGLES_MANIFEST}"
                           GRIDLINE_SINGLES_FLP="${GRIDLINE_SINGLES_FLP}")
add_test(NAME k484_singles_flp COMMAND gridline_tests_k484_singles_flp WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

endif()  # GL_TESTS

# ---- what every single shares (built once) ----
set(GRIDLINE_ALL_GROUPS builtin hosted synths samplers spacefx spectral dynamics modulation models utility creative edison flexpack
    tideline seltmann plasma mini platter trackerpack chater terrace autox scribe furrow voice)  # src/packs/RegistryGroups.h

# The interface as a static archive: a single links only the objects it reaches.
add_library(gridline_ui_archive STATIC EXCLUDE_FROM_ALL $<TARGET_OBJECTS:gridline_ui>)
set_target_properties(gridline_ui_archive PROPERTIES LINKER_LANGUAGE CXX)

# The plugin code in single mode, once for every single (the suite id comes from the identity).
set(GRIDLINE_SINGLE_DEFS GRIDLINE_SINGLE "GRIDLINE_SUITE=::gl::plugin::singleSuite()" GRIDLINE_VERSION_STRING="${GRIDLINE_VERSION_FULL}")
add_library(gridline_single_common OBJECT EXCLUDE_FROM_ALL src/plugin/PluginCore.cpp src/plugin/PluginSingle.cpp src/plugin/PluginFrame.cpp
            src/plugin/HostedWindows.cpp src/plugin/SingleAssets.cpp ${GRIDLINE_PLUGIN_VIEW_SRC})
target_link_libraries(gridline_single_common PRIVATE gridline_core imgui_core rtmidi gridline_sdl_headers)
gridline_wait_for_sdl_headers(gridline_single_common)
target_compile_options(gridline_single_common PRIVATE ${GL_WARN} ${GRIDLINE_SECTION_FLAGS})
target_compile_definitions(gridline_single_common PRIVATE ${GRIDLINE_SINGLE_DEFS})
if(GRIDLINE_DEV_ASSETS)
  target_compile_definitions(gridline_single_common PRIVATE GRIDLINE_SOURCE_ASSETS="${CMAKE_SOURCE_DIR}/assets")
endif()
if(NOT APPLE AND NOT WIN32 AND X11_FOUND)
  target_include_directories(gridline_single_common PRIVATE ${X11_INCLUDE_DIR})
endif()
set_target_properties(gridline_single_common PROPERTIES POSITION_INDEPENDENT_CODE ON)
foreach(fmt clap vst3)
  if(fmt STREQUAL "clap")
    set(src src/plugin/ClapEntry.cpp)
  else()
    set(src src/plugin/Vst3Entry.cpp)
  endif()
  add_library(gridline_single_entry_${fmt} OBJECT EXCLUDE_FROM_ALL ${src})
  target_link_libraries(gridline_single_entry_${fmt} PRIVATE gridline_core imgui_core rtmidi gridline_sdl_headers)
  gridline_wait_for_sdl_headers(gridline_single_entry_${fmt})
  target_compile_options(gridline_single_entry_${fmt} PRIVATE ${GL_WARN} ${GRIDLINE_SECTION_FLAGS})
  target_compile_definitions(gridline_single_entry_${fmt} PRIVATE ${GRIDLINE_SINGLE_DEFS})
  set_target_properties(gridline_single_entry_${fmt} PROPERTIES POSITION_INDEPENDENT_CODE ON)
endforeach()

# The plugin shell: the interface files that reach the workstation, compiled once more with
# GRIDLINE_PLUGIN_SHELL (their workstation calls left out). Linked ahead of the interface archive,
# they stand in for the archive's own copies (same functions, so the archive's are never pulled).
set(GRIDLINE_SINGLE_SHELL_SRC src/app/App.cpp src/app/Dialogs.cpp src/app/PluginUI.cpp src/app/ContextMenus.cpp)
if(CMAKE_SYSTEM_NAME MATCHES "BSD|DragonFly")
  # The MIDI devices without sndio, which a plugin never opens (GridlinePlugins.cmake has the same for Linux). --as-needed
  # alone is not enough: GNU ld (NetBSD) counts a library as needed before --gc-sections drops the code that names it.
  list(APPEND GRIDLINE_SINGLE_SHELL_SRC src/app/MidiBackend.cpp)
endif()
add_library(gridline_single_shell OBJECT EXCLUDE_FROM_ALL ${GRIDLINE_SINGLE_SHELL_SRC})
target_link_libraries(gridline_single_shell PRIVATE gridline_core imgui_core rtmidi gridline_sdl_headers)
gridline_wait_for_sdl_headers(gridline_single_shell)
target_compile_options(gridline_single_shell PRIVATE $<TARGET_PROPERTY:gridline_ui,COMPILE_OPTIONS>)
target_compile_definitions(gridline_single_shell PRIVATE $<TARGET_PROPERTY:gridline_ui,COMPILE_DEFINITIONS> GRIDLINE_PLUGIN_SHELL)
set_target_properties(gridline_single_shell PROPERTIES POSITION_INDEPENDENT_CODE ON)
# Engine files in the shell, with the engine's own flags (a single's project has no audio clips).
set(GRIDLINE_SINGLE_SHELL_CORE_SRC src/engine/Program.cpp)
add_library(gridline_single_shell_core OBJECT EXCLUDE_FROM_ALL ${GRIDLINE_SINGLE_SHELL_CORE_SRC})
target_link_libraries(gridline_single_shell_core PRIVATE gridline_core)
target_compile_options(gridline_single_shell_core PRIVATE $<TARGET_PROPERTY:gridline_core,COMPILE_OPTIONS>)
target_compile_definitions(gridline_single_shell_core PRIVATE $<TARGET_PROPERTY:gridline_core,COMPILE_DEFINITIONS> GRIDLINE_PLUGIN_SHELL)
set_target_properties(gridline_single_shell_core PROPERTIES POSITION_INDEPENDENT_CODE ON)

# The assets each single carries inside it (src/plugin/SingleAssets.h): the interface fonts and the
# translations; Loupe (group edison) also its audio scripts. Two variants, made at build time.
file(GLOB gl_single_fonts RELATIVE ${CMAKE_SOURCE_DIR}/assets CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/assets/fonts/*.ttf)
file(GLOB gl_single_po RELATIVE ${CMAKE_SOURCE_DIR}/assets CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/assets/i18n/*.po)
file(GLOB gl_single_scripts RELATIVE ${CMAKE_SOURCE_DIR}/assets CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/assets/scripts/audio/*)
set(gl_single_assets_common ${gl_single_fonts} ${gl_single_po} i18n/gridline.pot)
set(gl_single_assets_edison ${gl_single_assets_common} ${gl_single_scripts})
foreach(variant common edison)
  set(out ${CMAKE_BINARY_DIR}/generated/singles/PluginAssets_${variant}.cpp)
  set(deps "")
  foreach(f ${gl_single_assets_${variant}})
    list(APPEND deps ${CMAKE_SOURCE_DIR}/assets/${f})
  endforeach()
  string(REPLACE ";" "," files "${gl_single_assets_${variant}}")  # (cmd.exe keeps the backslash of an escaped semicolon)
  add_custom_command(OUTPUT ${out}
    COMMAND ${CMAKE_COMMAND} -DROOT=${CMAKE_SOURCE_DIR}/assets "-DFILES=${files}" -DOUT=${out}
            -DWORK=${CMAKE_BINARY_DIR}/generated/singles/assets-${variant} -P ${CMAKE_SOURCE_DIR}/cmake/EmbedPluginAssets.cmake
    DEPENDS ${deps} ${CMAKE_SOURCE_DIR}/cmake/EmbedPluginAssets.cmake
    COMMENT "Embedding the single plugins' assets (${variant})")
  add_library(gridline_single_assets_${variant} OBJECT EXCLUDE_FROM_ALL ${out})
  target_include_directories(gridline_single_assets_${variant} PRIVATE src)
  set_target_properties(gridline_single_assets_${variant} PROPERTIES POSITION_INDEPENDENT_CODE ON)
endforeach()

# The registry of one set of groups (shared by every single with the same groups).
function(gridline_single_registry out groups)
  list(SORT groups)
  list(REMOVE_DUPLICATES groups)
  string(JOIN "_" key ${groups})
  string(MD5 hash "${key}")
  string(SUBSTRING "${hash}" 0 10 hash)
  set(t gridline_single_reg_${hash})
  if(NOT TARGET ${t}_core)
    set(defs GRIDLINE_SINGLE_GROUPS)
    foreach(g ${groups})
      list(APPEND defs GL_GROUP_${g}=1)
    endforeach()
    add_library(${t}_core OBJECT EXCLUDE_FROM_ALL src/packs/Registry.cpp)
    target_link_libraries(${t}_core PRIVATE gridline_core)
    target_compile_options(${t}_core PRIVATE $<TARGET_PROPERTY:gridline_core,COMPILE_OPTIONS>)
    target_compile_definitions(${t}_core PRIVATE $<TARGET_PROPERTY:gridline_core,COMPILE_DEFINITIONS> ${defs})
    add_library(${t}_ui OBJECT EXCLUDE_FROM_ALL src/packs/RegistryUi.cpp)
    target_link_libraries(${t}_ui PRIVATE gridline_core imgui_core rtmidi gridline_sdl_headers)
    gridline_wait_for_sdl_headers(${t}_ui)
    target_compile_options(${t}_ui PRIVATE $<TARGET_PROPERTY:gridline_ui,COMPILE_OPTIONS>)
    target_compile_definitions(${t}_ui PRIVATE $<TARGET_PROPERTY:gridline_ui,COMPILE_DEFINITIONS> ${defs})
    set_target_properties(${t}_core ${t}_ui PROPERTIES POSITION_INDEPENDENT_CODE ON)
  endif()
  set(${out} ${t} PARENT_SCOPE)
endfunction()

# ---- one single: gridline_single(<type> <suite id> <suite name> <file> <groups...>) ----
set(GRIDLINE_SINGLE_TARGETS "")
set(GRIDLINE_SINGLE_SAMPLE_TARGETS "")
set(GRIDLINE_SINGLE_SAMPLE_FILES "")
function(gridline_single type suiteId suiteName file)
  set(groups ${ARGN})
  gridline_single_registry(reg "${groups}")
  set(idSrc ${CMAKE_BINARY_DIR}/generated/singles/${suiteId}/${file}.cpp)
  gridline_single_flp_source(${type} ${suiteId} flpSrc)
  gridline_single_wordmark_source(${type} "${groups}" markSrc)
  file(WRITE ${idSrc}.in "// Generated by cmake/GridlineSingles.cmake (K-484): the plugin this file holds.\n#include \"plugin/SingleIdentity.h\"\nnamespace gl::plugin {\nconst char* singleType() { return \"${type}\"; }\nconst char* singleSuite() { return \"${suiteId}\"; }\n}  // namespace gl::plugin\n${flpSrc}${markSrc}")
  configure_file(${idSrc}.in ${idSrc} COPYONLY)  # rewritten only when it changes
  set(base gridline_single_${suiteId}_${file})
  set(formats clap vst3)
  if(APPLE)
    list(APPEND formats au)
  endif()
  set(made "")
  set(files "")
  foreach(fmt ${formats})
    set(t ${base}_${fmt})
    if(fmt STREQUAL "au")
      # The Audio Unit's view factory is the one Objective-C class a host finds by name: each
      # single has its own, compiled in (no class is shared between two singles in one host).
      add_library(${t} MODULE EXCLUDE_FROM_ALL src/plugin/AuEntry.mm ${idSrc} $<TARGET_OBJECTS:gridline_single_common>)
      string(REPLACE " " "" suiteTag "${suiteName}")
      target_compile_definitions(${t} PRIVATE ${GRIDLINE_SINGLE_DEFS} GRIDLINE_AU_FACTORY=GridlineSuiteAUFactory
                                 GRIDLINE_AU_FACTORY_CLASS=GridlineAU_${suiteTag}_${file}_ViewFactory)
      target_link_libraries(${t} PRIVATE "-framework AudioToolbox")
    else()
      add_library(${t} MODULE EXCLUDE_FROM_ALL ${idSrc} $<TARGET_OBJECTS:gridline_single_entry_${fmt}> $<TARGET_OBJECTS:gridline_single_common>)
    endif()
    set(assets common)
    if("edison" IN_LIST groups)
      set(assets edison)
    endif()
    target_sources(${t} PRIVATE $<TARGET_OBJECTS:${reg}_core> $<TARGET_OBJECTS:${reg}_ui> $<TARGET_OBJECTS:gridline_single_shell> $<TARGET_OBJECTS:gridline_single_shell_core>
                   $<TARGET_OBJECTS:gridline_single_assets_${assets}> ${GRIDLINE_ICON_OBJS_NO_WORDMARKS})
    target_link_libraries(${t} PRIVATE gridline_ui_archive gridline_core imgui_core ${GRIDLINE_SINGLE_RTMIDI} ${CMAKE_DL_LIBS})
    target_include_directories(${t} PRIVATE src)
    target_compile_options(${t} PRIVATE ${GL_WARN})
    set_target_properties(${t} PROPERTIES PREFIX "" OUTPUT_NAME "${file}")
    if(fmt STREQUAL "clap")
      set(dir "${GRIDLINE_SINGLES_DIR}/CLAP/${suiteName}")
      set(bundle "${dir}/${file}.clap")
      set(exports clap_entry)
    elseif(fmt STREQUAL "au")
      set(dir "${GRIDLINE_SINGLES_DIR}/Components/${suiteName}")
      set(bundle "${dir}/${file}.component")
      set(exports GridlineSuiteAUFactory)
    else()
      set(dir "${GRIDLINE_SINGLES_DIR}/VST3/${suiteName}")
      set(bundle "${dir}/${file}.vst3")
      if(APPLE)
        set(exports GetPluginFactory bundleEntry bundleExit)
      elseif(WIN32)
        set(exports GetPluginFactory InitDll ExitDll)
      else()
        set(exports GetPluginFactory ModuleEntry ModuleExit)
      endif()
    endif()
    if(APPLE)
      target_link_libraries(${t} PRIVATE objc "-framework Cocoa" "-framework OpenGL")
      target_link_options(${t} PRIVATE "LINKER:-dead_strip")
      set_target_properties(${t} PROPERTIES SUFFIX "" LIBRARY_OUTPUT_DIRECTORY "${bundle}/Contents/MacOS")
      # Bundle identifiers per plugin: org.gridline.GridlineSuite.<File>.<clap|vst3|component>.
      if(suiteId STREQUAL "mini")
        set(idStem org.gridline.GridlineSuiteMini.${file})
      else()
        set(idStem org.gridline.GridlineSuite.${file})
      endif()
      if(fmt STREQUAL "au")
        set(id ${idStem}.component)
        math(EXPR auVersion "${PROJECT_VERSION_MAJOR} * 65536 + ${PROJECT_VERSION_MINOR} * 256 + ${PROJECT_VERSION_PATCH}")
        set(members ${CMAKE_BINARY_DIR}/generated/singles/${suiteId}/${file}.members.txt)
        file(WRITE ${members} "suite ${suiteId}\n${type}\n")
        add_dependencies(${t} gridline)
        add_custom_command(TARGET ${t} POST_BUILD
          COMMAND $<TARGET_FILE:gridline> suite-info ${suiteId} --plist "${bundle}/Contents/Info.plist" --name "${file}" --id ${id}
                  --exe "${file}" --version ${GRIDLINE_VERSION_NUMERIC} --min ${GL_MACOS_MIN} --factory GridlineSuiteAUFactory
                  --au-version ${auVersion} --members ${members}
          COMMENT "Writing the Audio Unit component of ${file}"
          VERBATIM)
      else()
        set(id ${idStem}.${fmt})
        file(WRITE "${bundle}/Contents/Info.plist"
             "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n<plist version=\"1.0\"><dict>\n<key>CFBundleDevelopmentRegion</key><string>English</string>\n<key>CFBundleName</key><string>${file}</string>\n<key>CFBundleDisplayName</key><string>${file}</string>\n<key>CFBundleExecutable</key><string>${file}</string>\n<key>CFBundleIdentifier</key><string>${id}</string>\n<key>CFBundleIconFile</key><string>Gridline</string>\n<key>CFBundleInfoDictionaryVersion</key><string>6.0</string>\n<key>CFBundlePackageType</key><string>BNDL</string>\n<key>CFBundleSignature</key><string>????</string>\n<key>CFBundleShortVersionString</key><string>${GRIDLINE_VERSION_NUMERIC}</string>\n<key>CFBundleVersion</key><string>${GRIDLINE_VERSION_NUMERIC}</string>\n<key>LSMinimumSystemVersion</key><string>${GL_MACOS_MIN}</string>\n<key>NSHighResolutionCapable</key><true/>\n</dict></plist>\n")
      endif()
      file(WRITE "${bundle}/Contents/PkgInfo" "BNDL????")
      set(list "")
      foreach(sym ${exports})
        string(APPEND list "_${sym}\n")
      endforeach()
      file(WRITE ${CMAKE_BINARY_DIR}/generated/${t}.exports "${list}")
      target_link_options(${t} PRIVATE "LINKER:-exported_symbols_list,${CMAKE_BINARY_DIR}/generated/${t}.exports")
      if(GRIDLINE_RELEASE_SYMBOLS)
        # K-798: a release's files carry neither the names of their local functions nor the map to the build's
        # object files, which only dsymutil reads (the macOS symbol files are the app's).
        target_link_options(${t} PRIVATE "LINKER:-x" "LINKER:-S")
      endif()
      add_custom_command(TARGET ${t} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${bundle}/Contents/Resources"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_SOURCE_DIR}/assets/icons/Gridline.icns "${bundle}/Contents/Resources/Gridline.icns"
        COMMAND touch "${bundle}"
        VERBATIM)
    elseif(WIN32)
      target_link_libraries(${t} PRIVATE OpenGL::GL)
      if(MSVC)
        # (no .pdb per file: no release ships them, and over 300 fill a release runner's disk)
        get_target_property(opts ${t} LINK_OPTIONS)
        if(opts)
          list(REMOVE_ITEM opts /DEBUG)
          set_target_properties(${t} PROPERTIES LINK_OPTIONS "${opts}")
        endif()
        target_link_options(${t} PRIVATE /OPT:REF /OPT:ICF)
      else()
        target_link_options(${t} PRIVATE "LINKER:--gc-sections")
      endif()
      if(fmt STREQUAL "clap")
        set_target_properties(${t} PROPERTIES SUFFIX ".clap" LIBRARY_OUTPUT_DIRECTORY "${dir}")
      else()
        set_target_properties(${t} PROPERTIES SUFFIX ".vst3" LIBRARY_OUTPUT_DIRECTORY "${bundle}/Contents/${GRIDLINE_LINUX_ARCH}")
      endif()
      set(def "EXPORTS\n")
      foreach(sym ${exports})
        string(APPEND def "    ${sym}\n")
      endforeach()
      file(WRITE ${CMAKE_BINARY_DIR}/generated/${t}.def "${def}")
      target_sources(${t} PRIVATE ${CMAKE_BINARY_DIR}/generated/${t}.def)
    else()
      if(fmt STREQUAL "clap")
        set_target_properties(${t} PROPERTIES SUFFIX ".clap" LIBRARY_OUTPUT_DIRECTORY "${dir}")
      else()
        set_target_properties(${t} PROPERTIES SUFFIX ".so" LIBRARY_OUTPUT_DIRECTORY "${bundle}/Contents/${GRIDLINE_LINUX_ARCH}")
      endif()
      set(list "{\n  global:\n")
      foreach(sym ${exports})
        string(APPEND list "    ${sym};\n")
      endforeach()
      string(APPEND list "  local: *;\n};\n")
      file(WRITE ${CMAKE_BINARY_DIR}/generated/${t}.map "${list}")
      target_link_options(${t} PRIVATE "LINKER:--version-script=${CMAKE_BINARY_DIR}/generated/${t}.map" "LINKER:-Bsymbolic"
                          "LINKER:--gc-sections"
                          # only the libraries it uses (k484_singles_alone: system libraries only)
                          "LINKER:--as-needed" ${GRIDLINE_SINGLE_LINK})
      if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT CMAKE_CXX_FLAGS MATCHES "fsanitize")
        target_link_options(${t} PRIVATE "LINKER:-z,defs")  # (GridlinePlugins.cmake)
      endif()
      target_link_libraries(${t} PRIVATE OpenGL::GL)
      if(X11_FOUND)
        target_link_libraries(${t} PRIVATE gridline_x11)
      endif()
      # K-798: a release's own files come without line tables (they would be over ten times as large, and all of
      # them fit neither the runner's disk nor a release file). Their function names stay.
      if(GRIDLINE_RELEASE_SYMBOLS)
        target_link_options(${t} PRIVATE "LINKER:-S")
      endif()
    endif()
    list(APPEND made ${t})
    if(NOT fmt STREQUAL "au")  # (Audio Units are found by their codes, not a path)
      list(APPEND files "${bundle}")
    endif()
  endforeach()
  # The same registry, decoders and shell engine in a test program: what the file still opens
  # (tests/test_k484_single_parts.cpp).
  if(GL_TESTS AND type IN_LIST GRIDLINE_SINGLES_PARTS)
    set(pt gridline_tests_k484_single_parts_${file})
    add_executable(${pt} tests/test_k484_single_parts.cpp ${idSrc} $<TARGET_OBJECTS:${reg}_core> $<TARGET_OBJECTS:gridline_single_shell_core>)
    target_link_libraries(${pt} PRIVATE gridline_core)
    target_include_directories(${pt} PRIVATE tests src)
    target_compile_options(${pt} PRIVATE ${GL_WARN})
    add_test(NAME k484_single_parts_${file} COMMAND ${pt} WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k484_single_parts_${file} PROPERTIES ENVIRONMENT "GRIDLINE_NO_UPDATE_CHECK=1" TIMEOUT 120)
  endif()
  add_custom_target(${base} DEPENDS ${made})
  set_property(GLOBAL APPEND PROPERTY GRIDLINE_SINGLE_MODULES ${made})
  set(GRIDLINE_SINGLE_TARGETS ${GRIDLINE_SINGLE_TARGETS} ${base} PARENT_SCOPE)
  if(type IN_LIST GRIDLINE_SINGLES_SAMPLE)
    set(GRIDLINE_SINGLE_SAMPLE_TARGETS ${GRIDLINE_SINGLE_SAMPLE_TARGETS} ${base} PARENT_SCOPE)
    set(GRIDLINE_SINGLE_SAMPLE_FILES ${GRIDLINE_SINGLE_SAMPLE_FILES} ${files} PARENT_SCOPE)
  endif()
endfunction()

# ---- the wordmarks each single carries (src/app/icons/Wordmark.h) ----
# Its own and the two suite logos, and every other plugin's mark colour; a plugin that hosts any built-in, or makes
# others itself, carries them all.
include(${CMAKE_SOURCE_DIR}/cmake/EmbedWordmarks.cmake)
file(GLOB gl_wordmark_svgs CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/assets/wordmarks/*.svg)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${gl_wordmark_svgs})
function(gridline_single_wordmark_source type groups out)
  list(LENGTH groups n)
  set(whole ${gl_wordmark_svgs})
  set(colours "")
  if(n EQUAL 1)
    set(marks ${CMAKE_SOURCE_DIR}/assets/wordmarks)
    string(REGEX REPLACE "^gl\\." "" stem "${type}")
    set(whole ${marks}/_suite.svg ${marks}/_suite-mini.svg ${marks}/${stem}.svg)
    set(colours ${gl_wordmark_svgs})
    list(REMOVE_ITEM colours ${whole})
  endif()
  gridline_wordmarks_source("${whole}" src ${colours})
  set(${out} "#include \"app/icons/Wordmark.h\"\n${src}" PARENT_SCOPE)
endfunction()

# ---- the FL preset decoders each single keeps (src/packs/singles.decoders, core/flp/FlpSingles.h) ----
set(gl_flp_fn_Effects registerEffectDecoders)
set(gl_flp_fn_Generators registerGeneratorDecoders)
set(gl_flp_fn_Effects2 registerEffectDecoders2)
set(gl_flp_fn_Generators2 registerGeneratorDecoders2)
set(gl_flp_fn_Decoders3 registerDecoders3)
set(gl_flp_fn_Decoders4 registerDecoders4)
set(gl_flp_fn_J22 registerDecodersJ22)
set(gl_flp_fn_J33 registerDecodersJ33)
set(gl_flp_fn_Wrapper registerWrapperDecoder)
set(gl_flp_all_families Effects Generators Effects2 Generators2 Decoders3 Decoders4 J22 J33 Wrapper)
file(STRINGS ${CMAKE_SOURCE_DIR}/src/packs/singles.decoders gl_flp_lines)
foreach(line IN LISTS gl_flp_lines)
  if(line MATCHES "^#" OR line STREQUAL "")
    continue()
  endif()
  string(REPLACE "\t" ";" f "${line}")
  list(LENGTH f n)
  if(NOT n EQUAL 3)
    message(FATAL_ERROR "singles.decoders: expected 3 tab-separated fields: ${line}")
  endif()
  list(GET f 0 ftype)
  list(GET f 1 ffam)
  list(GET f 2 fnames)
  set(gl_flp_fam_${ftype} "${ffam}")
  set(gl_flp_names_${ftype} "${fnames}")
endforeach()

# The decoders() of one single (into its identity source): its families in table order, then only
# its names (none of this for the plugins that keep the whole table).
function(gridline_single_flp_source type suiteId out)
  set(fam "${gl_flp_fam_${type}}")
  if(fam STREQUAL "")
    message(FATAL_ERROR "singles.decoders has no line for ${type} (gridline suite-info --flp src/packs/singles.manifest)")
  endif()
  set(calls "")
  if(fam STREQUAL "all")
    set(fams ${gl_flp_all_families})
  else()
    string(REPLACE "," ";" fams "${fam}")
  endif()
  foreach(x ${gl_flp_all_families})
    if(x IN_LIST fams)
      string(APPEND calls "    ${gl_flp_fn_${x}}(m);\n")
    endif()
  endforeach()
  # the types core/PluginStandIn.h opens in place of a missing plugin (Plasma, Tideline, Suite Mini), and
  # the plugins that host any of them
  set(standIn nullptr)
  if(fam STREQUAL "all" OR type MATCHES "^gl\\.(plasma|tideline)$" OR suiteId STREQUAL "mini")
    set(standIn "&standInForWrapped")
  endif()
  set(keep "")
  if(NOT fam STREQUAL "all")
    string(REPLACE "|" ";" names "${gl_flp_names_${type}}")
    set(arr "")
    foreach(nm ${names})
      string(REPLACE "\\" "\\\\" nm "${nm}")
      string(REPLACE "\"" "\\\"" nm "${nm}")
      string(APPEND arr "\"${nm}\", ")
    endforeach()
    string(APPEND keep "    static const char* const kKeep[] = {${arr}};\n")
    string(APPEND keep "    for (auto it = m.begin(); it != m.end();) {\n")
    string(APPEND keep "      bool k = false;\n      for (const char* n : kKeep) k = k || it->first == n;\n")
    string(APPEND keep "      it = k ? std::next(it) : m.erase(it);\n    }\n")
  endif()
  set(${out} "#include <iterator>\n#include \"core/flp/Flp.h\"\n#include \"core/flp/FlpJ22.h\"\n#include \"core/flp/FlpWrapper.h\"\nnamespace gl::flp {\n// The FL preset decoders this file keeps (src/packs/singles.decoders): it stands in for FlpDecoderTable.cpp.\nstd::map<std::string, PluginDecoder>& decoders() {\n  static std::map<std::string, PluginDecoder> d = [] {\n    std::map<std::string, PluginDecoder> m;\n${calls}${keep}    return m;\n  }();\n  return d;\n}\n// It hosts no plugins; only a stand-in for a missing one reads that plugin's saved settings.\nconst WrapperHosting* wrapperHosting() { return nullptr; }\nWrapperStandIn wrapperStandIn() { return ${standIn}; }\n}  // namespace gl::flp\n" PARENT_SCOPE)
endfunction()

# ---- every line of the manifest ----
file(STRINGS ${GRIDLINE_SINGLES_MANIFEST} gl_manifest_lines)
foreach(line IN LISTS gl_manifest_lines)
  string(REGEX REPLACE "#.*" "" line "${line}")
  string(STRIP "${line}" line)
  if(line STREQUAL "")
    continue()
  endif()
  string(REGEX REPLACE "[ \t]+" ";" f "${line}")
  list(LENGTH f n)
  if(NOT n EQUAL 5)
    message(FATAL_ERROR "singles.manifest: expected 5 fields: ${line}")
  endif()
  list(GET f 0 type)
  list(GET f 1 sid)
  list(GET f 2 group)
  list(GET f 3 file)
  list(GET f 4 uses)
  if(sid STREQUAL "mini")
    set(sname "Gridline Suite Mini")
  else()
    set(sname "Gridline Suite")
  endif()
  set(groups ${group})
  if(uses STREQUAL "all")
    set(groups ${GRIDLINE_ALL_GROUPS})
    list(REMOVE_ITEM groups hosted)
  elseif(NOT uses STREQUAL "-")
    string(REPLACE "," ";" u "${uses}")
    list(APPEND groups ${u})
  endif()
  gridline_single(${type} ${sid} "${sname}" ${file} ${groups})
endforeach()

add_custom_target(gridline_singles DEPENDS ${GRIDLINE_SINGLE_TARGETS})
if(NOT GL_TESTS)  # (the default build makes some of them for the tests only)
  return()
endif()
add_custom_target(gridline_singles_sample ALL DEPENDS ${GRIDLINE_SINGLE_SAMPLE_TARGETS})

# The sample singles through Gridline's own plugin host, against the one-bundle suites.
string(JOIN "|" gl_single_sample_files ${GRIDLINE_SINGLE_SAMPLE_FILES})
add_executable(gridline_tests_k484_singles tests/test_k484_singles.cpp)
target_link_libraries(gridline_tests_k484_singles PRIVATE gridline_core)
target_include_directories(gridline_tests_k484_singles PRIVATE tests)
target_compile_options(gridline_tests_k484_singles PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_k484_singles PRIVATE "GRIDLINE_SINGLES_FILES=\"${gl_single_sample_files}\""
                           GRIDLINE_SUITE_CLAP="${GRIDLINE_PLUGIN_DIR}/Gridline Suite.clap" GRIDLINE_SUITE_VST3="${GRIDLINE_PLUGIN_DIR}/Gridline Suite.vst3"
                           GRIDLINE_MINI_CLAP="${GRIDLINE_PLUGIN_DIR}/Gridline Suite Mini.clap"
                           GRIDLINE_MINI_VST3="${GRIDLINE_PLUGIN_DIR}/Gridline Suite Mini.vst3"
                           GRIDLINE_SOURCE_ASSETS_DIR="${CMAKE_SOURCE_DIR}/assets")
add_dependencies(gridline_tests_k484_singles gridline_singles_sample gridline_suite_gridline gridline_suite_mini)
if(NOT APPLE AND NOT WIN32 AND X11_FOUND)  # the editors open in an X11 window of the test (no offscreen parent there)
  target_link_libraries(gridline_tests_k484_singles PRIVATE X11::X11)
  target_compile_definitions(gridline_tests_k484_singles PRIVATE GL_TEST_X11)
endif()
add_test(NAME k484_singles COMMAND gridline_tests_k484_singles WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k484_singles PROPERTIES ENVIRONMENT "GRIDLINE_NO_UPDATE_CHECK=1" TIMEOUT 900 RESOURCE_LOCK plugin_window)  # (K-810)

# A single works on its own: copied into an empty folder, loaded and played from there with an empty
# cache, needing only system libraries (tests/test_k484_singles_alone.cpp).
set(gl_alone_files "${GRIDLINE_SINGLES_DIR}/CLAP/Gridline Suite/Plasma.clap|${GRIDLINE_SINGLES_DIR}/VST3/Gridline Suite/Reverb.vst3|${GRIDLINE_SINGLES_DIR}/CLAP/Gridline Suite Mini/Trim.clap")
add_executable(gridline_tests_k484_singles_alone tests/test_k484_singles_alone.cpp)
target_link_libraries(gridline_tests_k484_singles_alone PRIVATE gridline_core)
target_include_directories(gridline_tests_k484_singles_alone PRIVATE tests)
target_compile_options(gridline_tests_k484_singles_alone PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_k484_singles_alone PRIVATE "GRIDLINE_SINGLES_ALONE=\"${gl_alone_files}\""
                           GRIDLINE_PLUGIN_DIR="${GRIDLINE_PLUGIN_DIR}"
                           "GRIDLINE_SUITE_BUNDLES=\"${GRIDLINE_PLUGIN_DIR}/Gridline Suite.clap|${GRIDLINE_PLUGIN_DIR}/Gridline Suite.vst3|${GRIDLINE_PLUGIN_DIR}/Gridline Suite Mini.clap|${GRIDLINE_PLUGIN_DIR}/Gridline Suite Mini.vst3\"")
add_dependencies(gridline_tests_k484_singles_alone gridline_singles_sample gridline_suite_gridline gridline_suite_mini)
add_test(NAME k484_singles_alone COMMAND gridline_tests_k484_singles_alone WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k484_singles_alone PROPERTIES ENVIRONMENT "GRIDLINE_NO_UPDATE_CHECK=1" TIMEOUT 300)

# K-308: two plugin files of this build in two formats share no Objective-C class (macOS).
if(APPLE)
  add_executable(gridline_tests_k308_objc tests/test_k308_objc_classes.mm)
  target_link_libraries(gridline_tests_k308_objc PRIVATE gridline_core "-framework AppKit" "-framework AudioToolbox")
  target_include_directories(gridline_tests_k308_objc PRIVATE tests src)
  target_compile_options(gridline_tests_k308_objc PRIVATE ${GL_WARN})
  target_compile_definitions(gridline_tests_k308_objc PRIVATE GRIDLINE_SINGLES_DIR="${GRIDLINE_SINGLES_DIR}")
  add_dependencies(gridline_tests_k308_objc gridline_singles_sample)
  add_test(NAME k308_objc_classes COMMAND gridline_tests_k308_objc WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  set_tests_properties(k308_objc_classes PROPERTIES ENVIRONMENT "GRIDLINE_NO_UPDATE_CHECK=1" TIMEOUT 600)
endif()

# Linux and BSD: the pick-your-plugins .run made from these plugin files installs exactly the picked
# files, which then load on their own; changing picks and uninstalling leave exactly what they should.
if(NOT APPLE AND NOT WIN32 AND Python3_Interpreter_FOUND)
  add_test(NAME k484_run_real COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tools/release/suite-installer.py --real-run-test
           ${GRIDLINE_SINGLES_DIR} $<TARGET_FILE:gridline> $<TARGET_FILE:gridline_tests_k484_singles_alone> WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  set_tests_properties(k484_run_real PROPERTIES ENVIRONMENT "GRIDLINE_NO_UPDATE_CHECK=1" TIMEOUT 900)
endif()

# The sample singles stay lean: no workstation code, no other pack's plugins, and (Linux x86_64,
# GCC Release) under a size budget per file, stripped. Budgets in MB; 0 = only reported elsewhere.
if(NOT APPLE AND NOT WIN32 AND CMAKE_NM AND CMAKE_STRIP)
  set(gl_budgets OFF)
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64" AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU"
     AND CMAKE_BUILD_TYPE STREQUAL "Release")
    set(gl_budgets ON)
  endif()
  set(gl_other_packs plasma,seltmann,edison,modulation,synths,samplers,dynamics,spectral,models)
  # Code of other plugins that once came along unseen: the built-in editors (named by start-up objects) and the
  # built-in samplers' preparation (with Seltmann's analysis), the stand-ins (Serum's reader), Plasma's model.
  set(gl_no_builtin "gl::(anonymous namespace)::editorBitcrush(,gl::(anonymous namespace)::editorClipper(,gl::(anonymous namespace)::editorFpc(,gl::prepareBuiltinAux(,gl::packs::seltmann::requestAnalysis(")
  set(gl_no_standin "gl::standin::makeStandIn(,gl::packs::plasma::serum::runImporter(")
  set(gl_no_plasma "gl::packs::plasma::modelToData,gl::packs::plasma::dataForPreset(")
  # the plugin formats and the scan (JunctionFX keeps them: its stage's add menu lists installed plugins)
  set(gl_no_hosting "gl::host::findFormat(,gl::host::lv2Format(,gl::host::vst3Format(")
  set(gl_lean "")
  # target | own code | budget MB | packs it must not hold | other code it must not hold
  foreach(c "gridline_single_gridline_Mute_clap|gl::packs::utility::|17.5|${gl_other_packs},mini|${gl_no_builtin},${gl_no_standin},${gl_no_plasma},${gl_no_hosting}"
            "gridline_single_mini_Trim_clap|gl::packs::mini::|17|${gl_other_packs},utility|${gl_no_builtin},${gl_no_hosting}"
            "gridline_single_gridline_Plasma_clap|gl::packs::plasma::createGenerator(|19.5|seltmann,edison,modulation,synths,samplers,dynamics,spectral,models,mini,utility|${gl_no_builtin},${gl_no_hosting}"
            "gridline_single_gridline_Reverb_clap|gl::createEffectW5(|21|${gl_other_packs},mini,utility|${gl_no_standin},${gl_no_plasma},${gl_no_hosting}"
            "gridline_single_gridline_Sampler_clap|gl::createGeneratorW1(|20|${gl_other_packs},mini,utility|${gl_no_standin},${gl_no_plasma},${gl_no_hosting}"
            "gridline_single_gridline_JunctionFX_clap|gl::packs::modulation::createEffect(|46|-|-")
    string(REPLACE "|" ";" f "${c}")
    list(GET f 0 tgt)
    if(NOT TARGET ${tgt})
      continue()
    endif()
    list(GET f 1 own)
    list(GET f 2 budget)
    list(GET f 3 others)
    list(GET f 4 code)
    if(NOT gl_budgets)
      set(budget 0)
    endif()
    list(APPEND gl_lean "$<TARGET_FILE:${tgt}>|${own}|${budget}|${others}|${code}")
  endforeach()
  string(JOIN "@" gl_lean_arg ${gl_lean})  # one argument through ctest ("@" between checks)
  add_test(NAME k484_singles_lean COMMAND ${CMAKE_COMMAND} -DNM=${CMAKE_NM} -DSTRIP=${CMAKE_STRIP}
           -DWORK=${CMAKE_BINARY_DIR}/k484-lean "-DCHECKS=${gl_lean_arg}" -P ${CMAKE_SOURCE_DIR}/tests/k484_singles_lean.cmake)
endif()

# The app downloads only the plugins a person ticks, straight out of the release's zips
# (core/SuiteDownload.h): offline, with made-up zips and a fake server; hostile zips and a fuzz pass.
add_executable(gridline_tests_k484_suite_download tests/test_k484_suite_download.cpp)
target_link_libraries(gridline_tests_k484_suite_download PRIVATE gridline_core)
target_include_directories(gridline_tests_k484_suite_download PRIVATE tests src)
target_compile_options(gridline_tests_k484_suite_download PRIVATE ${GL_WARN})
add_test(NAME k484_suite_download COMMAND gridline_tests_k484_suite_download WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k484_suite_download PROPERTIES ENVIRONMENT "GRIDLINE_NO_UPDATE_CHECK=1" TIMEOUT 300)

# The plugins Gridline installs for other programs (core/SuiteInstall.h), end to end against a
# local stand-in for the release: the receipt, older one-file copies set aside, updates, system
# copies left alone, removal.
add_executable(gridline_tests_k484_suite_install tests/test_k484_suite_install.cpp)
target_link_libraries(gridline_tests_k484_suite_install PRIVATE gridline_core)
target_include_directories(gridline_tests_k484_suite_install PRIVATE tests src)
target_compile_options(gridline_tests_k484_suite_install PRIVATE ${GL_WARN})
add_test(NAME k484_suite_install COMMAND gridline_tests_k484_suite_install WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k484_suite_install PROPERTIES ENVIRONMENT "GRIDLINE_NO_UPDATE_CHECK=1" TIMEOUT 300)
# The same as on a Mac, where every plugin is a folder: only what system this is comes from the test (the linker sends
# the calls of update::currentTarget() to it). Linux: its linkers have --wrap.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  add_executable(gridline_tests_k484_suite_install_bundles tests/test_k484_suite_install.cpp)
  target_link_libraries(gridline_tests_k484_suite_install_bundles PRIVATE gridline_core)
  target_include_directories(gridline_tests_k484_suite_install_bundles PRIVATE tests src)
  target_compile_options(gridline_tests_k484_suite_install_bundles PRIVATE ${GL_WARN})
  target_compile_definitions(gridline_tests_k484_suite_install_bundles PRIVATE GRIDLINE_TEST_AS_MACOS)
  target_link_options(gridline_tests_k484_suite_install_bundles PRIVATE "LINKER:--wrap=_ZN2gl6update13currentTargetEv")
  add_test(NAME k484_suite_install_bundles COMMAND gridline_tests_k484_suite_install_bundles WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  set_tests_properties(k484_suite_install_bundles PROPERTIES ENVIRONMENT "GRIDLINE_NO_UPDATE_CHECK=1" TIMEOUT 300)
endif()
