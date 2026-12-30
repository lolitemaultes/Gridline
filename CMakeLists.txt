cmake_minimum_required(VERSION 3.16)
project(gridline VERSION 0.7.9 LANGUAGES C CXX)
# Prerelease label: "beta.1" makes this Gridline 0.7.0-beta.1 (published as a GitHub pre-release);
# empty ("") for a release. The version is set only here (cmake/GridlineVersion.cmake, docs/releasing.md).
set(GRIDLINE_VERSION_PRE "")
include(cmake/GridlineVersion.cmake)
gridline_version_forms(${PROJECT_VERSION} "${GRIDLINE_VERSION_PRE}" GRIDLINE_VERSION)

# Gridline — clean-room DAW. Native Linux target (also builds on macOS for development).
#   cmake -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j
#   ctest --test-dir build
#   ./build/gridline-app
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# ---- compilers and platforms ----
# Warning sets: GL_WARN (strict: -Wall -Wextra -Wpedantic), GL_WARN_LOOSE (no -Wpedantic; the
# interface code), GL_NOWARN (vendored code). GRIDLINE_WERROR=ON turns warnings into errors (CI).
option(GRIDLINE_WERROR "Treat compiler warnings as errors" OFF)
if(MSVC)
  # /W3 is MSVC's counterpart of -Wall -Wextra; the implicit narrowing conversions (C4244, C4267,
  # C4305) are what GCC/Clang leave to -Wconversion, which Gridline does not enable either.
  set(GL_WARN /W3 /wd4244 /wd4267 /wd4305 /wd4996 /wd4146 /wd4018 /wd4389)
  set(GL_WARN_LOOSE ${GL_WARN})
  set(GL_NOWARN /W0)
  if(GRIDLINE_WERROR)
    list(APPEND GL_WARN /WX)
    list(APPEND GL_WARN_LOOSE /WX)
  endif()
  # UTF-8 sources and narrow strings, standard conformance, large objects, <cmath> constants,
  # no min/max macros from <windows.h>.
  add_compile_options(/utf-8 /permissive- /Zc:__cplusplus /Zc:preprocessor /bigobj /EHsc)
  # <math.h> first everywhere: its M_PI (_USE_MATH_DEFINES) and SDL's fallback definition would
  # otherwise collide (C4005) depending on the include order.
  add_compile_options(/FImath.h)
  # Headers of vendored libraries (SYSTEM include folders) are not Gridline's warnings.
  add_compile_options(/external:W0)
  add_compile_definitions(_USE_MATH_DEFINES NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE
                          _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_WARNINGS _WINSOCK_DEPRECATED_NO_WARNINGS)
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  # The main thread gets 8 MB of stack like on Linux and macOS (Windows default: 1 MB); some
  # tests and the offline renderer keep large buffers on the stack.
  string(APPEND CMAKE_EXE_LINKER_FLAGS " /STACK:8388608")
else()
  set(GL_WARN -Wall -Wextra -Wpedantic)
  # Identical audio on every CPU: GCC fuses a*b+c into one rounding (FMA) wherever the CPU has it
  # (aarch64, and x86 with -march), unlike Clang and MSVC; the reference captures expect
  # separate roundings.
  if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    add_compile_options(-ffp-contract=off)
  endif()
  # musl gives the main thread of a program 8 MB but other threads 128 KB unless the program
  # asks for more; this sets the default (glibc ignores it and uses the stack limit).
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    string(APPEND CMAKE_EXE_LINKER_FLAGS " -Wl,-z,stack-size=8388608")
  endif()
  set(GL_WARN_LOOSE -Wall -Wextra)
  set(GL_NOWARN -w)
  if(GRIDLINE_WERROR)
    list(APPEND GL_WARN -Werror)
    list(APPEND GL_WARN_LOOSE -Werror)
  endif()
  if(WIN32)  # MinGW / clang (GNU driver) on Windows
    add_compile_definitions(_USE_MATH_DEFINES NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)
  endif()
endif()
if(WIN32)
  # gridline-app has its own WinMain (src/app/main.cpp); Windows 10 APIs (GetDpiForWindow, ...).
  add_compile_definitions(SDL_MAIN_HANDLED _WIN32_WINNT=0x0A00 WINVER=0x0A00)
endif()
if(CMAKE_SYSTEM_NAME MATCHES "BSD|DragonFly")
  # The BSDs use the Linux plugin conventions (VST3 bundle layout, X11 editors). The vendored
  # VST3 SDK headers (kept unmodified) only know Windows, Linux and macOS: let them take their
  # Linux branch. Nothing else in the tree or the system headers tests __gnu_linux__.
  add_compile_definitions(__gnu_linux__=1)
  if(CMAKE_SYSTEM_NAME STREQUAL "NetBSD")
    # The full NetBSD API with strict -std=c++17 (LLONG_MAX in <limits.h>, ...).
    add_compile_definitions(_NETBSD_SOURCE)
  endif()
  # Ports / pkgsrc / X11 install headers and libraries outside the compiler's default paths.
  foreach(_pfx /usr/local /usr/pkg /usr/X11R6 /usr/X11R7)
    if(EXISTS ${_pfx}/include)
      include_directories(SYSTEM ${_pfx}/include)
      link_directories(${_pfx}/lib)
      list(APPEND CMAKE_PREFIX_PATH ${_pfx})
    endif()
  endforeach()
endif()
# VST3 bundle architecture folder (Contents/<folder>/): <arch>-win on Windows, <arch>-linux on
# Linux and the BSDs (which use the Linux layout). Matches vst3::bundleArchFolder().
if(WIN32)
  if(CMAKE_SYSTEM_PROCESSOR MATCHES "ARM64|arm64|aarch64")
    set(GRIDLINE_VST3_ARCH arm64-win)
  elseif(CMAKE_SIZEOF_VOID_P EQUAL 4)
    set(GRIDLINE_VST3_ARCH x86-win)
  else()
    set(GRIDLINE_VST3_ARCH x86_64-win)
  endif()
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
  set(GRIDLINE_VST3_ARCH aarch64-linux)
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "amd64|AMD64|x86_64")
  set(GRIDLINE_VST3_ARCH x86_64-linux)
else()
  set(GRIDLINE_VST3_ARCH ${CMAKE_SYSTEM_PROCESSOR}-linux)
endif()
# Oldest macOS the bundles declare (Info.plist): the deployment target when one is set
# (universal builds: 11.0, the first with Apple Silicon), else 10.15.
if(CMAKE_OSX_DEPLOYMENT_TARGET)
  set(GL_MACOS_MIN ${CMAKE_OSX_DEPLOYMENT_TARGET})
else()
  set(GL_MACOS_MIN 10.15)
endif()
# Builds run from the build tree find assets/ in the source tree (a compiled-in fallback path);
# release packages turn this off so no build machine path ends up in the programs.
option(GRIDLINE_DEV_ASSETS "Fall back to the source tree's assets/ folder (development builds)" ON)
# K-112: developer commands switched on by the ui.layoutDev setting or --layout-dev (development
# builds only; release packages, GRIDLINE_DEV_ASSETS=OFF, leave the switch out). K-329: every layout
# people see (Studio, Clips, Smooth, Tracker) is the same in both kinds of build.
option(GRIDLINE_DEV_LAYOUTS "Allow the developer layout commands (ui.layoutDev, --layout-dev)" ${GRIDLINE_DEV_ASSETS})
if(GRIDLINE_DEV_LAYOUTS)  # read by this file only
  set_source_files_properties(src/core/LayoutPreset.cpp PROPERTIES COMPILE_DEFINITIONS GRIDLINE_DEV_LAYOUTS=1)
endif()
# GUI tests (the off-screen app runs) need a display; headless CI runners turn them off.
option(GRIDLINE_GUI_TESTS "Register the tests that open (hidden) application windows" ON)

# ---- core + engine (no UI dependencies) ----
# Plugin packs (src/packs/<pack>/): *_info/*_dsp go into the core library, *_ui into the app.
# K-39: crash reports walk the frame chain (Linux and the BSDs drop it otherwise; macOS and Windows keep or
# do not need it). Release builds add symbol files with GRIDLINE_RELEASE_SYMBOLS: line tables only, the code
# is the same, and tools/crash_symbolize.py turns a crash code into functions and lines with them.
option(GRIDLINE_RELEASE_SYMBOLS "Debug line tables in a release build, for the per-release symbol files" OFF)
if(NOT MSVC AND UNIX AND NOT APPLE)
  add_compile_options(-fno-omit-frame-pointer)
endif()
if(GRIDLINE_RELEASE_SYMBOLS)
  if(MSVC)
    add_compile_options(/Z7)
    add_link_options(/DEBUG /OPT:REF /OPT:ICF)
  elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    add_compile_options(-gline-tables-only)
  else()
    add_compile_options(-g1)
  endif()
endif()
file(GLOB GRIDLINE_CORE_SRC CONFIGURE_DEPENDS src/core/*.cpp src/core/flp/*.cpp src/core/surfaces/*.cpp src/engine/*.cpp src/engine/pitch/*.cpp src/engine/stems/*.cpp src/packs/Registry.cpp
     src/packs/*/*_info.cpp src/packs/*/*_dsp.cpp src/packs/samplers/sf2/*.cpp src/host/*.cpp src/host/*/*.cpp)
# Plugin hosting on macOS: Audio Units, Cocoa plugin views, sandbox windows (Objective-C++).
if(APPLE)
  # OBJC too: with only OBJCXX enabled, CMake would build plain Objective-C files (.m, e.g. the
  # bundled SDL2's) as Objective-C++ with the C++ standard flag.
  enable_language(OBJC)
  enable_language(OBJCXX)
  set(CMAKE_OBJCXX_STANDARD 17)
  set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)
  # Sanitizer builds (-DCMAKE_CXX_FLAGS="-fsanitize=…"): instrument the
  # Objective-C++ sources too. Mixing instrumented and uninstrumented code
  # that share std::vector makes ASan report false container overflows.
  if(CMAKE_CXX_FLAGS MATCHES "-fsanitize" AND NOT CMAKE_OBJCXX_FLAGS MATCHES "-fsanitize")
    string(APPEND CMAKE_OBJCXX_FLAGS " ${CMAKE_CXX_FLAGS}")
  endif()
  file(GLOB GRIDLINE_CORE_MM CONFIGURE_DEPENDS src/host/*/*.mm)
  list(APPEND GRIDLINE_CORE_SRC ${GRIDLINE_CORE_MM})
endif()
# Steinberg VST 3 SDK interfaces (MIT, vendored unmodified): the two sources that
# define FUnknown helpers and the core interface ids. Built without our warnings.
add_library(vst3_pluginterfaces STATIC third_party/vst3/pluginterfaces/base/funknown.cpp
                                       third_party/vst3/pluginterfaces/base/coreiids.cpp)
target_include_directories(vst3_pluginterfaces SYSTEM PUBLIC third_party/vst3)
target_compile_options(vst3_pluginterfaces PRIVATE ${GL_NOWARN})
set_target_properties(vst3_pluginterfaces PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(APPLE)
  target_link_libraries(vst3_pluginterfaces PUBLIC "-framework CoreFoundation")
endif()
# Lua 5.4 (MIT, vendored; one patch in lstrlib.c, see third_party/lua/README.gridline.md): the script
# engine (J-24). Compiled as C++ so script errors unwind with exceptions; no
# io / os / package / debug libraries (left out of the tree). A fixed hash seed
# keeps table iteration order the same on every run (deterministic scripts).
file(GLOB GRIDLINE_LUA_SRC CONFIGURE_DEPENDS third_party/lua/src/*.c)
set_source_files_properties(${GRIDLINE_LUA_SRC} PROPERTIES LANGUAGE CXX)
add_library(gridline_lua STATIC ${GRIDLINE_LUA_SRC})
target_include_directories(gridline_lua SYSTEM PUBLIC third_party)
target_compile_definitions(gridline_lua PRIVATE LUA_USER_H="gridline_lua_user.h")
target_include_directories(gridline_lua PRIVATE third_party/lua)
target_compile_options(gridline_lua PRIVATE ${GL_NOWARN})
set_target_properties(gridline_lua PROPERTIES POSITION_INDEPENDENT_CODE ON LINKER_LANGUAGE CXX)
# SC-07: the MCP server serves docs/scripting.md as a resource; it is compiled
# in (regenerated when the document changes).
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/docs/scripting.md)
file(READ ${CMAKE_SOURCE_DIR}/docs/scripting.md GRIDLINE_SCRIPTING_DOC_RAW)
# Adjacent raw-string pieces of at most 8000 bytes: MSVC limits a single literal piece to 16 KB.
string(LENGTH "${GRIDLINE_SCRIPTING_DOC_RAW}" _docLen)
set(GRIDLINE_SCRIPTING_DOC "")
set(_docPos 0)
while(_docPos LESS _docLen)
  string(SUBSTRING "${GRIDLINE_SCRIPTING_DOC_RAW}" ${_docPos} 8000 _docPiece)
  string(APPEND GRIDLINE_SCRIPTING_DOC "R\"GLDOC(${_docPiece})GLDOC\"\n      ")
  math(EXPR _docPos "${_docPos} + 8000")
endwhile()
file(WRITE ${CMAKE_BINARY_DIR}/generated/McpDocs.cpp.in
     "// Generated from docs/scripting.md by CMakeLists.txt (SC-07). Do not edit.\nnamespace gl::mcp {\nconst char* scriptingReferenceText() {\n  return @GRIDLINE_SCRIPTING_DOC@;\n}\n}  // namespace gl::mcp\n")
configure_file(${CMAKE_BINARY_DIR}/generated/McpDocs.cpp.in ${CMAKE_BINARY_DIR}/generated/McpDocs.cpp @ONLY)
if(NOT MSVC)
  set_source_files_properties(${CMAKE_BINARY_DIR}/generated/McpDocs.cpp PROPERTIES COMPILE_OPTIONS "-Wno-overlength-strings")
endif()
list(APPEND GRIDLINE_CORE_SRC ${CMAKE_BINARY_DIR}/generated/McpDocs.cpp)
# J-135: the demo song "Gridline" (assets/demo/Gridline.gridline.json, made by tools/make_demo_song.py)
# is compiled in as bytes, so every program and package opens it without looking for files.
set(GRIDLINE_DEMO_JSON ${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${GRIDLINE_DEMO_JSON} ${CMAKE_SOURCE_DIR}/cmake/EmbedDemo.cmake)
include(${CMAKE_SOURCE_DIR}/cmake/EmbedDemo.cmake)
gridline_embed_demo(${GRIDLINE_DEMO_JSON} ${CMAKE_BINARY_DIR}/generated/DemoSongData.cpp)
list(APPEND GRIDLINE_CORE_SRC ${CMAKE_BINARY_DIR}/generated/DemoSongData.cpp)
# ---- J-111: collaborative projects (src/collab) ----
# The replicated document, op log, profiles and the protocol are plain C++ in the core library.
# Networking: libjuice 1.7.4 (MPL-2.0, ICE / STUN / TURN, vendored unmodified), libplum 0.6.0
# (MPL-2.0, router port mapping) and Monocypher 4.0.2
# (BSD-2-Clause / CC0, X25519, EdDSA, BLAKE2b, XChaCha20-Poly1305, vendored unmodified).
# GRIDLINE_COLLAB=OFF leaves libjuice out (collaboration then works only between peers in one
# process, i.e. the tests; the app reports that networking is not built in).
option(GRIDLINE_COLLAB "Collaborative projects over the network (libjuice)" ON)
file(GLOB GRIDLINE_COLLAB_SRC CONFIGURE_DEPENDS src/collab/*.cpp)
list(APPEND GRIDLINE_CORE_SRC ${GRIDLINE_COLLAB_SRC})
add_library(gridline_monocypher STATIC third_party/monocypher/monocypher.c)
target_include_directories(gridline_monocypher SYSTEM PUBLIC third_party/monocypher)
target_compile_options(gridline_monocypher PRIVATE ${GL_NOWARN})
set_target_properties(gridline_monocypher PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(gridline_stbimage STATIC third_party/stb/gridline_stb_image.c third_party/stb/gridline_stb_pictures.c)  # J-184: + Pixel Tone pictures
target_compile_options(gridline_stbimage PRIVATE ${GL_NOWARN})
set_target_properties(gridline_stbimage PROPERTIES POSITION_INDEPENDENT_CODE ON)
# J-157: Rubber Band Library 4.0.0 (GPL-2.0-or-later, vendored unmodified; see
# third_party/rubberband/README.gridline.md), the Rubber Band stretch choice. Upstream's
# single-file build: built-in FFT and resampler, no threads, no system libraries (vDSP from
# Accelerate on macOS).
add_library(gridline_rubberband STATIC third_party/rubberband/single/RubberBandSingle.cpp)
target_include_directories(gridline_rubberband SYSTEM PUBLIC third_party/rubberband)
target_compile_options(gridline_rubberband PRIVATE ${GL_NOWARN})
set_target_properties(gridline_rubberband PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(APPLE)
  target_link_libraries(gridline_rubberband PUBLIC "-framework Accelerate")
endif()
find_package(Threads REQUIRED)
if(GRIDLINE_COLLAB)
  file(GLOB GRIDLINE_JUICE_SRC CONFIGURE_DEPENDS third_party/libjuice/src/*.c)
  add_library(gridline_juice STATIC ${GRIDLINE_JUICE_SRC})
  target_include_directories(gridline_juice SYSTEM PUBLIC third_party/libjuice/include)
  target_include_directories(gridline_juice PRIVATE third_party/libjuice/include/juice third_party/libjuice/src)
  target_compile_definitions(gridline_juice PUBLIC JUICE_STATIC PRIVATE JUICE_EXPORTS USE_NETTLE=0 JUICE_ENABLE_LOCALHOST_ADDRESS=1 $<$<CONFIG:Release>:RELEASE=1>)
  target_compile_options(gridline_juice PRIVATE ${GL_NOWARN})
  set_target_properties(gridline_juice PROPERTIES POSITION_INDEPENDENT_CODE ON C_STANDARD 11)
  target_link_libraries(gridline_juice PRIVATE Threads::Threads)
  if(WIN32)
    target_link_libraries(gridline_juice PUBLIC ws2_32 bcrypt)
  endif()
  # libplum 0.6.0 (MPL-2.0, vendored unmodified): router port mapping (PCP / NAT-PMP / UPnP-IGD).
  file(GLOB GRIDLINE_PLUM_SRC CONFIGURE_DEPENDS third_party/libplum/src/*.c)
  add_library(gridline_plum STATIC ${GRIDLINE_PLUM_SRC})
  target_include_directories(gridline_plum SYSTEM PUBLIC third_party/libplum/include)
  target_include_directories(gridline_plum PRIVATE third_party/libplum/include/plum third_party/libplum/src)
  target_compile_definitions(gridline_plum PUBLIC PLUM_STATIC PRIVATE PLUM_EXPORTS $<$<CONFIG:Release>:RELEASE=1>)
  # libjuice and libplum share internal helper names (addr.c, udp.c, timestamp.c): the plum copies
  # are renamed at compile time so both link into one program (sources unmodified).
  target_compile_definitions(gridline_plum PRIVATE
    addr_get_len=gl_plum_addr_get_len
    addr_get_port=gl_plum_addr_get_port
    addr_is_any=gl_plum_addr_is_any
    addr_is_equal=gl_plum_addr_is_equal
    addr_is_local=gl_plum_addr_is_local
    addr_map_inet6_v4mapped=gl_plum_addr_map_inet6_v4mapped
    addr_record_is_equal=gl_plum_addr_record_is_equal
    addr_record_to_string=gl_plum_addr_record_to_string
    addr_resolve=gl_plum_addr_resolve
    addr_set_port=gl_plum_addr_set_port
    addr_to_string=gl_plum_addr_to_string
    addr_unmap_inet6_v4mapped=gl_plum_addr_unmap_inet6_v4mapped
    current_timestamp=gl_plum_current_timestamp
    udp_create_socket=gl_plum_udp_create_socket
    udp_get_bound_addr=gl_plum_udp_get_bound_addr
    udp_get_local_addr=gl_plum_udp_get_local_addr
    udp_get_port=gl_plum_udp_get_port
    udp_recvfrom=gl_plum_udp_recvfrom
    udp_sendto=gl_plum_udp_sendto
    udp_sendto_self=gl_plum_udp_sendto_self
    udp_set_diffserv=gl_plum_udp_set_diffserv)
  target_compile_options(gridline_plum PRIVATE ${GL_NOWARN})
  set_target_properties(gridline_plum PROPERTIES POSITION_INDEPENDENT_CODE ON C_STANDARD 11)
  target_link_libraries(gridline_plum PRIVATE Threads::Threads)
  if(WIN32)
    target_link_libraries(gridline_plum PUBLIC ws2_32 iphlpapi bcrypt)
  endif()
endif()
# K-91: ARA 2 hosting. The Celemony ARA SDK 2.3 (Apache-2.0, vendored unmodified in third_party/ara,
# see VERSION.txt there): its host dispatch, built without our warnings; Gridline's host is src/host/ara.
add_library(gridline_ara_host STATIC third_party/ara/ARA_Library/Dispatch/ARAHostDispatch.cpp third_party/ara/ARA_Library/Debug/ARADebug.c)
target_include_directories(gridline_ara_host SYSTEM PUBLIC third_party/ara third_party/vst3 third_party/clap/include)
target_compile_options(gridline_ara_host PRIVATE ${GL_NOWARN})
set_target_properties(gridline_ara_host PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(gridline_core STATIC ${GRIDLINE_CORE_SRC})
set_target_properties(gridline_core PROPERTIES POSITION_INDEPENDENT_CODE ON)  # also linked into the plugin bundles (PH-09)
target_include_directories(gridline_core PUBLIC src)
# J-111: build id = the commit (collaborators must run the same build); GRIDLINE_BUILD_ID overrides it.
if(NOT GRIDLINE_BUILD_ID)
  execute_process(COMMAND git rev-parse --short=12 HEAD WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
                  OUTPUT_VARIABLE GRIDLINE_BUILD_ID OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET RESULT_VARIABLE _glGitRes)
  if(NOT _glGitRes EQUAL 0 OR NOT GRIDLINE_BUILD_ID)
    # K-1: a source archive (no .git) has the commit in cmake/build-id.txt (export-subst).
    file(STRINGS cmake/build-id.txt _glArchiveId LIMIT_COUNT 1)
    if(_glArchiveId MATCHES "^[0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f]")
      string(SUBSTRING "${_glArchiveId}" 0 12 GRIDLINE_BUILD_ID)
    else()
      set(GRIDLINE_BUILD_ID "unknown")
    endif()
  endif()
endif()
configure_file(cmake/Version.h.in ${CMAKE_BINARY_DIR}/generated/GridlineVersion.h @ONLY)
target_include_directories(gridline_core PUBLIC ${CMAKE_BINARY_DIR}/generated)
target_include_directories(gridline_core SYSTEM PUBLIC third_party)
# CLAP interface headers (MIT, vendored unmodified; see third_party/clap/LICENSE).
target_include_directories(gridline_core SYSTEM PUBLIC third_party/clap/include)
# LV2 specification headers (ISC, vendored unmodified; see third_party/lv2/COPYING).
target_include_directories(gridline_core SYSTEM PUBLIC third_party/lv2/include)
if(APPLE)
  target_link_libraries(gridline_core PUBLIC "-framework AudioToolbox" "-framework CoreAudio" "-framework CoreAudioKit"
                        "-framework AppKit" "-framework CoreGraphics" "-framework Foundation" "-framework Security"
                        "-framework Accelerate")  # J-191: stem splitter matrix products
elseif(WIN32)
  # Winsock (MCP server), Credential Manager (advapi32), process / memory statistics, windows,
  # WinHTTP (J-89 update check), Media Foundation (K-51: M4A / AAC samples).
  target_link_libraries(gridline_core PUBLIC ws2_32 bcrypt advapi32 psapi user32 gdi32 shell32 ole32 uuid urlmon comctl32 winhttp
                        mfplat mfreadwrite mfuuid avrt)
elseif(UNIX)
  find_library(GRIDLINE_RT_LIB rt)  # shm_open lives in librt on Linux / NetBSD; libc elsewhere
  if(GRIDLINE_RT_LIB)
    target_link_libraries(gridline_core PUBLIC ${GRIDLINE_RT_LIB})
  endif()
endif()
target_compile_options(gridline_core PRIVATE ${GL_WARN})
find_package(Threads REQUIRED)
target_link_libraries(gridline_core PUBLIC Threads::Threads vst3_pluginterfaces gridline_lua gridline_monocypher gridline_stbimage gridline_rubberband ${CMAKE_DL_LIBS})
target_link_libraries(gridline_core PUBLIC gridline_ara_host)  # K-91
if(GRIDLINE_COLLAB)
  target_link_libraries(gridline_core PUBLIC gridline_juice gridline_plum)
  target_compile_definitions(gridline_core PUBLIC GRIDLINE_COLLAB_NET=1)
endif()

add_executable(gridline src/cli/main.cpp src/cli/Bench.cpp src/cli/FlpTools.cpp src/cli/McpCli.cpp src/cli/CollabCli.cpp src/cli/SuiteCli.cpp
               src/cli/StemsCli.cpp)
target_link_libraries(gridline PRIVATE gridline_core)

# K-323: optional 32-bit plugin bridge child executable (gridline-bridge32), built in a 32-bit
# Windows (Win32 / x86) toolchain and placed beside 64-bit Gridline to host 32-bit PE VST2/VST3
# plugins over the bitness-independent sandbox SHM ABI.
option(GRIDLINE_BUILD_BRIDGE32 "Build the 32-bit plugin bridge child executable (gridline-bridge32)" OFF)
if(GRIDLINE_BUILD_BRIDGE32)
  add_executable(gridline-bridge32 src/cli/Bridge32Main.cpp)
  target_link_libraries(gridline-bridge32 PRIVATE gridline_core)
  target_compile_options(gridline-bridge32 PRIVATE ${GL_WARN})
endif()

add_executable(gridline_tests tests/test_engine.cpp)
target_link_libraries(gridline_tests PRIVATE gridline_core)
add_executable(gridline_tests_m1 tests/test_m1.cpp)
target_link_libraries(gridline_tests_m1 PRIVATE gridline_core)
add_executable(gridline_tests_parity tests/test_parity.cpp)
target_link_libraries(gridline_tests_parity PRIVATE gridline_core)
target_compile_options(gridline_tests_parity PRIVATE ${GL_WARN})
add_executable(gridline_tests_menus tests/test_menus.cpp)
target_link_libraries(gridline_tests_menus PRIVATE gridline_core)
target_compile_options(gridline_tests_menus PRIVATE ${GL_WARN})

enable_testing()
add_test(NAME engine COMMAND gridline_tests WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
add_test(NAME m1_foundations COMMAND gridline_tests_m1 WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
add_test(NAME plugin_parity COMMAND gridline_tests_parity WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
add_test(NAME menus COMMAND gridline_tests_menus WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# Issue 58: a whole-song edit keeps the buffers of the containers it does not change (pointers held
# across it stay valid), and undo / redo give back the right songs.
add_executable(gridline_tests_issue58_song_edit tests/test_issue58_song_edit.cpp)
target_link_libraries(gridline_tests_issue58_song_edit PRIVATE gridline_core)
target_include_directories(gridline_tests_issue58_song_edit PRIVATE tests)
target_compile_options(gridline_tests_issue58_song_edit PRIVATE ${GL_WARN})
add_test(NAME issue58_song_edit COMMAND gridline_tests_issue58_song_edit WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-250 / K-251: a clip rendered on its own (in place, to a file, each selected clip its own),
# sample for sample the reference render of its span.
add_executable(gridline_tests_k250_clip_render tests/test_k250_clip_render.cpp)
target_link_libraries(gridline_tests_k250_clip_render PRIVATE gridline_core)
target_include_directories(gridline_tests_k250_clip_render PRIVATE src tests)
target_compile_options(gridline_tests_k250_clip_render PRIVATE ${GL_WARN})
add_test(NAME k250_clip_render COMMAND gridline_tests_k250_clip_render WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-254: render MIDI to audio: the engine call (rows, patterns, clips, one-shots) and where it lands.
# K-262: note vibrato: its math and file round trip, playback, exports.
foreach(t k254_source k254_place k254_collab k262_vib_math k262_vib_render k262_export)
  add_executable(gridline_tests_${t} tests/test_${t}.cpp)
  target_link_libraries(gridline_tests_${t} PRIVATE gridline_core)
  target_include_directories(gridline_tests_${t} PRIVATE src tests)
  target_compile_options(gridline_tests_${t} PRIVATE ${GL_WARN})
  add_test(NAME ${t} COMMAND gridline_tests_${t} WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
endforeach()
# K-444: an audio clip's root note and fine tune set its pitch on the playlist (render, undo, collab).
add_executable(gridline_tests_k444_clip_root tests/test_k444_clip_root.cpp)
target_link_libraries(gridline_tests_k444_clip_root PRIVATE gridline_core)
target_include_directories(gridline_tests_k444_clip_root PRIVATE src tests)
target_compile_options(gridline_tests_k444_clip_root PRIVATE ${GL_WARN})
add_test(NAME k444_clip_root COMMAND gridline_tests_k444_clip_root WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# 0.7.8 picks, round 2: the library's automatic loop / one-shot tag; Loupe's warp markers in the project (file, undo, collab).
add_executable(gridline_tests_k078_picks2 tests/test_k078_picks2.cpp)
target_link_libraries(gridline_tests_k078_picks2 PRIVATE gridline_core)
target_include_directories(gridline_tests_k078_picks2 PRIVATE src tests)
target_compile_options(gridline_tests_k078_picks2 PRIVATE ${GL_WARN})
add_test(NAME k078_picks2 COMMAND gridline_tests_k078_picks2 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-253: Trim silence at the ends and Remove silence, one engine for clips, Loupe and instruments.
add_executable(gridline_tests_k253_silence tests/test_k253_silence.cpp)
target_link_libraries(gridline_tests_k253_silence PRIVATE gridline_core)
target_include_directories(gridline_tests_k253_silence PRIVATE src tests)
target_compile_options(gridline_tests_k253_silence PRIVATE ${GL_WARN})
add_test(NAME k253_silence COMMAND gridline_tests_k253_silence WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

# K-259 (GitHub #58): Sample-to-MIDI tool in Sampler linked to Piano Roll.
add_executable(gridline_tests_k259_sample_to_midi tests/test_k259_sample_to_midi.cpp)
target_link_libraries(gridline_tests_k259_sample_to_midi PRIVATE gridline_core)
target_include_directories(gridline_tests_k259_sample_to_midi PRIVATE src tests)
target_compile_options(gridline_tests_k259_sample_to_midi PRIVATE ${GL_WARN})
add_test(NAME k259_sample_to_midi COMMAND gridline_tests_k259_sample_to_midi WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

# K-249: the audio clip editor's fields (multi-select deltas, one undo step) and shared gestures.
add_executable(gridline_tests_k249_fields tests/test_k249_fields.cpp)
target_link_libraries(gridline_tests_k249_fields PRIVATE gridline_core)
target_include_directories(gridline_tests_k249_fields PRIVATE src tests)
target_compile_options(gridline_tests_k249_fields PRIVATE ${GL_WARN})
add_test(NAME k249_fields COMMAND gridline_tests_k249_fields WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-249: Edit audio operations write a new file (the source untouched) with the expected result.
add_executable(gridline_tests_k249_audio_edit tests/test_k249_audio_edit.cpp)
target_link_libraries(gridline_tests_k249_audio_edit PRIVATE gridline_core)
target_include_directories(gridline_tests_k249_audio_edit PRIVATE src tests)
target_compile_options(gridline_tests_k249_audio_edit PRIVATE ${GL_WARN})
add_test(NAME k249_audio_edit COMMAND gridline_tests_k249_audio_edit WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# 0.7.8: the Audio clip window's plan: its tabs, the ways in, the cards' rows, the old controls' checklist.
add_executable(gridline_tests_k078_clipwin tests/test_k078_clipwin.cpp)
target_link_libraries(gridline_tests_k078_clipwin PRIVATE gridline_core)
target_include_directories(gridline_tests_k078_clipwin PRIVATE src tests)
target_compile_options(gridline_tests_k078_clipwin PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_k078_clipwin PRIVATE GL_SOURCE_DIR="${CMAKE_SOURCE_DIR}")  # reads app/ClipEditor.cpp
add_test(NAME k078_clipwin COMMAND gridline_tests_k078_clipwin WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-248: the shared warp waveform's geometry and the sample warp (sampler, slicer, pads).
add_executable(gridline_tests_k248_widget_geom tests/test_k248_widget_geom.cpp)
target_link_libraries(gridline_tests_k248_widget_geom PRIVATE gridline_core)
target_include_directories(gridline_tests_k248_widget_geom PRIVATE src tests)
target_compile_options(gridline_tests_k248_widget_geom PRIVATE ${GL_WARN})
add_test(NAME k248_widget_geom COMMAND gridline_tests_k248_widget_geom WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_k248_sample_warp tests/test_k248_sample_warp.cpp)
target_link_libraries(gridline_tests_k248_sample_warp PRIVATE gridline_core)
target_include_directories(gridline_tests_k248_sample_warp PRIVATE src tests)
target_compile_options(gridline_tests_k248_sample_warp PRIVATE ${GL_WARN})
add_test(NAME k248_sample_warp COMMAND gridline_tests_k248_sample_warp WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

add_executable(gridline_tests_k079_loupe_playlist tests/test_k079_loupe_playlist.cpp)
target_link_libraries(gridline_tests_k079_loupe_playlist PRIVATE gridline_core)
target_include_directories(gridline_tests_k079_loupe_playlist PRIVATE src tests)
target_compile_options(gridline_tests_k079_loupe_playlist PRIVATE ${GL_WARN})
add_test(NAME k079_loupe_playlist COMMAND gridline_tests_k079_loupe_playlist WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_k248_keys tests/test_k248_keys.cpp)
target_link_libraries(gridline_tests_k248_keys PRIVATE gridline_core)
target_include_directories(gridline_tests_k248_keys PRIVATE src tests)
target_compile_options(gridline_tests_k248_keys PRIVATE ${GL_WARN})
add_test(NAME k248_keys COMMAND gridline_tests_k248_keys WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# The audio clip editor's window against the engine: where a clip sounds (start, slip, trim, loop, tempo, sync) in ticks and pixels.
add_executable(gridline_tests_k078_clip_window tests/test_k078_clip_window.cpp)
target_link_libraries(gridline_tests_k078_clip_window PRIVATE gridline_core)
target_include_directories(gridline_tests_k078_clip_window PRIVATE src tests)
target_compile_options(gridline_tests_k078_clip_window PRIVATE ${GL_WARN})
add_test(NAME k078_clip_window COMMAND gridline_tests_k078_clip_window WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# Loupe's audio tools on audio clips: a new file per clip, the source untouched, the clip's part only, one undo step, collab.
add_executable(gridline_tests_k078_cliptools tests/test_k078_cliptools.cpp)
target_link_libraries(gridline_tests_k078_cliptools PRIVATE gridline_core)
target_include_directories(gridline_tests_k078_cliptools PRIVATE src tests)
target_compile_options(gridline_tests_k078_cliptools PRIVATE ${GL_WARN})
add_test(NAME k078_cliptools COMMAND gridline_tests_k078_cliptools WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-239: Kerf's Fit to tempo keeping the pitch (through the one stretch).
add_executable(gridline_tests_k239_kerf_keep_pitch tests/test_k239_kerf_keep_pitch.cpp)
target_link_libraries(gridline_tests_k239_kerf_keep_pitch PRIVATE gridline_core)
target_include_directories(gridline_tests_k239_kerf_keep_pitch PRIVATE src tests)
target_compile_options(gridline_tests_k239_kerf_keep_pitch PRIVATE ${GL_WARN})
add_test(NAME k239_kerf_keep_pitch COMMAND gridline_tests_k239_kerf_keep_pitch WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# The new Kerf editor: old states load and play as before (C-080).
add_executable(gridline_tests_c080_kerf_compat tests/test_c080_kerf_compat.cpp)
target_link_libraries(gridline_tests_c080_kerf_compat PRIVATE gridline_core)
target_include_directories(gridline_tests_c080_kerf_compat PRIVATE src tests)
target_compile_options(gridline_tests_c080_kerf_compat PRIVATE ${GL_WARN})
add_test(NAME c080_kerf_compat COMMAND gridline_tests_c080_kerf_compat WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# c080 safety fixes: failed writes keep the old file, backups keyed by the project's path and backing
# off when they fail; whole-song undo steps share the song's large members (memory per step, exact
# undo and redo of 500 seeded edits).
foreach(t c080_safety c080_undo_memory)
  add_executable(gridline_tests_${t} tests/test_${t}.cpp)
  target_link_libraries(gridline_tests_${t} PRIVATE gridline_core)
  target_include_directories(gridline_tests_${t} PRIVATE src tests)
  target_compile_options(gridline_tests_${t} PRIVATE ${GL_WARN})
  add_test(NAME ${t} COMMAND gridline_tests_${t} WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
endforeach()

add_executable(gridline_tests_command_palette tests/test_command_palette.cpp)  # K-93
target_link_libraries(gridline_tests_command_palette PRIVATE gridline_core)
target_include_directories(gridline_tests_command_palette PRIVATE src tests)
target_compile_options(gridline_tests_command_palette PRIVATE ${GL_WARN})
add_executable(gridline_tests_file_dialog tests/test_file_dialog.cpp)  # the Open / Save dialog's model
target_link_libraries(gridline_tests_file_dialog PRIVATE gridline_core)
target_include_directories(gridline_tests_file_dialog PRIVATE src tests)
target_compile_options(gridline_tests_file_dialog PRIVATE ${GL_WARN})
add_test(NAME k213_file_dialog COMMAND gridline_tests_file_dialog WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_layout_presets tests/test_layout_presets.cpp)  # K-79
target_link_libraries(gridline_tests_layout_presets PRIVATE gridline_core)
target_include_directories(gridline_tests_layout_presets PRIVATE src tests)
target_compile_options(gridline_tests_layout_presets PRIVATE ${GL_WARN})
add_test(NAME k79_layout_presets COMMAND gridline_tests_layout_presets WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-112: the layout foundation (homes, regions, styles, menus, key sets, anchors).
add_executable(gridline_tests_layout_homes tests/test_layout_homes.cpp)
target_link_libraries(gridline_tests_layout_homes PRIVATE gridline_core)
target_include_directories(gridline_tests_layout_homes PRIVATE src tests)
target_compile_options(gridline_tests_layout_homes PRIVATE ${GL_WARN})
add_test(NAME k112_layout_homes COMMAND gridline_tests_layout_homes WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_layout_shell tests/test_layout_shell.cpp)
target_link_libraries(gridline_tests_layout_shell PRIVATE gridline_core)
target_include_directories(gridline_tests_layout_shell PRIVATE src tests)
target_compile_options(gridline_tests_layout_shell PRIVATE ${GL_WARN})
add_test(NAME k112_layout_shell COMMAND gridline_tests_layout_shell WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-112D: the Smooth layout's window state saved with the project (Song::smooth).
add_executable(gridline_tests_k112d_smooth_view tests/test_k112d_smooth_view.cpp)
target_link_libraries(gridline_tests_k112d_smooth_view PRIVATE gridline_core)
target_include_directories(gridline_tests_k112d_smooth_view PRIVATE src tests)
target_compile_options(gridline_tests_k112d_smooth_view PRIVATE ${GL_WARN})
add_test(NAME k112d_smooth_view COMMAND gridline_tests_k112d_smooth_view WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-128: Smooth layout Event List, Project/Track Notes, and Score Editor.
add_executable(gridline_tests_k128_smooth_panels tests/test_k128_smooth_panels.cpp)
target_link_libraries(gridline_tests_k128_smooth_panels PRIVATE gridline_core)
target_include_directories(gridline_tests_k128_smooth_panels PRIVATE src tests)
target_compile_options(gridline_tests_k128_smooth_panels PRIVATE ${GL_WARN})
add_test(NAME test_k128_smooth_panels COMMAND gridline_tests_k128_smooth_panels WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-112D (R09-03): one fader law and geometry for a mixer fader's cap and its dB scale.
add_executable(gridline_tests_k112d_fader_scale tests/test_k112d_fader_scale.cpp)
target_link_libraries(gridline_tests_k112d_fader_scale PRIVATE gridline_core)
target_include_directories(gridline_tests_k112d_fader_scale PRIVATE src tests)
target_compile_options(gridline_tests_k112d_fader_scale PRIVATE ${GL_WARN})
add_test(NAME k112d_fader_scale COMMAND gridline_tests_k112d_fader_scale WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_clip_playback tests/test_clip_playback.cpp)
target_link_libraries(gridline_tests_clip_playback PRIVATE gridline_core)
target_include_directories(gridline_tests_clip_playback PRIVATE src tests)
target_compile_options(gridline_tests_clip_playback PRIVATE ${GL_WARN})
add_test(NAME k112_clip_playback COMMAND gridline_tests_clip_playback WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_menu_tree tests/test_menu_tree.cpp)
target_link_libraries(gridline_tests_menu_tree PRIVATE gridline_core)
target_include_directories(gridline_tests_menu_tree PRIVATE src tests)
target_compile_options(gridline_tests_menu_tree PRIVATE ${GL_WARN})
add_test(NAME k112_menu_tree COMMAND gridline_tests_menu_tree WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_dbus_menu tests/test_dbus_menu.cpp)
target_link_libraries(gridline_tests_dbus_menu PRIVATE gridline_core)
target_include_directories(gridline_tests_dbus_menu PRIVATE src tests)
target_compile_options(gridline_tests_dbus_menu PRIVATE ${GL_WARN})
add_test(NAME k112_dbus_menu COMMAND gridline_tests_dbus_menu WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_key_sets tests/test_key_sets.cpp)
target_link_libraries(gridline_tests_key_sets PRIVATE gridline_core)
target_include_directories(gridline_tests_key_sets PRIVATE src tests)
target_compile_options(gridline_tests_key_sets PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_key_sets PRIVATE GL_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
add_test(NAME k112_keys COMMAND gridline_tests_key_sets WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-112c: Document::onPluginPlaced fires for plugins put on a track here, never for undo, redo or
# a collaborator's edits (the Live layout's "open a plugin's window when it is put on a track").
add_executable(gridline_tests_k112_placed tests/test_k112_placed.cpp)
target_link_libraries(gridline_tests_k112_placed PRIVATE gridline_core)
target_include_directories(gridline_tests_k112_placed PRIVATE src tests)
target_compile_options(gridline_tests_k112_placed PRIVATE ${GL_WARN})
add_test(NAME k112_placed COMMAND gridline_tests_k112_placed WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k112_placed PROPERTIES TIMEOUT 300)
# K-112B (R11-01): Smooth's paste: the region plays the track it lands on, from a pattern of its own,
# and the region under it gives way in No Overlap (rendered before and after the paste).
add_executable(gridline_tests_k112b_paste tests/test_k112b_paste.cpp)
target_link_libraries(gridline_tests_k112b_paste PRIVATE gridline_core)
target_include_directories(gridline_tests_k112b_paste PRIVATE src tests)
target_compile_options(gridline_tests_k112b_paste PRIVATE ${GL_WARN})
add_test(NAME k112b_paste COMMAND gridline_tests_k112b_paste WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k112b_paste PROPERTIES TIMEOUT 300)
# K-112B (checkpoint 52): the data only the Smooth arrange writes is additive, round-trips and syncs.
add_executable(gridline_tests_k112b_compat tests/test_k112b_compat.cpp)
target_link_libraries(gridline_tests_k112b_compat PRIVATE gridline_core)
target_include_directories(gridline_tests_k112b_compat PRIVATE src tests)
target_compile_options(gridline_tests_k112b_compat PRIVATE ${GL_WARN})
add_test(NAME k112b_compat COMMAND gridline_tests_k112b_compat WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k112b_compat PROPERTIES TIMEOUT 300)
# K-106: the tracker view of a pattern (rows, note columns, cells, the edits, the derived order list).
add_executable(gridline_tests_k106_tracker_grid tests/test_k106_tracker_grid.cpp)
target_link_libraries(gridline_tests_k106_tracker_grid PRIVATE gridline_core)
target_include_directories(gridline_tests_k106_tracker_grid PRIVATE src tests)
target_compile_options(gridline_tests_k106_tracker_grid PRIVATE ${GL_WARN})
add_test(NAME k106_tracker_grid COMMAND gridline_tests_k106_tracker_grid WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-433 (GitHub #81): Strict FastTracker II (.xm) compatibility mode, live validator, guards, and v0x0104 binary exporter round-trip.
add_executable(gridline_tests_k433_xm_compat_export tests/test_k433_xm_compat_export.cpp)
target_link_libraries(gridline_tests_k433_xm_compat_export PRIVATE gridline_core)
target_include_directories(gridline_tests_k433_xm_compat_export PRIVATE src tests)
target_compile_options(gridline_tests_k433_xm_compat_export PRIVATE ${GL_WARN})
add_test(NAME k433_xm_compat_export COMMAND gridline_tests_k433_xm_compat_export WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# 0.7.9 review of the .xm export: the playlist as it plays (clip offsets, gaps, loops, layers, mutes),
# one channel layout for the validator and the export, key offs, transpose, note delays, imported speed.
add_executable(gridline_tests_c080_xm_review tests/test_c080_xm_review.cpp)
target_link_libraries(gridline_tests_c080_xm_review PRIVATE gridline_core)
target_include_directories(gridline_tests_c080_xm_review PRIVATE src tests)
target_compile_options(gridline_tests_c080_xm_review PRIVATE ${GL_WARN})
add_test(NAME c080_xm_review COMMAND gridline_tests_c080_xm_review WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-315: the Tracker About banner's meshes, morph correspondences and timing (pure geometry, no UI).
add_executable(gridline_tests_k315_banner tests/test_k315_banner.cpp src/app/ChromeBannerGeom.cpp)
target_include_directories(gridline_tests_k315_banner PRIVATE src tests)
target_compile_options(gridline_tests_k315_banner PRIVATE ${GL_WARN})
add_test(NAME k315_banner COMMAND gridline_tests_k315_banner WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-112c: the Clips layout's arrangement rows and clip grid columns are the same tracks, through
# adds, removals, moves and renames, alone and with a collaborator.
add_executable(gridline_tests_k112_clips_tracks tests/test_k112_clips_tracks.cpp)
target_link_libraries(gridline_tests_k112_clips_tracks PRIVATE gridline_core)
target_include_directories(gridline_tests_k112_clips_tracks PRIVATE src tests)
target_compile_options(gridline_tests_k112_clips_tracks PRIVATE ${GL_WARN})
add_test(NAME k112_clips_tracks COMMAND gridline_tests_k112_clips_tracks WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k112_clips_tracks PROPERTIES TIMEOUT 300)
# 0.7.9 Track 1 (K-395A, K-412, K-415, K-409): Clips track delete, Remote inverted/curves,
# Song-mode end loop/stop & export invariance, Tempo text formatting/parsing.
add_executable(gridline_tests_k079_bugs_core tests/test_k079_bugs_core.cpp)
target_link_libraries(gridline_tests_k079_bugs_core PRIVATE gridline_core)
target_include_directories(gridline_tests_k079_bugs_core PRIVATE src tests)
target_compile_options(gridline_tests_k079_bugs_core PRIVATE ${GL_WARN})
add_test(NAME k079_bugs_core COMMAND gridline_tests_k079_bugs_core WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k079_bugs_core PROPERTIES TIMEOUT 300)
# grid-1118: the Clips clip grid over the arrangement (launch quantisation, taking and giving back tracks,
# Repeat, legato, phase across a jump), rendered through the engine.
add_executable(gridline_tests_grid1118_session tests/test_grid1118_session.cpp)
target_link_libraries(gridline_tests_grid1118_session PRIVATE gridline_core)
target_include_directories(gridline_tests_grid1118_session PRIVATE src tests)
target_compile_options(gridline_tests_grid1118_session PRIVATE ${GL_WARN})
add_test(NAME launcher_grid1118_session COMMAND gridline_tests_grid1118_session WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# The Live layer grid (Clip Sources in Live mode): parent reconciliation, one queued launch per
# channel row, Fill restoring the loop, independent loop lengths.
add_executable(gridline_tests_live_layers_engine tests/test_live_layers_engine.cpp)
target_link_libraries(gridline_tests_live_layers_engine PRIVATE gridline_core)
target_include_directories(gridline_tests_live_layers_engine PRIVATE src tests)
target_compile_options(gridline_tests_live_layers_engine PRIVATE ${GL_WARN})
add_test(NAME live_layers_engine COMMAND gridline_tests_live_layers_engine WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# grid2-1118: clip / scene launch settings, follow actions, scene tempo and time signature, the transport
# moving with the Arrangement, and the version 10 format (one clip a grid slot, the migration).
add_executable(gridline_tests_grid2_1118 tests/test_grid2_1118.cpp)
target_link_libraries(gridline_tests_grid2_1118 PRIVATE gridline_core)
target_include_directories(gridline_tests_grid2_1118 PRIVATE src tests)
target_compile_options(gridline_tests_grid2_1118 PRIVATE ${GL_WARN})
add_test(NAME launcher_grid2_1118 COMMAND gridline_tests_grid2_1118 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_semantic_anchor tests/test_semantic_anchor.cpp)
target_link_libraries(gridline_tests_semantic_anchor PRIVATE gridline_core)
target_include_directories(gridline_tests_semantic_anchor PRIVATE src tests)
target_compile_options(gridline_tests_semantic_anchor PRIVATE ${GL_WARN})
add_test(NAME k112_semantic_anchor COMMAND gridline_tests_semantic_anchor WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_test(NAME k93_command_palette COMMAND gridline_tests_command_palette WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-1: the distribution channel files (packaging/: Flatpak, AUR, Homebrew, Windows package
# managers, FreeBSD port, COPR, Snap) render for this version and agree with the tree.
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
  add_test(NAME packaging_manifests COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/packaging/check.py
           WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
  # K-308: release file names and the release page's download sections (tools/release/downloads.py).
  add_test(NAME k308_release_downloads COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tools/release/downloads.py --self-test
           WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
  # K-452: Studio's menu rows reachable in Smooth and Clips (or on the test's written keep list).
  add_test(NAME k452_menu_reach COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k452_menu_reach.py ${CMAKE_SOURCE_DIR}/tests/k112)
  # K-308: the all-plugins zip per system (tools/release/package-plugins.py; single-plugin bundles for tests only).
  add_test(NAME k308_package_plugins COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tools/release/package-plugins.py --self-test
           WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
  # K-308 / K-309: the pick-your-plugins installers (.run installed and removed in a scratch folder,
  # the macOS .pkg built and taken apart, the Windows Inno script) for both suites.
  add_test(NAME k308_suite_installer COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tools/release/suite-installer.py --self-test
           WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
  # K-308: the release and packaging workflows' plugin downloads (stage, build, check; tools/release/suite-release.py).
  add_test(NAME k308_suite_release COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tools/release/suite-release.py --self-test
           WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
endif()
# J-141: welcome launcher logic (start-up plan, state machine, recents, sketches + cache, layout audit).
add_executable(gridline_tests_launcher tests/test_launcher.cpp)
target_link_libraries(gridline_tests_launcher PRIVATE gridline_core)
target_include_directories(gridline_tests_launcher PRIVATE src tests)
target_compile_options(gridline_tests_launcher PRIVATE ${GL_WARN})
add_test(NAME j141_launcher COMMAND gridline_tests_launcher WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# J-147: plugin manager logic (one row per plugin across formats, categories, preferred format).
add_executable(gridline_tests_plugin_groups tests/test_plugin_groups.cpp)
target_link_libraries(gridline_tests_plugin_groups PRIVATE gridline_core)
target_include_directories(gridline_tests_plugin_groups PRIVATE src tests)
target_compile_options(gridline_tests_plugin_groups PRIVATE ${GL_WARN})
add_test(NAME j147_plugin_groups COMMAND gridline_tests_plugin_groups WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-78: a project's third-party plugin opens in another installed format (matcher, state wrappings, projects).
add_executable(gridline_tests_cross_format tests/test_cross_format.cpp)
target_link_libraries(gridline_tests_cross_format PRIVATE gridline_core)
target_include_directories(gridline_tests_cross_format PRIVATE src tests)
target_compile_options(gridline_tests_cross_format PRIVATE ${GL_WARN})
add_test(NAME k78_cross_format COMMAND gridline_tests_cross_format WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_editing_tools tests/test_editing_tools.cpp)
target_link_libraries(gridline_tests_editing_tools PRIVATE gridline_core)
target_compile_options(gridline_tests_editing_tools PRIVATE ${GL_WARN})
add_test(NAME editing_tools COMMAND gridline_tests_editing_tools WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
add_executable(gridline_tests_timeline tests/test_timeline.cpp)
target_link_libraries(gridline_tests_timeline PRIVATE gridline_core)
add_test(NAME timeline COMMAND gridline_tests_timeline WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# GitHub #58: every grid and snap option, the fractional (tuplet) grid, Main, a pattern's own steps.
add_executable(gridline_tests_snap_options tests/test_snap_options.cpp)
target_link_libraries(gridline_tests_snap_options PRIVATE gridline_core)
target_compile_options(gridline_tests_snap_options PRIVATE ${GL_WARN})
add_test(NAME snap_options COMMAND gridline_tests_snap_options WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# K-179: meter changes across the song (meter map, grid and snap, pattern meters, pinning, save and load).
add_executable(gridline_tests_meter tests/test_meter.cpp)
target_link_libraries(gridline_tests_meter PRIVATE gridline_core)
target_compile_options(gridline_tests_meter PRIVATE ${GL_WARN})
add_test(NAME k179_meter COMMAND gridline_tests_meter WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# K-179: meter changes in the engine and files (metronome, MIDI, FL project, WAV cues, render identity).
add_executable(gridline_tests_meter_io tests/test_meter_io.cpp)
target_link_libraries(gridline_tests_meter_io PRIVATE gridline_core)
target_include_directories(gridline_tests_meter_io PRIVATE tests src)
target_compile_options(gridline_tests_meter_io PRIVATE ${GL_WARN})
add_test(NAME k179_meter_io COMMAND gridline_tests_meter_io WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
add_executable(gridline_tests_playlist_view tests/test_playlist_view.cpp)
target_link_libraries(gridline_tests_playlist_view PRIVATE gridline_core)
target_compile_options(gridline_tests_playlist_view PRIVATE ${GL_WARN})
add_test(NAME playlist_view COMMAND gridline_tests_playlist_view WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_mixer_parity tests/test_mixer_parity.cpp)
target_link_libraries(gridline_tests_mixer_parity PRIVATE gridline_core)
target_compile_options(gridline_tests_mixer_parity PRIVATE ${GL_WARN})
add_test(NAME mixer_parity COMMAND gridline_tests_mixer_parity WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
add_executable(gridline_tests_edison tests/test_edison.cpp)
target_link_libraries(gridline_tests_edison PRIVATE gridline_core)
target_compile_options(gridline_tests_edison PRIVATE ${GL_WARN})
add_test(NAME edison COMMAND gridline_tests_edison WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# J-191: stem splitter (tiny deterministic model, no real weights)
add_executable(gridline_tests_stems tests/test_stems.cpp)
target_link_libraries(gridline_tests_stems PRIVATE gridline_core)
target_compile_options(gridline_tests_stems PRIVATE ${GL_WARN})
add_test(NAME stems COMMAND gridline_tests_stems WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# Split stems takes only the part chosen (a clip's slice, a time selection): stems of that part
# alone, lined up with it sample for sample, muting only that part, in a collaboration session.
add_executable(gridline_tests_k447_stem_part tests/test_k447_stem_part.cpp)
target_link_libraries(gridline_tests_k447_stem_part PRIVATE gridline_core)
target_include_directories(gridline_tests_k447_stem_part PRIVATE src tests)
target_compile_options(gridline_tests_k447_stem_part PRIVATE ${GL_WARN})
add_test(NAME k447_stem_part COMMAND gridline_tests_k447_stem_part WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k447_stem_part PROPERTIES TIMEOUT 300)
add_test(NAME j191_stems_cli
         COMMAND ${CMAKE_COMMAND} -DCLI=$<TARGET_FILE:gridline> -DTESTBIN=$<TARGET_FILE:gridline_tests_stems>
                 -DSRC=${CMAKE_SOURCE_DIR} -DOUT=${CMAKE_BINARY_DIR}/j191_stems_cli -P ${CMAKE_SOURCE_DIR}/tests/j191_stems_cli.cmake
         WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(j191_stems_cli PROPERTIES TIMEOUT 300)
add_executable(gridline_tests_midi_workflow tests/test_midi_workflow.cpp)
target_link_libraries(gridline_tests_midi_workflow PRIVATE gridline_core)
target_compile_options(gridline_tests_midi_workflow PRIVATE ${GL_WARN})
add_test(NAME midi_workflow COMMAND gridline_tests_midi_workflow WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# K-98: Project History Timeline & Named Checkpoints.
add_executable(gridline_tests_k98_history_timeline tests/test_k98_history_timeline.cpp)
target_link_libraries(gridline_tests_k98_history_timeline PRIVATE gridline_core)
target_include_directories(gridline_tests_k98_history_timeline PRIVATE src tests)
target_compile_options(gridline_tests_k98_history_timeline PRIVATE ${GL_WARN})
add_test(NAME test_k98_history_timeline COMMAND gridline_tests_k98_history_timeline WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-99: Full MPE zones, MCM RPN 0x0006, 2-note pitch/timbre/pressure isolation, zero audio-thread allocs.
add_executable(gridline_tests_k99_mpe_full tests/test_k99_mpe.cpp)
target_link_libraries(gridline_tests_k99_mpe_full PRIVATE gridline_core)
target_include_directories(gridline_tests_k99_mpe_full PRIVATE src tests)
target_compile_options(gridline_tests_k99_mpe_full PRIVATE ${GL_WARN})
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 11)
  target_compile_options(gridline_tests_k99_mpe_full PRIVATE -Wno-mismatched-new-delete)  # (its operator new is malloc)
endif()
add_test(NAME test_k99_mpe_full COMMAND gridline_tests_k99_mpe_full WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# k078-linkctl: Link to controller takes the control moved on purpose (noise ignored, latest wins,
# surface ports, NRPN / RPN, 14-bit CCs, pickup), and decoded links drive their targets.
add_executable(gridline_tests_k078_linkctl tests/test_k078_linkctl.cpp)
target_link_libraries(gridline_tests_k078_linkctl PRIVATE gridline_core)
target_compile_options(gridline_tests_k078_linkctl PRIVATE ${GL_WARN})
add_test(NAME k078_linkctl COMMAND gridline_tests_k078_linkctl WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# k078-songlinks: internal controller links are offered only where the engine applies them (checked
# against the program builder for every parameter); an old link on a song setting still loads.
add_executable(gridline_tests_k078_songlinks tests/test_k078_songlinks.cpp)
target_link_libraries(gridline_tests_k078_songlinks PRIVATE gridline_core)
target_include_directories(gridline_tests_k078_songlinks PRIVATE tests src)
target_compile_options(gridline_tests_k078_songlinks PRIVATE ${GL_WARN})
add_test(NAME k078_songlinks COMMAND gridline_tests_k078_songlinks WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# 0.7.9 Track 20: live internal-controller links on song parameters (tempo, swing, master pitch, groove accents).
add_executable(gridline_tests_k079_song_links tests/test_k079_song_links.cpp)
target_link_libraries(gridline_tests_k079_song_links PRIVATE gridline_core)
target_include_directories(gridline_tests_k079_song_links PRIVATE tests src)
target_compile_options(gridline_tests_k079_song_links PRIVATE ${GL_WARN})
add_test(NAME k079_song_links COMMAND gridline_tests_k079_song_links WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# GitHub #63 / #60: Sustain holds notes (live, recorded, both modes) and MIDI Out reaching the
# channels on its port (same block, sample-accurate; knob automation; envelope controller; loops).
# R08-01: automation that holds its value renders in long blocks (bounce speed, same output).
add_executable(gridline_tests_r08_settled_automation tests/test_r08_settled_automation.cpp)
target_link_libraries(gridline_tests_r08_settled_automation PRIVATE gridline_core)
target_include_directories(gridline_tests_r08_settled_automation PRIVATE src tests)
target_compile_options(gridline_tests_r08_settled_automation PRIVATE ${GL_WARN})
add_test(NAME r08_settled_automation COMMAND gridline_tests_r08_settled_automation WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# it times renders against each other: alone, so the other tests do not load one render more than another
set_tests_properties(r08_settled_automation PROPERTIES RUN_SERIAL TRUE)
# Checkpoint 60 (N59-01): the hand override of automated controls (the live builder holds a parameter
# at its control's value; the song, its save and its render never see it).
add_executable(gridline_tests_n59_automation_override tests/test_n59_automation_override.cpp)
target_link_libraries(gridline_tests_n59_automation_override PRIVATE gridline_core)
target_include_directories(gridline_tests_n59_automation_override PRIVATE src tests)
target_compile_options(gridline_tests_n59_automation_override PRIVATE ${GL_WARN})
add_test(NAME n59_automation_override COMMAND gridline_tests_n59_automation_override WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
add_executable(gridline_tests_k263_midi tests/test_k263_midi.cpp)
target_link_libraries(gridline_tests_k263_midi PRIVATE gridline_core)
target_include_directories(gridline_tests_k263_midi PRIVATE src tests)
target_compile_options(gridline_tests_k263_midi PRIVATE ${GL_WARN})
add_test(NAME k263_midi COMMAND gridline_tests_k263_midi WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# Opening the system MIDI service in the background: timeout, retry, refusals and throws.
add_executable(gridline_tests_midi_open tests/test_midi_open.cpp)
target_link_libraries(gridline_tests_midi_open PRIVATE gridline_core)
target_compile_options(gridline_tests_midi_open PRIVATE ${GL_WARN})
add_test(NAME midi_open COMMAND gridline_tests_midi_open WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# K-226: recording notes (timing, undo, loops, replace, song-mode takes, quantize, count-in, punch, options kept).
add_executable(gridline_tests_k226_record tests/test_k226_record.cpp)
target_link_libraries(gridline_tests_k226_record PRIVATE gridline_core)
target_include_directories(gridline_tests_k226_record PRIVATE src tests)
target_compile_options(gridline_tests_k226_record PRIVATE ${GL_WARN})
add_test(NAME k226_record COMMAND gridline_tests_k226_record WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
add_executable(gridline_tests_typing_octave tests/test_typing_octave.cpp)
target_link_libraries(gridline_tests_typing_octave PRIVATE gridline_core)
target_compile_options(gridline_tests_typing_octave PRIVATE ${GL_WARN})
add_test(NAME typing_octave COMMAND gridline_tests_typing_octave WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# GitHub #79: "My keys say": shortcuts named by the printed key that runs them, the / key on Dvorak.
add_executable(gridline_tests_keycaps tests/test_keycaps.cpp)
target_link_libraries(gridline_tests_keycaps PRIVATE gridline_core)
target_compile_options(gridline_tests_keycaps PRIVATE ${GL_WARN})
add_test(NAME keycaps COMMAND gridline_tests_keycaps WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# GitHub #79: keys named inside tooltips, hints, status lines and the Tracker help (read from the sources).
add_executable(gridline_tests_keycaps_texts tests/test_keycaps_texts.cpp)
target_link_libraries(gridline_tests_keycaps_texts PRIVATE gridline_core)
target_compile_options(gridline_tests_keycaps_texts PRIVATE ${GL_WARN})
add_test(NAME keycaps_texts COMMAND gridline_tests_keycaps_texts WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# K-452: sentences read as written in the text notation (macOS shows glyphs; keycaps::glyphNotation)
set_property(TEST keycaps_texts APPEND PROPERTY ENVIRONMENT GRIDLINE_DEV_KEY_TEXT=1)
add_executable(gridline_tests_pdc tests/test_pdc.cpp)
target_link_libraries(gridline_tests_pdc PRIVATE gridline_core)
target_compile_options(gridline_tests_pdc PRIVATE ${GL_WARN})
add_test(NAME pdc COMMAND gridline_tests_pdc WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
add_executable(gridline_tests_video_driver tests/test_video_driver.cpp)
target_compile_options(gridline_tests_video_driver PRIVATE ${GL_WARN})
add_test(NAME video_driver COMMAND gridline_tests_video_driver)
add_executable(gridline_tests_program_retire tests/test_program_retire.cpp)
target_link_libraries(gridline_tests_program_retire PRIVATE gridline_core)
target_compile_options(gridline_tests_program_retire PRIVATE ${GL_WARN})
add_test(NAME program_retire COMMAND gridline_tests_program_retire WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
set_tests_properties(program_retire PROPERTIES TIMEOUT 300)
add_executable(gridline_tests_automation_edit tests/test_automation_edit.cpp)
target_link_libraries(gridline_tests_automation_edit PRIVATE gridline_core)
target_compile_options(gridline_tests_automation_edit PRIVATE ${GL_WARN})
add_test(NAME automation_edit COMMAND gridline_tests_automation_edit WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_j2 tests/test_j2.cpp)
target_link_libraries(gridline_tests_j2 PRIVATE gridline_core)
target_include_directories(gridline_tests_j2 PRIVATE tests)
target_compile_options(gridline_tests_j2 PRIVATE ${GL_WARN})
add_test(NAME j2_instruments COMMAND gridline_tests_j2 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-306 (R6-10): the New project's starter kit renders under full scale (master Limiter).
add_executable(gridline_tests_k306_headroom tests/test_k306_headroom.cpp)
target_link_libraries(gridline_tests_k306_headroom PRIVATE gridline_core)
target_include_directories(gridline_tests_k306_headroom PRIVATE tests)
target_compile_options(gridline_tests_k306_headroom PRIVATE ${GL_WARN})
add_test(NAME k306_starter_headroom COMMAND gridline_tests_k306_headroom WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-217: Kerf's classic engine (GitHub #54): mod routes, ...
add_executable(gridline_tests_k217 tests/test_k217.cpp)
target_link_libraries(gridline_tests_k217 PRIVATE gridline_core)
target_include_directories(gridline_tests_k217 PRIVATE tests)
target_compile_options(gridline_tests_k217 PRIVATE ${GL_WARN})
add_test(NAME k217_kerf COMMAND gridline_tests_k217 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-307: strings from plugins and projects never reach a throwing file system call (export crash).
add_executable(gridline_tests_k307 tests/test_k307.cpp)
target_link_libraries(gridline_tests_k307 PRIVATE gridline_core)
target_include_directories(gridline_tests_k307 PRIVATE tests)
target_compile_options(gridline_tests_k307 PRIVATE ${GL_WARN})
add_test(NAME k307_safe_paths COMMAND gridline_tests_k307 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-101: Hardware Insert against a simulated device loop (ping, latency, alignment, engine send).
add_executable(gridline_tests_k101 tests/test_k101.cpp)
target_link_libraries(gridline_tests_k101 PRIVATE gridline_core)
target_include_directories(gridline_tests_k101 PRIVATE tests)
target_compile_options(gridline_tests_k101 PRIVATE ${GL_WARN})
add_test(NAME k101_hwinsert COMMAND gridline_tests_k101 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_k123 tests/test_k123.cpp)
target_link_libraries(gridline_tests_k123 PRIVATE gridline_core)
target_include_directories(gridline_tests_k123 PRIVATE tests)
target_compile_options(gridline_tests_k123 PRIVATE ${GL_WARN})
add_test(NAME k123_recording COMMAND gridline_tests_k123 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-123 core A (0.7.7): quick punch, capture while armed, start on the first sound, punch crossfades, loopback latency.
add_executable(gridline_tests_k123_core_a tests/test_k123_core_a.cpp)
target_link_libraries(gridline_tests_k123_core_a PRIVATE gridline_core)
target_include_directories(gridline_tests_k123_core_a PRIVATE tests)
target_compile_options(gridline_tests_k123_core_a PRIVATE ${GL_WARN})
add_test(NAME k123_core_a COMMAND gridline_tests_k123_core_a WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-123 stage 3: take lanes, comping, flatten.
add_executable(gridline_tests_k123_takes tests/test_k123_takes.cpp)
target_link_libraries(gridline_tests_k123_takes PRIVATE gridline_core)
target_include_directories(gridline_tests_k123_takes PRIVATE tests)
target_compile_options(gridline_tests_k123_takes PRIVATE ${GL_WARN})
add_test(NAME k123_takes COMMAND gridline_tests_k123_takes WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-123 core B: take ratings, solo and the takes list; the MIDI input filter; Recover what I just played; arming.
add_executable(gridline_tests_k123_core_b tests/test_k123_core_b.cpp)
target_link_libraries(gridline_tests_k123_core_b PRIVATE gridline_core)
target_include_directories(gridline_tests_k123_core_b PRIVATE src tests)
target_compile_options(gridline_tests_k123_core_b PRIVATE ${GL_WARN})
add_test(NAME k123_core_b COMMAND gridline_tests_k123_core_b WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-214: Mackie Control / HUI surfaces against a simulated device; K-278: the Mackie transport template.
add_executable(gridline_tests_k214 tests/test_k214.cpp)
target_link_libraries(gridline_tests_k214 PRIVATE gridline_core)
target_include_directories(gridline_tests_k214 PRIVATE tests)
target_compile_options(gridline_tests_k214 PRIVATE ${GL_WARN})
add_test(NAME k214_mackie COMMAND gridline_tests_k214 WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# Launchpad Pro [MK3]: a virtual unit against the surface controller (handshake, LEDs, pages, faders).
add_executable(gridline_tests_k078_launchpad tests/test_k078_launchpad.cpp)
target_link_libraries(gridline_tests_k078_launchpad PRIVATE gridline_core)
target_include_directories(gridline_tests_k078_launchpad PRIVATE src tests)
target_compile_options(gridline_tests_k078_launchpad PRIVATE ${GL_WARN})
add_test(NAME k078_launchpad COMMAND gridline_tests_k078_launchpad WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# GitHub #58: hidden, narrow and folded mixer strips (views, undo, saving, collaboration, Mackie banks).
add_executable(gridline_tests_mixer_hide tests/test_mixer_hide.cpp)
target_link_libraries(gridline_tests_mixer_hide PRIVATE gridline_core)
target_include_directories(gridline_tests_mixer_hide PRIVATE tests)
target_compile_options(gridline_tests_mixer_hide PRIVATE ${GL_WARN})
add_test(NAME mixer_hide COMMAND gridline_tests_mixer_hide WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# GitHub #58: hidden browser folders (the saved list, nested folders, search filtering).
add_executable(gridline_tests_browser_hidden tests/test_browser_hidden.cpp)
target_link_libraries(gridline_tests_browser_hidden PRIVATE gridline_core)
target_include_directories(gridline_tests_browser_hidden PRIVATE tests)
target_compile_options(gridline_tests_browser_hidden PRIVATE ${GL_WARN})
add_test(NAME browser_hidden COMMAND gridline_tests_browser_hidden WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# k078-flkey: Novation FLkey keyboards (both generations) against a virtual device per model.
add_executable(gridline_tests_flkey tests/test_flkey.cpp)
target_link_libraries(gridline_tests_flkey PRIVATE gridline_core)
target_include_directories(gridline_tests_flkey PRIVATE tests)
target_compile_options(gridline_tests_flkey PRIVATE ${GL_WARN})
add_test(NAME flkey_surface COMMAND gridline_tests_flkey WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# J-32: level laws (Matrix FM pluck / waveshaper), Maximus decode, live-mode offline render.
add_executable(gridline_tests_j32 tests/test_j32.cpp)
target_link_libraries(gridline_tests_j32 PRIVATE gridline_core)
target_include_directories(gridline_tests_j32 PRIVATE tests)
target_compile_options(gridline_tests_j32 PRIVATE ${GL_WARN})
add_test(NAME j32_levels COMMAND gridline_tests_j32 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# J-48: interface sounds (loader, real-time mix without allocation, muting rules, settings).
add_executable(gridline_tests_ui_sounds tests/test_ui_sounds.cpp)
target_link_libraries(gridline_tests_ui_sounds PRIVATE gridline_core)
target_include_directories(gridline_tests_ui_sounds PRIVATE tests)
target_compile_options(gridline_tests_ui_sounds PRIVATE ${GL_WARN})
add_test(NAME ui_sounds COMMAND gridline_tests_ui_sounds WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# J-67: smooth scrolling and elastic edges (scroll model).
add_executable(gridline_tests_smooth_scroll tests/test_smooth_scroll.cpp)
target_link_libraries(gridline_tests_smooth_scroll PRIVATE gridline_core)
target_include_directories(gridline_tests_smooth_scroll PRIVATE tests)
target_compile_options(gridline_tests_smooth_scroll PRIVATE ${GL_WARN})
add_test(NAME smooth_scroll COMMAND gridline_tests_smooth_scroll WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# J-188: smooth zooming (zoom glide model, motion switch).
add_executable(gridline_tests_smooth_zoom tests/test_smooth_zoom.cpp)
target_link_libraries(gridline_tests_smooth_zoom PRIVATE gridline_core)
target_include_directories(gridline_tests_smooth_zoom PRIVATE tests)
target_compile_options(gridline_tests_smooth_zoom PRIVATE ${GL_WARN})
add_test(NAME smooth_zoom COMMAND gridline_tests_smooth_zoom WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# K-410: trackpad gestures (pinch zoom, 2D pan, smart-zoom, Windows trackers, settings).
add_executable(gridline_tests_k410_trackpad_gestures tests/test_k410_trackpad_gestures.cpp)
target_link_libraries(gridline_tests_k410_trackpad_gestures PRIVATE gridline_core)
target_include_directories(gridline_tests_k410_trackpad_gestures PRIVATE tests)
target_compile_options(gridline_tests_k410_trackpad_gestures PRIVATE ${GL_WARN})
add_test(NAME test_k410_trackpad_gestures COMMAND gridline_tests_k410_trackpad_gestures WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# J-99: smooth freehand drawing (stroke fill, one-euro filter, edge-preserving pass, undo grouping).
add_executable(gridline_tests_draw_smooth tests/test_draw_smooth.cpp)
target_link_libraries(gridline_tests_draw_smooth PRIVATE gridline_core)
target_include_directories(gridline_tests_draw_smooth PRIVATE tests)
target_compile_options(gridline_tests_draw_smooth PRIVATE ${GL_WARN})
add_test(NAME draw_smooth COMMAND gridline_tests_draw_smooth WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# J-83: wheel routing over mixer controls (thin mixer scrolls, wide adjusts, momentum, setting).
add_executable(gridline_tests_wheel_route tests/test_wheel_route.cpp)
target_link_libraries(gridline_tests_wheel_route PRIVATE gridline_core)
target_include_directories(gridline_tests_wheel_route PRIVATE tests)
target_compile_options(gridline_tests_wheel_route PRIVATE ${GL_WARN})
add_test(NAME wheel_route COMMAND gridline_tests_wheel_route WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
add_executable(gridline_tests_mixer_zones tests/test_mixer_zones.cpp)
target_link_libraries(gridline_tests_mixer_zones PRIVATE gridline_core)
target_include_directories(gridline_tests_mixer_zones PRIVATE tests)
target_compile_options(gridline_tests_mixer_zones PRIVATE ${GL_WARN})
add_test(NAME mixer_zones COMMAND gridline_tests_mixer_zones WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# J-84: channel rack layout (knobs at every width / length, name truncation, step scroll) and rack wheel routing.
add_executable(gridline_tests_k104_theme_import tests/test_k104_theme_import.cpp)
target_link_libraries(gridline_tests_k104_theme_import PRIVATE gridline_core)
target_include_directories(gridline_tests_k104_theme_import PRIVATE tests)
target_compile_options(gridline_tests_k104_theme_import PRIVATE ${GL_WARN})
add_test(NAME k104_theme_import COMMAND gridline_tests_k104_theme_import WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
add_executable(gridline_tests_rack_layout tests/test_rack_layout.cpp)
target_link_libraries(gridline_tests_rack_layout PRIVATE gridline_core)
target_include_directories(gridline_tests_rack_layout PRIVATE tests)
target_compile_options(gridline_tests_rack_layout PRIVATE ${GL_WARN})
add_test(NAME rack_layout COMMAND gridline_tests_rack_layout WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
add_executable(gridline_tests_j1 tests/test_j1.cpp)
target_link_libraries(gridline_tests_j1 PRIVATE gridline_core)
target_compile_options(gridline_tests_j1 PRIVATE ${GL_WARN})
add_test(NAME j1_effects COMMAND gridline_tests_j1 WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# J-92: every built-in plugin parameter recorded as working still changes the output
# (fast check against tests/param_audit_baseline.tsv; full sweep: gridline param-audit).
add_executable(gridline_tests_plugin_param_audit tests/test_plugin_param_audit.cpp)
target_link_libraries(gridline_tests_plugin_param_audit PRIVATE gridline_core)
target_compile_options(gridline_tests_plugin_param_audit PRIVATE ${GL_WARN})
add_test(NAME plugin_param_audit COMMAND gridline_tests_plugin_param_audit WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
set_tests_properties(plugin_param_audit PROPERTIES TIMEOUT 900)
add_executable(gridline_tests_bitcrush_range tests/test_bitcrush_range.cpp)
target_link_libraries(gridline_tests_bitcrush_range PRIVATE gridline_core)
target_compile_options(gridline_tests_bitcrush_range PRIVATE ${GL_WARN})
add_test(NAME bitcrush_range COMMAND gridline_tests_bitcrush_range WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# J-136: one reset-or-type rule for the double-click of every parameter control.
add_executable(gridline_tests_param_reset tests/test_param_reset.cpp)
target_link_libraries(gridline_tests_param_reset PRIVATE gridline_core)
target_include_directories(gridline_tests_param_reset PRIVATE tests)
target_compile_options(gridline_tests_param_reset PRIVATE ${GL_WARN})
add_test(NAME j136_param_reset COMMAND gridline_tests_param_reset WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
add_executable(gridline_tests_j33 tests/test_j33.cpp)
target_link_libraries(gridline_tests_j33 PRIVATE gridline_core)
target_include_directories(gridline_tests_j33 PRIVATE tests)
target_compile_options(gridline_tests_j33 PRIVATE ${GL_WARN})
add_test(NAME j33_instruments COMMAND gridline_tests_j33 WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
add_executable(gridline_tests_j41 tests/test_j41.cpp)
target_link_libraries(gridline_tests_j41 PRIVATE gridline_core)
target_include_directories(gridline_tests_j41 PRIVATE tests)
target_compile_options(gridline_tests_j41 PRIVATE ${GL_WARN})
add_test(NAME j41_articulators COMMAND gridline_tests_j41 WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
add_executable(gridline_tests_j50 tests/test_j50.cpp)
target_link_libraries(gridline_tests_j50 PRIVATE gridline_core)
target_include_directories(gridline_tests_j50 PRIVATE tests)
target_compile_options(gridline_tests_j50 PRIVATE ${GL_WARN})
add_test(NAME j50_matrixfm_reference COMMAND gridline_tests_j50 WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
add_executable(gridline_tests_kappa1 tests/test_kappa1.cpp)
target_link_libraries(gridline_tests_kappa1 PRIVATE gridline_core)
target_compile_options(gridline_tests_kappa1 PRIVATE ${GL_WARN})
add_test(NAME kappa1 COMMAND gridline_tests_kappa1 WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
add_executable(gridline_tests_j26 tests/test_j26.cpp)
target_link_libraries(gridline_tests_j26 PRIVATE gridline_core)
target_compile_options(gridline_tests_j26 PRIVATE ${GL_WARN})
add_test(NAME j26_effects COMMAND gridline_tests_j26 WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
add_executable(gridline_tests_j35 tests/test_j35.cpp)
target_link_libraries(gridline_tests_j35 PRIVATE gridline_core)
target_compile_options(gridline_tests_j35 PRIVATE ${GL_WARN})
add_test(NAME j35_effects COMMAND gridline_tests_j35 WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
add_executable(gridline_tests_j42 tests/test_j42.cpp)
target_link_libraries(gridline_tests_j42 PRIVATE gridline_core)
target_compile_options(gridline_tests_j42 PRIVATE ${GL_WARN})
add_test(NAME j42_effects COMMAND gridline_tests_j42 WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
add_executable(gridline_tests_kappa2 tests/test_kappa2.cpp)
target_link_libraries(gridline_tests_kappa2 PRIVATE gridline_core)
target_compile_options(gridline_tests_kappa2 PRIVATE ${GL_WARN})
add_test(NAME kappa2 COMMAND gridline_tests_kappa2 WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
add_executable(gridline_tests_kappa3 tests/test_kappa3.cpp)
target_link_libraries(gridline_tests_kappa3 PRIVATE gridline_core)
target_compile_options(gridline_tests_kappa3 PRIVATE ${GL_WARN})
add_test(NAME kappa3 COMMAND gridline_tests_kappa3 WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
add_executable(gridline_tests_wavpack tests/test_wavpack.cpp)
target_link_libraries(gridline_tests_wavpack PRIVATE gridline_core)
target_compile_options(gridline_tests_wavpack PRIVATE ${GL_WARN})
add_test(NAME wavpack COMMAND gridline_tests_wavpack WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
add_executable(gridline_tests_rawnorm tests/test_rawnorm.cpp)
target_link_libraries(gridline_tests_rawnorm PRIVATE gridline_core)
target_compile_options(gridline_tests_rawnorm PRIVATE ${GL_WARN})
add_test(NAME rawnorm COMMAND gridline_tests_rawnorm WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_flp tests/test_flp.cpp)
target_link_libraries(gridline_tests_flp PRIVATE gridline_core)
add_test(NAME flp_import COMMAND gridline_tests_flp WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_flp_gen2 tests/test_flp_gen2.cpp)
target_link_libraries(gridline_tests_flp_gen2 PRIVATE gridline_core)
target_compile_options(gridline_tests_flp_gen2 PRIVATE ${GL_WARN})
add_test(NAME flp_gen2 COMMAND gridline_tests_flp_gen2 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_flp_export tests/test_flp_export.cpp)
target_link_libraries(gridline_tests_flp_export PRIVATE gridline_core)
target_compile_options(gridline_tests_flp_export PRIVATE ${GL_WARN})
add_test(NAME flp_export COMMAND gridline_tests_flp_export WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_flp_export_perf tests/test_flp_export_perf.cpp)
target_link_libraries(gridline_tests_flp_export_perf PRIVATE gridline_core)
target_compile_options(gridline_tests_flp_export_perf PRIVATE ${GL_WARN})
add_test(NAME flp_export_perf COMMAND gridline_tests_flp_export_perf WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_flp_standin tests/test_flp_standin.cpp)
target_link_libraries(gridline_tests_flp_standin PRIVATE gridline_core)
target_compile_options(gridline_tests_flp_standin PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_flp_standin PRIVATE GRIDLINE_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
add_test(NAME flp_standin COMMAND gridline_tests_flp_standin WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_flp_suite tests/test_flp_suite.cpp)  # K-110
target_link_libraries(gridline_tests_flp_suite PRIVATE gridline_core)
target_compile_options(gridline_tests_flp_suite PRIVATE ${GL_WARN})
add_test(NAME flp_suite COMMAND gridline_tests_flp_suite WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_flp_dec3 tests/test_flp_dec3.cpp)
target_link_libraries(gridline_tests_flp_dec3 PRIVATE gridline_core)
target_compile_options(gridline_tests_flp_dec3 PRIVATE ${GL_WARN})
add_test(NAME flp_dec3 COMMAND gridline_tests_flp_dec3 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_flp_mixer tests/test_flp_mixer.cpp)
target_link_libraries(gridline_tests_flp_mixer PRIVATE gridline_core)
target_compile_options(gridline_tests_flp_mixer PRIVATE ${GL_WARN})
add_test(NAME flp_mixer COMMAND gridline_tests_flp_mixer WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_flp_fx2 tests/test_flp_fx2.cpp)
target_link_libraries(gridline_tests_flp_fx2 PRIVATE gridline_core)
target_compile_options(gridline_tests_flp_fx2 PRIVATE ${GL_WARN})
add_test(NAME flp_fx2 COMMAND gridline_tests_flp_fx2 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_flp_generators tests/test_flp_generators.cpp)
target_link_libraries(gridline_tests_flp_generators PRIVATE gridline_core)
target_compile_options(gridline_tests_flp_generators PRIVATE ${GL_WARN})
add_test(NAME flp_generators COMMAND gridline_tests_flp_generators WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_arrangement tests/test_arrangement.cpp)
target_link_libraries(gridline_tests_arrangement PRIVATE gridline_core)
target_compile_options(gridline_tests_arrangement PRIVATE ${GL_WARN})
add_test(NAME arrangement COMMAND gridline_tests_arrangement WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-406: multiple arrangements (reorder, 1-step undo, JSON round-trip, export single/all, MCP move, collab sync).
add_executable(gridline_tests_k406_arrangements tests/test_k406_arrangements.cpp)
target_link_libraries(gridline_tests_k406_arrangements PRIVATE gridline_core)
target_include_directories(gridline_tests_k406_arrangements PRIVATE tests)
target_compile_options(gridline_tests_k406_arrangements PRIVATE ${GL_WARN})
add_test(NAME k406_arrangements COMMAND gridline_tests_k406_arrangements WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-407 / K-416 / K-417: phase-locked tempo-synced preview, waveform scrubbing, pitch transpose.
add_executable(gridline_tests_k407_browser_preview tests/test_k407_browser_preview.cpp)
target_link_libraries(gridline_tests_k407_browser_preview PRIVATE gridline_core)
target_include_directories(gridline_tests_k407_browser_preview PRIVATE tests)
target_compile_options(gridline_tests_k407_browser_preview PRIVATE ${GL_WARN})
add_test(NAME k407_browser_preview COMMAND gridline_tests_k407_browser_preview WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_corpus tests/test_corpus.cpp)
target_link_libraries(gridline_tests_corpus PRIVATE gridline_core)
target_compile_options(gridline_tests_corpus PRIVATE ${GL_WARN})
add_test(NAME corpus COMMAND gridline_tests_corpus WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# GitHub issue #51: playlists saved before FL 12.9 (99, 199 or 500 tracks by version, or by the clips).
add_executable(gridline_tests_flp_legacy_tracks tests/test_flp_legacy_tracks.cpp)
target_link_libraries(gridline_tests_flp_legacy_tracks PRIVATE gridline_core)
target_compile_options(gridline_tests_flp_legacy_tracks PRIVATE ${GL_WARN})
add_test(NAME flp_legacy_tracks COMMAND gridline_tests_flp_legacy_tracks WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_browser tests/test_browser.cpp)
target_link_libraries(gridline_tests_browser PRIVATE gridline_core)
target_include_directories(gridline_tests_browser PRIVATE tests)
target_compile_options(gridline_tests_browser PRIVATE ${GL_WARN})
add_test(NAME browser COMMAND gridline_tests_browser WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# Every plugin listing shows each category once; Chater is listed under Multi FX.
add_executable(gridline_tests_k380_categories tests/test_k380_categories.cpp)
target_link_libraries(gridline_tests_k380_categories PRIVATE gridline_core)
target_include_directories(gridline_tests_k380_categories PRIVATE tests)
target_compile_options(gridline_tests_k380_categories PRIVATE ${GL_WARN})
add_test(NAME k380_categories COMMAND gridline_tests_k380_categories WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})

# K-410 Part 2: Linux native pinch-to-zoom gestures (Wayland zwp_pointer_gestures_v1 + X11 XI 2.4).
add_executable(gridline_tests_k410_linux_gestures tests/test_k410_linux_gestures.cpp src/app/LinuxGestures.cpp)
target_link_libraries(gridline_tests_k410_linux_gestures PRIVATE gridline_core)
target_include_directories(gridline_tests_k410_linux_gestures PRIVATE src tests)
target_compile_definitions(gridline_tests_k410_linux_gestures PRIVATE GRIDLINE_LINUX_GESTURES_NO_SDL=1)
target_compile_options(gridline_tests_k410_linux_gestures PRIVATE ${GL_WARN})
add_test(NAME test_k410_linux_gestures COMMAND gridline_tests_k410_linux_gestures WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

# GitHub #73: the guide to the instruments covers every instrument the pickers offer, in the page's order, each with a picture.
add_executable(gridline_tests_instrument_guide tests/test_instrument_guide.cpp)
target_link_libraries(gridline_tests_instrument_guide PRIVATE gridline_core)
target_include_directories(gridline_tests_instrument_guide PRIVATE tests)
target_compile_options(gridline_tests_instrument_guide PRIVATE ${GL_WARN})
add_test(NAME instrument_guide COMMAND gridline_tests_instrument_guide WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# K-161: sliced loops (.rx2), tagged loops (.caf), AIFF / WAV loop chunks, loop files into a project.
add_executable(gridline_tests_loop_files tests/test_loop_files.cpp)
target_link_libraries(gridline_tests_loop_files PRIVATE gridline_core)
target_include_directories(gridline_tests_loop_files PRIVATE tests)
target_compile_options(gridline_tests_loop_files PRIVATE ${GL_WARN})
add_test(NAME loop_files COMMAND gridline_tests_loop_files WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# J-75: drags from other applications (planning, formats, headers; macOS: pasteboards + the window's drag destination).
add_executable(gridline_tests_external_drop tests/test_external_drop.cpp)
target_link_libraries(gridline_tests_external_drop PRIVATE gridline_core)
target_include_directories(gridline_tests_external_drop PRIVATE tests)
target_compile_options(gridline_tests_external_drop PRIVATE ${GL_WARN})
add_test(NAME external_drop COMMAND gridline_tests_external_drop WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# J-97: drop-to-replace on the channel rack (row zones, sample slots, name policy).
add_executable(gridline_tests_j97 tests/test_j97.cpp)
target_link_libraries(gridline_tests_j97 PRIVATE gridline_core)
target_include_directories(gridline_tests_j97 PRIVATE tests)
target_compile_options(gridline_tests_j97 PRIVATE ${GL_WARN})
add_test(NAME j97 COMMAND gridline_tests_j97 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-16 / K-18: browser file operations (rename, folders, moves, the trash, project references
# and undo) and favourite plugins (settings round trip, picker order).
add_executable(gridline_tests_k18 tests/test_k18.cpp)
target_link_libraries(gridline_tests_k18 PRIVATE gridline_core)
target_include_directories(gridline_tests_k18 PRIVATE tests)
target_compile_options(gridline_tests_k18 PRIVATE ${GL_WARN})
add_test(NAME k18_file_ops COMMAND gridline_tests_k18 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-6: ASIO backend: sample formats, buffer sizes, channel plan and the host on the simulated
# driver (every platform); the registry driver list (Windows only, passes with none installed).
add_executable(gridline_tests_asio tests/test_asio.cpp)
target_link_libraries(gridline_tests_asio PRIVATE gridline_core)
target_include_directories(gridline_tests_asio PRIVATE tests)
target_compile_options(gridline_tests_asio PRIVATE ${GL_WARN})
add_test(NAME k6_asio COMMAND gridline_tests_asio WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-95: Windows WASAPI Exclusive backend (format negotiation, packing, latency math, fallback state machine).
add_executable(gridline_tests_k95_wasapi_backend tests/test_k95_wasapi_backend.cpp)
target_link_libraries(gridline_tests_k95_wasapi_backend PRIVATE gridline_core)
target_include_directories(gridline_tests_k95_wasapi_backend PRIVATE tests)
target_compile_options(gridline_tests_k95_wasapi_backend PRIVATE ${GL_WARN})
add_test(NAME test_k95_wasapi_backend COMMAND gridline_tests_k95_wasapi_backend WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-323: 32-bit Windows bridge prep (bitness-independent Sandbox SHM ABI, PE32 detection, bridge32 routing).
add_executable(gridline_tests_k323_bridge32_abi tests/test_k323_bridge32_abi.cpp)
target_link_libraries(gridline_tests_k323_bridge32_abi PRIVATE gridline_core)
target_include_directories(gridline_tests_k323_bridge32_abi PRIVATE tests)
target_compile_options(gridline_tests_k323_bridge32_abi PRIVATE ${GL_WARN})
add_test(NAME test_k323_bridge32_abi COMMAND gridline_tests_k323_bridge32_abi WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
if(WIN32)
  add_executable(gridline_tests_asio_win tests/test_asio_win.cpp)
  target_link_libraries(gridline_tests_asio_win PRIVATE gridline_core)
  target_include_directories(gridline_tests_asio_win PRIVATE tests)
  target_compile_options(gridline_tests_asio_win PRIVATE ${GL_WARN})
  add_test(NAME k6_asio_drivers COMMAND gridline_tests_asio_win WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
endif()
# K-357: JACK / PipeWire audio backend: port planning & sanitization, fake-server host lifecycle,
# per-track input routing, extra stereo outputs, saved links, collab isolation, 0 audio-thread allocs.
add_executable(gridline_tests_k357_jack_audio tests/test_k357_jack_audio.cpp)
target_link_libraries(gridline_tests_k357_jack_audio PRIVATE gridline_core)
target_include_directories(gridline_tests_k357_jack_audio PRIVATE tests)
target_compile_options(gridline_tests_k357_jack_audio PRIVATE ${GL_WARN})
add_test(NAME k357_jack_audio COMMAND gridline_tests_k357_jack_audio WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# J-143: the OUT meter (level meter ballistics, master bus peak) and the shipped templates.
add_executable(gridline_tests_j143 tests/test_j143.cpp)
target_link_libraries(gridline_tests_j143 PRIVATE gridline_core)
target_include_directories(gridline_tests_j143 PRIVATE tests)
target_compile_options(gridline_tests_j143 PRIVATE ${GL_WARN})
add_test(NAME j143_out_meter COMMAND gridline_tests_j143 WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# K-383: the Clips layout's track meters (top weighted 0..-60 dB scale, ticks, colour zones, ballistics).
add_executable(gridline_tests_k383 tests/test_k383_clips_meter.cpp)
target_link_libraries(gridline_tests_k383 PRIVATE gridline_core)
target_include_directories(gridline_tests_k383 PRIVATE tests)
target_compile_options(gridline_tests_k383 PRIVATE ${GL_WARN})
add_test(NAME k383_clips_meter COMMAND gridline_tests_k383 WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# J-89: update check (versions, release JSON, downloads per platform, SHA256SUMS, schedule; no network).
add_executable(gridline_tests_update tests/test_update.cpp)
target_link_libraries(gridline_tests_update PRIVATE gridline_core)
target_include_directories(gridline_tests_update PRIVATE tests)
target_compile_options(gridline_tests_update PRIVATE ${GL_WARN})
add_test(NAME update_check COMMAND gridline_tests_update WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# Automatic updates: signatures (SHA-512, Ed25519, minisign), how this copy was installed and what
# may be done for it, the swap / rollback / recovery machinery, and the splash flow against a local
# stand-in server with faults (127.0.0.1 only; never GitHub).
foreach(t update_verify update_install update_apply update_flow)
  add_executable(gridline_tests_${t} tests/test_${t}.cpp)
  target_link_libraries(gridline_tests_${t} PRIVATE gridline_core)
  target_include_directories(gridline_tests_${t} PRIVATE tests)
  target_compile_options(gridline_tests_${t} PRIVATE ${GL_WARN})
  add_test(NAME ${t} COMMAND gridline_tests_${t} WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  set_tests_properties(${t} PROPERTIES ENVIRONMENT "GRIDLINE_NO_UPDATE_CHECK=1" TIMEOUT 600)
endforeach()
# (the flow's offline, slow-server and stall cases are timed in seconds against a local server)
set_tests_properties(update_flow PROPERTIES RUN_SERIAL TRUE)
# J-125: the forms of the version (0.7.0-beta.1, 0.7.0, 0.7.0~beta.1, rpm Release) agree in CMake,
# tools/release/version.sh, GridlineVersion.h, `gridline --version`, the Info.plists and .rc files.
add_test(NAME version_forms COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_SOURCE_DIR} -DBIN=${CMAKE_BINARY_DIR} -DCLI=$<TARGET_FILE:gridline>
                                    -P ${CMAKE_SOURCE_DIR}/tests/version_forms.cmake)
# J-111: collaboration core (replicated document, sessions, undo locality, op log, files, policy,
# relay, conflicts and admin review, signatures, profiles), all in memory with fixed seeds.
add_executable(gridline_tests_collab tests/test_collab.cpp)
target_link_libraries(gridline_tests_collab PRIVATE gridline_core)
target_include_directories(gridline_tests_collab PRIVATE tests)
target_compile_options(gridline_tests_collab PRIVATE ${GL_WARN})
add_test(NAME collab COMMAND gridline_tests_collab WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(collab PROPERTIES TIMEOUT 600)
# J-111: encrypted reliable link (loss, reordering, tampering), invites, reply / expiry / reuse, the
# version gate between peers, relaying through a collaborator, introductions, reconnects (in memory).
add_executable(gridline_tests_collab_net tests/test_collab_net.cpp)
target_link_libraries(gridline_tests_collab_net PRIVATE gridline_core)
target_include_directories(gridline_tests_collab_net PRIVATE tests)
target_compile_options(gridline_tests_collab_net PRIVATE ${GL_WARN})
add_test(NAME collab_net COMMAND gridline_tests_collab_net WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(collab_net PROPERTIES TIMEOUT 600)
# K-174: joining between two networks: invite and reply codes as chat apps leave them, ICE
# agents that give up after 40 s, late and early reply codes, expiry, wrong codes, plain words.
add_executable(gridline_tests_collab_join tests/test_collab_join.cpp)
target_link_libraries(gridline_tests_collab_join PRIVATE gridline_core)
target_include_directories(gridline_tests_collab_join PRIVATE tests)
target_compile_options(gridline_tests_collab_join PRIVATE ${GL_WARN})
add_test(NAME k174_collab_join COMMAND gridline_tests_collab_join WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k174_collab_join PROPERTIES TIMEOUT 600)
# K-328: quitting while the router port mapper's threads still run (libplum's cleanup is never
# joined): its state outlives static teardown, so the process ends cleanly (was: abort, exit 134).
add_executable(gridline_tests_collab_quit tests/test_collab_quit.cpp)
target_link_libraries(gridline_tests_collab_quit PRIVATE gridline_core)
target_include_directories(gridline_tests_collab_quit PRIVATE tests)
target_compile_options(gridline_tests_collab_quit PRIVATE ${GL_WARN})
add_test(NAME k328_collab_quit COMMAND gridline_tests_collab_quit WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k328_collab_quit PROPERTIES TIMEOUT 120)
# K-174: the real ICE agents behind simulated home routers on 127.0.0.1 (no special rights):
# a late reply code, an old invite behind a router that forgets idle ports, a symmetric router.
# Runs in real time (about 8 minutes).
if(GRIDLINE_COLLAB AND NOT WIN32)
  add_executable(gridline_tests_collab_nat tests/test_collab_nat.cpp)
  target_link_libraries(gridline_tests_collab_nat PRIVATE gridline_core gridline_juice)
  target_include_directories(gridline_tests_collab_nat PRIVATE tests)
  target_compile_options(gridline_tests_collab_nat PRIVATE ${GL_WARN})
  add_test(NAME k174_collab_nat COMMAND gridline_tests_collab_nat WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  set_tests_properties(k174_collab_nat PROPERTIES TIMEOUT 1200)
endif()
# J-111: sound and playback stay on each computer (two collaborators with real engines, offline).
add_executable(gridline_tests_collab_local tests/test_collab_local.cpp)
target_link_libraries(gridline_tests_collab_local PRIVATE gridline_core)
target_include_directories(gridline_tests_collab_local PRIVATE tests)
target_compile_options(gridline_tests_collab_local PRIVATE ${GL_WARN})
add_test(NAME collab_local COMMAND gridline_tests_collab_local WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-348: the Patch Player between two collaborators (patch, Bank and Patch, a note's program change, undo).
add_executable(gridline_tests_k348_collab_patchplayer tests/test_k348_collab_patchplayer.cpp)
target_link_libraries(gridline_tests_k348_collab_patchplayer PRIVATE gridline_core)
target_include_directories(gridline_tests_k348_collab_patchplayer PRIVATE src tests)
target_compile_options(gridline_tests_k348_collab_patchplayer PRIVATE ${GL_WARN})
add_test(NAME k348_collab_patchplayer COMMAND gridline_tests_k348_collab_patchplayer WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k348_collab_patchplayer PROPERTIES TIMEOUT 600)
# Steps on an audio clip channel (the rack's row of steps in every layout) in a collaboration session:
# synced, one undo step, both computers play the same, the playlist audio clip untouched.
add_executable(gridline_tests_k078_clips_rack_collab tests/test_k078_clips_rack_collab.cpp)
target_link_libraries(gridline_tests_k078_clips_rack_collab PRIVATE gridline_core)
target_include_directories(gridline_tests_k078_clips_rack_collab PRIVATE src tests)
target_compile_options(gridline_tests_k078_clips_rack_collab PRIVATE ${GL_WARN})
add_test(NAME k078_clips_rack_collab COMMAND gridline_tests_k078_clips_rack_collab WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k078_clips_rack_collab PROPERTIES TIMEOUT 600)
# GitHub #58 and #74: clone with or without notes, hide channels from the rack, a channel's
# sequence in a new pattern, every selected note resized, the colour new channels and patterns take.
add_executable(gridline_tests_rack_tools tests/test_rack_tools.cpp)
target_link_libraries(gridline_tests_rack_tools PRIVATE gridline_core)
target_include_directories(gridline_tests_rack_tools PRIVATE tests)
target_compile_options(gridline_tests_rack_tools PRIVATE ${GL_WARN})
add_test(NAME rack_tools COMMAND gridline_tests_rack_tools WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_k351_duplicate_empty tests/test_k351_duplicate_empty.cpp)  # K-351
target_link_libraries(gridline_tests_k351_duplicate_empty PRIVATE gridline_core)
target_include_directories(gridline_tests_k351_duplicate_empty PRIVATE src tests)
target_compile_options(gridline_tests_k351_duplicate_empty PRIVATE ${GL_WARN})
add_test(NAME k351_duplicate_empty COMMAND gridline_tests_k351_duplicate_empty WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_k078p2_new_pattern_clip tests/test_k078p2_new_pattern_clip.cpp)  # Copy to a new pattern places its clip
target_link_libraries(gridline_tests_k078p2_new_pattern_clip PRIVATE gridline_core)
target_include_directories(gridline_tests_k078p2_new_pattern_clip PRIVATE src tests)
target_compile_options(gridline_tests_k078p2_new_pattern_clip PRIVATE ${GL_WARN})
add_test(NAME k078p2_new_pattern_clip COMMAND gridline_tests_k078p2_new_pattern_clip WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-255: a lane per channel (its own grid, length and mode): fields, files, undo, collaboration, MCP.
add_executable(gridline_tests_k255_lanes tests/test_k255_lanes.cpp)
target_link_libraries(gridline_tests_k255_lanes PRIVATE gridline_core)
target_include_directories(gridline_tests_k255_lanes PRIVATE tests)
target_compile_options(gridline_tests_k255_lanes PRIVATE ${GL_WARN})
add_test(NAME k255_lanes COMMAND gridline_tests_k255_lanes WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-255: lanes play exactly (5 and 7 a bar, run-on lanes, Clips slots, burn, MIDI and FL export).
add_executable(gridline_tests_k255_timing tests/test_k255_timing.cpp)
target_link_libraries(gridline_tests_k255_timing PRIVATE gridline_core)
target_include_directories(gridline_tests_k255_timing PRIVATE tests)
target_compile_options(gridline_tests_k255_timing PRIVATE ${GL_WARN})
add_test(NAME k255_timing COMMAND gridline_tests_k255_timing WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(collab_local PROPERTIES TIMEOUT 600)
# J-146: presence on the welcome screen (authenticated probes both ways, strangers, removed,
# hidden, other versions, no answer, transitive), project cards and the list model (in memory).
# K-141: undo and redo in a collaborative project: your own history, one of your steps per
# press, collaborators' later edits stay (with a message), redo, local settings, limits, reopening.
add_executable(gridline_tests_collab_undo tests/test_collab_undo.cpp)
target_link_libraries(gridline_tests_collab_undo PRIVATE gridline_core)
target_include_directories(gridline_tests_collab_undo PRIVATE tests)
target_compile_options(gridline_tests_collab_undo PRIVATE ${GL_WARN})
add_test(NAME k141_collab_undo COMMAND gridline_tests_collab_undo WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k141_collab_undo PROPERTIES TIMEOUT 900)
# K-314 B: every song field compared by its operator== and carried by collaboration (source checks), every
# shared song setting reaching a collaborator, older projects keeping theirs, record safe, view state per
# person, tracks the Clips layout shows on one computer only.
add_executable(gridline_tests_k314b tests/test_k314b.cpp)
target_link_libraries(gridline_tests_k314b PRIVATE gridline_core)
target_include_directories(gridline_tests_k314b PRIVATE tests)
target_compile_options(gridline_tests_k314b PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_k314b PRIVATE GRIDLINE_SOURCE_DIR="${CMAKE_SOURCE_DIR}")  # reads core/Song.h, core/Types.h, collab/Session.cpp
add_test(NAME k314b_collab_fields COMMAND gridline_tests_k314b WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k314b_collab_fields PROPERTIES TIMEOUT 600)
# The Stage: geometry, grouping and label rules, Arrange by sound, Distance and Focus, pan laws, the room, bit-exact old projects, undo, collaborators, FL export.
add_executable(gridline_tests_k188_stage tests/test_k188_stage.cpp)
target_link_libraries(gridline_tests_k188_stage PRIVATE gridline_core)
target_include_directories(gridline_tests_k188_stage PRIVATE tests)
target_compile_options(gridline_tests_k188_stage PRIVATE ${GL_WARN})
add_test(NAME k188_stage COMMAND gridline_tests_k188_stage WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k188_stage PROPERTIES TIMEOUT 600)
# Compact groups on the Stage (a mockup behind a switch): the chip's size and hit-testing, a drop beside
# it reaching the stage, and the focus rules that open and close a group.
add_executable(gridline_tests_stage_compact tests/test_stage_compact.cpp)
target_link_libraries(gridline_tests_stage_compact PRIVATE gridline_core)
target_include_directories(gridline_tests_stage_compact PRIVATE tests)
target_compile_options(gridline_tests_stage_compact PRIVATE ${GL_WARN})
add_test(NAME stage_compact COMMAND gridline_tests_stage_compact WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# Stage rooms: rooms and their edits, moving tracks between rooms (one undo step), templates, save / load,
# each room's own sound, room width, the box selection rules, collaborators, FL export.
add_executable(gridline_tests_k224_rooms tests/test_k224_rooms.cpp)
target_link_libraries(gridline_tests_k224_rooms PRIVATE gridline_core)
target_include_directories(gridline_tests_k224_rooms PRIVATE tests)
target_compile_options(gridline_tests_k224_rooms PRIVATE ${GL_WARN})
add_test(NAME k224_rooms COMMAND gridline_tests_k224_rooms WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k224_rooms PROPERTIES TIMEOUT 600)
# Tracks from the playlist on the Stage: the selection and a marker area resolved to mixer tracks, the
# marker areas, free places at the front, the arrange presets, and the edits (one undo step each).
add_executable(gridline_tests_stage_pick tests/test_stage_pick.cpp)
target_link_libraries(gridline_tests_stage_pick PRIVATE gridline_core)
target_include_directories(gridline_tests_stage_pick PRIVATE tests)
target_compile_options(gridline_tests_stage_pick PRIVATE ${GL_WARN})
add_test(NAME stage_pick COMMAND gridline_tests_stage_pick WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(stage_pick PROPERTIES TIMEOUT 300)
# K-288: Stage room edits on a big room while the engine plays (audio thread safety).
add_executable(gridline_tests_k288_room_race tests/test_k288_room_race.cpp)
target_link_libraries(gridline_tests_k288_room_race PRIVATE gridline_core)
target_include_directories(gridline_tests_k288_room_race PRIVATE tests)
target_compile_options(gridline_tests_k288_room_race PRIVATE ${GL_WARN})
add_test(NAME k288_room_race COMMAND gridline_tests_k288_room_race WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k288_room_race PROPERTIES TIMEOUT 600)
# GitHub #46: mixer and playlist tracks in a new order: every stored mixer index follows its track,
# bit-exact renders, playlist clips and groups, undo, save / load, collaboration, FL export.
add_executable(gridline_tests_k197_reorder tests/test_k197_reorder.cpp)
target_link_libraries(gridline_tests_k197_reorder PRIVATE gridline_core)
target_include_directories(gridline_tests_k197_reorder PRIVATE tests)
target_compile_options(gridline_tests_k197_reorder PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_k197_reorder PRIVATE GRIDLINE_SOURCE_DIR="${CMAKE_SOURCE_DIR}")  # its older-project fixture
add_test(NAME k197_reorder COMMAND gridline_tests_k197_reorder WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k197_reorder PROPERTIES TIMEOUT 600)
# K-141: the history: notes with each step, levels and memory budget, clearing / rebuilding it,
# stepping on a scratch song, the move callback, rollbacks that never take an unrelated step.
add_executable(gridline_tests_undo_history tests/test_undo_history.cpp)
target_link_libraries(gridline_tests_undo_history PRIVATE gridline_core)
target_include_directories(gridline_tests_undo_history PRIVATE tests)
target_compile_options(gridline_tests_undo_history PRIVATE ${GL_WARN})
add_test(NAME k141_undo_history COMMAND gridline_tests_undo_history WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_collab_presence tests/test_collab_presence.cpp)
target_link_libraries(gridline_tests_collab_presence PRIVATE gridline_core)
target_include_directories(gridline_tests_collab_presence PRIVATE tests)
target_compile_options(gridline_tests_collab_presence PRIVATE ${GL_WARN})
add_test(NAME j146_collab_presence COMMAND gridline_tests_collab_presence WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(j146_collab_presence PROPERTIES TIMEOUT 600)
# J-111: two gridline processes, separate configs, real ICE on this computer (no server).
if(GRIDLINE_COLLAB)
  add_test(NAME j111_collab_processes
           COMMAND ${CMAKE_COMMAND} -DCLI=$<TARGET_FILE:gridline> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                   -DOUT=${CMAKE_BINARY_DIR}/j111_collab -P ${CMAKE_SOURCE_DIR}/tests/j111_collab.cmake
           WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  set_tests_properties(j111_collab_processes PROPERTIES TIMEOUT 400)
endif()
set_tests_properties(update_check PROPERTIES ENVIRONMENT "GRIDLINE_NO_UPDATE_CHECK=1")
if(APPLE)
  add_executable(gridline_tests_external_drop_mac tests/test_external_drop_mac.mm)
  target_link_libraries(gridline_tests_external_drop_mac PRIVATE gridline_core "-framework AppKit")
  target_include_directories(gridline_tests_external_drop_mac PRIVATE tests)
  target_compile_options(gridline_tests_external_drop_mac PRIVATE ${GL_WARN_LOOSE})
  add_test(NAME external_drop_mac COMMAND gridline_tests_external_drop_mac WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  # K-36: the Audio Unit listener and the backend's lifetime (Apple's AUDelay, create/listen/destroy stress).
  add_executable(gridline_tests_k36 tests/test_k36_au_listener.mm)
  target_link_libraries(gridline_tests_k36 PRIVATE gridline_core)
  target_include_directories(gridline_tests_k36 PRIVATE tests)
  target_compile_options(gridline_tests_k36 PRIVATE ${GL_WARN})
  add_test(NAME k36_au_listener COMMAND gridline_tests_k36 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  set_tests_properties(k36_au_listener PROPERTIES TIMEOUT 300)
  # Quiet windows (src/host/ui/QuietWindows.h): off changes nothing; on, windows are ordered in but
  # never visible, the app never activates, and the key window is kept inside the app.
  add_executable(gridline_tests_quiet_windows_mac tests/test_quiet_windows_mac.mm)
  target_link_libraries(gridline_tests_quiet_windows_mac PRIVATE gridline_core "-framework AppKit")
  target_include_directories(gridline_tests_quiet_windows_mac PRIVATE tests)
  target_compile_options(gridline_tests_quiet_windows_mac PRIVATE ${GL_WARN_LOOSE})
  add_test(NAME quiet_windows_mac COMMAND gridline_tests_quiet_windows_mac WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  set_tests_properties(quiet_windows_mac PROPERTIES TIMEOUT 60)
endif()
add_executable(gridline_tests_channels tests/test_channels.cpp)
target_link_libraries(gridline_tests_channels PRIVATE gridline_core)
target_compile_options(gridline_tests_channels PRIVATE ${GL_WARN})
add_test(NAME channels COMMAND gridline_tests_channels WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# J-138: song swing (smooth knob, notes swing with steps, sample-accurate playback).
add_executable(gridline_tests_swing tests/test_swing.cpp)
target_link_libraries(gridline_tests_swing PRIVATE gridline_core)
target_compile_options(gridline_tests_swing PRIVATE ${GL_WARN})
add_test(NAME swing COMMAND gridline_tests_swing WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-151: swing presets and grooves (classic swing unchanged to the bit, presets place notes exactly,
# preset files, project, undo, collaboration, FLP, groove extraction from notes, audio and score files).
add_executable(gridline_tests_k151_groove tests/test_k151_groove.cpp)
target_link_libraries(gridline_tests_k151_groove PRIVATE gridline_core)
target_include_directories(gridline_tests_k151_groove PRIVATE tests)
target_compile_options(gridline_tests_k151_groove PRIVATE ${GL_WARN})
add_test(NAME k151_groove COMMAND gridline_tests_k151_groove WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k151_groove PROPERTIES TIMEOUT 600)
add_executable(gridline_tests_presets tests/test_presets.cpp)
target_link_libraries(gridline_tests_presets PRIVATE gridline_core)
add_test(NAME presets COMMAND gridline_tests_presets WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_coverage tests/test_coverage.cpp)
target_link_libraries(gridline_tests_coverage PRIVATE gridline_core)
target_compile_options(gridline_tests_coverage PRIVATE ${GL_WARN})
add_test(NAME coverage COMMAND gridline_tests_coverage WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# J-27 menu parity sweep: the new menu operations (MenuParity, NoteFxBurn).
# J-55: keymap registry, translation layer and i18n coverage of the sources (runs in the source dir).
add_executable(gridline_tests_shortcuts_i18n tests/test_shortcuts_i18n.cpp)
target_link_libraries(gridline_tests_shortcuts_i18n PRIVATE gridline_core)
target_compile_options(gridline_tests_shortcuts_i18n PRIVATE ${GL_WARN})
add_test(NAME shortcuts_i18n COMMAND gridline_tests_shortcuts_i18n WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# K-88: bundled multi-language .po catalogs (UTF-8, printf specifier parity, live lookup, English fallback).
add_executable(gridline_tests_k88_i18n_languages tests/test_k88_i18n_languages.cpp)
target_link_libraries(gridline_tests_k88_i18n_languages PRIVATE gridline_core)
target_compile_options(gridline_tests_k88_i18n_languages PRIVATE ${GL_WARN})
add_test(NAME k88_i18n_languages COMMAND gridline_tests_k88_i18n_languages WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
add_executable(gridline_tests_menu_parity tests/test_menu_parity.cpp)
target_link_libraries(gridline_tests_menu_parity PRIVATE gridline_core)
target_compile_options(gridline_tests_menu_parity PRIVATE ${GL_WARN})
add_test(NAME menu_parity COMMAND gridline_tests_menu_parity WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# VST3 hosting: a tiny in-tree test plugin bundle (instrument + effect) and the host tests.
add_library(gridline_vst3_testplug MODULE tests/vst3/TestPlugin.cpp)
target_link_libraries(gridline_vst3_testplug PRIVATE vst3_pluginterfaces)
target_compile_options(gridline_vst3_testplug PRIVATE ${GL_WARN})
set(GRIDLINE_TESTPLUG_BUNDLE ${CMAKE_BINARY_DIR}/test-vst3/GridlineTest.vst3)
if(APPLE)
  set(GRIDLINE_TESTPLUG_DIR ${GRIDLINE_TESTPLUG_BUNDLE}/Contents/MacOS)
  set_target_properties(gridline_vst3_testplug PROPERTIES PREFIX "" SUFFIX "" OUTPUT_NAME GridlineTest
                        LIBRARY_OUTPUT_DIRECTORY ${GRIDLINE_TESTPLUG_DIR})
  file(WRITE ${GRIDLINE_TESTPLUG_BUNDLE}/Contents/Info.plist
       "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n<plist version=\"1.0\"><dict>\n<key>CFBundleExecutable</key><string>GridlineTest</string>\n<key>CFBundleIdentifier</key><string>org.gridline.vst3.test</string>\n<key>CFBundlePackageType</key><string>BNDL</string>\n</dict></plist>\n")
else()
  if(WIN32)
    set(_vst3suffix ".vst3")
  else()
    set(_vst3suffix ".so")
  endif()
  set_target_properties(gridline_vst3_testplug PROPERTIES PREFIX "" SUFFIX "${_vst3suffix}" OUTPUT_NAME GridlineTest
                        LIBRARY_OUTPUT_DIRECTORY ${GRIDLINE_TESTPLUG_BUNDLE}/Contents/${GRIDLINE_VST3_ARCH})
  # Multi-config generators (Visual Studio) add a per-configuration folder unless told otherwise.
  foreach(_cfg Debug Release RelWithDebInfo MinSizeRel)
    string(TOUPPER ${_cfg} _CFG)
    set_target_properties(gridline_vst3_testplug PROPERTIES LIBRARY_OUTPUT_DIRECTORY_${_CFG} ${GRIDLINE_TESTPLUG_BUNDLE}/Contents/${GRIDLINE_VST3_ARCH})
  endforeach()
endif()
add_executable(gridline_tests_vst3 tests/test_vst3.cpp)
target_link_libraries(gridline_tests_vst3 PRIVATE gridline_core)
target_compile_options(gridline_tests_vst3 PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_vst3 PRIVATE GRIDLINE_TESTPLUG_BUNDLE="${GRIDLINE_TESTPLUG_BUNDLE}"
                           GRIDLINE_CLI_EXE="$<TARGET_FILE:gridline>")
add_dependencies(gridline_tests_vst3 gridline_vst3_testplug gridline)
add_test(NAME vst3_host COMMAND gridline_tests_vst3 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

# CLAP / VST2 / AU hosting, the plugin sandbox and FL "Fruity Wrapper" import:
# in-tree test plugins (never installed) and the host tests.
add_library(gridline_clap_testplug MODULE tests/clap/TestPlugin.cpp)
target_include_directories(gridline_clap_testplug SYSTEM PRIVATE third_party/clap/include)
target_compile_options(gridline_clap_testplug PRIVATE ${GL_WARN})
add_library(gridline_vst2_testplug MODULE tests/vst2/TestPlugin.cpp)
target_include_directories(gridline_vst2_testplug PRIVATE src)
target_compile_options(gridline_vst2_testplug PRIVATE ${GL_WARN})
# The VST3 and CLAP test synths have their own interface on macOS (a plain
# Cocoa view, one class name per binary).
if(APPLE)
  target_sources(gridline_vst3_testplug PRIVATE tests/common/TestViewMac.mm)
  target_sources(gridline_clap_testplug PRIVATE tests/common/TestViewMac.mm)
  target_compile_definitions(gridline_vst3_testplug PRIVATE GRIDLINE_TEST_VIEW_CLASS=GridlineVst3TestView)
  target_compile_definitions(gridline_clap_testplug PRIVATE GRIDLINE_TEST_VIEW_CLASS=GridlineClapTestView)
  target_link_libraries(gridline_vst3_testplug PRIVATE "-framework AppKit")
  target_link_libraries(gridline_clap_testplug PRIVATE "-framework AppKit")
endif()
set(GRIDLINE_CLAP_TESTPLUG ${CMAKE_BINARY_DIR}/test-clap/GridlineTest.clap)
if(APPLE)
  set(GRIDLINE_VST2_TESTPLUG ${CMAKE_BINARY_DIR}/test-vst2/GridlineTestVst2.vst)
  set_target_properties(gridline_clap_testplug PROPERTIES PREFIX "" SUFFIX "" OUTPUT_NAME GridlineTest
                        LIBRARY_OUTPUT_DIRECTORY ${GRIDLINE_CLAP_TESTPLUG}/Contents/MacOS)
  set_target_properties(gridline_vst2_testplug PROPERTIES PREFIX "" SUFFIX "" OUTPUT_NAME GridlineTestVst2
                        LIBRARY_OUTPUT_DIRECTORY ${GRIDLINE_VST2_TESTPLUG}/Contents/MacOS)
  foreach(b clap vst2)
    if(b STREQUAL "clap")
      set(_dir ${GRIDLINE_CLAP_TESTPLUG})
      set(_exe GridlineTest)
    else()
      set(_dir ${GRIDLINE_VST2_TESTPLUG})
      set(_exe GridlineTestVst2)
    endif()
    file(WRITE ${_dir}/Contents/Info.plist
         "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n<plist version=\"1.0\"><dict>\n<key>CFBundleExecutable</key><string>${_exe}</string>\n<key>CFBundleIdentifier</key><string>org.gridline.${b}.test</string>\n<key>CFBundlePackageType</key><string>BNDL</string>\n</dict></plist>\n")
  endforeach()
else()
  set(GRIDLINE_VST2_TESTPLUG ${CMAKE_BINARY_DIR}/test-vst2/GridlineTestVst2${CMAKE_SHARED_MODULE_SUFFIX})
  set_target_properties(gridline_clap_testplug PROPERTIES PREFIX "" SUFFIX ".clap" OUTPUT_NAME GridlineTest
                        LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/test-clap)
  set_target_properties(gridline_vst2_testplug PROPERTIES PREFIX "" SUFFIX "${CMAKE_SHARED_MODULE_SUFFIX}" OUTPUT_NAME GridlineTestVst2
                        LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/test-vst2)
endif()
add_executable(gridline_tests_hosting tests/test_hosting.cpp)
target_link_libraries(gridline_tests_hosting PRIVATE gridline_core)
target_compile_options(gridline_tests_hosting PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_hosting PRIVATE GRIDLINE_CLAP_TESTPLUG="${GRIDLINE_CLAP_TESTPLUG}"
                           GRIDLINE_VST2_TESTPLUG="${GRIDLINE_VST2_TESTPLUG}" GRIDLINE_TESTPLUG_BUNDLE="${GRIDLINE_TESTPLUG_BUNDLE}"
                           GRIDLINE_CLI_EXE="$<TARGET_FILE:gridline>")
add_dependencies(gridline_tests_hosting gridline_clap_testplug gridline_vst2_testplug gridline_vst3_testplug gridline)
add_test(NAME plugin_hosting COMMAND gridline_tests_hosting WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-432 (GL-8006CE18): Linux Wayland/XWayland X11 error safety policy and static/global std::thread teardown safety.
add_executable(gridline_tests_k432_x11_wayland_crash tests/test_k432_x11_wayland_crash.cpp)
target_link_libraries(gridline_tests_k432_x11_wayland_crash PRIVATE gridline_core)
target_include_directories(gridline_tests_k432_x11_wayland_crash PRIVATE src tests)
target_compile_options(gridline_tests_k432_x11_wayland_crash PRIVATE ${GL_WARN})
add_test(NAME k432_x11_wayland_crash COMMAND gridline_tests_k432_x11_wayland_crash WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# Installed plugins in a collaborative project: in-process collaborators with the CLAP test synth and
# a plugin one of them lacks (parameters, states, big states as files, conflicts, placeholders).
add_executable(gridline_tests_collab_plugins tests/test_collab_plugins.cpp)
target_link_libraries(gridline_tests_collab_plugins PRIVATE gridline_core)
target_include_directories(gridline_tests_collab_plugins PRIVATE src tests)
target_compile_options(gridline_tests_collab_plugins PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_collab_plugins PRIVATE GRIDLINE_CLAP_TESTPLUG="${GRIDLINE_CLAP_TESTPLUG}")
add_dependencies(gridline_tests_collab_plugins gridline_clap_testplug)
add_test(NAME collab_plugins COMMAND gridline_tests_collab_plugins WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(collab_plugins PROPERTIES TIMEOUT 600)
# K-86 part 2 (0.7.9): collaboration chat sync, ordering, all attachment types, rename/delete
# resilience, persistence round-trip, empty-project byte-identity, and undo-stack isolation.
add_executable(gridline_tests_k86_collab_chat tests/test_k86_collab_chat.cpp)
target_link_libraries(gridline_tests_k86_collab_chat PRIVATE gridline_core)
target_include_directories(gridline_tests_k86_collab_chat PRIVATE src tests)
target_compile_options(gridline_tests_k86_collab_chat PRIVATE ${GL_WARN})
add_test(NAME k86_collab_chat COMMAND gridline_tests_k86_collab_chat WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# The channel pitch knob in cents on every instrument kind (built-in and hosted), rendered and measured.
add_executable(gridline_tests_channel_pitch tests/test_channel_pitch.cpp)
target_link_libraries(gridline_tests_channel_pitch PRIVATE gridline_core)
target_include_directories(gridline_tests_channel_pitch PRIVATE tests src)
target_compile_options(gridline_tests_channel_pitch PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_channel_pitch PRIVATE GRIDLINE_CLAP_TESTPLUG="${GRIDLINE_CLAP_TESTPLUG}"
                           GRIDLINE_VST2_TESTPLUG="${GRIDLINE_VST2_TESTPLUG}" GRIDLINE_TESTPLUG_BUNDLE="${GRIDLINE_TESTPLUG_BUNDLE}")
add_dependencies(gridline_tests_channel_pitch gridline_clap_testplug gridline_vst2_testplug gridline_vst3_testplug)
add_test(NAME channel_pitch_cents COMMAND gridline_tests_channel_pitch WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-411: per-channel semitone transpose + fine cents across native & hosted instruments (zero stuck notes)
# plus coarse semitone pitch stepping audit across every native instrument.
add_executable(gridline_tests_k411_semitone_pitch tests/test_k411_semitone_pitch.cpp)
target_link_libraries(gridline_tests_k411_semitone_pitch PRIVATE gridline_core)
target_include_directories(gridline_tests_k411_semitone_pitch PRIVATE tests src)
target_compile_options(gridline_tests_k411_semitone_pitch PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_k411_semitone_pitch PRIVATE GRIDLINE_CLAP_TESTPLUG="${GRIDLINE_CLAP_TESTPLUG}"
                           GRIDLINE_VST2_TESTPLUG="${GRIDLINE_VST2_TESTPLUG}" GRIDLINE_TESTPLUG_BUNDLE="${GRIDLINE_TESTPLUG_BUNDLE}")
add_dependencies(gridline_tests_k411_semitone_pitch gridline_clap_testplug gridline_vst2_testplug gridline_vst3_testplug)
add_test(NAME test_k411_semitone_pitch COMMAND gridline_tests_k411_semitone_pitch WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(test_k411_semitone_pitch PROPERTIES TIMEOUT 300)
# K-91: ARA 2. The ARA SDK's own test plug-in (ARATestPlugIn: analysis, rendering from the host's audio
# sources, archives), built from the vendored example sources as a CLAP (the SDK's entry) and as a VST3
# (Gridline's own entry over the same document controller, tests/ara/AraTestVst3.cpp, since the SDK's
# VST3 entry needs Steinberg's public.sdk). Tests only, never installed. API validation is on, reporting
# through the host's assert hook.
# (The SDK's example code builds on macOS, Windows and Linux only: on the BSDs it has no byte-order
# helpers or debugger check, so there the test plug-in and k91_ara are left out; ARA hosting still builds.)
if(APPLE OR WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux")
set(GL_ARA_TESTPLUG_ON ON)
set(GL_ARA_TESTPLUG_SRC
    third_party/ara/examples/TestPlugIn/ARATestAudioSource.cpp third_party/ara/examples/TestPlugIn/ARATestDocumentController.cpp
    third_party/ara/examples/TestPlugIn/ARATestPlaybackRenderer.cpp third_party/ara/examples/TestPlugIn/TestAnalysis.cpp
    third_party/ara/examples/TestPlugIn/TestPersistency.cpp third_party/ara/ARA_Library/PlugIn/ARAPlug.cpp
    third_party/ara/ARA_Library/Dispatch/ARAPlugInDispatch.cpp third_party/ara/ARA_Library/Utilities/ARAChannelFormat.cpp
    third_party/ara/ARA_Library/Utilities/ARAPitchInterpretation.cpp third_party/ara/ARA_Library/Debug/ARADebug.c)
add_library(gridline_ara_testplug_clap MODULE third_party/ara/examples/TestPlugIn/CLAP/TestCLAPPlugIn.cpp ${GL_ARA_TESTPLUG_SRC})
add_library(gridline_ara_testplug_vst3 MODULE tests/ara/AraTestVst3.cpp ${GL_ARA_TESTPLUG_SRC})
target_link_libraries(gridline_ara_testplug_vst3 PRIVATE vst3_pluginterfaces)
foreach(t gridline_ara_testplug_clap gridline_ara_testplug_vst3)
  target_include_directories(${t} SYSTEM PRIVATE third_party/ara third_party/ara/examples third_party/ara/examples/TestPlugIn
                             third_party/clap/include third_party/vst3)
  target_compile_definitions(${t} PRIVATE ARA_MAJOR_VERSION=2 ARA_MINOR_VERSION=3 ARA_PATCH_VERSION=0 ARA_BUILD_VERSION=1
                             ARA_VALIDATE_API_CALLS=1 ARA_ENABLE_DEBUG_OUTPUT=1)
  target_compile_options(${t} PRIVATE ${GL_NOWARN})
  # The example sources use <cstdint> types without including it (newer GCC no longer brings it in
  # through other headers), and the CLAP entry uses designated initializers (MSVC needs C++20 for
  # them). Set here, so the vendored SDK stays untouched.
  if(NOT MSVC)
    target_compile_options(${t} PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:SHELL:-include cstdint>")
  endif()
  if(MSVC)
    set_target_properties(${t} PROPERTIES CXX_STANDARD 20)
  endif()
  set_target_properties(${t} PROPERTIES C_VISIBILITY_PRESET hidden CXX_VISIBILITY_PRESET hidden)
  if(UNIX AND NOT APPLE)
    target_link_options(${t} PRIVATE -Wl,-Bsymbolic)
  endif()
endforeach()
set(GRIDLINE_ARA_CLAP ${CMAKE_BINARY_DIR}/test-ara/ARATestPlugIn.clap)
set(GRIDLINE_ARA_VST3 ${CMAKE_BINARY_DIR}/test-ara/ARATestPlugIn.vst3)
if(APPLE)
  set_target_properties(gridline_ara_testplug_clap PROPERTIES PREFIX "" SUFFIX "" OUTPUT_NAME ARATestPlugIn
                        LIBRARY_OUTPUT_DIRECTORY ${GRIDLINE_ARA_CLAP}/Contents/MacOS)
  set_target_properties(gridline_ara_testplug_vst3 PROPERTIES PREFIX "" SUFFIX "" OUTPUT_NAME ARATestPlugIn
                        LIBRARY_OUTPUT_DIRECTORY ${GRIDLINE_ARA_VST3}/Contents/MacOS)
  foreach(_b ${GRIDLINE_ARA_CLAP} ${GRIDLINE_ARA_VST3})
    file(WRITE ${_b}/Contents/Info.plist
         "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n<plist version=\"1.0\"><dict>\n<key>CFBundleExecutable</key><string>ARATestPlugIn</string>\n<key>CFBundleIdentifier</key><string>org.gridline.ara.test</string>\n<key>CFBundlePackageType</key><string>BNDL</string>\n</dict></plist>\n")
  endforeach()
else()
  set(GRIDLINE_ARA_CLAP ${CMAKE_BINARY_DIR}/test-ara/ARATestPlugIn.clap)
  set_target_properties(gridline_ara_testplug_clap PROPERTIES PREFIX "" SUFFIX ".clap" OUTPUT_NAME ARATestPlugIn
                        LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/test-ara)
  if(WIN32)
    set(_aravst3suffix ".vst3")
  else()
    set(_aravst3suffix ".so")
  endif()
  set_target_properties(gridline_ara_testplug_vst3 PROPERTIES PREFIX "" SUFFIX "${_aravst3suffix}" OUTPUT_NAME ARATestPlugIn
                        LIBRARY_OUTPUT_DIRECTORY ${GRIDLINE_ARA_VST3}/Contents/${GRIDLINE_VST3_ARCH})
  foreach(_cfg Debug Release RelWithDebInfo MinSizeRel)
    string(TOUPPER ${_cfg} _CFG)
    set_target_properties(gridline_ara_testplug_vst3 PROPERTIES LIBRARY_OUTPUT_DIRECTORY_${_CFG} ${GRIDLINE_ARA_VST3}/Contents/${GRIDLINE_VST3_ARCH})
    set_target_properties(gridline_ara_testplug_clap PROPERTIES LIBRARY_OUTPUT_DIRECTORY_${_CFG} ${CMAKE_BINARY_DIR}/test-ara)
  endforeach()
endif()
endif()  # GL_ARA_TESTPLUG_ON
# K-102: the song's harmony (key and chord tracks), chord symbols, file, undo, MIDI, collaboration.
add_executable(gridline_tests_k102_harmony tests/test_k102_harmony.cpp)
target_link_libraries(gridline_tests_k102_harmony PRIVATE gridline_core)
target_include_directories(gridline_tests_k102_harmony PRIVATE src tests)
target_compile_options(gridline_tests_k102_harmony PRIVATE ${GL_WARN})
add_test(NAME k102_harmony COMMAND gridline_tests_k102_harmony WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k102_harmony PROPERTIES TIMEOUT 600)

add_executable(gridline_tests_k102_read tests/test_k102_read.cpp)
target_link_libraries(gridline_tests_k102_read PRIVATE gridline_core)
target_include_directories(gridline_tests_k102_read PRIVATE src tests)
target_compile_options(gridline_tests_k102_read PRIVATE ${GL_WARN})
add_test(NAME k102_read COMMAND gridline_tests_k102_read WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k102_read PROPERTIES TIMEOUT 600)
if(GRIDLINE_GUI_TESTS)  # the real app's window: only where the GUI tests run
add_test(NAME k102_tools_app COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k102_tools_app
                                     -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/k102_tools_app.cmake)
set_tests_properties(k102_tools_app PROPERTIES TIMEOUT 900 LABELS gui)
add_test(NAME k102_collab_app COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k102_collab_app
                                     -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/k102_collab_app.cmake)
set_tests_properties(k102_collab_app PROPERTIES TIMEOUT 600 LABELS gui)
add_test(NAME k102_lane_app COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k102_lane_app
                                    -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/k102_lane_app.cmake)
set_tests_properties(k102_lane_app PROPERTIES TIMEOUT 900 LABELS gui)
endif()
# c080-hype-bugs: marker chips at one place, the song's key, the load meter's first reading (unit), and the
# Clips key box, the Tracker's chord column and the dummy driver's CPU readout in the real app.
add_executable(gridline_tests_c080_hype_bugs tests/test_c080_hype_bugs.cpp)
target_link_libraries(gridline_tests_c080_hype_bugs PRIVATE gridline_core)
target_include_directories(gridline_tests_c080_hype_bugs PRIVATE src tests)
target_compile_options(gridline_tests_c080_hype_bugs PRIVATE ${GL_WARN})
add_test(NAME c080_hype_bugs COMMAND gridline_tests_c080_hype_bugs WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
if(GRIDLINE_GUI_TESTS)
add_test(NAME c080_hype_bugs_app COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DSRC=${CMAKE_CURRENT_SOURCE_DIR}
                                        -DOUT=${CMAKE_BINARY_DIR}/c080_hype_bugs_app -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/c080_hype_bugs_app.cmake)
set_tests_properties(c080_hype_bugs_app PROPERTIES TIMEOUT 900 LABELS gui)
endif()

if(GL_ARA_TESTPLUG_ON)
add_executable(gridline_tests_k91_ara tests/test_k91_ara.cpp)
target_link_libraries(gridline_tests_k91_ara PRIVATE gridline_core)
target_include_directories(gridline_tests_k91_ara PRIVATE src tests)
target_compile_options(gridline_tests_k91_ara PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_k91_ara PRIVATE GRIDLINE_ARA_CLAP="${GRIDLINE_ARA_CLAP}" GRIDLINE_ARA_VST3="${GRIDLINE_ARA_VST3}")
add_dependencies(gridline_tests_k91_ara gridline_ara_testplug_clap gridline_ara_testplug_vst3)
add_test(NAME k91_ara COMMAND gridline_tests_k91_ara WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k91_ara PROPERTIES TIMEOUT 300)
endif()
# K-465: ARA 2 against a real installed ARA plug-in (Melodyne 5, VST3 and AU); skips (77) where none is installed.
add_executable(gridline_tests_k465_ara_real tests/test_k465_ara_real.cpp)
target_link_libraries(gridline_tests_k465_ara_real PRIVATE gridline_core)
target_include_directories(gridline_tests_k465_ara_real PRIVATE src tests)
target_compile_options(gridline_tests_k465_ara_real PRIVATE ${GL_WARN})
add_test(NAME k465_ara_real COMMAND gridline_tests_k465_ara_real WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k465_ara_real PROPERTIES TIMEOUT 900 SKIP_RETURN_CODE 77)
# K-211: strict instruments (no input, three stereo outputs, main output not always on bus 0,
# latency, a boot delay, MIDI-only notes) that report every hosting call out of order. Their own
# folders, so the other tests' folder scans do not see them.
add_library(gridline_vst3_strictplug MODULE tests/vst3/StrictPlugin.cpp)
target_link_libraries(gridline_vst3_strictplug PRIVATE vst3_pluginterfaces)
target_compile_options(gridline_vst3_strictplug PRIVATE ${GL_WARN})
add_library(gridline_clap_strictplug MODULE tests/clap/StrictPlugin.cpp)
target_include_directories(gridline_clap_strictplug SYSTEM PRIVATE third_party/clap/include)
target_compile_options(gridline_clap_strictplug PRIVATE ${GL_WARN})
set(GRIDLINE_STRICT_VST3 ${CMAKE_BINARY_DIR}/test-vst3-strict/GridlineStrict.vst3)
set(GRIDLINE_STRICT_CLAP ${CMAKE_BINARY_DIR}/test-clap-strict/GridlineStrict.clap)
if(APPLE)
  set_target_properties(gridline_vst3_strictplug PROPERTIES PREFIX "" SUFFIX "" OUTPUT_NAME GridlineStrict
                        LIBRARY_OUTPUT_DIRECTORY ${GRIDLINE_STRICT_VST3}/Contents/MacOS)
  set_target_properties(gridline_clap_strictplug PROPERTIES PREFIX "" SUFFIX "" OUTPUT_NAME GridlineStrict
                        LIBRARY_OUTPUT_DIRECTORY ${GRIDLINE_STRICT_CLAP}/Contents/MacOS)
  foreach(_d ${GRIDLINE_STRICT_VST3} ${GRIDLINE_STRICT_CLAP})
    file(WRITE ${_d}/Contents/Info.plist
         "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n<plist version=\"1.0\"><dict>\n<key>CFBundleExecutable</key><string>GridlineStrict</string>\n<key>CFBundleIdentifier</key><string>org.gridline.strict.test</string>\n<key>CFBundlePackageType</key><string>BNDL</string>\n</dict></plist>\n")
  endforeach()
else()
  set_target_properties(gridline_vst3_strictplug PROPERTIES PREFIX "" SUFFIX "${_vst3suffix}" OUTPUT_NAME GridlineStrict
                        LIBRARY_OUTPUT_DIRECTORY ${GRIDLINE_STRICT_VST3}/Contents/${GRIDLINE_VST3_ARCH})
  set_target_properties(gridline_clap_strictplug PROPERTIES PREFIX "" SUFFIX ".clap" OUTPUT_NAME GridlineStrict
                        LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/test-clap-strict)
  foreach(_cfg Debug Release RelWithDebInfo MinSizeRel)
    string(TOUPPER ${_cfg} _CFG)
    set_target_properties(gridline_vst3_strictplug PROPERTIES LIBRARY_OUTPUT_DIRECTORY_${_CFG} ${GRIDLINE_STRICT_VST3}/Contents/${GRIDLINE_VST3_ARCH})
    set_target_properties(gridline_clap_strictplug PROPERTIES LIBRARY_OUTPUT_DIRECTORY_${_CFG} ${CMAKE_BINARY_DIR}/test-clap-strict)
  endforeach()
endif()
add_executable(gridline_tests_strict_hosting tests/test_strict_hosting.cpp)
target_link_libraries(gridline_tests_strict_hosting PRIVATE gridline_core)
target_include_directories(gridline_tests_strict_hosting PRIVATE src tests)
target_compile_options(gridline_tests_strict_hosting PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_strict_hosting PRIVATE GRIDLINE_STRICT_VST3="${GRIDLINE_STRICT_VST3}" GRIDLINE_STRICT_CLAP="${GRIDLINE_STRICT_CLAP}")
add_dependencies(gridline_tests_strict_hosting gridline_vst3_strictplug gridline_clap_strictplug)
add_test(NAME k211_strict_hosting COMMAND gridline_tests_strict_hosting WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-13: plugin search folders per format (fixture CLAP plugin in temp folders only).
add_executable(gridline_tests_plugin_folders tests/test_plugin_folders.cpp)
target_link_libraries(gridline_tests_plugin_folders PRIVATE gridline_core)
target_include_directories(gridline_tests_plugin_folders PRIVATE src tests)
target_compile_options(gridline_tests_plugin_folders PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_plugin_folders PRIVATE GRIDLINE_CLAP_TESTPLUG="${GRIDLINE_CLAP_TESTPLUG}"
                           GRIDLINE_CLI_EXE="$<TARGET_FILE:gridline>")
add_dependencies(gridline_tests_plugin_folders gridline_clap_testplug gridline)
add_test(NAME k13_plugin_folders COMMAND gridline_tests_plugin_folders WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-437: "Block internet access": a CLAP effect that tries to connect (TCP, UDP, a forked child, a
# program it starts) to a listener the test opens on 127.0.0.1; no internet is used. POSIX only.
if(NOT WIN32)
  add_library(gridline_clap_netprobe MODULE tests/clap/NetProbe.cpp)
  target_include_directories(gridline_clap_netprobe SYSTEM PRIVATE third_party/clap/include)
  target_compile_options(gridline_clap_netprobe PRIVATE ${GL_WARN})
  add_executable(gridline_netprobe_helper tests/clap/NetProbeHelper.cpp)
  target_compile_options(gridline_netprobe_helper PRIVATE ${GL_WARN})
  set(GRIDLINE_NETPROBE_CLAP ${CMAKE_BINARY_DIR}/test-clap-netprobe/GridlineNetProbe.clap)
  if(APPLE)
    set_target_properties(gridline_clap_netprobe PROPERTIES PREFIX "" SUFFIX "" OUTPUT_NAME GridlineNetProbe
                          LIBRARY_OUTPUT_DIRECTORY ${GRIDLINE_NETPROBE_CLAP}/Contents/MacOS)
    file(WRITE ${GRIDLINE_NETPROBE_CLAP}/Contents/Info.plist
         "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n<plist version=\"1.0\"><dict>\n<key>CFBundleExecutable</key><string>GridlineNetProbe</string>\n<key>CFBundleIdentifier</key><string>org.gridline.netprobe.test</string>\n<key>CFBundlePackageType</key><string>BNDL</string>\n</dict></plist>\n")
  else()
    set_target_properties(gridline_clap_netprobe PROPERTIES PREFIX "" SUFFIX ".clap" OUTPUT_NAME GridlineNetProbe
                          LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/test-clap-netprobe)
  endif()
  add_executable(gridline_tests_net_block tests/test_net_block.cpp)
  target_link_libraries(gridline_tests_net_block PRIVATE gridline_core)
  target_include_directories(gridline_tests_net_block PRIVATE src tests)
  target_compile_options(gridline_tests_net_block PRIVATE ${GL_WARN})
  target_compile_definitions(gridline_tests_net_block PRIVATE GRIDLINE_NETPROBE_PLUG="${GRIDLINE_NETPROBE_CLAP}"
                             GRIDLINE_NETPROBE_HELPER="$<TARGET_FILE:gridline_netprobe_helper>" GRIDLINE_CLI_EXE="$<TARGET_FILE:gridline>"
                             GRIDLINE_CLAP_TESTPLUG="${GRIDLINE_CLAP_TESTPLUG}")
  add_dependencies(gridline_tests_net_block gridline_clap_netprobe gridline_netprobe_helper gridline gridline_clap_testplug)
  add_test(NAME k437_net_block COMMAND gridline_tests_net_block WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  set_tests_properties(k437_net_block PROPERTIES TIMEOUT 300)
endif()
# K-71: a plugin scan never holds up the interface (fake scanner children, fake plugin folders).
add_executable(gridline_tests_scan_hang tests/test_scan_hang.cpp)
target_link_libraries(gridline_tests_scan_hang PRIVATE gridline_core)
target_include_directories(gridline_tests_scan_hang PRIVATE src tests)
target_compile_options(gridline_tests_scan_hang PRIVATE ${GL_WARN})
add_test(NAME k71_scan_hang COMMAND gridline_tests_scan_hang WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k71_scan_hang PROPERTIES TIMEOUT 240)
# K-73: a stand-in plugin scanner child (fake plugins that hang, crash, are slow or hold many plugins).
# K-154: a plugin scan never runs the computer out of memory (the test is its own fake scanner child).
add_executable(gridline_tests_scan_memory tests/test_scan_memory.cpp)
target_link_libraries(gridline_tests_scan_memory PRIVATE gridline_core)
target_include_directories(gridline_tests_scan_memory PRIVATE src tests)
target_compile_options(gridline_tests_scan_memory PRIVATE ${GL_WARN})
add_test(NAME k154_scan_memory COMMAND gridline_tests_scan_memory WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k154_scan_memory PROPERTIES TIMEOUT 300)
add_executable(gridline_tests_demo_memory tests/test_demo_memory.cpp)
target_link_libraries(gridline_tests_demo_memory PRIVATE gridline_core)
target_include_directories(gridline_tests_demo_memory PRIVATE src tests)
target_compile_options(gridline_tests_demo_memory PRIVATE ${GL_WARN})
add_test(NAME k154_demo_memory COMMAND gridline_tests_demo_memory WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k154_demo_memory PROPERTIES TIMEOUT 600)

add_executable(gridline_fake_plugin_scanner tests/fake_plugin_scanner.cpp)
target_compile_options(gridline_fake_plugin_scanner PRIVATE ${GL_WARN})
# K-73: scans at a big collection's scale (1836 fake plugins), shells, hung plugins, VST3 search, Windows DLL check.
add_executable(gridline_tests_scan_stress tests/test_scan_stress.cpp)
target_link_libraries(gridline_tests_scan_stress PRIVATE gridline_core)
target_include_directories(gridline_tests_scan_stress PRIVATE src tests)
target_compile_options(gridline_tests_scan_stress PRIVATE ${GL_WARN})
add_dependencies(gridline_tests_scan_stress gridline_fake_plugin_scanner)
add_test(NAME k73_scan_stress COMMAND gridline_tests_scan_stress $<TARGET_FILE:gridline_fake_plugin_scanner> WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# (RUN_SERIAL: it times the interface's reads during the scan; a test beside it on a two-CPU VM stalls them)
set_tests_properties(k73_scan_stress PROPERTIES TIMEOUT 600 RUN_SERIAL TRUE)
# K-267 / K-268: the platform-independent parts of the Windows plugin fixes (scan timeouts, scan log,
# PE check, VST3 bundle binaries and search, UTF-8 paths).
add_executable(gridline_tests_win_plugins tests/test_win_plugins.cpp)
target_link_libraries(gridline_tests_win_plugins PRIVATE gridline_core)
target_include_directories(gridline_tests_win_plugins PRIVATE src tests)
target_compile_options(gridline_tests_win_plugins PRIVATE ${GL_WARN})
add_test(NAME k267_win_plugins COMMAND gridline_tests_win_plugins WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k267_win_plugins PROPERTIES TIMEOUT 120)
# J-66: keys from plugin interfaces to Gridline's shortcuts.
add_executable(gridline_tests_j66 tests/test_j66.cpp)
target_link_libraries(gridline_tests_j66 PRIVATE gridline_core)
target_compile_options(gridline_tests_j66 PRIVATE ${GL_WARN})
add_test(NAME j66_plugin_keys COMMAND gridline_tests_j66 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# Q-4: piano roll event lane painting (segment sweep) and line tool.
add_executable(gridline_tests_q4 tests/test_q4.cpp)
target_link_libraries(gridline_tests_q4 PRIVATE gridline_core)
target_compile_options(gridline_tests_q4 PRIVATE ${GL_WARN})
add_test(NAME q4_event_lane COMMAND gridline_tests_q4 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# J-73: eye toggle, shared minimum inset, effect reorder by wheel, reverb room drag, lane bar glides.
add_executable(gridline_tests_j73 tests/test_j73.cpp)
target_link_libraries(gridline_tests_j73 PRIVATE gridline_core)
target_compile_options(gridline_tests_j73 PRIVATE ${GL_WARN})
add_test(NAME j73_ui_polish COMMAND gridline_tests_j73 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

# J-128: layout alignment checker (rows, labels, gaps, baselines, overlaps, clipping) and its regression gate.
add_executable(gridline_tests_align_check tests/test_align_check.cpp)
target_compile_options(gridline_tests_align_check PRIVATE ${GL_WARN})
add_test(NAME j128_align_check COMMAND gridline_tests_align_check WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

# LV2 hosting (PH-04): an in-tree test bundle (three plugins, their interfaces,
# presets) plus a presets-only bundle, built into test-lv2/ (never installed).
set(GRIDLINE_LV2_DIR ${CMAKE_BINARY_DIR}/test-lv2)
set(GRIDLINE_LV2_BUNDLE ${GRIDLINE_LV2_DIR}/GridlineTest.lv2)
set(GL_LV2_EXT ${CMAKE_SHARED_LIBRARY_SUFFIX})
set(GRIDLINE_LV2_UI_SRC tests/lv2/TestUi.cpp)
if(APPLE)
  list(APPEND GRIDLINE_LV2_UI_SRC tests/lv2/TestUiCocoa.mm)
  set(GL_LV2_GAIN_UI "ui:ui <urn:gridline:lv2test:gain#ui> ;")
  set(GL_LV2_COCOA_MANIFEST "<urn:gridline:lv2test:gain#ui> a ui:CocoaUI ; ui:binary <GridlineTestLv2UI${GL_LV2_EXT}> ; rdfs:seeAlso <ui.ttl> .")
  set(GL_LV2_COCOA_UI "<urn:gridline:lv2test:gain#ui> a ui:CocoaUI ; ui:binary <GridlineTestLv2UI${GL_LV2_EXT}> ; lv2:optionalFeature ui:resize .")
else()
  set(GL_LV2_GAIN_UI "")
  set(GL_LV2_COCOA_MANIFEST "")
  set(GL_LV2_COCOA_UI "")
endif()
add_library(gridline_lv2_testplug MODULE tests/lv2/TestPlugins.cpp)
add_library(gridline_lv2_testui MODULE ${GRIDLINE_LV2_UI_SRC})
foreach(t gridline_lv2_testplug gridline_lv2_testui)
  target_include_directories(${t} SYSTEM PRIVATE third_party/lv2/include)
  target_compile_options(${t} PRIVATE ${GL_WARN})
  set_target_properties(${t} PROPERTIES PREFIX "" SUFFIX "${GL_LV2_EXT}" LIBRARY_OUTPUT_DIRECTORY ${GRIDLINE_LV2_BUNDLE})
endforeach()
set_target_properties(gridline_lv2_testplug PROPERTIES OUTPUT_NAME GridlineTestLv2)
set_target_properties(gridline_lv2_testui PROPERTIES OUTPUT_NAME GridlineTestLv2UI)
if(APPLE)
  target_link_libraries(gridline_lv2_testui PRIVATE "-framework AppKit")
endif()
foreach(f manifest.ttl gain.ttl ui.ttl)
  configure_file(tests/lv2/bundle/${f}.in ${GRIDLINE_LV2_BUNDLE}/${f} @ONLY)
endforeach()
foreach(f synth.ttl state.ttl presets.ttl)
  configure_file(tests/lv2/bundle/${f} ${GRIDLINE_LV2_BUNDLE}/${f} COPYONLY)
endforeach()
foreach(f manifest.ttl extra.ttl)
  configure_file(tests/lv2/presets-bundle/${f} ${GRIDLINE_LV2_DIR}/GridlineTestPresets.lv2/${f} COPYONLY)
endforeach()
add_executable(gridline_tests_lv2 tests/test_lv2.cpp)
target_link_libraries(gridline_tests_lv2 PRIVATE gridline_core)
target_compile_options(gridline_tests_lv2 PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_lv2 PRIVATE GRIDLINE_LV2_DIR="${GRIDLINE_LV2_DIR}" GRIDLINE_LV2_BUNDLE="${GRIDLINE_LV2_BUNDLE}"
                           GRIDLINE_LV2_EXT="${GL_LV2_EXT}" GRIDLINE_CLI_EXE="$<TARGET_FILE:gridline>")
add_dependencies(gridline_tests_lv2 gridline_lv2_testplug gridline_lv2_testui gridline)
add_test(NAME lv2_host COMMAND gridline_tests_lv2 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# Q-11: hermetic per-PID config/tmp/state dirs, offline sandbox data-path checks, and accurate
# load-warning filtering keep lv2_host parallel-safe under ctest -jN (no RUN_SERIAL needed).
# Q-11 / Q-13 / Q-14 hosting QA suite (LV2 parallel isolation, 5-format fine-pitch dispatch +
# zero audio-thread allocs, "Not scanned yet" vs "Not installed" & placeholder auto-resolution).
add_executable(gridline_tests_q11_q13_q14_hosting tests/test_q11_q13_q14_hosting.cpp)
target_link_libraries(gridline_tests_q11_q13_q14_hosting PRIVATE gridline_core)
target_include_directories(gridline_tests_q11_q13_q14_hosting PRIVATE src tests)
target_compile_options(gridline_tests_q11_q13_q14_hosting PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_q11_q13_q14_hosting PRIVATE GRIDLINE_CLAP_TESTPLUG="${GRIDLINE_CLAP_TESTPLUG}"
                           GRIDLINE_VST2_TESTPLUG="${GRIDLINE_VST2_TESTPLUG}" GRIDLINE_TESTPLUG_BUNDLE="${GRIDLINE_TESTPLUG_BUNDLE}"
                           GRIDLINE_LV2_DIR="${GRIDLINE_LV2_DIR}" GRIDLINE_LV2_BUNDLE="${GRIDLINE_LV2_BUNDLE}"
                           GRIDLINE_LV2_EXT="${GL_LV2_EXT}" GRIDLINE_CLI_EXE="$<TARGET_FILE:gridline>")
add_dependencies(gridline_tests_q11_q13_q14_hosting gridline_clap_testplug gridline_vst2_testplug gridline_vst3_testplug
                 gridline_lv2_testplug gridline)
add_test(NAME test_q11_q13_q14_hosting COMMAND gridline_tests_q11_q13_q14_hosting WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-180: a bundle of hundreds of LV2 plugins scans in little memory. The test writes its bundles
# around this binary of 256 plugins (each instance holds 24 MB).
add_library(gridline_lv2_manytestplug MODULE tests/lv2/ManyPlugins.cpp)
target_include_directories(gridline_lv2_manytestplug SYSTEM PRIVATE third_party/lv2/include)
target_compile_options(gridline_lv2_manytestplug PRIVATE ${GL_WARN})
set_target_properties(gridline_lv2_manytestplug PROPERTIES PREFIX "" OUTPUT_NAME GridlineManyLv2 SUFFIX "${GL_LV2_EXT}"
                      LIBRARY_OUTPUT_DIRECTORY ${GRIDLINE_LV2_DIR}/many-bin)
add_executable(gridline_tests_lv2_many tests/test_lv2_many.cpp)
target_link_libraries(gridline_tests_lv2_many PRIVATE gridline_core)
target_include_directories(gridline_tests_lv2_many PRIVATE src tests)
target_compile_options(gridline_tests_lv2_many PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_lv2_many PRIVATE GRIDLINE_LV2_MANY_BINARY="$<TARGET_FILE:gridline_lv2_manytestplug>")
add_dependencies(gridline_tests_lv2_many gridline_lv2_manytestplug)
add_test(NAME k180_lv2_many COMMAND gridline_tests_lv2_many WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k180_lv2_many PROPERTIES TIMEOUT 300 RUN_SERIAL TRUE)

add_executable(gridline_tests_scripting tests/test_scripting.cpp)
target_link_libraries(gridline_tests_scripting PRIVATE gridline_core)
target_compile_options(gridline_tests_scripting PRIVATE ${GL_WARN})
add_test(NAME scripting COMMAND gridline_tests_scripting WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})

# SC-07: MCP server (protocol, tools, loopback HTTP transport, stdio, attach bridge).
add_executable(gridline_tests_mcp tests/test_mcp.cpp)
target_link_libraries(gridline_tests_mcp PRIVATE gridline_core)
target_compile_options(gridline_tests_mcp PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_mcp PRIVATE GRIDLINE_CLI_EXE="$<TARGET_FILE:gridline>")
add_dependencies(gridline_tests_mcp gridline)
add_test(NAME mcp COMMAND gridline_tests_mcp WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})

# MCP coverage: every command, plugin, setting and project field is reachable; tool families.
add_executable(gridline_tests_k281_mcp tests/test_k281_mcp.cpp)
target_link_libraries(gridline_tests_k281_mcp PRIVATE gridline_core)
target_include_directories(gridline_tests_k281_mcp PRIVATE tests src)
target_compile_options(gridline_tests_k281_mcp PRIVATE ${GL_WARN})
add_test(NAME k281_mcp COMMAND gridline_tests_k281_mcp WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})

# K-308 / K-309: the Suite and Suite Mini members' product data (vendor, brand, version, category).
add_executable(gridline_tests_k308_suite_products tests/test_k308_suite_products.cpp)
target_link_libraries(gridline_tests_k308_suite_products PRIVATE gridline_core)
target_include_directories(gridline_tests_k308_suite_products PRIVATE tests src)
target_compile_options(gridline_tests_k308_suite_products PRIVATE ${GL_WARN})
add_test(NAME test_k308_suite_products COMMAND gridline_tests_k308_suite_products WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

# OSC: codec, server (UDP, TCP), address space, links, feedback, loopback.
add_executable(gridline_tests_k201 tests/test_k201_osc.cpp)
target_link_libraries(gridline_tests_k201 PRIVATE gridline_core)
target_include_directories(gridline_tests_k201 PRIVATE tests src)
target_compile_options(gridline_tests_k201 PRIVATE ${GL_WARN})
add_test(NAME k201_osc COMMAND gridline_tests_k201 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

# J-57: full-model project scripting API (SC-02).
add_executable(gridline_tests_project_script tests/test_project_script.cpp)
target_link_libraries(gridline_tests_project_script PRIVATE gridline_core)
target_compile_options(gridline_tests_project_script PRIVATE ${GL_WARN})
add_test(NAME project_script COMMAND gridline_tests_project_script WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})

# J-59: loop starter (GEN-01) and render to sampled instrument (RN-08).
add_executable(gridline_tests_j59 tests/test_j59.cpp)
target_link_libraries(gridline_tests_j59 PRIVATE gridline_core)
target_compile_options(gridline_tests_j59 PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_j59 PRIVATE GRIDLINE_TESTPLUG_BUNDLE="${GRIDLINE_TESTPLUG_BUNDLE}")
add_dependencies(gridline_tests_j59 gridline_vst3_testplug)
add_test(NAME j59_loopstarter_sampler COMMAND gridline_tests_j59 WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})

# J-61: audio load meter, secret store (MCP token) and its migration.
add_executable(gridline_tests_j61 tests/test_j61.cpp)
target_link_libraries(gridline_tests_j61 PRIVATE gridline_core)
target_compile_options(gridline_tests_j61 PRIVATE ${GL_WARN})
add_test(NAME j61_followups COMMAND gridline_tests_j61 WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# K-327: item walks never reach the secret store (NoAccess, the TURN password read only when a
# session starts) and the config folder follows HOME.
add_executable(gridline_tests_k327 tests/test_k327.cpp)
target_link_libraries(gridline_tests_k327 PRIVATE gridline_core)
target_include_directories(gridline_tests_k327 PRIVATE src tests)
target_compile_options(gridline_tests_k327 PRIVATE ${GL_WARN})
add_test(NAME k327_secrets_config COMMAND gridline_tests_k327 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

# J-86: the operating-system layer (folders, processes, numbers, sockets, shared objects, keys).
add_executable(gridline_tests_portability tests/test_portability.cpp)
target_link_libraries(gridline_tests_portability PRIVATE gridline_core)
target_include_directories(gridline_tests_portability PRIVATE tests)
target_compile_options(gridline_tests_portability PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_portability PRIVATE GRIDLINE_CLI_EXE="$<TARGET_FILE:gridline>")
add_dependencies(gridline_tests_portability gridline)
add_test(NAME portability COMMAND gridline_tests_portability WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

add_executable(gridline_tests_recording tests/test_recording.cpp)
target_link_libraries(gridline_tests_recording PRIVATE gridline_core)
target_compile_options(gridline_tests_recording PRIVATE ${GL_WARN})
add_test(NAME recording COMMAND gridline_tests_recording WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-430 (GitHub #84): Linux / AppImage recording fixes — mono hardware capture, bursty PipeWire/PulseAudio
# delivery, capture/output sample-rate mismatch resampling, Input only + Low latency round-trip, zero audio-thread allocs.
add_executable(gridline_tests_k430_linux_recording tests/test_k430_linux_recording.cpp)
target_link_libraries(gridline_tests_k430_linux_recording PRIVATE gridline_core)
target_compile_options(gridline_tests_k430_linux_recording PRIVATE ${GL_WARN})
add_test(NAME k430_linux_recording COMMAND gridline_tests_k430_linux_recording WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-215: MIDI 2.0 Universal MIDI Packet (UMP) Foundation (bit-scaling, Type 0/2/4 round-trips, stream parser, engine bridge).
add_executable(gridline_tests_k215_midi2_ump tests/test_k215_midi2_ump.cpp)
target_link_libraries(gridline_tests_k215_midi2_ump PRIVATE gridline_core)
target_include_directories(gridline_tests_k215_midi2_ump PRIVATE src tests)
target_compile_options(gridline_tests_k215_midi2_ump PRIVATE ${GL_WARN})
add_test(NAME test_k215_midi2_ump COMMAND gridline_tests_k215_midi2_ump WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# J-20: export & interop (render scopes, tails, dither, stems, MIDI, zipped projects, relinking).
add_executable(gridline_tests_export tests/test_export.cpp)
target_link_libraries(gridline_tests_export PRIVATE gridline_core)
target_include_directories(gridline_tests_export PRIVATE tests)
target_compile_options(gridline_tests_export PRIVATE ${GL_WARN})
add_test(NAME export COMMAND gridline_tests_export WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# Export marker areas: the areas of an arrangement, their file names, and an export of each.
add_executable(gridline_tests_marker_areas tests/test_marker_areas.cpp)
target_link_libraries(gridline_tests_marker_areas PRIVATE gridline_core)
target_include_directories(gridline_tests_marker_areas PRIVATE src tests)
target_compile_options(gridline_tests_marker_areas PRIVATE ${GL_WARN})
add_test(NAME marker_areas COMMAND gridline_tests_marker_areas WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# Export audio dialog: formats ticked (Opus too), name pieces from %-patterns, the one-line folder, the fixed tail.
add_executable(gridline_tests_export_dialog tests/test_export_dialog.cpp)
target_link_libraries(gridline_tests_export_dialog PRIVATE gridline_core)
target_include_directories(gridline_tests_export_dialog PRIVATE src tests)
target_compile_options(gridline_tests_export_dialog PRIVATE ${GL_WARN})
add_test(NAME export_dialog COMMAND gridline_tests_export_dialog WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# J-52: project files — open vs import routing, dialog types, FL Studio zipped loop package.
add_executable(gridline_tests_project_files tests/test_project_files.cpp)
target_link_libraries(gridline_tests_project_files PRIVATE gridline_core)
target_include_directories(gridline_tests_project_files PRIVATE tests)
target_compile_options(gridline_tests_project_files PRIVATE ${GL_WARN})
add_test(NAME project_files COMMAND gridline_tests_project_files WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-51: M4A (AAC, Apple Lossless) and ADTS AAC samples: system decoder and FFmpeg routes, FL import.
add_executable(gridline_tests_k51 tests/test_k51.cpp)
target_link_libraries(gridline_tests_k51 PRIVATE gridline_core)
target_include_directories(gridline_tests_k51 PRIVATE tests src)
target_compile_options(gridline_tests_k51 PRIVATE ${GL_WARN})
add_test(NAME k51_m4a COMMAND gridline_tests_k51 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-121: single project extensions (.gridline, .gridlinez; the older names still open) and one Gridline per user.
add_executable(gridline_tests_k121 tests/test_k121.cpp)
target_link_libraries(gridline_tests_k121 PRIVATE gridline_core)
target_include_directories(gridline_tests_k121 PRIVATE tests src)
target_compile_options(gridline_tests_k121 PRIVATE ${GL_WARN})
add_test(NAME k121 COMMAND gridline_tests_k121 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# J-78: FLP export hunt, FLP file writing, save types (Gridline zipped project), notification copy text.
add_executable(gridline_tests_j78 tests/test_j78.cpp src/app/ToastText.cpp)
target_link_libraries(gridline_tests_j78 PRIVATE gridline_core)
target_include_directories(gridline_tests_j78 PRIVATE tests src)
target_compile_options(gridline_tests_j78 PRIVATE ${GL_WARN})
add_test(NAME j78 COMMAND gridline_tests_j78 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# J-135: the "Gridline" demo song loads, has its section markers and renders on target (loudness, true peak).
add_executable(gridline_tests_demo_song tests/test_demo_song.cpp)
target_link_libraries(gridline_tests_demo_song PRIVATE gridline_core)
target_include_directories(gridline_tests_demo_song PRIVATE tests src)
target_compile_options(gridline_tests_demo_song PRIVATE ${GL_WARN})
add_test(NAME j135_demo_song COMMAND gridline_tests_demo_song WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
set_tests_properties(j135_demo_song PROPERTIES TIMEOUT 900)
# Stand-ins for missing Serum / Kickstart (Plasma / Tideline) and Plasma's one Open path for preset files.
add_executable(gridline_tests_standin tests/test_standin.cpp)
target_link_libraries(gridline_tests_standin PRIVATE gridline_core)
target_include_directories(gridline_tests_standin PRIVATE tests src)
target_compile_options(gridline_tests_standin PRIVATE ${GL_WARN})
add_test(NAME standin COMMAND gridline_tests_standin WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# J-31: chord progression editor core, groups & loops, recording extras, key markers, quantized jumps.
add_executable(gridline_tests_j31 tests/test_j31.cpp)
target_link_libraries(gridline_tests_j31 PRIVATE gridline_core)
target_include_directories(gridline_tests_j31 PRIVATE tests)
target_compile_options(gridline_tests_j31 PRIVATE ${GL_WARN})
add_test(NAME j31 COMMAND gridline_tests_j31 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-169: split and layer instrument (zones, modes, macros, layer presets, FLP rules).
add_executable(gridline_tests_layer_rack tests/test_layer_rack.cpp)
target_link_libraries(gridline_tests_layer_rack PRIVATE gridline_core)
target_include_directories(gridline_tests_layer_rack PRIVATE tests src)
target_compile_options(gridline_tests_layer_rack PRIVATE ${GL_WARN})
add_test(NAME k169_layer_rack COMMAND gridline_tests_layer_rack WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# J-77: engine note state (lit keys, pad flashes), Keep / Revert flow, PAT shows the rack.
add_executable(gridline_tests_j77 tests/test_j77.cpp src/app/DisplayConfirm.cpp)
target_link_libraries(gridline_tests_j77 PRIVATE gridline_core)
target_include_directories(gridline_tests_j77 PRIVATE tests src)
target_compile_options(gridline_tests_j77 PRIVATE ${GL_WARN})
add_test(NAME j77 COMMAND gridline_tests_j77 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# J-217: the incremental waveform summary of takes being recorded; live placement equals the committed clips.
add_executable(gridline_tests_j217 tests/test_j217.cpp)
target_link_libraries(gridline_tests_j217 PRIVATE gridline_core)
target_include_directories(gridline_tests_j217 PRIVATE tests src)
target_compile_options(gridline_tests_j217 PRIVATE ${GL_WARN})
add_test(NAME j217_live_take COMMAND gridline_tests_j217 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# J-186: play lights: channel activity (note starts, held notes, output peak), the rack light model, Kerf's sounding regions.
add_executable(gridline_tests_j186 tests/test_j186.cpp)
target_link_libraries(gridline_tests_j186 PRIVATE gridline_core)
target_include_directories(gridline_tests_j186 PRIVATE tests src)
target_compile_options(gridline_tests_j186 PRIVATE ${GL_WARN})
add_test(NAME j186 COMMAND gridline_tests_j186 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# J-79: topmost-only delete sweeps, the audio clip volume line, zero crossings, stretch mode, toggles.
add_executable(gridline_tests_j79 tests/test_j79.cpp)
target_link_libraries(gridline_tests_j79 PRIVATE gridline_core)
target_include_directories(gridline_tests_j79 PRIVATE tests src)
target_compile_options(gridline_tests_j79 PRIVATE ${GL_WARN})
add_test(NAME j79 COMMAND gridline_tests_j79 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_clip_multi_edit tests/test_clip_multi_edit.cpp)
target_link_libraries(gridline_tests_clip_multi_edit PRIVATE gridline_core)
target_include_directories(gridline_tests_clip_multi_edit PRIVATE tests src)
target_compile_options(gridline_tests_clip_multi_edit PRIVATE ${GL_WARN})
add_test(NAME clip_multi_edit COMMAND gridline_tests_clip_multi_edit WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# 0.7.9 Track 6: K-413, K-414, K-422, K-423, K-424, K-425.
add_executable(gridline_tests_k079_piano_channel_clips tests/test_k079_piano_channel_clips.cpp)
target_link_libraries(gridline_tests_k079_piano_channel_clips PRIVATE gridline_core)
target_include_directories(gridline_tests_k079_piano_channel_clips PRIVATE tests src)
target_compile_options(gridline_tests_k079_piano_channel_clips PRIVATE ${GL_WARN})
add_test(NAME k079_piano_channel_clips COMMAND gridline_tests_k079_piano_channel_clips WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# J-196: clip level drags patch the playing program; pitch drags defer renders and keep voices.
add_executable(gridline_tests_j196 tests/test_j196.cpp)
target_link_libraries(gridline_tests_j196 PRIVATE gridline_core)
target_include_directories(gridline_tests_j196 PRIVATE tests src)
target_compile_options(gridline_tests_j196 PRIVATE ${GL_WARN})
add_test(NAME j196 COMMAND gridline_tests_j196 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# J-208: the playlist picker's "+" (New pattern naming) and instruments dropped on playlist tracks.
add_executable(gridline_tests_j208 tests/test_j208.cpp)
target_link_libraries(gridline_tests_j208 PRIVATE gridline_core)
target_include_directories(gridline_tests_j208 PRIVATE tests src)
target_compile_options(gridline_tests_j208 PRIVATE ${GL_WARN})
add_test(NAME j208 COMMAND gridline_tests_j208 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-12: the playlist track "+" edits (an instrument for a track, a pattern started on it; one undo step each).
add_executable(gridline_tests_k12 tests/test_k12.cpp)
target_link_libraries(gridline_tests_k12 PRIVATE gridline_core)
target_include_directories(gridline_tests_k12 PRIVATE tests src)
target_compile_options(gridline_tests_k12 PRIVATE ${GL_WARN})
add_test(NAME k12 COMMAND gridline_tests_k12 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# J-213: replacing a channel's instrument renames an automatically named channel (one undo step).
add_executable(gridline_tests_j213 tests/test_j213.cpp)
target_link_libraries(gridline_tests_j213 PRIVATE gridline_core)
target_include_directories(gridline_tests_j213 PRIVATE tests src)
target_compile_options(gridline_tests_j213 PRIVATE ${GL_WARN})
add_test(NAME j213 COMMAND gridline_tests_j213 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-126: the channel rack's solo (right-click on a channel's LED) and its unsolo.
add_executable(gridline_tests_k126 tests/test_k126.cpp)
target_link_libraries(gridline_tests_k126 PRIVATE gridline_core)
target_include_directories(gridline_tests_k126 PRIVATE tests src)
target_compile_options(gridline_tests_k126 PRIVATE ${GL_WARN})
add_test(NAME k126_channel_solo COMMAND gridline_tests_k126 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# J-85: one-step song loop markers; marker actions in the audio engine (sample-exact).
add_executable(gridline_tests_j85 tests/test_j85.cpp)
target_link_libraries(gridline_tests_j85 PRIVATE gridline_core)
target_include_directories(gridline_tests_j85 PRIVATE tests src)
target_compile_options(gridline_tests_j85 PRIVATE ${GL_WARN})
add_test(NAME j85 COMMAND gridline_tests_j85 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# J-87: time stretching / pitch shifting (engine/TimeStretch, Signalsmith Stretch).
add_executable(gridline_tests_j87 tests/test_j87.cpp)
target_link_libraries(gridline_tests_j87 PRIVATE gridline_core)
target_include_directories(gridline_tests_j87 PRIVATE tests src)
target_compile_options(gridline_tests_j87 PRIVATE ${GL_WARN})
add_test(NAME j87 COMMAND gridline_tests_j87 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# J-164: an audio clip's pitch never changes its length or how its audio fills it.
add_executable(gridline_tests_j164 tests/test_j164.cpp)
target_link_libraries(gridline_tests_j164 PRIVATE gridline_core)
target_include_directories(gridline_tests_j164 PRIVATE tests src)
target_compile_options(gridline_tests_j164 PRIVATE ${GL_WARN})
add_test(NAME j164 COMMAND gridline_tests_j164 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# J-168: FLP playlist records of every size; an unknown layout is read or reported, never dropped.
add_executable(gridline_tests_j168 tests/test_j168.cpp)
target_link_libraries(gridline_tests_j168 PRIVATE gridline_core)
target_include_directories(gridline_tests_j168 PRIVATE tests src)
target_compile_options(gridline_tests_j168 PRIVATE ${GL_WARN})
add_test(NAME j168 COMMAND gridline_tests_j168 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# J-177: FL channel stretch "time": imported clips play on the beat grid, round trip.
add_executable(gridline_tests_j177 tests/test_j177.cpp)
target_link_libraries(gridline_tests_j177 PRIVATE gridline_core)
target_include_directories(gridline_tests_j177 PRIVATE tests src)
target_compile_options(gridline_tests_j177 PRIVATE ${GL_WARN})
add_test(NAME j177_flp_clip_time COMMAND gridline_tests_j177 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# J-167: the project loader's progress / cancel model (reading, samples, plugins, cancel at each phase).
# K-42: opening projects from web and network drives (zip streaming, the local cache, stalled and
# failing reads, cancel, no folder walks).
add_executable(gridline_tests_k42 tests/test_k42.cpp)
target_link_libraries(gridline_tests_k42 PRIVATE gridline_core)
target_include_directories(gridline_tests_k42 PRIVATE tests src)
target_compile_options(gridline_tests_k42 PRIVATE ${GL_WARN})
add_test(NAME k42_web_drives COMMAND gridline_tests_k42 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k42_web_drives PROPERTIES TIMEOUT 120)
add_executable(gridline_tests_k44 tests/test_k44.cpp)
target_link_libraries(gridline_tests_k44 PRIVATE gridline_core)
target_include_directories(gridline_tests_k44 PRIVATE tests src)
target_compile_options(gridline_tests_k44 PRIVATE ${GL_WARN})
add_test(NAME k44_zip_holds_everything COMMAND gridline_tests_k44 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k44_zip_holds_everything PROPERTIES TIMEOUT 300)

# K-45: the unpacked project cache: local archives, close, sweep, limit, Clear cache.
add_executable(gridline_tests_k45 tests/test_k45.cpp)
target_link_libraries(gridline_tests_k45 PRIVATE gridline_core)
target_include_directories(gridline_tests_k45 PRIVATE tests src)
target_compile_options(gridline_tests_k45 PRIVATE ${GL_WARN})
add_test(NAME k45_unpacked_cache COMMAND gridline_tests_k45 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

add_executable(gridline_tests_q18 tests/test_q18.cpp)
target_link_libraries(gridline_tests_q18 PRIVATE gridline_core)
target_include_directories(gridline_tests_q18 PRIVATE tests src)
target_compile_options(gridline_tests_q18 PRIVATE ${GL_WARN})
add_test(NAME q18_first_block COMMAND gridline_tests_q18 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k45_unpacked_cache PROPERTIES TIMEOUT 180)

add_executable(gridline_tests_j167 tests/test_j167.cpp)
target_link_libraries(gridline_tests_j167 PRIVATE gridline_core)
target_include_directories(gridline_tests_j167 PRIVATE tests src)
target_compile_options(gridline_tests_j167 PRIVATE ${GL_WARN})
add_test(NAME j167_project_load COMMAND gridline_tests_j167 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# J-166: imported Slicex chops (order, keys, names, ends) play and export exactly in Kerf.
add_executable(gridline_tests_j166 tests/test_j166.cpp)
target_link_libraries(gridline_tests_j166 PRIVATE gridline_core)
target_include_directories(gridline_tests_j166 PRIVATE tests src)
target_compile_options(gridline_tests_j166 PRIVATE ${GL_WARN})
add_test(NAME j166_slicex_chops COMMAND gridline_tests_j166 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# J-176: Slicex states with long sample paths (0xFF + u32 length) and hundreds of regions reach Kerf.
add_executable(gridline_tests_j176 tests/test_j176.cpp)
target_link_libraries(gridline_tests_j176 PRIVATE gridline_core)
target_include_directories(gridline_tests_j176 PRIVATE tests src)
target_compile_options(gridline_tests_j176 PRIVATE ${GL_WARN})
add_test(NAME j176_slicex_long_path COMMAND gridline_tests_j176 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# J-180: a note's fine pitch (and channel / master pitch) tunes key-mapped instruments without moving the key.
add_executable(gridline_tests_j180 tests/test_j180.cpp)
target_link_libraries(gridline_tests_j180 PRIVATE gridline_core)
target_include_directories(gridline_tests_j180 PRIVATE tests src)
target_compile_options(gridline_tests_j180 PRIVATE ${GL_WARN})
add_test(NAME j180_note_fine_pitch COMMAND gridline_tests_j180 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# J-182: Kerf's time and marker settings: snap sizes, nudging, bars:beats ruler, names, state round trips.
add_executable(gridline_tests_j182 tests/test_j182.cpp)
target_link_libraries(gridline_tests_j182 PRIVATE gridline_core)
target_include_directories(gridline_tests_j182 PRIVATE tests src)
target_compile_options(gridline_tests_j182 PRIVATE ${GL_WARN})
add_test(NAME j182_kerf_time_markers COMMAND gridline_tests_j182 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# J-190: Kerf slices on the beat grid (synthetic loops: tempos, pickup, drift, 3/4, triplets, fallback, state, FL export).
add_executable(gridline_tests_j190 tests/test_j190.cpp)
target_link_libraries(gridline_tests_j190 PRIVATE gridline_core)
target_include_directories(gridline_tests_j190 PRIVATE tests src)
target_compile_options(gridline_tests_j190 PRIVATE ${GL_WARN})
add_test(NAME j190_kerf_beat_grid COMMAND gridline_tests_j190 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(j190_kerf_beat_grid PROPERTIES TIMEOUT 600)

# J-193: stretched clips follow the tempo; unstretched clips keep their audio (their border follows).
add_executable(gridline_tests_j193 tests/test_j193.cpp)
target_link_libraries(gridline_tests_j193 PRIVATE gridline_core)
target_include_directories(gridline_tests_j193 PRIVATE tests src)
target_compile_options(gridline_tests_j193 PRIVATE ${GL_WARN})
add_test(NAME j193_tempo_follow COMMAND gridline_tests_j193 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(j193_tempo_follow PROPERTIES TIMEOUT 600)

# K-431: audio stretch crash/race hardening + FL-style stretch & BPM grid-lock.
add_executable(gridline_tests_k431_audio_stretch tests/test_k431_audio_stretch.cpp)
target_link_libraries(gridline_tests_k431_audio_stretch PRIVATE gridline_core)
target_include_directories(gridline_tests_k431_audio_stretch PRIVATE tests src)
target_compile_options(gridline_tests_k431_audio_stretch PRIVATE ${GL_WARN})
add_test(NAME k431_audio_stretch COMMAND gridline_tests_k431_audio_stretch WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k431_audio_stretch PROPERTIES TIMEOUT 600)
# J-192: Import from URL (core/UrlImport.h, core/MediaTools.h) with a fake yt-dlp / ffmpeg: never the network.
add_executable(gridline_fake_media_tool tests/fake_media_tool.cpp)
target_compile_options(gridline_fake_media_tool PRIVATE ${GL_WARN})
add_executable(gridline_tests_urlimport tests/test_urlimport.cpp)
target_link_libraries(gridline_tests_urlimport PRIVATE gridline_core)
target_include_directories(gridline_tests_urlimport PRIVATE tests src)
target_compile_options(gridline_tests_urlimport PRIVATE ${GL_WARN})
add_dependencies(gridline_tests_urlimport gridline_fake_media_tool)
add_test(NAME j192_import_url COMMAND gridline_tests_urlimport $<TARGET_FILE:gridline_fake_media_tool> WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(j192_import_url PROPERTIES TIMEOUT 300)
# K-408: Import from URL inside every audio-loading plugin (complete plugin audit + stand-in fetch/import).
add_executable(gridline_tests_k408_plugin_url_import tests/test_k408_plugin_url_import.cpp)
target_link_libraries(gridline_tests_k408_plugin_url_import PRIVATE gridline_core)
target_include_directories(gridline_tests_k408_plugin_url_import PRIVATE tests src)
target_compile_options(gridline_tests_k408_plugin_url_import PRIVATE ${GL_WARN})
add_dependencies(gridline_tests_k408_plugin_url_import gridline_fake_media_tool)
add_test(NAME test_k408_plugin_url_import COMMAND gridline_tests_k408_plugin_url_import $<TARGET_FILE:gridline_fake_media_tool> WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(test_k408_plugin_url_import PROPERTIES TIMEOUT 300)
# Import from URL over the real network (first-use set-up, a public Creative Commons clip); skipped
# without a network, when GitHub limits requests, or with GRIDLINE_NO_NETWORK=1.
add_executable(gridline_tests_urlimport_net tests/test_urlimport_net.cpp)
target_link_libraries(gridline_tests_urlimport_net PRIVATE gridline_core)
target_include_directories(gridline_tests_urlimport_net PRIVATE tests src)
target_compile_options(gridline_tests_urlimport_net PRIVATE ${GL_WARN})
add_test(NAME urlimport_network COMMAND gridline_tests_urlimport_net WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(urlimport_network PROPERTIES TIMEOUT 600 SKIP_RETURN_CODE 77 LABELS network)
# J-109: Stop releases every sound outside the song; Stop twice (panic) silences tails too.
add_executable(gridline_tests_j109 tests/test_j109.cpp)
target_link_libraries(gridline_tests_j109 PRIVATE gridline_core)
# backtrace() for the allocation-stack aid lives in libexecinfo on the BSDs (and musl with it installed).
include(CheckSymbolExists)
find_library(GL_EXECINFO_LIB execinfo)
if(GL_EXECINFO_LIB)
  set(CMAKE_REQUIRED_LIBRARIES ${GL_EXECINFO_LIB})
endif()
check_symbol_exists(backtrace execinfo.h GL_HAVE_BACKTRACE)
unset(CMAKE_REQUIRED_LIBRARIES)
if(GL_HAVE_BACKTRACE)
  target_compile_definitions(gridline_tests_j109 PRIVATE GL_HAVE_BACKTRACE=1)
  if(GL_EXECINFO_LIB)
    target_link_libraries(gridline_tests_j109 PRIVATE ${GL_EXECINFO_LIB})
  endif()
endif()
target_include_directories(gridline_tests_j109 PRIVATE tests src)
target_compile_options(gridline_tests_j109 PRIVATE ${GL_WARN})
add_test(NAME j109_stop_sound COMMAND gridline_tests_j109 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# J-110: plugins' own play / run states (Seltmann's pattern, one-shots, Shuttle, Loupe) follow Stop.
add_executable(gridline_tests_j110 tests/test_j110.cpp)
target_link_libraries(gridline_tests_j110 PRIVATE gridline_core)
target_include_directories(gridline_tests_j110 PRIVATE tests src)
target_compile_options(gridline_tests_j110 PRIVATE ${GL_WARN})
add_test(NAME j110_play_state COMMAND gridline_tests_j110 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# J-112: Play while the transport is stopped and a plugin plays on its own stops that playback first.
add_executable(gridline_tests_j112 tests/test_j112.cpp)
target_link_libraries(gridline_tests_j112 PRIVATE gridline_core)
target_include_directories(gridline_tests_j112 PRIVATE tests src)
target_compile_options(gridline_tests_j112 PRIVATE ${GL_WARN})
add_test(NAME j112_play_stops_plugins COMMAND gridline_tests_j112 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# J-113: detachable windows: saved positions recovered onto the monitors, re-anchored, title bars kept reachable.
add_executable(gridline_tests_j113 tests/test_j113.cpp)
target_include_directories(gridline_tests_j113 PRIVATE tests src)
target_compile_options(gridline_tests_j113 PRIVATE ${GL_WARN})
add_test(NAME j113_window_placement COMMAND gridline_tests_j113 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# J-117: the elastic boundary of floating windows inside the main window (core/WindowRubber.h).
add_executable(gridline_tests_j117 tests/test_j117.cpp src/core/SmoothScroll.cpp)
target_include_directories(gridline_tests_j117 PRIVATE tests src)
target_compile_options(gridline_tests_j117 PRIVATE ${GL_WARN})
add_test(NAME j117_window_rubber COMMAND gridline_tests_j117 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# J-118: the playlist's clip brush: a clicked clip paints as it is (engine/PlaylistTools.h).
add_executable(gridline_tests_j118 tests/test_j118.cpp)
target_link_libraries(gridline_tests_j118 PRIVATE gridline_core)
target_include_directories(gridline_tests_j118 PRIVATE tests src)
target_compile_options(gridline_tests_j118 PRIVATE ${GL_WARN})
add_test(NAME j118_paint_brush COMMAND gridline_tests_j118 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# J-91 (GitHub issue #1): system interface scale, plugin keys on X11 / Windows, Auto Pan pad, motion switches.
add_executable(gridline_tests_j91 tests/test_j91.cpp)
target_link_libraries(gridline_tests_j91 PRIVATE gridline_core)
target_include_directories(gridline_tests_j91 PRIVATE tests src)
target_compile_options(gridline_tests_j91 PRIVATE ${GL_WARN})
add_test(NAME j91 COMMAND gridline_tests_j91 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-19 / K-15: plugin editor sizes (zoom rules, remembered per type) and Loupe's layout per dock spot.
add_executable(gridline_tests_k19 tests/test_k19.cpp)
target_link_libraries(gridline_tests_k19 PRIVATE gridline_core)
target_include_directories(gridline_tests_k19 PRIVATE tests src)
target_compile_options(gridline_tests_k19 PRIVATE ${GL_WARN})
add_test(NAME k19_editor_size COMMAND gridline_tests_k19 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-147: magnetic knob detents (soft magnets at the divisions of a synced time knob) and the
# plugin window fit rules.
add_executable(gridline_tests_k147 tests/test_k147.cpp)
target_link_libraries(gridline_tests_k147 PRIVATE gridline_core)
target_include_directories(gridline_tests_k147 PRIVATE tests src)
target_compile_options(gridline_tests_k147 PRIVATE ${GL_WARN})
add_test(NAME k147_magnets COMMAND gridline_tests_k147 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-230: one snapping for every delay time knob (note values, round ms, even travel, readouts).
add_executable(gridline_tests_k245 tests/test_k245.cpp)  # macro knobs for every plugin (K-245, K-246)
target_link_libraries(gridline_tests_k245 PRIVATE gridline_core)
target_include_directories(gridline_tests_k245 PRIVATE tests src)
target_compile_options(gridline_tests_k245 PRIVATE ${GL_WARN})
add_test(NAME k245_macros COMMAND gridline_tests_k245 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_k460 tests/test_k460_curves.cpp)  # 0.7.9: response curves for macro, LFO and controller links
target_link_libraries(gridline_tests_k460 PRIVATE gridline_core)
target_include_directories(gridline_tests_k460 PRIVATE tests src)
target_compile_options(gridline_tests_k460 PRIVATE ${GL_WARN})
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 11)
  target_compile_options(gridline_tests_k460 PRIVATE -Wno-mismatched-new-delete)  # (its operator new is malloc)
endif()
target_compile_definitions(gridline_tests_k460 PRIVATE GL_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
add_test(NAME k460_mod_curves COMMAND gridline_tests_k460 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k460_mod_curves PROPERTIES TIMEOUT 300)
add_executable(gridline_tests_k247 tests/test_k247.cpp)  # the LFO board: model, file, undo, engine (K-247)
target_link_libraries(gridline_tests_k247 PRIVATE gridline_core)
target_include_directories(gridline_tests_k247 PRIVATE tests src)
target_compile_options(gridline_tests_k247 PRIVATE ${GL_WARN})
add_test(NAME k247_lfoboard COMMAND gridline_tests_k247 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_k257 tests/test_k257.cpp)  # the Shaper's own lane lengths and band split (K-257)
target_link_libraries(gridline_tests_k257 PRIVATE gridline_core)
target_include_directories(gridline_tests_k257 PRIVATE tests src)
target_compile_options(gridline_tests_k257 PRIVATE ${GL_WARN})
add_test(NAME k257_shaper_lanes COMMAND gridline_tests_k257 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_k257b tests/test_k257b.cpp)  # the Shaper's free lanes, chance, repeats, patterns and chain (K-257 phase 2)
target_link_libraries(gridline_tests_k257b PRIVATE gridline_core)
target_include_directories(gridline_tests_k257b PRIVATE tests src)
target_compile_options(gridline_tests_k257b PRIVATE ${GL_WARN})
add_test(NAME k257_shaper_patterns COMMAND gridline_tests_k257b WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_k240 tests/test_k240.cpp)  # every plugin's time controls get the time knob (K-240)
target_link_libraries(gridline_tests_k240 PRIVATE gridline_core)
target_include_directories(gridline_tests_k240 PRIVATE tests src)
target_compile_options(gridline_tests_k240 PRIVATE ${GL_WARN})
add_test(NAME k240_time_controls COMMAND gridline_tests_k240 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_k230 tests/test_k230.cpp)
target_link_libraries(gridline_tests_k230 PRIVATE gridline_core)
target_include_directories(gridline_tests_k230 PRIVATE tests src)
target_compile_options(gridline_tests_k230 PRIVATE ${GL_WARN})
add_test(NAME k230_time_knobs COMMAND gridline_tests_k230 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-311: typed values on every plugin control (core/ParamText.h).
add_executable(gridline_tests_k311 tests/test_k311_typein.cpp)
target_link_libraries(gridline_tests_k311 PRIVATE gridline_core)
target_include_directories(gridline_tests_k311 PRIVATE tests src)
target_compile_options(gridline_tests_k311 PRIVATE ${GL_WARN})
add_test(NAME k311_typein COMMAND gridline_tests_k311 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-401: Dusk Grid Option B makeovers for Tercet, Compressor, and Distortion.
add_executable(gridline_tests_k401_makeovers_tcd tests/test_k401_makeovers_tcd.cpp)
target_link_libraries(gridline_tests_k401_makeovers_tcd PRIVATE gridline_core)
target_include_directories(gridline_tests_k401_makeovers_tcd PRIVATE tests src)
target_compile_options(gridline_tests_k401_makeovers_tcd PRIVATE ${GL_WARN})
add_test(NAME k401_makeovers_tcd COMMAND gridline_tests_k401_makeovers_tcd WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# K-401 review: plugin states saved by main before the editor makeovers load with every value.
add_executable(gridline_tests_k401_state_compat tests/test_k401_state_compat.cpp)
target_link_libraries(gridline_tests_k401_state_compat PRIVATE gridline_core)
target_include_directories(gridline_tests_k401_state_compat PRIVATE tests src)
target_compile_options(gridline_tests_k401_state_compat PRIVATE ${GL_WARN})
add_test(NAME k401_state_compat COMMAND gridline_tests_k401_state_compat WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# K-401 review: a control edit in every reviewed plugin and its undo reach a collaborator.
add_executable(gridline_tests_k401_collab_params tests/test_k401_collab_params.cpp)
target_link_libraries(gridline_tests_k401_collab_params PRIVATE gridline_core)
target_include_directories(gridline_tests_k401_collab_params PRIVATE tests src)
target_compile_options(gridline_tests_k401_collab_params PRIVATE ${GL_WARN})
add_test(NAME k401_collab_params COMMAND gridline_tests_k401_collab_params WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# The plugin header (B2) with a collaborator: a preset or A/B switch on one side reaches the other.
add_executable(gridline_tests_c080_header_collab tests/test_c080_header_collab.cpp)
target_link_libraries(gridline_tests_c080_header_collab PRIVATE gridline_core)
target_include_directories(gridline_tests_c080_header_collab PRIVATE tests src)
target_compile_options(gridline_tests_c080_header_collab PRIVATE ${GL_WARN})
add_test(NAME c080_header_collab COMMAND gridline_tests_c080_header_collab WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# Suite Mini editors (Strip layout): a knob, every option and the display controls of all 35 reach a
# collaborator, and one undo takes each back.
add_executable(gridline_tests_k401_mini_collab tests/test_k401_mini_collab.cpp)
target_link_libraries(gridline_tests_k401_mini_collab PRIVATE gridline_core)
target_include_directories(gridline_tests_k401_mini_collab PRIVATE tests src)
target_compile_options(gridline_tests_k401_mini_collab PRIVATE ${GL_WARN})
add_test(NAME k401_mini_collab COMMAND gridline_tests_k401_mini_collab WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-401 Batch 3: Dusk Grid Option A makeovers for Acid Bass (gl.acid) and Sampler (gl.sampler).
add_executable(gridline_tests_k401_acid_sampler tests/test_k401_acid_sampler.cpp)
target_link_libraries(gridline_tests_k401_acid_sampler PRIVATE gridline_core)
target_include_directories(gridline_tests_k401_acid_sampler PRIVATE tests src)
target_compile_options(gridline_tests_k401_acid_sampler PRIVATE ${GL_WARN})
add_test(NAME k401_acid_sampler COMMAND gridline_tests_k401_acid_sampler WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# K-401 Batch 3: Dusk Grid Option A makeovers for Flanger and Phaser.
add_executable(gridline_tests_k401_flanger_phaser tests/test_k401_flanger_phaser.cpp)
target_link_libraries(gridline_tests_k401_flanger_phaser PRIVATE gridline_core)
target_include_directories(gridline_tests_k401_flanger_phaser PRIVATE tests src)
target_compile_options(gridline_tests_k401_flanger_phaser PRIVATE ${GL_WARN})
add_test(NAME k401_flanger_phaser COMMAND gridline_tests_k401_flanger_phaser WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# K-401 Batch 4: Dusk Grid Option A makeovers for Bitcrusher (gl.bitcrush) and Multiband Compressor (gl.multiband).
add_executable(gridline_tests_k401_bitcrush_multiband tests/test_k401_bitcrush_multiband.cpp)
target_link_libraries(gridline_tests_k401_bitcrush_multiband PRIVATE gridline_core)
target_include_directories(gridline_tests_k401_bitcrush_multiband PRIVATE tests src)
target_compile_options(gridline_tests_k401_bitcrush_multiband PRIVATE ${GL_WARN})
add_test(NAME k401_bitcrush_multiband COMMAND gridline_tests_k401_bitcrush_multiband WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# K-401 Batch 4: Dusk Grid Option A makeovers for Gate (gl.gate) and Transient Shaper (gl.transient).
add_executable(gridline_tests_k401_gate_transient tests/test_k401_gate_transient.cpp)
target_link_libraries(gridline_tests_k401_gate_transient PRIVATE gridline_core)
target_include_directories(gridline_tests_k401_gate_transient PRIVATE tests src)
target_compile_options(gridline_tests_k401_gate_transient PRIVATE ${GL_WARN})
add_test(NAME k401_gate_transient COMMAND gridline_tests_k401_gate_transient WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# K-401 Batch 6: Dusk Grid Option A makeovers for Core Drum Synths (Kick & Snare).
add_executable(gridline_tests_k401_kick_snare tests/test_k401_kick_snare.cpp)
target_link_libraries(gridline_tests_k401_kick_snare PRIVATE gridline_core)
target_include_directories(gridline_tests_k401_kick_snare PRIVATE tests src)
target_compile_options(gridline_tests_k401_kick_snare PRIVATE ${GL_WARN})
add_test(NAME k401_kick_snare COMMAND gridline_tests_k401_kick_snare WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# K-401 Batch 6: Dusk Grid Option A makeovers for Hi-Hat (gl.hat) and Clap (gl.clap).
add_executable(gridline_tests_k401_hat_clap tests/test_k401_hat_clap.cpp)
target_link_libraries(gridline_tests_k401_hat_clap PRIVATE gridline_core)
target_include_directories(gridline_tests_k401_hat_clap PRIVATE tests src)
target_compile_options(gridline_tests_k401_hat_clap PRIVATE ${GL_WARN})
add_test(NAME k401_hat_clap COMMAND gridline_tests_k401_hat_clap WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# K-401 Batch 7: Dusk Grid Option A makeovers for Clipper and Stereo Width.
add_executable(gridline_tests_k401_clipper_stereo tests/test_k401_clipper_stereo.cpp)
target_link_libraries(gridline_tests_k401_clipper_stereo PRIVATE gridline_core)
target_include_directories(gridline_tests_k401_clipper_stereo PRIVATE tests src)
target_compile_options(gridline_tests_k401_clipper_stereo PRIVATE ${GL_WARN})
add_test(NAME k401_clipper_stereo COMMAND gridline_tests_k401_clipper_stereo WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# K-401 Batch 7: Dusk Grid Option A makeovers for Maximizer (gl.maximizer) and Auto Pan (gl.autopan).
add_executable(gridline_tests_k401_maximizer_autopan tests/test_k401_maximizer_autopan.cpp)
target_link_libraries(gridline_tests_k401_maximizer_autopan PRIVATE gridline_core)
target_include_directories(gridline_tests_k401_maximizer_autopan PRIVATE tests src)
target_compile_options(gridline_tests_k401_maximizer_autopan PRIVATE ${GL_WARN})
add_test(NAME k401_maximizer_autopan COMMAND gridline_tests_k401_maximizer_autopan WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# K-401 Batch 8: Dusk Grid Option A makeovers for Pluck (gl.pluck) and Granular (gl.granular).
add_executable(gridline_tests_k401_pluck_granular tests/test_k401_pluck_granular.cpp)
target_link_libraries(gridline_tests_k401_pluck_granular PRIVATE gridline_core)
target_include_directories(gridline_tests_k401_pluck_granular PRIVATE tests src)
target_compile_options(gridline_tests_k401_pluck_granular PRIVATE ${GL_WARN})
add_test(NAME k401_pluck_granular COMMAND gridline_tests_k401_pluck_granular WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# K-401 Batch 8: Dusk Grid Option A makeovers for Shuttle and Sub Focus.
add_executable(gridline_tests_k401_shuttle_subfocus tests/test_k401_shuttle_subfocus.cpp)
target_link_libraries(gridline_tests_k401_shuttle_subfocus PRIVATE gridline_core)
target_include_directories(gridline_tests_k401_shuttle_subfocus PRIVATE tests src)
target_compile_options(gridline_tests_k401_shuttle_subfocus PRIVATE ${GL_WARN})
add_test(NAME k401_shuttle_subfocus COMMAND gridline_tests_k401_shuttle_subfocus WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# K-401 Batch 9: Dusk Grid Option A makeovers for Graphic EQ and Freq Shifter.
add_executable(gridline_tests_k401_geq_freqshift tests/test_k401_geq_freqshift.cpp)
target_link_libraries(gridline_tests_k401_geq_freqshift PRIVATE gridline_core)
target_include_directories(gridline_tests_k401_geq_freqshift PRIVATE tests src)
target_compile_options(gridline_tests_k401_geq_freqshift PRIVATE ${GL_WARN})
add_test(NAME k401_geq_freqshift COMMAND gridline_tests_k401_geq_freqshift WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# K-401 Batch 9: Dusk Grid Option A makeovers for Analyzer and Tuner.
add_executable(gridline_tests_k401_analyzer_tuner tests/test_k401_analyzer_tuner.cpp)
target_link_libraries(gridline_tests_k401_analyzer_tuner PRIVATE gridline_core)
target_include_directories(gridline_tests_k401_analyzer_tuner PRIVATE tests src)
target_compile_options(gridline_tests_k401_analyzer_tuner PRIVATE ${GL_WARN})
add_test(NAME k401_analyzer_tuner COMMAND gridline_tests_k401_analyzer_tuner WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# K-401 review: states saved before the editor redesigns load with every parameter unchanged.
add_executable(gridline_tests_k401_review_b_states tests/test_k401_review_b_states.cpp)
target_link_libraries(gridline_tests_k401_review_b_states PRIVATE gridline_core)
target_include_directories(gridline_tests_k401_review_b_states PRIVATE tests src)
target_compile_options(gridline_tests_k401_review_b_states PRIVATE ${GL_WARN})
add_test(NAME k401_review_b_states COMMAND gridline_tests_k401_review_b_states WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# K-401 Batch 5: Dusk Grid Option A makeovers for Waveshaper and Filter.
add_executable(gridline_tests_k401_waveshaper_filter tests/test_k401_waveshaper_filter.cpp)
target_link_libraries(gridline_tests_k401_waveshaper_filter PRIVATE gridline_core)
target_include_directories(gridline_tests_k401_waveshaper_filter PRIVATE tests src)
target_compile_options(gridline_tests_k401_waveshaper_filter PRIVATE ${GL_WARN})
add_test(NAME k401_waveshaper_filter COMMAND gridline_tests_k401_waveshaper_filter WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# K-401 Batch 5: Dusk Grid Option A makeovers for Keys (gl.keys) and Abacus (gl.pads).
add_executable(gridline_tests_k401_keys_abacus tests/test_k401_keys_abacus.cpp)
target_link_libraries(gridline_tests_k401_keys_abacus PRIVATE gridline_core)
target_include_directories(gridline_tests_k401_keys_abacus PRIVATE tests src)
target_compile_options(gridline_tests_k401_keys_abacus PRIVATE ${GL_WARN})
add_test(NAME k401_keys_abacus COMMAND gridline_tests_k401_keys_abacus WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# K-401 Batch 2: Dusk Grid Option A makeovers for Analog Synth and Saw Swarm.
add_executable(gridline_tests_k401_analog_sawswarm tests/test_k401_analog_sawswarm.cpp)
target_link_libraries(gridline_tests_k401_analog_sawswarm PRIVATE gridline_core)
target_include_directories(gridline_tests_k401_analog_sawswarm PRIVATE tests src)
target_compile_options(gridline_tests_k401_analog_sawswarm PRIVATE ${GL_WARN})
add_test(NAME k401_analog_sawswarm COMMAND gridline_tests_k401_analog_sawswarm WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# K-401 Batch 2: Dusk Grid makeovers for FM Synth (Option A) and Chorus (Option C).
add_executable(gridline_tests_k401_fm_chorus tests/test_k401_fm_chorus.cpp)
target_link_libraries(gridline_tests_k401_fm_chorus PRIVATE gridline_core)
target_include_directories(gridline_tests_k401_fm_chorus PRIVATE tests src)
target_compile_options(gridline_tests_k401_fm_chorus PRIVATE ${GL_WARN})
add_test(NAME k401_fm_chorus COMMAND gridline_tests_k401_fm_chorus WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# The Kick and Snare pictures use the instruments' own maths (engine/DrumModels.h).
add_executable(gridline_tests_k401_drum_model tests/test_k401_drum_model.cpp)
target_link_libraries(gridline_tests_k401_drum_model PRIVATE gridline_core)
target_include_directories(gridline_tests_k401_drum_model PRIVATE tests src)
target_compile_options(gridline_tests_k401_drum_model PRIVATE ${GL_WARN})
add_test(NAME k401_drum_model COMMAND gridline_tests_k401_drum_model WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# Drum Rack: a pad loaded with an instrument plays it from the pad's note (pad click / typing keyboard).
add_executable(gridline_tests_drumrack tests/test_drumrack.cpp)
target_link_libraries(gridline_tests_drumrack PRIVATE gridline_core)
target_include_directories(gridline_tests_drumrack PRIVATE tests src)
target_compile_options(gridline_tests_drumrack PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_drumrack PRIVATE GRIDLINE_CLAP_TESTPLUG="${GRIDLINE_CLAP_TESTPLUG}")
add_dependencies(gridline_tests_drumrack gridline_clap_testplug)
add_test(NAME drumrack COMMAND gridline_tests_drumrack WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# K-308: the update check shared by the app and the plugins, and the plugin installer picked from a release.
add_executable(gridline_tests_k308 tests/test_k308_update_shared.cpp)
target_link_libraries(gridline_tests_k308 PRIVATE gridline_core)
target_include_directories(gridline_tests_k308 PRIVATE tests src)
target_compile_options(gridline_tests_k308 PRIVATE ${GL_WARN})
add_test(NAME k308_update_shared COMMAND gridline_tests_k308 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_k308_members tests/test_k308_members.cpp)
target_link_libraries(gridline_tests_k308_members PRIVATE gridline_core)
target_include_directories(gridline_tests_k308_members PRIVATE tests src)
target_compile_options(gridline_tests_k308_members PRIVATE ${GL_WARN})
add_test(NAME k308_members COMMAND gridline_tests_k308_members WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-309: each suite's plugins offer that suite's installer for the system (names from suite-installer.py).
if(Python3_Interpreter_FOUND)
  add_executable(gridline_tests_k309_installers tests/test_k309_installers.cpp)
  target_link_libraries(gridline_tests_k309_installers PRIVATE gridline_core)
  target_include_directories(gridline_tests_k309_installers PRIVATE tests src)
  target_compile_options(gridline_tests_k309_installers PRIVATE ${GL_WARN})
  target_compile_definitions(gridline_tests_k309_installers PRIVATE GRIDLINE_PYTHON="${Python3_EXECUTABLE}"
                             GRIDLINE_SUITE_INSTALLER="${CMAKE_SOURCE_DIR}/tools/release/suite-installer.py")
  add_test(NAME k309_installers COMMAND gridline_tests_k309_installers WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
endif()
# K-237: pane tab strips (core/PaneTabs.h).
add_executable(gridline_tests_k237 tests/test_k237_pane_tabs.cpp)
target_link_libraries(gridline_tests_k237 PRIVATE gridline_core)
target_include_directories(gridline_tests_k237 PRIVATE tests src)
target_compile_options(gridline_tests_k237 PRIVATE ${GL_WARN})
add_test(NAME k237_pane_tabs COMMAND gridline_tests_k237 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-237: named workspaces of a layout (core/Workspaces.h).
add_executable(gridline_tests_k237_workspaces tests/test_k237_workspaces.cpp)
target_link_libraries(gridline_tests_k237_workspaces PRIVATE gridline_core)
target_include_directories(gridline_tests_k237_workspaces PRIVATE tests src)
target_compile_options(gridline_tests_k237_workspaces PRIVATE ${GL_WARN})
add_test(NAME k237_workspaces COMMAND gridline_tests_k237_workspaces WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-256: the dock plan of a Studio workspace (core/DockPlan.h).
add_executable(gridline_tests_k256_dockplan tests/test_k256_dockplan.cpp)
target_link_libraries(gridline_tests_k256_dockplan PRIVATE gridline_core)
target_include_directories(gridline_tests_k256_dockplan PRIVATE tests src)
target_compile_options(gridline_tests_k256_dockplan PRIVATE ${GL_WARN})
add_test(NAME k256_dockplan COMMAND gridline_tests_k256_dockplan WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-256: the control bar model of each layout (core/Toolbar.h).
add_executable(gridline_tests_k256_toolbar tests/test_k256_toolbar.cpp)
target_link_libraries(gridline_tests_k256_toolbar PRIVATE gridline_core)
target_include_directories(gridline_tests_k256_toolbar PRIVATE tests src)
target_compile_options(gridline_tests_k256_toolbar PRIVATE ${GL_WARN})
add_test(NAME k256_toolbar COMMAND gridline_tests_k256_toolbar WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-340: the Studio zone keys layer (core/ZoneKeys.h).
add_executable(gridline_tests_k340_zones tests/test_k340_zones.cpp)
target_link_libraries(gridline_tests_k340_zones PRIVATE gridline_core)
target_include_directories(gridline_tests_k340_zones PRIVATE tests src)
target_compile_options(gridline_tests_k340_zones PRIVATE ${GL_WARN})
add_test(NAME k340_zones COMMAND gridline_tests_k340_zones WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-199: controller rules (core/Gamepad.h).
add_executable(gridline_tests_k199 tests/test_k199_gamepad.cpp)
target_link_libraries(gridline_tests_k199 PRIVATE gridline_core)
target_include_directories(gridline_tests_k199 PRIVATE tests src)
target_compile_options(gridline_tests_k199 PRIVATE ${GL_WARN})
add_test(NAME k199_gamepad COMMAND gridline_tests_k199 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-261: Tracer has one view; every saved state keeps its engine and sound.
add_executable(gridline_tests_k261 tests/test_k261.cpp)
target_link_libraries(gridline_tests_k261 PRIVATE gridline_core)
target_include_directories(gridline_tests_k261 PRIVATE tests src)
target_compile_options(gridline_tests_k261 PRIVATE ${GL_WARN})
add_test(NAME k261_tracer_one_view COMMAND gridline_tests_k261 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-232 / K-234: the rack's select buttons, the keyboard on every selected channel, selection follow.
add_executable(gridline_tests_k232 tests/test_k232.cpp)
target_link_libraries(gridline_tests_k232 PRIVATE gridline_core)
target_include_directories(gridline_tests_k232 PRIVATE tests src)
target_compile_options(gridline_tests_k232 PRIVATE ${GL_WARN})
add_test(NAME k232_rack_select COMMAND gridline_tests_k232 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-264: the MCP server's listen address (loopback default; WSL / VMs, one address, all networks), host checks, throttle.
add_executable(gridline_tests_k264 tests/test_k264.cpp)
target_link_libraries(gridline_tests_k264 PRIVATE gridline_core)
target_include_directories(gridline_tests_k264 PRIVATE tests src)
target_compile_options(gridline_tests_k264 PRIVATE ${GL_WARN})
add_test(NAME k264_mcp_listen COMMAND gridline_tests_k264 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-265: the data folder setting (pointer file, portable folder, missing folder, copy, revert).
add_executable(gridline_tests_k265 tests/test_k265.cpp)
target_link_libraries(gridline_tests_k265 PRIVATE gridline_core)
target_include_directories(gridline_tests_k265 PRIVATE tests src)
target_compile_options(gridline_tests_k265 PRIVATE ${GL_WARN})
add_test(NAME k265_data_folder COMMAND gridline_tests_k265 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-25: per-note pitch bend lines: shape, save / load, undo, note edits, playback (measured pitch,
# per voice, block sizes, MIDI Out), MIDI file export / import, FL export report.
add_executable(gridline_tests_k25 tests/test_k25.cpp)
target_link_libraries(gridline_tests_k25 PRIVATE gridline_core)
target_include_directories(gridline_tests_k25 PRIVATE tests src)
target_compile_options(gridline_tests_k25 PRIVATE ${GL_WARN})
add_test(NAME k25_pitch_bend COMMAND gridline_tests_k25 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-28: bend curve shapes and amounts, FL export as slide notes (pitch tracks compared by ear).
add_executable(gridline_tests_k28 tests/test_k28.cpp)
target_link_libraries(gridline_tests_k28 PRIVATE gridline_core)
target_include_directories(gridline_tests_k28 PRIVATE tests src)
target_compile_options(gridline_tests_k28 PRIVATE ${GL_WARN})
add_test(NAME k28_bend_curves_fl COMMAND gridline_tests_k28 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-22: channel rack steps in the piano roll: the view, the first edit's conversion (one undo step),
# playback identical before / after (rendered audio), save / load, FL export / import round trip.
add_executable(gridline_tests_k22 tests/test_k22.cpp)
target_link_libraries(gridline_tests_k22 PRIVATE gridline_core)
target_include_directories(gridline_tests_k22 PRIVATE tests src)
target_compile_options(gridline_tests_k22 PRIVATE ${GL_WARN})
add_test(NAME k22_steps_in_piano_roll COMMAND gridline_tests_k22 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

# K-47: exports with progress and Cancel, no partial target; a clipboard that holds a closed project's copy.
add_executable(gridline_tests_k49 tests/test_k49.cpp)
target_link_libraries(gridline_tests_k49 PRIVATE gridline_core)
target_include_directories(gridline_tests_k49 PRIVATE tests src)
target_compile_options(gridline_tests_k49 PRIVATE ${GL_WARN})
add_test(NAME k49_fl_tempo_clips_and_stretched_clips COMMAND gridline_tests_k49 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k49_fl_tempo_clips_and_stretched_clips PROPERTIES TIMEOUT 300)

# K-58: FL audio clips on a channel that resamples hold their rate and pitch under tempo automation.
add_executable(gridline_tests_k58 tests/test_k58.cpp)
target_link_libraries(gridline_tests_k58 PRIVATE gridline_core)
target_include_directories(gridline_tests_k58 PRIVATE tests src)
target_compile_options(gridline_tests_k58 PRIVATE ${GL_WARN})
add_test(NAME k58_fl_resampled_clips_under_tempo_automation COMMAND gridline_tests_k58 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k58_fl_resampled_clips_under_tempo_automation PROPERTIES TIMEOUT 300)

add_executable(gridline_tests_k62 tests/test_k62.cpp)
target_link_libraries(gridline_tests_k62 PRIVATE gridline_core)
target_include_directories(gridline_tests_k62 PRIVATE tests src)
target_compile_options(gridline_tests_k62 PRIVATE ${GL_WARN})
add_test(NAME k62_convolver_against_fl COMMAND gridline_tests_k62 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k62_convolver_against_fl PROPERTIES TIMEOUT 300)

add_executable(gridline_tests_k63 tests/test_k63.cpp)
target_link_libraries(gridline_tests_k63 PRIVATE gridline_core)
target_include_directories(gridline_tests_k63 PRIVATE tests src)
target_compile_options(gridline_tests_k63 PRIVATE ${GL_WARN})
add_test(NAME k63_fl_sampler_note_level COMMAND gridline_tests_k63 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k63_fl_sampler_note_level PROPERTIES TIMEOUT 300)

# K-87: freeze and hibernate: null tests (frozen = live), plugins unloaded, exact unfreeze,
# out-of-date detection, save / load / zip, hibernate and wake, undo.
add_executable(gridline_tests_freeze tests/test_freeze.cpp)
target_link_libraries(gridline_tests_freeze PRIVATE gridline_core)
target_include_directories(gridline_tests_freeze PRIVATE tests src)
target_compile_options(gridline_tests_freeze PRIVATE ${GL_WARN})
add_test(NAME k87_freeze COMMAND gridline_tests_freeze WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k87_freeze PROPERTIES TIMEOUT 600)

add_executable(gridline_tests_k64 tests/test_k64.cpp)
target_link_libraries(gridline_tests_k64 PRIVATE gridline_core)
target_include_directories(gridline_tests_k64 PRIVATE tests src)
target_compile_options(gridline_tests_k64 PRIVATE ${GL_WARN})
add_test(NAME k64_smooth_playback_and_solo COMMAND gridline_tests_k64 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k64_smooth_playback_and_solo PROPERTIES TIMEOUT 300)
# K-277: silent instruments rest (counted, woken on the note's own sample, output unchanged), muted
# channels rest, the realtime graph wakes worker threads only for heavy blocks, idle frame pacing.
add_executable(gridline_tests_k277 tests/test_k277_rest.cpp)
target_link_libraries(gridline_tests_k277 PRIVATE gridline_core)
target_include_directories(gridline_tests_k277 PRIVATE tests src)
target_compile_options(gridline_tests_k277 PRIVATE ${GL_WARN})
add_test(NAME k277_rest_silent COMMAND gridline_tests_k277 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# (1500 s as CI gives every test: on a slow virtual machine, NetBSD, its four-thread renders took over 300 s)
set_tests_properties(k277_rest_silent PROPERTIES TIMEOUT 1500)
# GitHub #66: chip-level emulations (a noise floor of their own, a cost in every block) rest when
# inaudible; hosted effects fed silence rest while stopped (the VST3 test plugin plays one).
add_executable(gridline_tests_k078_idlecpu tests/test_k078_idlecpu.cpp)
target_link_libraries(gridline_tests_k078_idlecpu PRIVATE gridline_core)
target_include_directories(gridline_tests_k078_idlecpu PRIVATE tests src)
target_compile_options(gridline_tests_k078_idlecpu PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_k078_idlecpu PRIVATE GRIDLINE_TESTPLUG_BUNDLE="${GRIDLINE_TESTPLUG_BUNDLE}")
add_dependencies(gridline_tests_k078_idlecpu gridline_vst3_testplug)
add_test(NAME k078_idle_cpu COMMAND gridline_tests_k078_idlecpu WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k078_idle_cpu PROPERTIES TIMEOUT 600)
# GitHub #66: an idle graph runs on the audio thread alone (the parallel gate, no worker woken, built-in
# effects resting while stopped) and the browser's index keeps to its pace and holds.
# K-142 (0.7.8): the CPU report's counters change nothing heard (bit-identical renders with counting on
# and off), count only while on, and thread names and wakeups read back.
add_executable(gridline_tests_k142_harness tests/test_k142_harness.cpp)
target_link_libraries(gridline_tests_k142_harness PRIVATE gridline_core)
target_include_directories(gridline_tests_k142_harness PRIVATE tests src)
target_compile_options(gridline_tests_k142_harness PRIVATE ${GL_WARN})
add_test(NAME k142_harness COMMAND gridline_tests_k142_harness WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k142_harness PROPERTIES TIMEOUT 600)
# K-142 (0.7.8): every built-in plugin rests after its tail (stopped, realtime), with its offline sound hashed.
add_executable(gridline_tests_k142_plugins tests/test_k142_plugins.cpp)
target_link_libraries(gridline_tests_k142_plugins PRIVATE gridline_core)
target_include_directories(gridline_tests_k142_plugins PRIVATE tests src)
target_compile_options(gridline_tests_k142_plugins PRIVATE ${GL_WARN})
add_test(NAME k142_plugins_rest COMMAND gridline_tests_k142_plugins WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k142_plugins_rest PROPERTIES TIMEOUT 1500 LABELS k142)
# K-142 (0.7.8) interface slice: idle pacing's wait, the Tracker's cached order list, playedMixers
add_executable(gridline_tests_k142_ui tests/test_k142_ui.cpp)
target_link_libraries(gridline_tests_k142_ui PRIVATE gridline_core)
target_include_directories(gridline_tests_k142_ui PRIVATE tests src)
target_compile_options(gridline_tests_k142_ui PRIVATE ${GL_WARN})
add_test(NAME k142_ui COMMAND gridline_tests_k142_ui WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k142_ui PROPERTIES TIMEOUT 300)
# K-142 (0.7.8): the engine at rest (automated instruments and side-input bus effects rest, a fully
# resting graph is left out as a whole and wakes on the sample, offline renders unchanged).
add_executable(gridline_tests_k142_engine tests/test_k142_engine.cpp)
target_link_libraries(gridline_tests_k142_engine PRIVATE gridline_core)
target_include_directories(gridline_tests_k142_engine PRIVATE tests src)
target_compile_options(gridline_tests_k142_engine PRIVATE ${GL_WARN})
add_test(NAME k142_engine_rest COMMAND gridline_tests_k142_engine WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k142_engine_rest PROPERTIES TIMEOUT 1800 LABELS k142)  # (about 725 s on a CI runner)
# K-142e (0.7.9): true O(1) whole-graph deep sleep, instant sample-accurate wakeup, zero audio-thread allocs.
add_executable(gridline_tests_k142e_audio_sleep tests/test_k142e_audio_sleep.cpp)
target_link_libraries(gridline_tests_k142e_audio_sleep PRIVATE gridline_core)
target_include_directories(gridline_tests_k142e_audio_sleep PRIVATE tests src)
target_compile_options(gridline_tests_k142e_audio_sleep PRIVATE ${GL_WARN})
add_test(NAME k142e_audio_sleep COMMAND gridline_tests_k142e_audio_sleep WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# (RUN_SERIAL: it times microseconds a block and wakeups; NetBSD ran it beside k142_engine_rest)
set_tests_properties(k142e_audio_sleep PROPERTIES TIMEOUT 300 LABELS k142 RUN_SERIAL TRUE)
# K-142 (0.7.8) slice D: background services sleep until there is work.
add_executable(gridline_tests_k142_midi_send tests/test_k142_midi_send.cpp)
target_link_libraries(gridline_tests_k142_midi_send PRIVATE gridline_core)
target_include_directories(gridline_tests_k142_midi_send PRIVATE tests src)
target_compile_options(gridline_tests_k142_midi_send PRIVATE ${GL_WARN})
add_test(NAME k142_midi_send COMMAND gridline_tests_k142_midi_send WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k142_midi_send PROPERTIES TIMEOUT 300 RUN_SERIAL TRUE)
# K-142 (0.7.8 follow-up): work another thread queues (OSC, the AI assistant's server, any poke) wakes the
# sleeping interface loop at once; nothing while it is awake; a real-time thread's poke never wakes.
add_executable(gridline_tests_k142_wake tests/test_k142_wake.cpp)
target_link_libraries(gridline_tests_k142_wake PRIVATE gridline_core)
target_include_directories(gridline_tests_k142_wake PRIVATE tests src)
target_compile_options(gridline_tests_k142_wake PRIVATE ${GL_WARN})
add_test(NAME k142_wake COMMAND gridline_tests_k142_wake WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k142_wake PROPERTIES TIMEOUT 120 LABELS k142 RUN_SERIAL TRUE)  # (times wakeups, as k142e)
# K-142 (0.7.8): every built-in instrument plays its next note after a rest exactly as if it never rested.
add_executable(gridline_tests_k142_rested tests/test_k142_rested.cpp)
target_link_libraries(gridline_tests_k142_rested PRIVATE gridline_core)
target_include_directories(gridline_tests_k142_rested PRIVATE tests src)
target_compile_options(gridline_tests_k142_rested PRIVATE ${GL_WARN})
add_test(NAME k142_rested_same COMMAND gridline_tests_k142_rested WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k142_rested_same PROPERTIES TIMEOUT 1500 LABELS k142)
add_executable(gridline_tests_k078_idlecpu2 tests/test_k078_idlecpu2.cpp)
target_link_libraries(gridline_tests_k078_idlecpu2 PRIVATE gridline_core)
target_include_directories(gridline_tests_k078_idlecpu2 PRIVATE tests src)
target_compile_options(gridline_tests_k078_idlecpu2 PRIVATE ${GL_WARN})
add_test(NAME k078_idlecpu2 COMMAND gridline_tests_k078_idlecpu2 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k078_idlecpu2 PROPERTIES TIMEOUT 600)

# K-50: the pitch of FL audio clips: times beyond the sampler's range, sources far above the engine's rate.
add_executable(gridline_tests_k50 tests/test_k50.cpp)
target_link_libraries(gridline_tests_k50 PRIVATE gridline_core)
target_include_directories(gridline_tests_k50 PRIVATE tests src)
target_compile_options(gridline_tests_k50 PRIVATE ${GL_WARN})
add_test(NAME k50_fl_clip_pitch COMMAND gridline_tests_k50 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k50_fl_clip_pitch PROPERTIES TIMEOUT 300)

add_executable(gridline_tests_k47 tests/test_k47.cpp)
target_link_libraries(gridline_tests_k47 PRIVATE gridline_core)
target_include_directories(gridline_tests_k47 PRIVATE tests src)
target_compile_options(gridline_tests_k47 PRIVATE ${GL_WARN})
add_test(NAME k47_exports_and_clipboard COMMAND gridline_tests_k47 ${CMAKE_BINARY_DIR}/k47_units WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k47_exports_and_clipboard PROPERTIES TIMEOUT 180)
# K-133: project bones over an earlier export replace nothing until all is written; the render
# worker's sign of life; the sound fixes measured against the reference renders.
add_executable(gridline_tests_k133 tests/test_k133.cpp)
target_link_libraries(gridline_tests_k133 PRIVATE gridline_core)
target_include_directories(gridline_tests_k133 PRIVATE tests src)
target_compile_options(gridline_tests_k133 PRIVATE ${GL_WARN})
add_test(NAME k133_recovery_and_sound COMMAND gridline_tests_k133 ${CMAKE_BINARY_DIR}/k133_units WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k133_recovery_and_sound PROPERTIES TIMEOUT 300)
# K-75: Chromebook / Android terminal Linux environments (detection, audio defaults), GLSL for OpenGL 2.x.
add_executable(gridline_tests_k75 tests/test_k75.cpp)
target_link_libraries(gridline_tests_k75 PRIVATE gridline_core)
target_include_directories(gridline_tests_k75 PRIVATE tests src)
target_compile_options(gridline_tests_k75 PRIVATE ${GL_WARN})
add_test(NAME k75_chromeos COMMAND gridline_tests_k75 ${CMAKE_BINARY_DIR}/k75_units WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

# K-39: crash reports. The probe has debug information of its own: the symbol test needs no debug build of the app.
add_executable(gridline_tests_k39 tests/test_k39.cpp)
target_link_libraries(gridline_tests_k39 PRIVATE gridline_core)
target_include_directories(gridline_tests_k39 PRIVATE tests src)
target_compile_options(gridline_tests_k39 PRIVATE ${GL_WARN})
add_test(NAME k39_crash_units COMMAND gridline_tests_k39 ${CMAKE_BINARY_DIR}/k39_units WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_crash_probe tests/crash_probe.cpp)
target_link_libraries(gridline_crash_probe PRIVATE gridline_core)
target_include_directories(gridline_crash_probe PRIVATE tests src)
target_compile_options(gridline_crash_probe PRIVATE ${GL_WARN} $<IF:$<CXX_COMPILER_ID:MSVC>,/Z7,-g>)
if(MSVC)
  target_link_options(gridline_crash_probe PRIVATE /DEBUG)
endif()
find_program(GRIDLINE_PYTHON3 NAMES python3 python)
if(GRIDLINE_PYTHON3)
  add_test(NAME k39_crash_symbols_and_false_alarms
           COMMAND ${CMAKE_COMMAND} -DPROBE=$<TARGET_FILE:gridline_crash_probe> -DTOOL=${CMAKE_SOURCE_DIR}/tools/crash_symbolize.py -DPYTHON=${GRIDLINE_PYTHON3}
                   -DOUT=${CMAKE_BINARY_DIR}/k39_probe -P ${CMAKE_SOURCE_DIR}/tests/k39_crash_probe.cmake
           WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  set_tests_properties(k39_crash_symbols_and_false_alarms PROPERTIES TIMEOUT 200)
endif()
add_executable(gridline_tests_k29 tests/test_k29.cpp)
target_link_libraries(gridline_tests_k29 PRIVATE gridline_core)
target_include_directories(gridline_tests_k29 PRIVATE tests src)
target_compile_options(gridline_tests_k29 PRIVATE ${GL_WARN})
add_test(NAME k29_bend_shapes_played COMMAND gridline_tests_k29 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_clip_sources tests/test_clip_sources.cpp)
target_link_libraries(gridline_tests_clip_sources PRIVATE gridline_core)
target_include_directories(gridline_tests_clip_sources PRIVATE tests src)
target_compile_options(gridline_tests_clip_sources PRIVATE ${GL_WARN})
add_test(NAME clip_sources COMMAND gridline_tests_clip_sources WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# Hierarchical Patterns / Nested Pattern Layers.
add_executable(gridline_tests_pattern_layers tests/test_pattern_layers.cpp)
target_link_libraries(gridline_tests_pattern_layers PRIVATE gridline_core)
target_include_directories(gridline_tests_pattern_layers PRIVATE tests src)
target_compile_options(gridline_tests_pattern_layers PRIVATE ${GL_WARN})
add_test(NAME pattern_layers COMMAND gridline_tests_pattern_layers WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-349: every way the engine places audio on the playlist leaves a channel the rack lists.
add_executable(gridline_tests_k349_audio_rack tests/test_k349_audio_rack.cpp)
target_link_libraries(gridline_tests_k349_audio_rack PRIVATE gridline_core)
target_include_directories(gridline_tests_k349_audio_rack PRIVATE tests src)
target_compile_options(gridline_tests_k349_audio_rack PRIVATE ${GL_WARN})
add_test(NAME k349_audio_rack COMMAND gridline_tests_k349_audio_rack WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# Audio dropped on the channel rack: the drop table and plan, and an audio clip as a Sampler channel.
add_executable(gridline_tests_rack_audio_drop tests/test_rack_audio_drop.cpp)
target_link_libraries(gridline_tests_rack_audio_drop PRIVATE gridline_core)
target_include_directories(gridline_tests_rack_audio_drop PRIVATE tests src)
target_compile_options(gridline_tests_rack_audio_drop PRIVATE ${GL_WARN})
add_test(NAME rack_audio_drop COMMAND gridline_tests_rack_audio_drop WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# J-173: automation clips inside patterns (model, playback, undo, files, FL / MIDI, collaboration).
add_executable(gridline_tests_pattern_automation_clips tests/test_pattern_automation_clips.cpp)
target_link_libraries(gridline_tests_pattern_automation_clips PRIVATE gridline_core)
target_include_directories(gridline_tests_pattern_automation_clips PRIVATE tests src)
target_compile_options(gridline_tests_pattern_automation_clips PRIVATE ${GL_WARN})
add_test(NAME pattern_automation_clips COMMAND gridline_tests_pattern_automation_clips WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# J-56: playlist track modes (PL-08), MTC / clock receive and chase (MI-02), master chain + loudness (RN-09).
add_executable(gridline_tests_chop tests/test_chop.cpp)
target_link_libraries(gridline_tests_chop PRIVATE gridline_core)
target_include_directories(gridline_tests_chop PRIVATE tests)
target_compile_options(gridline_tests_chop PRIVATE ${GL_WARN})
add_test(NAME chop COMMAND gridline_tests_chop WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# Q-1 / Q-3: looping pattern clips, Shift+drag copies (core side).
add_executable(gridline_tests_q1 tests/test_q1_loops.cpp)
target_link_libraries(gridline_tests_q1 PRIVATE gridline_core)
target_include_directories(gridline_tests_q1 PRIVATE tests)
target_compile_options(gridline_tests_q1 PRIVATE ${GL_WARN})
add_test(NAME q1_loops COMMAND gridline_tests_q1 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-114: clips loop only when asked (per clip: pattern, audio, automation); old projects and FL keep playing as before.
add_executable(gridline_tests_k114 tests/test_k114.cpp)
target_link_libraries(gridline_tests_k114 PRIVATE gridline_core)
target_include_directories(gridline_tests_k114 PRIVATE tests)
target_compile_options(gridline_tests_k114 PRIVATE ${GL_WARN})
add_test(NAME k114_clip_loops COMMAND gridline_tests_k114 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-140: a cut clip loops from its cut point (the part it showed repeats).
add_executable(gridline_tests_k140 tests/test_k140.cpp)
target_link_libraries(gridline_tests_k140 PRIVATE gridline_core)
target_include_directories(gridline_tests_k140 PRIVATE tests)
target_compile_options(gridline_tests_k140 PRIVATE ${GL_WARN})
add_test(NAME k140_cut_loops COMMAND gridline_tests_k140 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# PL-1118: the Smooth layout's region Loop runs regions on in repeats to the next region (and back).
add_executable(gridline_tests_pl1118_loop tests/test_pl1118_loop_regions.cpp)
target_link_libraries(gridline_tests_pl1118_loop PRIVATE gridline_core)
target_include_directories(gridline_tests_pl1118_loop PRIVATE tests)
target_compile_options(gridline_tests_pl1118_loop PRIVATE ${GL_WARN})
add_test(NAME pl1118_loop_regions COMMAND gridline_tests_pl1118_loop WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-85: sampler start / end handles trim audio clips; warp markers.
add_executable(gridline_tests_k85 tests/test_k85.cpp)
target_link_libraries(gridline_tests_k85 PRIVATE gridline_core)
target_include_directories(gridline_tests_k85 PRIVATE tests src)
target_compile_options(gridline_tests_k85 PRIVATE ${GL_WARN})
add_test(NAME k85_clip_trim_warp COMMAND gridline_tests_k85 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_j56 tests/test_j56.cpp)
target_link_libraries(gridline_tests_j56 PRIVATE gridline_core)
target_include_directories(gridline_tests_j56 PRIVATE tests)
target_compile_options(gridline_tests_j56 PRIVATE ${GL_WARN})
add_test(NAME j56 COMMAND gridline_tests_j56 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

# J-21 QA: mutation fuzzer over the file readers (tests/fuzz/fuzz_main.cpp; long runs by hand,
# a short smoke run per reader under ctest) and the cross-feature regression tests.
add_executable(gridline_fuzz tests/fuzz/fuzz_main.cpp)
target_link_libraries(gridline_fuzz PRIVATE gridline_core)
target_compile_options(gridline_fuzz PRIVATE ${GL_WARN})
add_executable(gridline_tests_qa tests/test_qa.cpp)
target_link_libraries(gridline_tests_qa PRIVATE gridline_core)
target_include_directories(gridline_tests_qa PRIVATE tests)
target_compile_options(gridline_tests_qa PRIVATE ${GL_WARN})
add_test(NAME qa COMMAND gridline_tests_qa WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_qa_cross tests/test_qa_cross.cpp)
target_link_libraries(gridline_tests_qa_cross PRIVATE gridline_core)
target_include_directories(gridline_tests_qa_cross PRIVATE tests)
target_compile_options(gridline_tests_qa_cross PRIVATE ${GL_WARN})
add_test(NAME qa_cross COMMAND gridline_tests_qa_cross WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
foreach(ft flp flp-export fst project sample midi browser-index zip lua lua-project lua-audio song-flp fx-preset)
  add_test(NAME fuzz_${ft} COMMAND gridline_fuzz ${ft} 3 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
endforeach()

# One test executable per pack: tests/packs/test_<pack>.cpp
file(GLOB GRIDLINE_PACK_TESTS CONFIGURE_DEPENDS tests/packs/test_*.cpp)
foreach(t ${GRIDLINE_PACK_TESTS})
  get_filename_component(tn ${t} NAME_WE)
  add_executable(gridline_${tn} ${t})
  target_link_libraries(gridline_${tn} PRIVATE gridline_core)
  add_test(NAME ${tn} COMMAND gridline_${tn} WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
endforeach()
# These two time the warp worker against a real-time audio thread: alone, not beside other tests
# on a shared machine.
set_tests_properties(test_seltmann_restretch test_seltmann_lifetime PROPERTIES RUN_SERIAL TRUE)

# ---- desktop application (SDL2 + OpenGL 3 + Dear ImGui) ----
# GRIDLINE_BUNDLED_SDL2=ON builds SDL2 from source as a static library (Windows, the macOS
# universal2 release, any system without SDL2 development files). Otherwise the system SDL2.
option(GRIDLINE_BUNDLED_SDL2 "Build SDL2 from source (static) instead of using the system SDL2" OFF)
if(GRIDLINE_BUNDLED_SDL2)
  include(FetchContent)
  set(SDL_SHARED OFF CACHE BOOL "" FORCE)
  set(SDL_STATIC ON CACHE BOOL "" FORCE)
  set(SDL_TEST OFF CACHE BOOL "" FORCE)
  set(SDL2_DISABLE_INSTALL ON CACHE BOOL "" FORCE)
  set(SDL_STATIC_PIC ON CACHE BOOL "" FORCE)
  if(MSVC)
    set(SDL_FORCE_STATIC_VCRT ON CACHE BOOL "" FORCE)
  elseif(UNIX AND NOT APPLE)
    # K-430: dynamically load host Linux audio backends (dlopen) so bundled SDL2 uses the host's
    # native PipeWire / PulseAudio / ALSA / JACK libraries without bundling incompatible distro libs.
    set(SDL_PIPEWIRE ON CACHE BOOL "" FORCE)
    set(SDL_PIPEWIRE_SHARED ON CACHE BOOL "" FORCE)
    set(SDL_PULSEAUDIO ON CACHE BOOL "" FORCE)
    set(SDL_PULSEAUDIO_SHARED ON CACHE BOOL "" FORCE)
    set(SDL_ALSA ON CACHE BOOL "" FORCE)
    set(SDL_ALSA_SHARED ON CACHE BOOL "" FORCE)
    set(SDL_JACK ON CACHE BOOL "" FORCE)
    set(SDL_JACK_SHARED ON CACHE BOOL "" FORCE)
  endif()
  FetchContent_Declare(SDL2
    URL https://github.com/libsdl-org/SDL/releases/download/release-2.30.9/SDL2-2.30.9.tar.gz
    URL_HASH SHA256=24b574f71c87a763f50704bbb630cbe38298d544a1f890f099a4696b1d6beba4)
  FetchContent_MakeAvailable(SDL2)
  set(SDL2_FOUND TRUE)
  if(NOT TARGET SDL2::SDL2)
    add_library(SDL2::SDL2 ALIAS SDL2-static)
  endif()
endif()
if(NOT SDL2_FOUND)
  find_package(SDL2 QUIET)
endif()
if(NOT SDL2_FOUND)
  find_package(PkgConfig QUIET)
  if(PKG_CONFIG_FOUND)
    pkg_check_modules(SDL2PC QUIET IMPORTED_TARGET sdl2)
  endif()
endif()
find_package(OpenGL QUIET)

if((SDL2_FOUND OR SDL2PC_FOUND) AND OPENGL_FOUND)
  # Dear ImGui core + OpenGL 3 renderer (no window system: the plugin build, PH-09),
  # and the SDL2 platform backend on top for the application.
  add_library(imgui_core STATIC
    third_party/imgui/imgui.cpp third_party/imgui/imgui_draw.cpp third_party/imgui/imgui_tables.cpp
    third_party/imgui/imgui_widgets.cpp third_party/imgui/imgui_demo.cpp third_party/imgui/imgui_impl_opengl3.cpp
    src/app/imgui_hooks/ImGuiItemHook.cpp)
  # J-92: ImGui's item hooks (off unless the editor audit turns them on: one branch per item).
  target_compile_definitions(imgui_core PUBLIC IMGUI_ENABLE_TEST_ENGINE)
  # K-24: 32-bit draw indices. A busy window (the playlist with many clips and automation lanes) can
  # pass 65535 vertices; with 16-bit indices that relies on draw-command vertex offsets, which the
  # OpenGL renderer only honours on GL 3.2+. Some Windows drivers give a 3.0/3.1 context, and the
  # indices then wrapped (blank ruler and track headers, streaks across the playlist).
  target_compile_definitions(imgui_core PUBLIC "ImDrawIdx=unsigned int")
  target_include_directories(imgui_core SYSTEM PUBLIC third_party/imgui)
  target_link_libraries(imgui_core PUBLIC ${CMAKE_DL_LIBS})
  set_target_properties(imgui_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
  # SDL2 headers only (the interface sources include SDL_opengl.h for GL declarations).
  add_library(gridline_sdl_headers INTERFACE)
  if(SDL2_FOUND)
    if(TARGET SDL2::SDL2)
      target_include_directories(gridline_sdl_headers SYSTEM INTERFACE $<TARGET_PROPERTY:SDL2::SDL2,INTERFACE_INCLUDE_DIRECTORIES>)
    else()
      target_include_directories(gridline_sdl_headers SYSTEM INTERFACE ${SDL2_INCLUDE_DIRS})
    endif()
  else()
    target_include_directories(gridline_sdl_headers SYSTEM INTERFACE $<TARGET_PROPERTY:PkgConfig::SDL2PC,INTERFACE_INCLUDE_DIRECTORIES>)
  endif()
  # K-326: the bundled SDL2 copies its headers into the build tree when it builds. A target that only
  # takes gridline_sdl_headers' include paths (not SDL2 itself) waits for that copy: the plugin
  # downloads build the suites without the application, which would otherwise have built SDL2 first.
  function(gridline_wait_for_sdl_headers target)
    if(GRIDLINE_BUNDLED_SDL2)
      if(TARGET sdl_headers_copy)
        add_dependencies(${target} sdl_headers_copy)
      else()
        add_dependencies(${target} SDL2-static)
      endif()
    endif()
  endfunction()
  add_library(imgui STATIC third_party/imgui/imgui_impl_sdl2.cpp)
  target_link_libraries(imgui PUBLIC imgui_core)
  if(SDL2_FOUND)
    if(TARGET SDL2::SDL2)
      target_link_libraries(imgui PUBLIC SDL2::SDL2)
    else()
      target_include_directories(imgui SYSTEM PUBLIC ${SDL2_INCLUDE_DIRS})
      target_link_libraries(imgui PUBLIC ${SDL2_LIBRARIES})
    endif()
  else()
    target_link_libraries(imgui PUBLIC PkgConfig::SDL2PC)
  endif()
  target_link_libraries(imgui PUBLIC OpenGL::GL ${CMAKE_DL_LIBS})

  # MIDI I/O (RtMidi): CoreMIDI on macOS, ALSA (+JACK if present) on Linux.
  add_library(rtmidi STATIC third_party/rtmidi/RtMidi.cpp)
  set_target_properties(rtmidi PROPERTIES POSITION_INDEPENDENT_CODE ON)
  target_include_directories(rtmidi SYSTEM PUBLIC third_party/rtmidi)
  target_compile_options(rtmidi PRIVATE ${GL_NOWARN})  # vendored code
  if(APPLE)
    target_compile_definitions(rtmidi PUBLIC __MACOSX_CORE__)
    target_link_libraries(rtmidi PUBLIC "-framework CoreMIDI" "-framework CoreAudio" "-framework CoreFoundation")
  elseif(WIN32)
    target_compile_definitions(rtmidi PUBLIC __WINDOWS_MM__)
    target_link_libraries(rtmidi PUBLIC winmm)
  elseif(CMAKE_SYSTEM_NAME MATCHES "BSD|DragonFly")
    # RtMidi has no BSD back end: sndio (src/app/MidiBackend.cpp) behind RtMidi's dummy API.
    find_path(GRIDLINE_SNDIO_INCLUDE sndio.h PATHS /usr/local/include /usr/pkg/include)
    find_library(GRIDLINE_SNDIO_LIB sndio PATHS /usr/local/lib /usr/pkg/lib)
    target_compile_definitions(rtmidi PUBLIC __RTMIDI_DUMMY__)
    if(GRIDLINE_SNDIO_INCLUDE AND GRIDLINE_SNDIO_LIB)
      target_compile_definitions(rtmidi PUBLIC GRIDLINE_MIDI_SNDIO)
      target_include_directories(rtmidi SYSTEM PUBLIC ${GRIDLINE_SNDIO_INCLUDE})
      target_link_libraries(rtmidi PUBLIC ${GRIDLINE_SNDIO_LIB} Threads::Threads)
      message(STATUS "MIDI devices: sndio")
    else()
      message(WARNING "sndio not found: MIDI devices disabled (install the sndio package)")
    endif()
  elseif(UNIX)
    find_package(PkgConfig QUIET)
    if(PKG_CONFIG_FOUND)
      pkg_check_modules(ALSA QUIET IMPORTED_TARGET alsa)
      pkg_check_modules(JACK QUIET IMPORTED_TARGET jack)
    endif()
    if(ALSA_FOUND)
      target_compile_definitions(rtmidi PUBLIC __LINUX_ALSA__)
      target_link_libraries(rtmidi PUBLIC PkgConfig::ALSA Threads::Threads)
    endif()
    if(JACK_FOUND)
      target_compile_definitions(rtmidi PUBLIC __UNIX_JACK__)
      target_link_libraries(rtmidi PUBLIC PkgConfig::JACK)
    endif()
    if(NOT ALSA_FOUND AND NOT JACK_FOUND)
      message(WARNING "Neither ALSA nor JACK development files found: MIDI devices disabled (install libasound2-dev)")
      target_compile_definitions(rtmidi PUBLIC __RTMIDI_DUMMY__)
    endif()
  endif()

  # Q-13: interface icons. assets/icons/ui/*.svg (Lucide ISC / Tabler MIT geometry) are embedded at
  # build time and rasterised by nanosvg (zlib, vendored in third_party/nanosvg, one local guard: see VERSION.txt) into an
  # alpha atlas at the exact device size (src/app/icons).
  file(GLOB GRIDLINE_UI_SVGS CONFIGURE_DEPENDS assets/icons/ui/*.svg)
  set(GRIDLINE_ICON_DATA ${CMAKE_BINARY_DIR}/generated/IconData.cpp)
  add_custom_command(OUTPUT ${GRIDLINE_ICON_DATA}
    COMMAND ${CMAKE_COMMAND} -DICON_DIR=${CMAKE_SOURCE_DIR}/assets/icons/ui -DOUT=${GRIDLINE_ICON_DATA}
            -P ${CMAKE_SOURCE_DIR}/cmake/EmbedIcons.cmake
    DEPENDS ${GRIDLINE_UI_SVGS} ${CMAKE_SOURCE_DIR}/cmake/EmbedIcons.cmake
    COMMENT "Embedding interface icons")
  # J-130: plugin wordmarks (assets/wordmarks/*.svg, made by tools/wordmarks/make_wordmarks.py),
  # embedded the same way and rasterised per colour role at the exact device height.
  file(GLOB GRIDLINE_WORDMARK_SVGS CONFIGURE_DEPENDS assets/wordmarks/*.svg)
  set(GRIDLINE_WORDMARK_DATA ${CMAKE_BINARY_DIR}/generated/WordmarkData.cpp)
  add_custom_command(OUTPUT ${GRIDLINE_WORDMARK_DATA}
    COMMAND ${CMAKE_COMMAND} -DWORDMARK_DIR=${CMAKE_SOURCE_DIR}/assets/wordmarks -DOUT=${GRIDLINE_WORDMARK_DATA}
            -P ${CMAKE_SOURCE_DIR}/cmake/EmbedWordmarks.cmake
    DEPENDS ${GRIDLINE_WORDMARK_SVGS} ${CMAKE_SOURCE_DIR}/cmake/EmbedWordmarks.cmake
    COMMENT "Embedding plugin wordmarks")
  add_library(gridline_nanosvg OBJECT src/app/icons/NanoSvgImpl.cpp)
  target_compile_options(gridline_nanosvg PRIVATE ${GL_NOWARN})  # vendored code
  set_target_properties(gridline_nanosvg PROPERTIES POSITION_INDEPENDENT_CODE ON)
  add_library(gridline_icons OBJECT src/app/icons/IconAtlas.cpp src/app/icons/IconTexture.cpp src/app/icons/IconNames.cpp ${GRIDLINE_ICON_DATA}
              src/app/icons/Wordmark.cpp ${GRIDLINE_WORDMARK_DATA})
  target_include_directories(gridline_icons PRIVATE src/app/icons)
  target_link_libraries(gridline_icons PRIVATE imgui_core)
  target_compile_options(gridline_icons PRIVATE ${GL_WARN})
  set_target_properties(gridline_icons PROPERTIES POSITION_INDEPENDENT_CODE ON)
  set(GRIDLINE_ICON_OBJS $<TARGET_OBJECTS:gridline_icons> $<TARGET_OBJECTS:gridline_nanosvg>)
  # Q-13 tests: the atlas builds, every icon has its SVG, re-rasterisation on a scale change only.
  add_executable(gridline_tests_icons tests/test_icons.cpp ${GRIDLINE_ICON_OBJS})
  target_link_libraries(gridline_tests_icons PRIVATE imgui_core)
  target_include_directories(gridline_tests_icons PRIVATE src tests)
  target_compile_options(gridline_tests_icons PRIVATE ${GL_WARN})
  add_test(NAME q13_icons COMMAND gridline_tests_icons WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
  # K-271: float to int conversions that overflowed (editor mouse cells, the icon rasteriser's flat edges).
  add_executable(gridline_tests_k271 tests/test_k271.cpp $<TARGET_OBJECTS:gridline_nanosvg>)
  target_include_directories(gridline_tests_k271 PRIVATE src tests)
  target_compile_options(gridline_tests_k271 PRIVATE ${GL_WARN})
  add_test(NAME k271_safe_cast COMMAND gridline_tests_k271)
  # K-24: busy windows past 65535 vertices draw intact without renderer vertex offsets (GL 3.0/3.1).
  add_executable(gridline_tests_draw_index tests/test_draw_index.cpp)
  target_link_libraries(gridline_tests_draw_index PRIVATE imgui_core)
  target_include_directories(gridline_tests_draw_index PRIVATE src tests)
  target_compile_options(gridline_tests_draw_index PRIVATE ${GL_WARN})
  add_test(NAME k24_draw_index COMMAND gridline_tests_draw_index)
  # K-142: plugin editors copy an unchanged knob's triangles from the frame before: the same vertices, never stale.
  add_executable(gridline_tests_k142_draw_memo tests/test_k142_draw_memo.cpp src/app/PluginSkinMemo.cpp)
  target_link_libraries(gridline_tests_k142_draw_memo PRIVATE imgui_core)
  target_include_directories(gridline_tests_k142_draw_memo PRIVATE src tests)
  target_compile_options(gridline_tests_k142_draw_memo PRIVATE ${GL_WARN})
  add_test(NAME k142_draw_memo COMMAND gridline_tests_k142_draw_memo)
  set_tests_properties(k142_draw_memo PROPERTIES LABELS k142)
  # J-130: every catalogue plugin has a wordmark that parses, rasterises and carries its name.
  add_executable(gridline_tests_wordmarks tests/test_wordmarks.cpp ${GRIDLINE_ICON_OBJS})
  target_link_libraries(gridline_tests_wordmarks PRIVATE imgui_core gridline_core)
  target_include_directories(gridline_tests_wordmarks PRIVATE src tests)
  target_compile_options(gridline_tests_wordmarks PRIVATE ${GL_WARN})
  add_test(NAME j130_wordmarks COMMAND gridline_tests_wordmarks WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
  # K-450: every catalogue plugin has its own icon (plugin-<id>.svg): unique, readable at 16 px, crisp,
  # the same picture as its wordmark's tile.
  add_executable(gridline_tests_plugin_icons tests/test_plugin_icons.cpp ${GRIDLINE_ICON_OBJS})
  target_link_libraries(gridline_tests_plugin_icons PRIVATE imgui_core gridline_core)
  target_include_directories(gridline_tests_plugin_icons PRIVATE src tests)
  target_compile_options(gridline_tests_plugin_icons PRIVATE ${GL_WARN})
  add_test(NAME k450_plugin_icons COMMAND gridline_tests_plugin_icons WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})

  # J-54: dialog layout checks, headless Dear ImGui (no window, no renderer).
  add_executable(gridline_tests_dialog_layout tests/test_dialog_layout.cpp src/app/DialogLayout.cpp src/app/Theme.cpp src/core/SmoothScroll.cpp)
  target_link_libraries(gridline_tests_dialog_layout PRIVATE imgui)
  target_include_directories(gridline_tests_dialog_layout PRIVATE src tests)
  target_compile_options(gridline_tests_dialog_layout PRIVATE ${GL_WARN})
  add_test(NAME dialog_layout COMMAND gridline_tests_dialog_layout WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
  # K-357 step zero: the system audio streams are named Gridline / Playback / Recording (SDL hints, headless).
  add_executable(gridline_tests_k357_sdlname tests/test_k357_sdlname.cpp)
  target_link_libraries(gridline_tests_k357_sdlname PRIVATE imgui)
  target_include_directories(gridline_tests_k357_sdlname PRIVATE src tests)
  target_compile_options(gridline_tests_k357_sdlname PRIVATE ${GL_WARN})
  add_test(NAME k357_sdlname COMMAND gridline_tests_k357_sdlname WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
  # J-55: theme page settings (mode, accent / role colours, contrast, brightness), headless.
  add_executable(gridline_tests_theme_settings tests/test_theme_settings.cpp src/app/Theme.cpp src/app/ThemeSettings.cpp)
  target_link_libraries(gridline_tests_theme_settings PRIVATE imgui gridline_core)
  target_include_directories(gridline_tests_theme_settings PRIVATE src tests)
  target_compile_options(gridline_tests_theme_settings PRIVATE ${GL_WARN})
  add_test(NAME theme_settings COMMAND gridline_tests_theme_settings WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  # K-177: brightness down to pitch black and the white text option (mapping, readability, defaults kept), headless.
  add_executable(gridline_tests_k177_theme tests/test_k177_theme.cpp src/app/Theme.cpp src/app/ThemeSettings.cpp)
  target_link_libraries(gridline_tests_k177_theme PRIVATE imgui gridline_core)
  target_include_directories(gridline_tests_k177_theme PRIVATE src tests)
  target_compile_options(gridline_tests_k177_theme PRIVATE ${GL_WARN})
  add_test(NAME k177_theme COMMAND gridline_tests_k177_theme WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  # K-395B: theme palette stack, colour clamping, NaN/Inf tweak sanitation, readability invariants.
  add_executable(gridline_tests_k079_theme_stability tests/test_k079_theme_stability.cpp src/app/Theme.cpp src/app/ThemeSettings.cpp)
  target_link_libraries(gridline_tests_k079_theme_stability PRIVATE imgui gridline_core)
  target_include_directories(gridline_tests_k079_theme_stability PRIVATE src tests)
  target_compile_options(gridline_tests_k079_theme_stability PRIVATE ${GL_WARN})
  add_test(NAME k079_theme_stability COMMAND gridline_tests_k079_theme_stability WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  # K-177: no new hard-coded light colours in UI code (allowlist: tests/theme_colour_allowlist.tsv).
  add_executable(gridline_tests_k177_colour_audit tests/test_k177_colour_audit.cpp)
  target_include_directories(gridline_tests_k177_colour_audit PRIVATE tests)
  target_compile_options(gridline_tests_k177_colour_audit PRIVATE ${GL_WARN})
  add_test(NAME k177_colour_audit COMMAND gridline_tests_k177_colour_audit ${CMAKE_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/tests/theme_colour_allowlist.tsv
           ${CMAKE_SOURCE_DIR}/tests/k457_dark_literal_allowlist.tsv)  # K-457: and no unmapped dark literal fills in plugin editors

  # K-404: Studio inline Device chain layout math, height-fit scaling, culling, Junction FX & undo.
  add_executable(gridline_tests_k404_device_chain tests/test_k404_device_chain.cpp)
  target_link_libraries(gridline_tests_k404_device_chain PRIVATE gridline_core)
  target_include_directories(gridline_tests_k404_device_chain PRIVATE src tests)
  target_compile_options(gridline_tests_k404_device_chain PRIVATE ${GL_WARN})
  add_test(NAME k404_device_chain COMMAND gridline_tests_k404_device_chain WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

  # K-457: the Light mapping of the plugin editors (Dark untouched, Light roles, 9 pt captions).
  add_executable(gridline_tests_k457_light_roles tests/test_k457_light_roles.cpp src/app/PluginSkinLight.cpp src/app/Theme.cpp)
  target_link_libraries(gridline_tests_k457_light_roles PRIVATE imgui gridline_core)
  target_include_directories(gridline_tests_k457_light_roles PRIVATE src tests)
  target_compile_options(gridline_tests_k457_light_roles PRIVATE ${GL_WARN})
  add_test(NAME k457_light_roles COMMAND gridline_tests_k457_light_roles)
  # K-404 part 2 (0.8.0) + 0.7.9 E3: native view embedding state machine, size negotiation,
  # Wayland/sandboxed fallbacks, sandbox SHM in-use rest flag, and VST3/CLAP editor lifecycle.
  add_executable(gridline_tests_k404_native_embed tests/test_k404_native_embed.cpp)
  target_link_libraries(gridline_tests_k404_native_embed PRIVATE gridline_core)
  target_include_directories(gridline_tests_k404_native_embed PRIVATE src tests)
  target_compile_options(gridline_tests_k404_native_embed PRIVATE ${GL_WARN})
  target_compile_definitions(gridline_tests_k404_native_embed PRIVATE GRIDLINE_TESTPLUG_BUNDLE="${GRIDLINE_TESTPLUG_BUNDLE}"
                             GRIDLINE_CLAP_TESTPLUG="${GRIDLINE_CLAP_TESTPLUG}" GRIDLINE_CLI_EXE="$<TARGET_FILE:gridline>")
  add_dependencies(gridline_tests_k404_native_embed gridline_vst3_testplug gridline_clap_testplug gridline)
  add_test(NAME k404_native_embed COMMAND gridline_tests_k404_native_embed WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  set_tests_properties(k404_native_embed PROPERTIES TIMEOUT 180)
  # J-137: the Theme page's control style cards fit, wrap and keep their previews whole, headless.
  add_executable(gridline_tests_theme_layout tests/test_theme_layout.cpp)
  target_include_directories(gridline_tests_theme_layout PRIVATE src tests)
  target_compile_options(gridline_tests_theme_layout PRIVATE ${GL_WARN})
  add_test(NAME j137_theme_layout COMMAND gridline_tests_theme_layout WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  # J-139: faders and sliders centred on their track in every control style, headless.
  add_executable(gridline_tests_fader_centre tests/test_fader_centre.cpp)
  target_include_directories(gridline_tests_fader_centre PRIVATE src tests)
  target_compile_options(gridline_tests_fader_centre PRIVATE ${GL_WARN})
  add_test(NAME j139_fader_centre COMMAND gridline_tests_fader_centre WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  # K-276: touching clips, notes and step pads keep one gap at every zoom and interface scale (app/PixelGrid.h), headless.
  add_executable(gridline_tests_pixel_grid tests/test_pixel_grid.cpp)
  target_link_libraries(gridline_tests_pixel_grid PRIVATE imgui_core)
  target_include_directories(gridline_tests_pixel_grid PRIVATE src tests)
  target_compile_options(gridline_tests_pixel_grid PRIVATE ${GL_WARN})
  add_test(NAME k276_clip_gaps COMMAND gridline_tests_pixel_grid WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  # K-112c: the Live session grid's gaps are one width across columns and rows, on whole device
  # pixels at every interface scale (app/LiveGrid.h on app/PixelGrid.h), headless.
  add_executable(gridline_tests_k112_grid_gaps tests/test_k112_grid_gaps.cpp)
  target_link_libraries(gridline_tests_k112_grid_gaps PRIVATE imgui_core)
  target_include_directories(gridline_tests_k112_grid_gaps PRIVATE src tests)
  target_compile_options(gridline_tests_k112_grid_gaps PRIVATE ${GL_WARN})
  add_test(NAME k112_grid_gaps COMMAND gridline_tests_k112_grid_gaps WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

  # The interface (every window and editor) is compiled once and used by the
  # application and by the plugin build (PH-09). main.cpp and PluginWindow.cpp
  # (SDL windows), Viewports.cpp (J-113: detached windows) and LiveResize.cpp (J-116) belong to the application only.
  file(GLOB GRIDLINE_APP_SRC CONFIGURE_DEPENDS src/app/*.cpp src/packs/RegistryUi.cpp src/packs/*/*_ui.cpp src/packs/*/*_session.cpp)
  list(REMOVE_ITEM GRIDLINE_APP_SRC ${CMAKE_SOURCE_DIR}/src/app/main.cpp ${CMAKE_SOURCE_DIR}/src/app/PluginWindow.cpp
       ${CMAKE_SOURCE_DIR}/src/app/Viewports.cpp ${CMAKE_SOURCE_DIR}/src/app/LiveResize.cpp
       ${CMAKE_SOURCE_DIR}/src/app/AppIcon.cpp ${CMAKE_SOURCE_DIR}/src/app/AppIconImage.cpp  # K-14: the program only
       ${CMAKE_SOURCE_DIR}/src/app/GlRecovery.cpp ${CMAKE_SOURCE_DIR}/src/app/VideoDriver.cpp  # K-47: the program's own OpenGL context
       ${CMAKE_SOURCE_DIR}/src/app/OpenDocuments.cpp  # K-119: the program's SDL events
       ${CMAKE_SOURCE_DIR}/src/app/WindowActivate.cpp  # K-153: the program's main window
       ${CMAKE_SOURCE_DIR}/src/app/GamepadSdl.cpp  # K-199: game controllers through SDL
       ${CMAKE_SOURCE_DIR}/src/app/AraWindowSdl.cpp  # K-91: the ARA plug-ins' SDL windows
       ${CMAKE_SOURCE_DIR}/src/app/CpuReport.cpp  # K-142: --cpu-report reads the program's SDL window
       ${CMAKE_SOURCE_DIR}/src/app/EndlessDragSdl.cpp  # GitHub #93: the endless drag's SDL pointer calls
       ${CMAKE_SOURCE_DIR}/src/app/LinuxGestures.cpp)  # the Linux pinch gestures read the program's SDL window
  add_library(gridline_ui OBJECT ${GRIDLINE_APP_SRC})
  target_link_libraries(gridline_ui PRIVATE gridline_core imgui_core rtmidi gridline_sdl_headers)
  gridline_wait_for_sdl_headers(gridline_ui)
  target_compile_options(gridline_ui PRIVATE ${GL_WARN_LOOSE})
  if(GL_HAVE_BACKTRACE)
    target_compile_definitions(gridline_ui PRIVATE GL_HAVE_BACKTRACE=1)  # the drag log's stacks (musl has no execinfo.h)
  endif()
  set_target_properties(gridline_ui PROPERTIES POSITION_INDEPENDENT_CODE ON)
  # K-14: the application icon built into the program (every window's icon, AppIcon.h).
  set(GRIDLINE_APP_ICON_DATA ${CMAKE_BINARY_DIR}/generated/AppIconData.cpp)
  add_custom_command(OUTPUT ${GRIDLINE_APP_ICON_DATA}
    COMMAND ${CMAKE_COMMAND} -DICON_DIR=${CMAKE_SOURCE_DIR}/assets/icons -DSIZES=256,512 -DOUT=${GRIDLINE_APP_ICON_DATA}
            -P ${CMAKE_SOURCE_DIR}/cmake/EmbedAppIcon.cmake
    DEPENDS ${CMAKE_SOURCE_DIR}/assets/icons/gridline-app-256.png ${CMAKE_SOURCE_DIR}/assets/icons/gridline-app-512.png
            ${CMAKE_SOURCE_DIR}/cmake/EmbedAppIcon.cmake
    COMMENT "Embedding the application icon")
  add_library(gridline_appicon OBJECT src/app/AppIconImage.cpp ${GRIDLINE_APP_ICON_DATA})
  target_include_directories(gridline_appicon PRIVATE src/app)
  target_compile_options(gridline_appicon PRIVATE ${GL_WARN})
  add_executable(gridline_tests_app_icon tests/test_app_icon.cpp $<TARGET_OBJECTS:gridline_appicon>)
  target_link_libraries(gridline_tests_app_icon PRIVATE gridline_stbimage)
  target_include_directories(gridline_tests_app_icon PRIVATE src tests)
  target_compile_options(gridline_tests_app_icon PRIVATE ${GL_WARN})
  add_test(NAME k14_app_icon COMMAND gridline_tests_app_icon WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
  # ---- the Web Browser panel (macOS) ----
  # A real Chromium page inside Gridline: a CEF helper process of its own (a macOS app,
  # cloned out of Gridline.app before launch because CEF resolves its framework against the
  # outermost bundle) draws the page off screen into shared memory and streams its audio
  # there; the app draws the frames and pulls the audio (src/webbrowser). CEF is not part of
  # the tree: point GRIDLINE_CEF_ROOT at a CEF binary distribution.
  option(GRIDLINE_WEB_BROWSER "Build the Web Browser panel (macOS; needs a CEF binary distribution)" OFF)
  if(GRIDLINE_WEB_BROWSER)
    if(NOT APPLE)
      message(FATAL_ERROR "GRIDLINE_WEB_BROWSER is macOS only for now: the CEF helper is a macOS application.")
    endif()
    set(GRIDLINE_CEF_ROOT "" CACHE PATH "CEF binary distribution (cef_binary_<version>_macos<arch>)")
    if(NOT GRIDLINE_CEF_ROOT OR NOT EXISTS "${GRIDLINE_CEF_ROOT}/cmake/FindCEF.cmake")
      message(FATAL_ERROR "Set GRIDLINE_CEF_ROOT to a CEF binary distribution (webbrowser/README.md).")
    endif()
    set(_glDeploymentTarget "${CMAKE_OSX_DEPLOYMENT_TARGET}")
    set(CEF_ROOT "${GRIDLINE_CEF_ROOT}" CACHE PATH "CEF binary distribution")
    list(APPEND CMAKE_MODULE_PATH "${GRIDLINE_CEF_ROOT}/cmake")
    set(USE_SANDBOX OFF CACHE BOOL "Use the CEF sandbox on macOS" FORCE)
    find_package(CEF REQUIRED)
    add_subdirectory(${CEF_LIBCEF_DLL_WRAPPER_PATH} ${CMAKE_CURRENT_BINARY_DIR}/cef_wrapper EXCLUDE_FROM_ALL)
    find_library(CEF_FRAMEWORK "Chromium Embedded Framework" HINTS "${GRIDLINE_CEF_ROOT}/Release" REQUIRED)

    # The transport shared by the app and the helper: shared-memory audio / video, the
    # framed Unix-socket IPC, the protocol, ad blocking and BPM / key analysis. No CEF, no UI.
    file(GLOB GRIDLINE_WEB_COMMON_SRC CONFIGURE_DEPENDS src/webbrowser/common/*.cpp)
    add_library(gridline_web_common STATIC ${GRIDLINE_WEB_COMMON_SRC})
    target_include_directories(gridline_web_common PUBLIC src/webbrowser/common)
    target_compile_options(gridline_web_common PRIVATE ${GL_WARN})
    set_target_properties(gridline_web_common PROPERTIES POSITION_INDEPENDENT_CODE ON)

    # The CEF helper process: a macOS app of its own that carries a copy of the CEF framework.
    add_executable(GridlineWebHelper MACOSX_BUNDLE
      src/webbrowser/helper/BrowserClient.cpp
      src/webbrowser/helper/ControlServer.cpp
      src/webbrowser/helper/HelperApp.cpp
      src/webbrowser/helper/HelperContext.cpp
      src/webbrowser/helper/HelperMain.mm
      src/webbrowser/helper/HelperOptions.cpp)
    target_link_libraries(GridlineWebHelper PRIVATE gridline_web_common libcef_dll_wrapper ${CEF_FRAMEWORK} ${CEF_STANDARD_LIBS})
    target_sources(GridlineWebHelper PRIVATE src/webbrowser/helper/Resources/adblock_hosts.txt)
    set_source_files_properties(src/webbrowser/helper/Resources/adblock_hosts.txt PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    SET_EXECUTABLE_TARGET_PROPERTIES(GridlineWebHelper)
    # CEF's headers use C++20 concepts; its flags set that for C and C++ sources, and this does
    # for the Objective-C++ entry point (and pins both whatever the global standard is).
    set_target_properties(GridlineWebHelper PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON
                                                      OBJCXX_STANDARD 20 OBJCXX_STANDARD_REQUIRED ON)
    target_compile_options(GridlineWebHelper PRIVATE -Wno-deprecated-declarations -Wno-unused-parameter)
    set_target_properties(GridlineWebHelper PROPERTIES
      MACOSX_BUNDLE_INFO_PLIST "${CMAKE_SOURCE_DIR}/src/webbrowser/helper/Info.plist"
      INSTALL_RPATH "@executable_path/../Frameworks"
      BUILD_WITH_INSTALL_RPATH TRUE)
    add_custom_command(TARGET GridlineWebHelper POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_BUNDLE_CONTENT_DIR:GridlineWebHelper>/Frameworks"
      COMMAND ${CMAKE_COMMAND} -E copy_directory
              "${GRIDLINE_CEF_ROOT}/Release/Chromium Embedded Framework.framework"
              "$<TARGET_BUNDLE_CONTENT_DIR:GridlineWebHelper>/Frameworks/Chromium Embedded Framework.framework"
      VERBATIM)
    # CEF's own cmake raises the deployment target; the app keeps its own.
    set(CMAKE_OSX_DEPLOYMENT_TARGET "${_glDeploymentTarget}")

    # The app side: the helper's host (process, IPC, shared memory), the audio bridge and the
    # panel. Linked into the app and the plugin builds (the panel is a layout part everywhere).
    add_library(gridline_webbrowser STATIC
      src/webbrowser/AudioFileAnalysis.cpp
      src/webbrowser/RealtimeAnalyzer.cpp
      src/webbrowser/SampleDownloader.cpp
      src/webbrowser/SampleLibrary.cpp
      src/webbrowser/SampleRecorder.cpp
      src/webbrowser/WebAudio.cpp
      src/webbrowser/WebBrowserHost.cpp
      src/webbrowser/WebBrowserUi.cpp)
    target_include_directories(gridline_webbrowser PUBLIC src src/webbrowser PRIVATE src/webbrowser/common)
    target_link_directories(gridline_webbrowser PRIVATE)
    target_link_libraries(gridline_webbrowser PUBLIC gridline_core imgui_core gridline_web_common gridline_sdl_headers)
    target_compile_definitions(gridline_webbrowser PUBLIC GRIDLINE_WEB_BROWSER=1)
    target_compile_options(gridline_webbrowser PRIVATE ${GL_WARN_LOOSE})
    # The interface library (LayoutParts.cpp, LayoutShellUi.cpp, Dialogs.cpp) knows the panel.
    target_compile_definitions(gridline_ui PRIVATE GRIDLINE_WEB_BROWSER=1)

    # The transport tested without CEF or a window: audio ring, shared memory, video hand-over,
    # ad blocking, media URLs, BPM / key analysis, IPC.
    add_executable(gridline_tests_webbrowser tests/test_webbrowser.cpp)
    target_link_libraries(gridline_tests_webbrowser PRIVATE gridline_web_common gridline_core)
    target_include_directories(gridline_tests_webbrowser PRIVATE src tests src/webbrowser/common)
    target_compile_options(gridline_tests_webbrowser PRIVATE ${GL_WARN})
    add_test(NAME webbrowser COMMAND gridline_tests_webbrowser WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

    # End to end (development): starts the helper against a test page and checks OSR frames and
    # the captured audio (440 Hz tone) at the given rate:
    #   build/GridlineWebHelperHarness build/GridlineWebHelper.app/Contents/MacOS/GridlineWebHelper --media --rate=44100
    add_executable(GridlineWebHelperHarness tools/webhelper-harness.cpp)
    target_link_libraries(GridlineWebHelperHarness PRIVATE gridline_web_common)
    add_dependencies(GridlineWebHelperHarness GridlineWebHelper)
  endif()

  add_executable(gridline-app src/app/main.cpp src/app/PluginWindow.cpp src/app/Viewports.cpp src/app/LiveResize.cpp src/app/GlRecovery.cpp src/app/VideoDriver.cpp src/app/OpenDocuments.cpp src/app/WindowActivate.cpp src/app/GamepadSdl.cpp src/app/AraWindowSdl.cpp src/app/CpuReport.cpp src/app/EndlessDragSdl.cpp $<TARGET_OBJECTS:gridline_ui> ${GRIDLINE_ICON_OBJS}
                              src/app/AppIcon.cpp src/app/LinuxGestures.cpp $<TARGET_OBJECTS:gridline_appicon>)
  target_link_libraries(gridline-app PRIVATE gridline_core imgui rtmidi)
  if(GRIDLINE_WEB_BROWSER)
    target_link_libraries(gridline-app PRIVATE gridline_webbrowser)
    add_dependencies(gridline-app GridlineWebHelper)
  endif()
  if(GL_EXECINFO_LIB)
    target_link_libraries(gridline-app PRIVATE ${GL_EXECINFO_LIB})  # backtrace() for the drag log lives in libexecinfo on the BSDs
  endif()
  if(APPLE)
    target_link_libraries(gridline-app PRIVATE objc)  # plugin editor windows (NSView of an SDL window)
  elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_libraries(gridline-app PRIVATE ${CMAKE_DL_LIBS})  # K-410 Part 2: dlopen Wayland/XInput 2.4
  endif()
  target_compile_options(gridline-app PRIVATE ${GL_WARN_LOOSE})
  # Run from the build tree: assets are found next to the source tree.
  if(GRIDLINE_DEV_ASSETS)
    target_compile_definitions(gridline-app PRIVATE GRIDLINE_SOURCE_ASSETS="${CMAKE_SOURCE_DIR}/assets")
  endif()

  # App icon (tools/make_app_icon.py): Gridline.icns for the macOS bundle, gridline-app-<size>.png
  # for Linux, gridline-app-256.bmp for the SDL window / dock icon (loaded at startup).
  if(APPLE)
    # build/Gridline.app: a launchable bundle (Finder / Dock icon) whose executable is a hard
    # link to build/gridline-app, refreshed after every link. Assets resolve to the source tree.
    set(GRIDLINE_APP_BUNDLE ${CMAKE_BINARY_DIR}/Gridline.app)
    file(MAKE_DIRECTORY ${GRIDLINE_APP_BUNDLE}/Contents/MacOS ${GRIDLINE_APP_BUNDLE}/Contents/Resources)
    # K-119: the plist holds the file types Gridline opens (cmake/macos/Info.plist.in).
    configure_file(${CMAKE_SOURCE_DIR}/cmake/macos/Info.plist.in ${GRIDLINE_APP_BUNDLE}/Contents/Info.plist @ONLY)
    add_custom_command(TARGET gridline-app POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_SOURCE_DIR}/assets/icons/Gridline.icns
              ${GRIDLINE_APP_BUNDLE}/Contents/Resources/Gridline.icns
      COMMAND ${CMAKE_COMMAND} -E rm -f ${GRIDLINE_APP_BUNDLE}/Contents/MacOS/gridline-app
      COMMAND ${CMAKE_COMMAND} -E create_hardlink $<TARGET_FILE:gridline-app> ${GRIDLINE_APP_BUNDLE}/Contents/MacOS/gridline-app
      COMMAND touch ${GRIDLINE_APP_BUNDLE}
      COMMENT "Assembling Gridline.app")
    if(GRIDLINE_WEB_BROWSER)
      # The helper stays in the build tree (a packaged release copies it in): the bundle points
      # at it, so a run of Gridline.app finds the same helper a run of gridline-app does.
      add_custom_command(TARGET gridline-app POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory ${GRIDLINE_APP_BUNDLE}/Contents/Frameworks
        COMMAND ${CMAKE_COMMAND} -E rm -f ${GRIDLINE_APP_BUNDLE}/Contents/Frameworks/GridlineWebHelper.app
        COMMAND ${CMAKE_COMMAND} -E create_symlink $<TARGET_BUNDLE_DIR:GridlineWebHelper>
                ${GRIDLINE_APP_BUNDLE}/Contents/Frameworks/GridlineWebHelper.app
        COMMENT "Pointing Gridline.app at the web browser helper")
    endif()
  endif()

  if(GRIDLINE_GUI_TESTS)
    # K-157 (GitHub issue #33): the main window is an ordinary top-level window. On X11 the test
    # runs its own Xvfb and a minimal window manager that decides floating as tiling managers do.
    add_executable(gridline_tests_k157 tests/test_k157.cpp)
    target_link_libraries(gridline_tests_k157 PRIVATE imgui Threads::Threads)
    target_include_directories(gridline_tests_k157 PRIVATE src tests)
    target_compile_options(gridline_tests_k157 PRIVATE ${GL_WARN})
    if(NOT APPLE AND NOT WIN32)
      find_package(X11 QUIET)
      if(X11_FOUND)
        target_compile_definitions(gridline_tests_k157 PRIVATE GRIDLINE_K157_X11=1)
        target_link_libraries(gridline_tests_k157 PRIVATE X11::X11)
      endif()
    endif()
    add_test(NAME k157_window_hints COMMAND gridline_tests_k157)
    set_tests_properties(k157_window_hints PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)
    # GitHub issue #52: keys and text that name no window reach the interface (src/app/KeyFocus.h).
    add_executable(gridline_tests_key_focus tests/test_key_focus.cpp)
    target_link_libraries(gridline_tests_key_focus PRIVATE imgui)
    target_include_directories(gridline_tests_key_focus PRIVATE src tests)
    target_compile_options(gridline_tests_key_focus PRIVATE ${GL_WARN})
    add_test(NAME key_focus COMMAND gridline_tests_key_focus)
    set_tests_properties(key_focus PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)
    # GitHub #88: a held key's repeats sent as a release and a press are one press (src/app/KeyRepeatPairs.h).
    add_executable(gridline_tests_key_repeat_pairs tests/test_key_repeat_pairs.cpp)
    target_link_libraries(gridline_tests_key_repeat_pairs PRIVATE imgui)
    target_include_directories(gridline_tests_key_repeat_pairs PRIVATE src tests)
    target_compile_options(gridline_tests_key_repeat_pairs PRIVATE ${GL_WARN})
    add_test(NAME key_repeat_pairs COMMAND gridline_tests_key_repeat_pairs)
    set_tests_properties(key_repeat_pairs PROPERTIES TIMEOUT 60)
    # GitHub #93: a held value's drag past the window's edge, the pointer always let go (src/app/EndlessDrag.h).
    add_executable(gridline_tests_endless_drag tests/test_endless_drag.cpp)
    target_link_libraries(gridline_tests_endless_drag PRIVATE imgui)
    target_include_directories(gridline_tests_endless_drag PRIVATE src tests)
    target_compile_options(gridline_tests_endless_drag PRIVATE ${GL_WARN})
    add_test(NAME endless_drag COMMAND gridline_tests_endless_drag)
    set_tests_properties(endless_drag PROPERTIES TIMEOUT 60)

    get_property(_glGuiBefore DIRECTORY PROPERTY TESTS)  # K-153: the "gui" label (end of this block)
    # Q-7: every built-in editor at widths x1 / x1.5 / x2, no control within
    # inset::kMinInset px of its panel's edge (off-screen run; isolated config).
    # Hidden window: the desktop cursor cannot hover a control and show its readout.
    # K-164: the window holds the widest editor (Plasma, 1280 px) at x2 with its full height.
    add_test(NAME editor_layout_audit
             COMMAND gridline-app --hidden --layout-audit ${CMAKE_BINARY_DIR}/layout_audit --size 2600x1700
                     --screenshot ${CMAKE_BINARY_DIR}/layout_audit/frame.ppm --frames 100000 --no-ui-sounds
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    # J-103: a failing exit fails the test (ctest checks the code); an abort message on the way out does too.
    # J-128: also fails on alignment findings above tests/alignment_baseline.tsv that
    # tests/alignment_allowlist.tsv does not justify (AlignCheck.h gate()).
    set_tests_properties(editor_layout_audit PROPERTIES ENVIRONMENT
                         "GRIDLINE_CONFIG_HOME=${CMAKE_BINARY_DIR}/layout_audit_cfg;GRIDLINE_ALIGN_BASELINE=${CMAKE_SOURCE_DIR}/tests/alignment_baseline.tsv;GRIDLINE_ALIGN_ALLOW=${CMAKE_SOURCE_DIR}/tests/alignment_allowlist.tsv;GRIDLINE_AUDIT_DRAW_MAX_MB=128"
                         TIMEOUT 1800  # about 630 s on an x86_64 CI runner; software-rendered arm64 takes longer
                         FAIL_REGULAR_EXPRESSION "terminating due to|mutex lock failed|libc\\+\\+abi")
    # K-155: the heaviest editors opened and closed four times at the audit's size: the rounds after
    # the second add no windows, no draw buffers and almost no memory (memory.tsv; Thumbs.cpp gate).
    add_test(NAME k155_audit_memory
             COMMAND gridline-app --hidden --layout-audit ${CMAKE_BINARY_DIR}/k155_audit_memory --size 2600x1700
                     --screenshot ${CMAKE_BINARY_DIR}/k155_audit_memory/frame.ppm --frames 100000 --no-ui-sounds
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k155_audit_memory PROPERTIES ENVIRONMENT
                         "GRIDLINE_CONFIG_HOME=${CMAKE_BINARY_DIR}/k155_audit_memory_cfg;GRIDLINE_AUDIT_ONLY=gl.slicer,gl.wavetable,gl.matrixfm,gl.hexsynth;GRIDLINE_AUDIT_REPEAT=4;GRIDLINE_AUDIT_DRAW_MAX_MB=128;SDL_AUDIODRIVER=dummy"
                         TIMEOUT 900
                         PASS_REGULAR_EXPRESSION "memory gate: rounds 3-4"
                         FAIL_REGULAR_EXPRESSION "memory regression|terminating due to|libc\\+\\+abi")

    # J-129: every built-in editor renders in every control style (thumbnail run, hidden, isolated config).
    foreach(style classic slate graphite hairline lumen)
      add_test(NAME j129_style_${style}
               COMMAND gridline-app --hidden --no-ui-sounds --no-update-check --look ${style} --make-thumbs --size 1600x1100
                       --screenshot ${CMAKE_BINARY_DIR}/j129_style_${style}/frame.ppm --frames 100000
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(j129_style_${style} PROPERTIES
                           ENVIRONMENT "GRIDLINE_CONFIG_HOME=${CMAKE_BINARY_DIR}/j129_style_${style};GRIDLINE_NO_PLUGIN_SCAN=1;GRIDLINE_HIDE_PLUGINS=all"
                           TIMEOUT 600 PASS_REGULAR_EXPRESSION "thumbnails: [1-9][0-9]* written"
                           FAIL_REGULAR_EXPRESSION "Assertion|assert|terminating due to|libc\\+\\+abi")
    endforeach()

    # K-349: audio placed on the playlist every way the app allows shows its channel in the channel rack
    # (in view, past a display filter, listed as an audio clip channel); select, settings, rename, delete, undo.
    add_test(NAME k349_audio_rack_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DWAV=${CMAKE_SOURCE_DIR}/assets/sounds/classic/startup.wav
                     -DOUT=${CMAKE_BINARY_DIR}/k349_audio_rack -P ${CMAKE_SOURCE_DIR}/tests/k349_audio_rack_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k349_audio_rack_app PROPERTIES TIMEOUT 600)

    # J-78: clicks on a notification card never reach the playlist clip below it (hidden off-screen run).
    add_test(NAME j78_toast_click
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/j78_toast_click -P ${CMAKE_SOURCE_DIR}/tests/j78_toast_click.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j78_toast_click PROPERTIES TIMEOUT 300)

    # J-91: the transport buttons answer real (SDL) clicks at 100 / 150 / 200 % and the metronome stays still.
    add_test(NAME j91_transport_click
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/j91_transport_click
                     -P ${CMAKE_SOURCE_DIR}/tests/j91_transport_click.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j91_transport_click PROPERTIES TIMEOUT 300)
    # J-216: automated and dev-layout runs never write the user's saved layout.
    add_test(NAME j216_layout_untouched
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/j216_layout_untouched
                     -P ${CMAKE_SOURCE_DIR}/tests/j216_layout_untouched.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j216_layout_untouched PROPERTIES TIMEOUT 300)
    # J-212: Stop clicked with the transport stopped (or a double-click) goes back to the beginning.
    add_test(NAME j212_stop_to_start
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/j212_stop_to_start
                     -P ${CMAKE_SOURCE_DIR}/tests/j212_stop_to_start.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j212_stop_to_start PROPERTIES TIMEOUT 480)
    # J-213: replacing the instrument of an open channel renames it and resets the plugin view's preset.
    add_test(NAME j213_replace_instrument_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/j213_replace_instrument
                     -P ${CMAKE_SOURCE_DIR}/tests/j213_replace_instrument.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j213_replace_instrument_app PROPERTIES TIMEOUT 240)
    # K-124 to K-127: Esc back to the playlist, a new instrument opens its editor, the rack LED's
    # right-click solo and the activity light before the steps (geometry at 100% and 200%).
    add_test(NAME k124_rack_and_keys_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k124_rack_and_keys
                     -P ${CMAKE_SOURCE_DIR}/tests/k124_rack_and_keys.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k124_rack_and_keys_app PROPERTIES TIMEOUT 600)
    # K-450: every surface that lists or opens a built-in plugin shows its own icon (four layouts, Dark and Light, 100% and 200%).
    add_test(NAME k450_plugin_icons_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k450_plugin_icons_app
                     -P ${CMAKE_SOURCE_DIR}/tests/k450_plugin_icons_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k450_plugin_icons_app PROPERTIES TIMEOUT 900)
    # K-255: the rack's lane column (grid chips, the length handle: one undo step) and the same rows in Smooth, Clips and the Tracker.
    add_test(NAME k255_lanes_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DLANES=${CMAKE_SOURCE_DIR}/tests/fixtures/k255_lanes.gridline.json
                     -DPLAIN=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json -DOUT=${CMAKE_BINARY_DIR}/k255_lanes_app
                     -P ${CMAKE_SOURCE_DIR}/tests/k255_lanes_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k255_lanes_app PROPERTIES TIMEOUT 600)
    # K-186: the rack's headphones button (click mutes, right-click solos, again: back to normal).
    add_test(NAME k186_rack_headphones_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k186_rack_headphones
                     -P ${CMAKE_SOURCE_DIR}/tests/k186_rack_headphones_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k186_rack_headphones_app PROPERTIES TIMEOUT 600)
    # GitHub #58 and #74: the channel menu's Clone without notes, Copy / Move to a new pattern and
    # Hide from the rack (the toolbar count, Show all), in every layout that shows the rack.
    add_test(NAME rack_hide_clone_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/rack_hide_clone
                     -P ${CMAKE_SOURCE_DIR}/tests/rack_hide_clone_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(rack_hide_clone_app PROPERTIES TIMEOUT 900)
    # K-351: the Clips and Smooth track menus' Duplicate without notes and Copy to a new pattern.
    add_test(NAME k351_track_menu_app
             COMMAND ${CMAKE_COMMAND} "-DAPP=$<TARGET_FILE:gridline-app>" "-DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json"
                     "-DOUT=${CMAKE_BINARY_DIR}/k351_track_menu" -P "${CMAKE_SOURCE_DIR}/tests/k351_track_menu_app.cmake"
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k351_track_menu_app PROPERTIES TIMEOUT 900)
    # K-232 / K-233: the rack's select buttons toggle, typing plays every selected channel, a
    # double-click on a name opens the piano roll.
    add_test(NAME k232_rack_select_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k232_rack_select
                     -P ${CMAKE_SOURCE_DIR}/tests/k232_rack_select_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k232_rack_select_app PROPERTIES TIMEOUT 600)
    # The rack's mixer track number dragged: its target is previewed in the mixer while held and
    # the preview clears on release.
    add_test(NAME rack_route_preview_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/rack_route_preview
                     -P ${CMAKE_SOURCE_DIR}/tests/rack_route_preview_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(rack_route_preview_app PROPERTIES TIMEOUT 600)
    # K-235: pressing a row of the playlist's clip sources list auditions it while held.
    add_test(NAME k235_picker_audition_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k235_picker_audition
                     -P ${CMAKE_SOURCE_DIR}/tests/k235_picker_audition_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k235_picker_audition_app PROPERTIES TIMEOUT 600)
    # The Live layer grid in Clip Sources: Live mode's grid, launches, queue / cancel, parent
    # reconciliation, the row's style and MIDI transformations, and the list back in Song / Pattern.
    add_test(NAME live_layer_grid_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/live_layer_grid
                     -P ${CMAKE_SOURCE_DIR}/tests/live_layer_grid_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(live_layer_grid_app PROPERTIES TIMEOUT 600)
    # K-278: a click on a pattern clip selects its note channel; a double-click opens the piano roll.
    add_test(NAME k278_pattern_clip_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k278_pattern_clip
                     -P ${CMAKE_SOURCE_DIR}/tests/k278_pattern_clip_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k278_pattern_clip_app PROPERTIES TIMEOUT 600)

    # J-109: Stop releases preview keys, typed keys (also on focus loss) and the browser preview; Stop twice = panic.
    add_test(NAME j109_stop_sound_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DCLI=$<TARGET_FILE:gridline>
                     -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json -DOUT=${CMAKE_BINARY_DIR}/j109_stop_sound
                     -P ${CMAKE_SOURCE_DIR}/tests/j109_stop_sound.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j109_stop_sound_app PROPERTIES TIMEOUT 300)

    # J-83: wheel over a mixer gain fader: thin mixer scrolls, wide adjusts, Ctrl / click / momentum / live resize.
    add_test(NAME j83_mixer_wheel
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/j83_mixer_wheel -P ${CMAKE_SOURCE_DIR}/tests/j83_mixer_wheel.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j83_mixer_wheel PROPERTIES TIMEOUT 300)

    # Mixer selection: Ctrl+A only with the mixer focused, a reset covers the selected tracks, the wheel scrolls the strips (docked and detached).
    add_test(NAME k176_mixer_select_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k176_mixer_select -P ${CMAKE_SOURCE_DIR}/tests/k176_mixer_select_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k176_mixer_select_app PROPERTIES TIMEOUT 300)

    # GitHub #46: mixer strips and playlist headers dragged to a new place, several together, Esc, undo, Alt+arrows.
    add_test(NAME k197_reorder_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k197_reorder -P ${CMAKE_SOURCE_DIR}/tests/k197_reorder_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k197_reorder_app PROPERTIES TIMEOUT 300)

    # K-112: Studio stays exactly as it was (the layout style report against the committed one).
    add_test(NAME k112_studio_golden
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DEXPECT=${CMAKE_SOURCE_DIR}/tests/k112 -DOUT=${CMAKE_BINARY_DIR}/k112_studio_golden
                     -P ${CMAKE_SOURCE_DIR}/tests/k112_studio_golden_app.cmake)
    # K-112: switching layouts keeps project, selection, playback and windows, never blank, fast on a big project.
    add_test(NAME k112_switch
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k112_switch -P ${CMAKE_SOURCE_DIR}/tests/k112_switch_app.cmake)
    # K-297 (round 9): each layout keeps its own regions and tabs in front across switches; plugin
    # windows open again with their project; Settings' minimum size is the same in every layout.
    add_test(NAME k297_layout_state
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k297_layout_state -P ${CMAKE_SOURCE_DIR}/tests/k297_layout_state_app.cmake)
    set_tests_properties(k297_layout_state PROPERTIES TIMEOUT 600)
    # rsz-1118: every divider of Clips and Smooth dragged: the edge follows the pointer each frame, stops at
    # its limits, bands beside the main view keep their size, the size is kept across a restart.
    if(Python3_Interpreter_FOUND)
      add_test(NAME k297_splitter_drag
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k297_splitter_drag_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k297_splitter_drag)
      set_tests_properties(k297_splitter_drag PROPERTIES TIMEOUT 900)
      # gap-1118: every window docked into a region of Clips, Smooth and the Tracker opened and closed: its
      # region collapses in the frame its last window closes (no empty node, the neighbours take the room
      # back), comes back at its size, stays while another window holds it.
      add_test(NAME k297_region_collapse
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k297_region_collapse_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k297_region_collapse)
      set_tests_properties(k297_region_collapse PROPERTIES TIMEOUT 900)
      # K-297: a window outside the layout table (the Clip sources) docked in a region stays there across
      # a rebuild of the shell's dock tree and a restart.
      add_test(NAME k297_free_dock
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k297_free_dock_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k297_free_dock)
      set_tests_properties(k297_free_dock PROPERTIES TIMEOUT 900)
      # J-11: the channel rack's graph / keyboard editor stays open (or closed) and on its lane across a restart.
      add_test(NAME rack_graph_kept
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/rack_graph_kept_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/rack_graph_kept)
      set_tests_properties(rack_graph_kept PROPERTIES TIMEOUT 600)
      # 0.7.9: the Tracker's Strict .xm switch in Settings > Miscellaneous and its .xm export in File > Export,
      # clicked with the pointer (Dark, Light, 100 % and 200 %); the page tabs' row holds neither button any more.
      add_test(NAME c080_tracker_xm_menus
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/c080_tracker_xm_menus_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/c080_tracker_xm_menus)
      set_tests_properties(c080_tracker_xm_menus PROPERTIES TIMEOUT 900)
      # trackerband (0.7.8): the Tracker's header band is never covered or lost: every way the Browser opens
      # puts it in the side panel, and a layout saved by 0.7.7 with the Browser over the band loads whole.
      add_test(NAME k078_tracker_band
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k078_tracker_band_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k078_tracker_band)
      set_tests_properties(k078_tracker_band PROPERTIES TIMEOUT 900)
      # The Browser in the Tracker, drawn in the Tracker's look: search, tabs, preview, keys, a mouse drag, a drop on
      # an instrument, double-click, the file menu and the + menu all work there; the look is the Tracker's only.
      add_test(NAME k078_tracker_browser
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k078_tracker_browser_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k078_tracker_browser)
      set_tests_properties(k078_tracker_browser PROPERTIES TIMEOUT 600)
      # K-428: right-click pattern context menu & inline rename everywhere patterns appear (top bar,
      # top bar dropdown, browser Current project > Patterns, playlist breadcrumb, tracker pattern bank).
      add_test(NAME k428_pattern_rename_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k428_pattern_rename_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k428_pattern_rename)
      set_tests_properties(k428_pattern_rename_app PROPERTIES TIMEOUT 600)
      # GitHub #87: slide notes glide velocity: the fades drawn in the piano roll in every layout, Dark and
      # Light, 1x and 2x; a 0% note kept; the menu item turns the setting off, Undo on again.
      add_test(NAME gh87_slide_velocity_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/gh87_slide_velocity_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/gh87_slide_velocity_app)
      set_tests_properties(gh87_slide_velocity_app PROPERTIES TIMEOUT 1200)
      # clipsrack (0.7.8): an audio clip channel is a row of steps in the channel rack in every layout: a click sets
      # a step (one undo step), the step plays its sample in a render, the playlist audio clip stays, save and load keep it.
      add_test(NAME k078_clips_rack
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k078_clips_rack_app.py $<TARGET_FILE:gridline-app> $<TARGET_FILE:gridline>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_SOURCE_DIR}/assets/sounds/classic/startup.wav
                       ${CMAKE_BINARY_DIR}/k078_clips_rack)
      set_tests_properties(k078_clips_rack PROPERTIES TIMEOUT 900)
      # K-383: the Clips track meters while the demo plays: typical tracks in a sensible part of the height (not
      # pinned near the top), the top only for overs, headers and strips alike, all at rest soon after the stop.
      add_test(NAME k383_clips_meters_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k383_clips_meters_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json ${CMAKE_BINARY_DIR}/k383_clips_meters_app)
      set_tests_properties(k383_clips_meters_app PROPERTIES TIMEOUT 600)
      # K-452: Smooth and Clips in Studio's styling (Dark and Light; the pixel checks read the app's own frame).
      add_test(NAME k452_layout_look_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k452_layout_look_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k452_layout_look_app)
      set_tests_properties(k452_layout_look_app PROPERTIES TIMEOUT 900)
      # The Beta tag of Clips and Smooth: in their own bars (menu row, or with the system menu bar Smooth's bar and
      # Clips' status bar), on the layout cards and in View > Window layout; never on Studio or Tracker.
      add_test(NAME beta_layout_badge_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/beta_layout_badge_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/beta_layout_badge_app)
      set_tests_properties(beta_layout_badge_app PROPERTIES TIMEOUT 900)
      # Smooth audit: the lower pane's tab strip follows the view it shows (the chord progression and
      # automation editors have their tab; a click on another tab brings that view to the front).
      add_test(NAME smaud_pane_tabs_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/smaud_pane_tabs_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/smaud_pane_tabs_app)
      set_tests_properties(smaud_pane_tabs_app PROPERTIES TIMEOUT 600)
      # c080 (Smooth redesign A): the inspector's channel card reaches every function of the two strips it
      # replaced (mute, solo, arm, pan, level, the chain, sends, output), follows the selected track and the
      # channel window, and keeps one grid in Dark and Light at 100 and 200 percent.
      add_test(NAME c080_smooth_card_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/c080_smooth_card_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/c080_smooth_card_app)
      set_tests_properties(c080_smooth_card_app PROPERTIES TIMEOUT 600)
      # clips-audit: Clips' windows (panel gaps in Dark and Light, dialogs inside the work area, ...).
      add_test(NAME clips_audit_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/clips_audit_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/clips_audit_app)
      set_tests_properties(clips_audit_app PROPERTIES TIMEOUT 600)
      # The Performance panel in the Tracker: drawn in the Tracker's own look, the side panel wide enough for it
      # (nothing cut or wrapped at 1440x900 and 1024x700, 100 and 200 percent); the other layouts keep their window.
      add_test(NAME k078_tracker_perf
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k078_tracker_perf_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k078_tracker_perf)
      set_tests_properties(k078_tracker_perf PROPERTIES TIMEOUT 600)
      # The Tracker Sampler's sample entries in the Tracker: pick an empty entry, load into it from the Files page
      # and the Browser, its menu's keys, a note plays it, a range To entry > Next free (one undo step), and the
      # play line walking back on a ping-pong loop.
      add_test(NAME k078_tracker_entries
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k078_tracker_entries_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k078_tracker_entries)
      set_tests_properties(k078_tracker_entries PROPERTIES TIMEOUT 600)
      # K-435 / K-436: a module's sounds as presets that keep their samples (in a fresh config folder too),
      # as WAV files, and Gridline's effects over a sample (one undo step), the Effects box in both themes.
      add_test(NAME k435_tracker_samples
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k435_tracker_samples_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k435_tracker_samples)
      set_tests_properties(k435_tracker_samples PROPERTIES TIMEOUT 600)
      # The Tracker Sampler's Backwards option in the Tracker: a click is one undo step, a note's play line then
      # moves left from the sample's end (and round a forward loop backwards), Ctrl+Z takes it back, every label fits.
      # The list marks a backwards sample (B); Cut after loop and Minimise take what precedes its loop (forward:
      # what follows, as before), each one undo step.
      add_test(NAME k078_tracker_reverse
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k078_tracker_reverse_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k078_tracker_reverse)
      set_tests_properties(k078_tracker_reverse PROPERTIES TIMEOUT 600)
      # A Sampler's Sample editor in the Tracker holds the Audio clip window's settings: every way in opens it in
      # the band (no window), every control is there (one undo step each), nothing over another, outside or cut
      # at 1440x900 and 1024x700 in both themes.
      add_test(NAME k078_tracker_clipform
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k078_tracker_clipform_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_SOURCE_DIR}/assets/sounds/classic/startup.wav
                       ${CMAKE_BINARY_DIR}/k078_tracker_clipform)
      set_tests_properties(k078_tracker_clipform PROPERTIES TIMEOUT 900)
      # Every parameter control of the Audio clip window (switches, segmented choices, value fields and knobs) opens
      # the parameter menu on a right-click in Studio (Main and Advanced), Clips, Smooth and the Tracker: reset, type
      # a value, automation, Modulate, controller link; a reset from it is one undo step.
      add_test(NAME k462_clip_param_menus
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k462_clip_param_menus_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_SOURCE_DIR}/assets/sounds/classic/startup.wav
                       ${CMAKE_BINARY_DIR}/k462_clip_param_menus)
      # (it took 590 to 870 s on CI's shared Linux machines: 1800 s there)
      set_tests_properties(k462_clip_param_menus PROPERTIES TIMEOUT 1800)
      # K-467: the Tracker Sampler's plugin window in Studio, Smooth and Clips (the entry rail and two pages): rail
      # rows and page tabs by the pointer; a loop point, an envelope point and a key-map zone dragged are each one
      # undo step and heard; every INVENTORY row is offered; the Tracker layout keeps its classic editor; state
      # and .xm round trips keep the edits.
      add_test(NAME k467_tracker_sampler
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k467_tracker_sampler_app.py $<TARGET_FILE:gridline-app> $<TARGET_FILE:gridline>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k467_tracker_sampler)
      set_tests_properties(k467_tracker_sampler PROPERTIES TIMEOUT 900)
      # Plugins float in the Tracker: every built-in instrument's, Seltmann's, a Tracker Sampler's and a
      # third-party stand-in's settings, a Sampler's Audio clip window, the mixer's effects and the Master
      # chain open floating windows from each way in; the lower band never draws a plugin and keeps the
      # Tracker's own screens.
      add_test(NAME k078_tracker_float_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k078_tracker_float_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_SOURCE_DIR}/assets/sounds/classic/startup.wav
                       ${CMAKE_BINARY_DIR}/k078_tracker_float_app)
      set_tests_properties(k078_tracker_float_app PROPERTIES TIMEOUT 600)
      # Seltmann's own screens in the Tracker: the Chop screen (open and close every way, its keys, one undo step
      # an edit, split, send, record), the Instrument screen (a layout by key, the base note), the Chop page and
      # its tab, and every button label at three band heights, 100 % and 200 %, both themes.
      add_test(NAME k078_seltmann_tracker
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k078_seltmann_tracker_app.py $<TARGET_FILE:gridline-app>
                       $<TARGET_FILE:gridline_test_seltmann> ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                       ${CMAKE_BINARY_DIR}/k078_seltmann_tracker)
      set_tests_properties(k078_seltmann_tracker PROPERTIES TIMEOUT 1200)
      # 0.7.8: control bar parts dragged from the left side to the right side and back in the bar list
      # (with the keys lost mid-drag), the side saved; the bar's alignment at 1024 to 2560 wide; at 1x, 2x
      # and a small window.
      foreach(k078bs_cfg "1;1440x900" "2;1440x900" "1;1024x700")
        list(GET k078bs_cfg 0 k078bs_scale)
        list(GET k078bs_cfg 1 k078bs_size)
        add_test(NAME k078_barsides_${k078bs_scale}x_${k078bs_size}_app
                 COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k078_barsides_app.py $<TARGET_FILE:gridline-app>
                         ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k078_barsides_${k078bs_scale}x_${k078bs_size}
                         ${k078bs_scale} ${k078bs_size})
        set_tests_properties(k078_barsides_${k078bs_scale}x_${k078bs_size}_app PROPERTIES TIMEOUT 900)
      endforeach()
      # 0.7.8: the Clips control bar's metronome box: after the meter, one box, a click toggles it, the
      # arrow opens its menu, it fills while on, and the filled circle swaps on every beat while playing.
      add_test(NAME k078_clipsmetro_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k078_clipsmetro_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k078_clipsmetro)
      set_tests_properties(k078_clipsmetro_app PROPERTIES TIMEOUT 300)
      # flick-1119: every layout's top bar, frame after frame, stopped and playing with frames that finish no
      # audio buffer: nothing alternates (Smooth's master volume pill flashed empty on those frames).
      add_test(NAME topbar_flicker_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/topbar_flicker_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/topbar_flicker_app)
      set_tests_properties(topbar_flicker_app PROPERTIES TIMEOUT 600)
      # hunt-1119: Smooth used as a person uses it from a fresh start (a new project, the pointer and keys
      # over many frames): Space plays the song, notes drawn with no region get one, a reopened project's
      # piano roll shows its region, the piano roll's ruler moves the song's playhead.
      # K-142 (0.7.8): the CPU report itself (--cpu-report): a short run of the demo song through every window
      # state writes a full report (process, named threads, frames, audio blocks, instruments and effects).
      add_test(NAME k142_cpu_report_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k142_cpu_report_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tools/cpu ${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json ${CMAKE_BINARY_DIR}/k142_cpu_report_app)
      set_tests_properties(k142_cpu_report_app PROPERTIES TIMEOUT 300)
      # K-142 (0.7.8): idle pacing through the window states: the idle pace visible, nothing drawn minimised or
      # hidden, drawn again on the way back.
      add_test(NAME k142_ui_pacing_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k142_ui_pacing_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tools/cpu ${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json ${CMAKE_BINARY_DIR}/k142_ui_pacing_app)
      set_tests_properties(k142_ui_pacing_app PROPERTIES TIMEOUT 300 RUN_SERIAL TRUE)
      # K-142 (0.7.8): the demo song idle in every layout, visible and hidden: frames at most the idle pace (none
      # hidden), no DSP on silent instruments and effects, no worker waking without work, process CPU within the
      # 0.7.8 budget (with a margin; hidden capped at 1.0 % on macOS for 0.7.8, the interface thread alone at 0.15 %). A real gate since K-142z.
      add_test(NAME k142_idle_budget_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k142_idle_budget_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tools/cpu ${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json ${CMAKE_BINARY_DIR}/k142_idle_budget_app)
      set_tests_properties(k142_idle_budget_app PROPERTIES TIMEOUT 900 RUN_SERIAL TRUE LABELS "k142")
      # K-142 (0.7.8 follow-up): hidden with OSC and the AI assistant's server on, nothing is drawn while idle, and an
      # OSC message, an assistant request and a MIDI controller's message (from its own thread) each wake it at once.
      add_test(NAME k142_wake_sources_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k142_wake_sources_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json ${CMAKE_BINARY_DIR}/k142_wake_sources_app)
      set_tests_properties(k142_wake_sources_app PROPERTIES TIMEOUT 300 RUN_SERIAL TRUE LABELS k142)
      add_test(NAME hunt1119_smooth_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/hunt1119_smooth_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_BINARY_DIR}/hunt1119_smooth_app)
      set_tests_properties(hunt1119_smooth_app PROPERTIES TIMEOUT 900)
      add_test(NAME hunt1119b_smooth_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/hunt1119b_smooth_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json ${CMAKE_BINARY_DIR}/hunt1119b_smooth_app)
      set_tests_properties(hunt1119b_smooth_app PROPERTIES TIMEOUT 900)
      # K-388: Smooth's loop divots: on each loop point's grid edge at several zooms, thinned when repeats are narrow.
      add_test(NAME k388_smooth_divots_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k388_smooth_divots_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_SOURCE_DIR}/assets/sounds/classic/startup.wav
                       ${CMAKE_BINARY_DIR}/k388_smooth_divots_app)
      set_tests_properties(k388_smooth_divots_app PROPERTIES TIMEOUT 600)
      # Smooth's control bar pane buttons and their keys: open, close on the second click, open the same view
      # again on the third (not the pane's default), switch an open pane to another view, the lit buttons.
      add_test(NAME k078_smooth_view_buttons_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k078_smooth_view_buttons_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json ${CMAKE_BINARY_DIR}/k078_smooth_view_buttons_app)
      set_tests_properties(k078_smooth_view_buttons_app PROPERTIES TIMEOUT 600)
      # Smooth and Clips editing: the Pointer's Cmd+drag (Ctrl+drag) copy, Copy to a new pattern placing its clip
      # (track menus and Smooth's Track menu), the clip band's Launch and Follow chips.
      foreach(k078p2_group pointer menus chips)
        add_test(NAME k078p2_${k078p2_group}_app
                 COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k078p2_edit_app.py $<TARGET_FILE:gridline-app>
                         ${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                         ${CMAKE_SOURCE_DIR}/assets/sounds/classic/startup.wav ${CMAKE_BINARY_DIR}/k078p2_${k078p2_group} ${k078p2_group})
        set_tests_properties(k078p2_${k078p2_group}_app PROPERTIES TIMEOUT 900)
      endforeach()
      # k078: notes, regions, clips and the loop range dragged in Smooth and Clips as a person drags (real SDL
      # pointer events over real time: a hand's drag, a slow one, a flick, a trackpad's stream, one leaving the
      # editor), at 1x and 2x, and with a fixed frame time: a note 7 rows and 3 bars in one drag with the layout's
      # own Pointer (it drew a selection box), selected notes together, a note's end resized, regions and clips
      # 3 tracks and 4 bars, audio and clip grid clips, the cycle area and loop brace, playback looping.
      foreach(k078_group smooth clips audio loop)
        foreach(k078_scale 1 2)
          add_test(NAME k078_drag_${k078_group}_${k078_scale}x_app
                   COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k078_drag_app.py $<TARGET_FILE:gridline-app>
                           ${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json ${CMAKE_BINARY_DIR}/k078_drag_${k078_group}_${k078_scale}x
                           ${k078_group} ${k078_scale})
          set_tests_properties(k078_drag_${k078_group}_${k078_scale}x_app PROPERTIES TIMEOUT 900)
        endforeach()
      endforeach()
      foreach(k078_group smooth clips)
        add_test(NAME k078_drag_${k078_group}_fixed_app
                 COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k078_drag_app.py $<TARGET_FILE:gridline-app>
                         ${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json ${CMAKE_BINARY_DIR}/k078_drag_${k078_group}_fixed
                         ${k078_group} 1 fixed)
        set_tests_properties(k078_drag_${k078_group}_fixed_app PROPERTIES TIMEOUT 900)
      endforeach()
      # 0.7.8: the same drags with the system menu bar filled from the menus' code (as the real app on macOS
      # does, again on every edit) and the real app's idle pacing, each from the long idle: regions, clips and
      # notes in Smooth and Clips follow to the end, and a note moves under a step with snap off. The menus'
      # walk took the active item (a plugin picker's search field asks for the keyboard): a drag stopped after
      # its first step. "walk": the walk also runs during the drags, so the walk alone must leave them alone.
      foreach(k078_mode defer walk)
        add_test(NAME k078_drag_menubar_${k078_mode}_app
                 COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k078_drag_app.py $<TARGET_FILE:gridline-app>
                         ${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json ${CMAKE_BINARY_DIR}/k078_drag_menubar_${k078_mode}
                         menubar 1 ${k078_mode})
        set_tests_properties(k078_drag_menubar_${k078_mode}_app PROPERTIES TIMEOUT 900)
      endforeach()
      # 0.7.8: Smooth's time zoom sliders (tracks area and piano roll) dragged out and back by a hand and a
      # trackpad, from the long idle with the system menu bar filled: the zoom follows the pointer one way, never
      # jumps, holds its point, and stays where the slider was released.
      add_test(NAME k078_smooth_zoom_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k078_smooth_zoom_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json ${CMAKE_BINARY_DIR}/k078_smooth_zoom)
      set_tests_properties(k078_smooth_zoom_app PROPERTIES TIMEOUT 600)
      # K-410: trackpad gestures in the real quiet app (Playlist, Piano Roll, Automation Editor, Loupe).
      add_test(NAME k410_trackpad_gestures_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k410_trackpad_gestures_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json ${CMAKE_BINARY_DIR}/k410_trackpad_gestures)
      set_tests_properties(k410_trackpad_gestures_app PROPERTIES TIMEOUT 600)
      # 0.7.8: the Tracker Sample editor's loop: each pin, each line from the middle of the well, the whole
      # ping-pong loop by its strip, and a drag that loses the keys half-way; one undo step each.
      add_test(NAME k078_sample_markers_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k078_sample_markers_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json ${CMAKE_BINARY_DIR}/k078_sample_markers)
      set_tests_properties(k078_sample_markers_app PROPERTIES TIMEOUT 600)
    endif()
    # K-237: a pane tab dragged to another pane and back, the side panel rail, each layout's tab state
    # across a switch and a restart, and the workspaces copy in a project (an older project unchanged).
    add_test(NAME k237_tabs
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k237_tabs -P ${CMAKE_SOURCE_DIR}/tests/k237_tabs_app.cmake)
    set_tests_properties(k237_tabs PROPERTIES TIMEOUT 600)
    # K-256 / K-340: bars, pins, what a workspace keeps, Studio's dock plan and zone keys, in the app.
    add_test(NAME k256_workspaces
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k256_workspaces -P ${CMAKE_SOURCE_DIR}/tests/k256_workspaces_app.cmake)
    set_tests_properties(k256_workspaces PROPERTIES TIMEOUT 1200)
    # 0.7.8: parts of the control bar list dragged into a new order (by name or grip, above, below, after the last).
    add_test(NAME k078_barmove
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k078_barmove -P ${CMAKE_SOURCE_DIR}/tests/k078_barmove_app.cmake)
    set_tests_properties(k078_barmove PROPERTIES TIMEOUT 600)
    # K-112: every window of the homes table opens where its home says, in every layout.
    add_test(NAME k112_inventory
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k112_inventory -P ${CMAKE_SOURCE_DIR}/tests/k112_inventory_app.cmake)
    set_tests_properties(k112_inventory PROPERTIES TIMEOUT 2400)
    # K-106: the tracker pattern editor: keyboard entry, edit step, the piano roll's notes, undo, save, follow play.
    add_test(NAME k106_tracker_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k106_tracker_app -P ${CMAKE_SOURCE_DIR}/tests/k106_tracker_app.cmake)
    # K-106 cp16: a song arranged in the Tracker saves the same bytes from Studio, Clips, Smooth and back; reopened, it holds.
    add_test(NAME k106_compat_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k106_compat_app
                     -P ${CMAKE_SOURCE_DIR}/tests/k106_compat_app.cmake)
    set_tests_properties(k106_compat_app PROPERTIES TIMEOUT 600)
    # K-106 cp17: the Tracker's sideways zoom: Fit all at 1024x640, round trips, the cursor in view, the Song timeline and lanes.
    add_test(NAME k106_zoom_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k106_zoom_app -P ${CMAKE_SOURCE_DIR}/tests/k106_zoom_app.cmake)
    # K-106 cp18: the Tracker's lower-band screens: the Sample editor (zoom, range, play, keys, edits and undo), the
    # Channel frame (its controls, Convert to Tracker Sampler... and undo), Open plugin window, byte-identical saves.
    add_test(NAME k316_tracker_editors_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DWAV=${CMAKE_SOURCE_DIR}/assets/sounds/classic/startup.wav
                     -DOUT=${CMAKE_BINARY_DIR}/k316_tracker_editors_app -P ${CMAKE_SOURCE_DIR}/tests/k316_tracker_editors_app.cmake)
    set_tests_properties(k316_tracker_editors_app PROPERTIES TIMEOUT 600)
    # TRK-1118 (the 0.7.7 candidate's Tracker): Open plugin window opens on its first click (the Channel
    # frame's button, the list's menu, View), Duplicate pattern (menu, Ctrl+Alt+U, into the song), the
    # instrument picker and the Mix page's effects, and MIDI notes entered as note keys are.
    add_test(NAME trk1118_tracker_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/trk1118_tracker_app -P ${CMAKE_SOURCE_DIR}/tests/trk1118_tracker_app.cmake)
    set_tests_properties(trk1118_tracker_app PROPERTIES TIMEOUT 600)
    # HUNT-1119 (a new song played in the Tracker): the Channel frame's key names and Pitch arrows, the
    # sample list's hex numbers, the Audio page while the Channel frame shows, Ctrl+Alt+Z frame by frame.
    add_test(NAME hunt1119_tracker_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DWAV=${CMAKE_SOURCE_DIR}/assets/sounds/classic/export.wav
                     -DOUT=${CMAKE_BINARY_DIR}/hunt1119_tracker_app -P ${CMAKE_SOURCE_DIR}/tests/hunt1119_tracker_app.cmake)
    set_tests_properties(hunt1119_tracker_app PROPERTIES TIMEOUT 600)
    # HUNT2-1119: Ctrl+Alt+N gives the new pattern the keys (from the Channel frame, from another page)
    # and the current pattern's length; Esc closes the header's screens (About, Settings, Help).
    add_test(NAME hunt2_1119_tracker_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/hunt2_1119_tracker_app
                     -P ${CMAKE_SOURCE_DIR}/tests/hunt2_1119_tracker_app.cmake)
    set_tests_properties(hunt2_1119_tracker_app PROPERTIES TIMEOUT 600)
    # K-106 cp22: in the Tracker no click on an instrument (the list, Instrument, Sample, a double-click,
    # Ctrl+Alt+I/E, the Steps page) shows the shared plugin or channel settings window for even one frame.
    add_test(NAME k106_tracker_no_window_flash_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DWAV=${CMAKE_SOURCE_DIR}/assets/sounds/classic/startup.wav
                     -DOUT=${CMAKE_BINARY_DIR}/k106_tracker_no_window_flash_app -P ${CMAKE_SOURCE_DIR}/tests/k106_tracker_no_window_flash_app.cmake)
    set_tests_properties(k106_tracker_no_window_flash_app PROPERTIES TIMEOUT 300)
    # K-376: the Tracker's key focus frame stays round the pattern while idle (paced or not), under a
    # hint or a notification and while a header band button is held; a page switch moves it, never drops it.
    add_test(NAME k376_tracker_key_frame_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k376_tracker_key_frame_app -P ${CMAKE_SOURCE_DIR}/tests/k376_tracker_key_frame_app.cmake)
    set_tests_properties(k376_tracker_key_frame_app PROPERTIES TIMEOUT 300)
    # K-106 cp20: a song written in the Tracker alone (samples, both editors, every track, the Song page) saves the
    # same bytes and renders the same audio from Studio, Clips and Smooth, and reopens in the Tracker as it was.
    add_test(NAME k316_layout_roundtrip_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DWAVS=${CMAKE_SOURCE_DIR}/assets/sounds/classic
                     -DOUT=${CMAKE_BINARY_DIR}/k316_layout_roundtrip_app -P ${CMAKE_SOURCE_DIR}/tests/k316_layout_roundtrip_app.cmake)
    set_tests_properties(k316_layout_roundtrip_app PROPERTIES TIMEOUT 900)
    # K-112: the menu bars as data: Studio, Live and Logic trees as committed, Tracker's is Studio's, the palette reads the tree.
    add_test(NAME k112_textfit
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k112_textfit -P ${CMAKE_SOURCE_DIR}/tests/k112_textfit_app.cmake)
    set_tests_properties(k112_textfit PROPERTIES TIMEOUT 900)
    # K-314 (C-01, C-03): About, Project info and Undo history open centred where they float; the
    # Collaboration panel stacks its form in a narrow side panel (every layout, 1024x640).
    add_test(NAME k314_dialog_place_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k314_dialog_place_app -P ${CMAKE_SOURCE_DIR}/tests/k314_dialog_place_app.cmake)
    set_tests_properties(k314_dialog_place_app PROPERTIES TIMEOUT 600)
    # K-329: Clips, Smooth and the Tracker as people get them (no --layout-dev, no ui.layoutDev):
    # built from their region shells, the same as with the developer switch.
    add_test(NAME k329_user_layouts_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k329_user_layouts_app -P ${CMAKE_SOURCE_DIR}/tests/k329_user_layouts_app.cmake)
    set_tests_properties(k329_user_layouts_app PROPERTIES TIMEOUT 600)
    # K-327: --frames runs end on a modified song without asking (changes discarded, nothing saved),
    # and the command palette's walk of the menus and settings pages touches no secret.
    add_test(NAME k327_frames_palette_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k327_frames_palette_app -P ${CMAKE_SOURCE_DIR}/tests/k327_frames_palette_app.cmake)
    set_tests_properties(k327_frames_palette_app PROPERTIES TIMEOUT 600)
    # Export marker areas: the menu item in every layout, the dialog's list of areas, a Studio export.
    add_test(NAME marker_areas_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/marker_areas_app -P ${CMAKE_SOURCE_DIR}/tests/marker_areas_app.cmake)
    set_tests_properties(marker_areas_app PROPERTIES TIMEOUT 600)
    # The Export audio dialog: one dialog from every row, scope cards, endings, name pieces, Opus.
    add_test(NAME export_dialog_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/export_dialog_app -P ${CMAKE_SOURCE_DIR}/tests/export_dialog_app.cmake)
    set_tests_properties(export_dialog_app PROPERTIES TIMEOUT 1500)
    add_test(NAME k112_menus
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DEXPECT=${CMAKE_SOURCE_DIR}/tests/k112 -DOUT=${CMAKE_BINARY_DIR}/k112_menus -P ${CMAKE_SOURCE_DIR}/tests/k112_menus_app.cmake)
    # The assistant tools inside the app: palette rows, windows, run_command, patch, settings.
    add_test(NAME k281_mcp_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k281_mcp_app -P ${CMAKE_SOURCE_DIR}/tests/k281_mcp_app.cmake)
    # K-483: an assistant builds a song with the 0.7.9 features in each window layout; project rows blocked.
    add_test(NAME k483_mcp_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DSAMPLE=${CMAKE_SOURCE_DIR}/assets/sounds/classic/open.wav
                     -DOUT=${CMAKE_BINARY_DIR}/k483_mcp_app -P ${CMAKE_SOURCE_DIR}/tests/k483_mcp_app.cmake)
    set_tests_properties(k483_mcp_app PROPERTIES TIMEOUT 900)
    # K-112: the track header and clip context menus, row for row, in Studio's order and in Live's.
    add_test(NAME k112_ctxmenus
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DEXPECT=${CMAKE_SOURCE_DIR}/tests/k112 -DOUT=${CMAKE_BINARY_DIR}/k112_ctxmenus -P ${CMAKE_SOURCE_DIR}/tests/k112_ctxmenus_app.cmake)
    set_tests_properties(k112_ctxmenus PROPERTIES TIMEOUT 900)
    # K-452: the menu goldens keep the text notation on every system (macOS shows glyphs)
    set_property(TEST k112_menus k112_ctxmenus APPEND PROPERTY ENVIRONMENT GRIDLINE_DEV_KEY_TEXT=1)
    # K-112c: the Live knob menu's rows (a new lane, re-enable, copy the name) do what they say.
    add_test(NAME k112_knobmenu
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k112_knobmenu -P ${CMAKE_SOURCE_DIR}/tests/k112_knobmenu_app.cmake)
    set_tests_properties(k112_knobmenu PROPERTIES TIMEOUT 300)
    # K-112c: the Live control bar's Capture, Session record and Draw mode buttons.
    add_test(NAME k112_livebar
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k112_livebar -P ${CMAKE_SOURCE_DIR}/tests/k112_livebar_app.cmake)
    set_tests_properties(k112_livebar PROPERTIES TIMEOUT 300)
    # 0.7.8: the Clips device band's title arrow folds a device in place; editors open in their windows.
    add_test(NAME k379_clips_fold_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k379_clips_fold_app -P ${CMAKE_SOURCE_DIR}/tests/k379_clips_fold_app.cmake)
    set_tests_properties(k379_clips_fold_app PROPERTIES TIMEOUT 300)
    # 0.7.8: the Clips clip view and device view share one spot; the selection, Shift+Tab and the buttons switch it.
    add_test(NAME k078_clips_detail_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k078_clips_detail_app -P ${CMAKE_SOURCE_DIR}/tests/k078_clips_detail_app.cmake)
    set_tests_properties(k078_clips_detail_app PROPERTIES TIMEOUT 300)
    # K-112: in Live the notes editor's envelope is drawn and edited over the notes; Studio keeps its strip.
    add_test(NAME k112_envelope
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k112_envelope -P ${CMAKE_SOURCE_DIR}/tests/k112_envelope_app.cmake)
    set_tests_properties(k112_envelope PROPERTIES TIMEOUT 300)
    # K-112: in Live a selected audio clip shows in the clip band as an audio clip view; Studio never.
    add_test(NAME k112_audioclip
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k112_audioclip -P ${CMAKE_SOURCE_DIR}/tests/k112_audioclip_app.cmake)
    set_tests_properties(k112_audioclip PROPERTIES TIMEOUT 300)
    # K-249: the audio clip editor opens on a double-click in every layout; the setting keeps the old way; Edit audio is one undo step.
    add_test(NAME k249_editor
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k249_editor -P ${CMAKE_SOURCE_DIR}/tests/k249_editor_app.cmake)
    set_tests_properties(k249_editor PROPERTIES TIMEOUT 600)
    # 0.7.8: the Audio clip window in every layout: the ways in, every tab, the old controls' checklist,
    # one control per card in one undo step, a sampler channel with no clip.
    add_test(NAME k078_clipwin_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k078_clipwin_app -P ${CMAKE_SOURCE_DIR}/tests/k078_clipwin_app.cmake)
    set_tests_properties(k078_clipwin_app PROPERTIES TIMEOUT 900)
    # 0.7.8: the Audio clip window's mixer track box in its header in every layout (as a plugin window's
    # header has it): a track picked in it, and the free track's button, one undo step each.
    add_test(NAME k078_cliproute_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k078_cliproute_app -P ${CMAKE_SOURCE_DIR}/tests/k078_cliproute_app.cmake)
    set_tests_properties(k078_cliproute_app PROPERTIES TIMEOUT 300)
    # 0.7.8: the Audio clip window's Main view (the old sampler window's settings on one page) and its
    # Advanced view: every old control on each, the page fitting the window, the choice remembered.
    add_test(NAME k078_clipview_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k078_clipview_app -P ${CMAKE_SOURCE_DIR}/tests/k078_clipview_app.cmake)
    set_tests_properties(k078_clipview_app PROPERTIES TIMEOUT 600)
    # 0.7.8: no Dear ImGui "conflicting ID" error: the pointer swept over every item of the Audio clip
    # window (Main, every Advanced tab), the LFO board, knob and slot menus, channel settings, Smooth's
    # Audio editor and the Tracker's clip page (user report rc11: two chips of the Main page shared an ID).
    add_test(NAME k078_idconflict_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k078_idconflict_app -P ${CMAKE_SOURCE_DIR}/tests/k078_idconflict_app.cmake)
    set_tests_properties(k078_idconflict_app PROPERTIES TIMEOUT 900)
    # K-459: no "conflicting ID" error in any built-in plugin editor (every instrument, note processor
    # and effect, in each layout), nor in the dialogs or any menu (user report: Isoline's two wavetable graphs).
    foreach(part studio live logic tracker)
      add_test(NAME k459_idconflict_${part}_app
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                       -DPART=${part} -DOUT=${CMAKE_BINARY_DIR}/k459_idconflict_${part}_app -P ${CMAKE_SOURCE_DIR}/tests/k459_idconflict_editors_app.cmake)
      set_tests_properties(k459_idconflict_${part}_app PROPERTIES TIMEOUT 600)
    endforeach()
    # 0.7.8: the Audio clip window's tabs of modules in every layout, two sizes, both themes: nothing
    # outside its module or the panel, overlapping or cut, the rows, knob names, knobs and values on shared lines.
    add_test(NAME k078_clipstrip_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k078_clipstrip_app -P ${CMAKE_SOURCE_DIR}/tests/k078_clipstrip_app.cmake)
    set_tests_properties(k078_clipstrip_app PROPERTIES TIMEOUT 900)
    # 0.7.8: the clip's and sampler's settings in the layouts' own places (the Clips band's cards, Smooth's
    # inspector and audio editor), two sizes: every control reached, nothing drawn over the views above.
    add_test(NAME k078_nativeclip_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k078_nativeclip_app -P ${CMAKE_SOURCE_DIR}/tests/k078_nativeclip_app.cmake)
    set_tests_properties(k078_nativeclip_app PROPERTIES TIMEOUT 900)
    # The clip menus' Audio tools in every layout: the submenu, Clean up's window, Accept (a new file on a "(edited)" channel copy, undo), Reverse at once on two clips.
    # 0.7.8: the audio clip editor's spectrum: an image per view at the screen's pixels (no texel wider than
    # a pixel, out and zoomed in, 1x and 2x) in every layout, and nothing made again while idle.
    add_test(NAME k078_clipspectrum_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k078_clipspectrum_app -P ${CMAKE_SOURCE_DIR}/tests/k078_clipspectrum_app.cmake)
    set_tests_properties(k078_clipspectrum_app PROPERTIES TIMEOUT 600)
    add_test(NAME k078_cliptools_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k078_cliptools_app -P ${CMAKE_SOURCE_DIR}/tests/k078_cliptools_app.cmake)
    set_tests_properties(k078_cliptools_app PROPERTIES TIMEOUT 900)
    # 0.7.8: the settled small picks: the library render's tag chip, the piano roll's zoom over the Vibrato icon,
    # Alt+P on the Tracker's Audio page, Loupe's markers saved, the Tracker Browser's tabs whole, the LFO page's keys.
    add_test(NAME k078_picks2_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k078_picks2_app -P ${CMAKE_SOURCE_DIR}/tests/k078_picks2_app.cmake)
    set_tests_properties(k078_picks2_app PROPERTIES TIMEOUT 900)
    # 0.7.8 polish, round 3: the Tracker LFO page's Exit closes the board; Studio's piano roll folds the tools that do not fit, zoom always shows.
    add_test(NAME k078_polish3_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k078_polish3_app -P ${CMAKE_SOURCE_DIR}/tests/k078_polish3_app.cmake)
    set_tests_properties(k078_polish3_app PROPERTIES TIMEOUT 900)
    # K-248: the warp marker lanes of the sampler, Kerf and Loupe: add, move, remove, each one undo step; Kerf's lane never selects a region.
    add_test(NAME k078_warp_lanes
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DTESTBIN=$<TARGET_FILE:gridline_test_seltmann>
                     -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k078_warp_lanes -P ${CMAKE_SOURCE_DIR}/tests/k078_warp_lanes_app.cmake)
    set_tests_properties(k078_warp_lanes PROPERTIES TIMEOUT 600)
    # K-112: the Notes panel keeps 20 KB of multi-byte notes whole while one character is typed.
    add_test(NAME k112_notes
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k112_notes -P ${CMAKE_SOURCE_DIR}/tests/k112_notes_app.cmake)
    # c080: the Notes plugin's rich page editor: typing keeps old notes byte-identical; markdown-style typing.
    add_test(NAME c080_notes_editor
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/c080_notes_editor -P ${CMAKE_SOURCE_DIR}/tests/c080_notes_editor_app.cmake)
    # K-128: Smooth layout Event List, Project/Track Notes, and Score Editor quiet app verification.
    add_test(NAME k128_smooth_panels_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k128_smooth_panels_app -P ${CMAKE_SOURCE_DIR}/tests/k128_smooth_panels_app.cmake)
    # K-112D: Smooth's Library opens with a project, loads a patch onto the selected track, and its
    # shown state is saved with the project.
    add_test(NAME k112d_library
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k112d_library -P ${CMAKE_SOURCE_DIR}/tests/k112d_library_app.cmake)
    # lib-1118: Smooth's Library: a click previews one C5 note (the song untouched), a double-click or
    # Enter replaces the selected track's instrument in one undo step; stopped and while playing.
    add_test(NAME k112d_library_preview
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k112d_library_preview -P ${CMAKE_SOURCE_DIR}/tests/k112d_library_preview_app.cmake)
    # K-112D (D5): Smart Controls learn in place (External Assignment and Parameter Mapping), saved.
    add_test(NAME k112d_smart
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k112d_smart -P ${CMAKE_SOURCE_DIR}/tests/k112d_smart_app.cmake)
    # K-112D (D7): a mapping follows its plugin through slot moves, moves on Learn, goes with its plugin.
    add_test(NAME k112d_smart_remap
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k112d_smart_remap -P ${CMAKE_SOURCE_DIR}/tests/k112d_smart_remap_app.cmake)
    # K-112D: Smooth's window state and an edit made elsewhere survive Studio, a reopen, Clips and Tracker.
    add_test(NAME k112d_switch
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k112d_switch -P ${CMAKE_SOURCE_DIR}/tests/k112d_switch_app.cmake)
    # K-112B (R09-01): in Smooth a Pencil click on a bus track's row adds an automation point, never a region.
    add_test(NAME k112b_bus_pencil
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${GRIDLINE_DEMO_JSON}
                     -DOUT=${CMAKE_BINARY_DIR}/k112b_bus_pencil -P ${CMAKE_SOURCE_DIR}/tests/k112b_bus_pencil_app.cmake)
    set_tests_properties(k112b_bus_pencil PROPERTIES TIMEOUT 300)
    # K-112B (checkpoint 52): the Smooth arrange's fields survive Studio, Tracker and Clips saves byte
    # for byte, and a new project saved from Smooth still opens with its default rows in Studio.
    add_test(NAME k112b_compat_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${GRIDLINE_DEMO_JSON}
                     -DOUT=${CMAKE_BINARY_DIR}/k112b_compat_app -P ${CMAKE_SOURCE_DIR}/tests/k112b_compat_app.cmake)
    set_tests_properties(k112b_compat_app PROPERTIES TIMEOUT 600)
    # K-112B (R14-01): Smooth's Record button records and plays when stopped (with the Recording card)
    # and punches in and out with quick punch while playing, as the R key and the other layouts' buttons.
    add_test(NAME k112b_record_button_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k112b_record_button_app -P ${CMAKE_SOURCE_DIR}/tests/k112b_record_button_app.cmake)
    set_tests_properties(k112b_record_button_app PROPERTIES TIMEOUT 300)
    # K-112: a run whose layout never asks for the system menu bar never starts it (no D-Bus on Linux).
    add_test(NAME k112_sysmenu_idle
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k112_sysmenu_idle -P ${CMAKE_SOURCE_DIR}/tests/k112_sysmenu_idle_app.cmake)
    set_tests_properties(k112_sysmenu_idle PROPERTIES TIMEOUT 300)
    # K-112: the Bar and Float homes are met (Info box in the status bar, panels floating over the centre).
    add_test(NAME k112_homes
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k112_homes -P ${CMAKE_SOURCE_DIR}/tests/k112_homes_app.cmake)
    set_tests_properties(k112_homes PROPERTIES TIMEOUT 300)
    # K-112 (R3): every editor body has one host at a time (the Device chain or its window), in every layout.
    add_test(NAME k112_hosts
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k112_hosts -P ${CMAKE_SOURCE_DIR}/tests/k112_hosts_app.cmake)
    set_tests_properties(k112_hosts PROPERTIES TIMEOUT 600)
    # K-112: the switch snapshot is dropped behind the home screen and freed after its fade.
    add_test(NAME k112_snapshot
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k112_snapshot -P ${CMAKE_SOURCE_DIR}/tests/k112_snapshot_app.cmake)
    # K-284: a layout switch opens the layout's designed arrangement, whatever was saved for it.
    add_test(NAME k112_switch_default
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k112_switch_default -P ${CMAKE_SOURCE_DIR}/tests/k112_switch_default_app.cmake)
    set_tests_properties(k112_switch_default PROPERTIES TIMEOUT 600)
    # K-112c: showing the mixer in Clips (--show mixer, its shortcut, --pane mixer) docks it in the mixer band.
    add_test(NAME k112_clips_mixer
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k112_clips_mixer -P ${CMAKE_SOURCE_DIR}/tests/k112_clips_mixer_app.cmake)
    set_tests_properties(k112_clips_mixer PROPERTIES TIMEOUT 600)
    # K-112c: Clips' arrangement rows and clip grid columns: the same tracks, and a move in either shows in the other.
    add_test(NAME k112_clips_tracks_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k112_clips_tracks_app -P ${CMAKE_SOURCE_DIR}/tests/k112_clips_tracks_app.cmake)
    set_tests_properties(k112_clips_tracks_app PROPERTIES TIMEOUT 600)
    # grid-1118: the clip grid as a session grid (over the arrangement, Back to arrangement, Alt+drag copy, a
    # drag onto a full slot, Capture and insert scene, the scene keys, Cmd+Enter).
    # grid2-1118: the clip grid's stop buttons (Cmd+E), range / rubber-band selection and edits, the global
    # quantisation and edit grid keys, a scene's tempo and time signature, a drag onto the Arrangement.
    add_test(NAME launcher_grid2_1118_clips_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/grid2_1118_clips_app -P ${CMAKE_SOURCE_DIR}/tests/grid2_1118_clips_app.cmake)
    set_tests_properties(launcher_grid2_1118_clips_app PROPERTIES TIMEOUT 600)
    # K-100: the Pads view (grid and rail) in Studio, Smooth, Clips and the Tracker: launch, scene, stop,
    # crossfader side and drag, a macro, the ring box on hover, a loop layer recorded and merged, Make a grid.
    add_test(NAME k100_pads_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k100_pads_app -P ${CMAKE_SOURCE_DIR}/tests/k100_pads_app.cmake)
    set_tests_properties(k100_pads_app PROPERTIES TIMEOUT 1200 RUN_SERIAL TRUE)
    add_test(NAME launcher_grid1118_clips_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/grid1118_clips_app -P ${CMAKE_SOURCE_DIR}/tests/grid1118_clips_app.cmake)
    set_tests_properties(launcher_grid1118_clips_app PROPERTIES TIMEOUT 600)
    # K-112c (checkpoint 48): Session record into a grid slot (clips play on) and Capture into a new clip.
    add_test(NAME k112_clips_record_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k112_clips_record_app
                     -P ${CMAKE_SOURCE_DIR}/tests/k112_clips_record_app.cmake)
    set_tests_properties(k112_clips_record_app PROPERTIES TIMEOUT 600)
    # K-112c (checkpoint 52, N51-01): Studio keeps the song loop with Record armed and no armed track.
    add_test(NAME k112_studio_rec_loop_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app>
                     -DOUT=${CMAKE_BINARY_DIR}/k112_studio_rec_loop_app -P ${CMAKE_SOURCE_DIR}/tests/k112_studio_rec_loop_app.cmake)
    set_tests_properties(k112_studio_rec_loop_app PROPERTIES TIMEOUT 600)
    # K-112c (round 43): files dropped onto Clips' clip grid land in the slot under the pointer, or make a new track in the free column.
    add_test(NAME k112_clips_drop_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DSRC=${CMAKE_SOURCE_DIR}/tests -DOUT=${CMAKE_BINARY_DIR}/k112_clips_drop_app -P ${CMAKE_SOURCE_DIR}/tests/k112_clips_drop_app.cmake)
    set_tests_properties(k112_clips_drop_app PROPERTIES TIMEOUT 600)
    # The Stage: drag, multi-drag, width handles, wheel, double-click reset, rubber band, keys, live automation, detached.
    add_test(NAME k188_stage_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k188_stage -P ${CMAKE_SOURCE_DIR}/tests/k188_stage_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k188_stage_app PROPERTIES TIMEOUT 300)
    # Compact groups (the default): closed chips, a track placed behind a group, clicks beside a
    # chip reaching the stage, a click opening it, Esc and a click elsewhere closing it, drag to join.
    add_test(NAME stage_compact_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/stage_compact_app -P ${CMAKE_SOURCE_DIR}/tests/stage_compact_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(stage_compact_app PROPERTIES TIMEOUT 300)

    # Stage rooms: the rooms list, a box select held and released (Shift, Esc), a selection dragged onto
    # another room and back (one undo step each).
    add_test(NAME k224_rooms_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k224_rooms -P ${CMAKE_SOURCE_DIR}/tests/k224_rooms_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k224_rooms_app PROPERTIES TIMEOUT 300)

    # Tracks from the playlist on the Stage: a marker area and the selection resolved to mixer tracks, Spread /
    # Push back / Bring forward, Move to a new room named after the marker, Add to the stage (one undo step
    # each), the panel from the palette in every layout.
    add_test(NAME stage_pick_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/stage_pick_app -P ${CMAKE_SOURCE_DIR}/tests/stage_pick_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(stage_pick_app PROPERTIES TIMEOUT 600)

    # A system MIDI service that refuses or hangs: the app starts, plays and says so in Settings > MIDI.
    foreach(mode fail hang)
      add_test(NAME midi_unavailable_${mode}_app
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                       -DOUT=${CMAKE_BINARY_DIR}/midi_unavailable_${mode} -DMODE=${mode} -P ${CMAKE_SOURCE_DIR}/tests/midi_unavailable_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(midi_unavailable_${mode}_app PROPERTIES TIMEOUT 180)
    endforeach()

    # MIDI-1118: hidden / scripted runs open no system MIDI ports (GRIDLINE_TEST_MIDI asks the service again).
    add_test(NAME midi1118_hidden_ports_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/midi1118_hidden_ports_app -P ${CMAKE_SOURCE_DIR}/tests/midi1118_hidden_ports_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(midi1118_hidden_ports_app PROPERTIES TIMEOUT 300)

    # MIDIHP-1119: MIDI devices plugged in or out while the app runs open and close on their own
    # (stand-in devices, GRIDLINE_TEST_MIDI=fake); held notes are released; a hidden run never rescans.
    add_test(NAME midihp1119_hotplug_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/midihp1119_hotplug_app -P ${CMAKE_SOURCE_DIR}/tests/midihp1119_hotplug_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(midihp1119_hotplug_app PROPERTIES TIMEOUT 300)

    # Launchpad Pro [MK3] in the app (a stand-in DAW port): handshake, clip launch and LEDs in Clips,
    # pages, a fader move as one undo step, unplug / replug; the arrangement and Steps page in Studio.
    add_test(NAME k078_launchpad_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k078_launchpad_app -P ${CMAKE_SOURCE_DIR}/tests/k078_launchpad_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k078_launchpad_app PROPERTIES TIMEOUT 300)
    # k078-flkey: Novation FLkey keyboards in the app (Studio): found by port name, handshake, step
    # lights, LCD / OLED text, pads, buttons, faders, two at once, unplug and replug (stand-in ports).
    add_test(NAME flkey078_studio_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/flkey078_studio_app -P ${CMAKE_SOURCE_DIR}/tests/flkey078_studio_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(flkey078_studio_app PROPERTIES TIMEOUT 300)
    # k078-linkctl: Link to controller in the app: it opens listening, ignores a value stream, the keys
    # and waiting messages, captures the knob moved (the latest wins), Apply links it in one undo step,
    # an FLkey pot on its DAW port is taken over from the surface, Cancel, NRPN, Remove (stand-in ports).
    add_test(NAME k078_linkctl_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k078_linkctl_app -P ${CMAKE_SOURCE_DIR}/tests/k078_linkctl_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k078_linkctl_app PROPERTIES TIMEOUT 300)
    # k078-songlinks: the dialog on swing shows the note and no controller choice, on a channel volume the
    # choice; an internal link on swing from an older project loads and its Remove button removes it.
    add_test(NAME k078_songlinks_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k078_songlinks_app -P ${CMAKE_SOURCE_DIR}/tests/k078_songlinks_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k078_songlinks_app PROPERTIES TIMEOUT 300)

    # J-84: channel rack with long patterns / narrow racks: knobs drawn, steps scroll, Q-15 wheel routing.
    add_test(NAME j84_rack_scroll
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/j84_rack_scroll -P ${CMAKE_SOURCE_DIR}/tests/j84_rack_scroll.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j84_rack_scroll PROPERTIES TIMEOUT 300)

    # K-4: auto scrolling switches: the playlist and the pattern editors (piano roll, channel rack) follow
    # playback only while theirs is on; manual scrolling while playing still works.
    add_test(NAME k4_follow
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k4_follow -P ${CMAKE_SOURCE_DIR}/tests/k4_follow.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k4_follow PROPERTIES TIMEOUT 300)

    # K-24: the playlist zoom anchored at the pointer on both axes: Alt+wheel keeps the track under the
    # pointer (top, middle, bottom, mixed heights, folded group), the scrollers' ends zoom with the other end
    # fixed, Ctrl+wheel keeps its tick, the piano roll's Alt+wheel keeps its row, the vertical zoom is remembered.
    add_test(NAME k24_zoom_anchor
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${GRIDLINE_DEMO_JSON}
                     -DSONG=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k24_zoom_anchor -P ${CMAKE_SOURCE_DIR}/tests/k24_zoom_anchor.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k24_zoom_anchor PROPERTIES TIMEOUT 600)
    # The piano roll's scrollers (thumbs scroll, ends zoom with the other end fixed, the rail pages, a
    # double-click fits) and its wheel and trackpad scrolling (sideways over the time strip, gliding notches,
    # 1:1 trackpad deltas, Ctrl+wheel anchored at the pointer).
    add_test(NAME k167_piano_scroll_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DSONG=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k167_piano_scroll -P ${CMAKE_SOURCE_DIR}/tests/k167_piano_scroll_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k167_piano_scroll_app PROPERTIES TIMEOUT 400)

    # K-12: the playlist track "+": a click opens its menu; an existing channel, a new instrument (a favourite)
    # and a new pattern on the track (clip place, piano roll on the track's channel), one undo step each; the
    # View switch hides it and is remembered; at 24 px tracks and 200 % it overlaps none of the header's parts.
    add_test(NAME k12_track_plus
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k12_track_plus -P ${CMAKE_SOURCE_DIR}/tests/k12_track_plus.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k12_track_plus PROPERTIES TIMEOUT 600)

    # K-26: overlapping playlist clips: the clip beneath shows through the one on top, dimmed (pixels),
    # no shadow on it, grid lines one brightness through overlaps; a right-click there picks the top clip.
    add_test(NAME k26_clip_overlap
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k26_clip_overlap -P ${CMAKE_SOURCE_DIR}/tests/k26_clip_overlap.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k26_clip_overlap PROPERTIES TIMEOUT 600)

    # K-276: clips touching in time show one gap that looks the same (no line in one gap and none in the next,
    # no edge blurred its own way) at 100 / 125 / 150 % interface scale and several zooms (pixels).
    add_test(NAME k276_clip_gaps_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k276_clip_gaps -P ${CMAKE_SOURCE_DIR}/tests/k276_clip_gaps_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k276_clip_gaps_app PROPERTIES TIMEOUT 600)
    # K-112b: the same gaps in the Tracks layout's regions.
    add_test(NAME k276_clip_gaps_logic_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k276_clip_gaps_logic -DLAYOUT=logic -P ${CMAKE_SOURCE_DIR}/tests/k276_clip_gaps_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k276_clip_gaps_logic_app PROPERTIES TIMEOUT 600)
    # K-287: clips move in the Tracks and Live layouts as in Studio (the pointer, the overlay scrollers,
    # Live mode, the session grid's slots), one undo step per gesture.
    foreach(k287_layout logic live)
      add_test(NAME k287_clip_move_${k287_layout}_app
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                       -DOUT=${CMAKE_BINARY_DIR}/k287_clip_move_${k287_layout} -DLAYOUT=${k287_layout} -P ${CMAKE_SOURCE_DIR}/tests/k287_clip_move_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(k287_clip_move_${k287_layout}_app PROPERTIES TIMEOUT 600)
    endforeach()
    # drag-1119: a clip of a new set dragged in one go across three tracks in each layout (Smooth's spare
    # rows below the last track, Clips' audio tracks under its MIDI tracks, a dock rebuild mid-drag).
    foreach(drag1119_layout studio logic live)
      add_test(NAME drag1119_new_set_drag_${drag1119_layout}_app
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app>
                       -DOUT=${CMAKE_BINARY_DIR}/drag1119_new_set_drag_${drag1119_layout} -DLAYOUT=${drag1119_layout} -P ${CMAKE_SOURCE_DIR}/tests/drag1119_new_set_drag_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(drag1119_new_set_drag_${drag1119_layout}_app PROPERTIES TIMEOUT 600)
    endforeach()
    # hunt-clips4-1119: effects double-clicked onto Main and the returns (the band shows their chain), effects
    # dropped on the strips, an instrument double-clicked onto the chosen MIDI track, notes drawn row by row.
    add_test(NAME hunt1119d_clips_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/hunt1119d_clips -DSRC=${CMAKE_SOURCE_DIR}
                     -P ${CMAKE_SOURCE_DIR}/tests/hunt1119d_clips_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(hunt1119d_clips_app PROPERTIES TIMEOUT 600)
    # hunt-clips3-1119: Delete on the Arrangement's chosen track titles deletes those tracks (never after a lane press).
    add_test(NAME hunt1119c_clips_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/hunt1119c_clips -DSRC=${CMAKE_SOURCE_DIR}
                     -P ${CMAKE_SOURCE_DIR}/tests/hunt1119c_clips_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(hunt1119c_clips_app PROPERTIES TIMEOUT 600)
    # hunt-clips2-1119: a file dropped in a slot selects it, a fresh set's Main unchosen, Cmd+Shift+M clears the
    # time selection, the grid's rows after a 3/4 scene, the browser's list at the least layout size.
    add_test(NAME hunt1119b_clips_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/hunt1119b_clips -DSRC=${CMAKE_SOURCE_DIR}
                     -P ${CMAKE_SOURCE_DIR}/tests/hunt1119b_clips_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(hunt1119b_clips_app PROPERTIES TIMEOUT 600)
    # hunt-clips-1119: a new Clips set used by pointer and keys: clips moved by their body, the insert marker,
    # Alt+drag time selection and Cmd+E, the clip band's Loop, grid slots by kind, Tab during a slot drag, the
    # device band's browser drop, the Main row.
    add_test(NAME hunt1119_clips_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/hunt1119_clips -DSRC=${CMAKE_SOURCE_DIR}
                     -P ${CMAKE_SOURCE_DIR}/tests/hunt1119_clips_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(hunt1119_clips_app PROPERTIES TIMEOUT 600)
    # PL-1118: in Smooth and Clips a drag of one of several selected clips moves them all (drawn together
    # mid-drag, one undo step, the selection kept); the Smooth loop zone; fade shades without seams.
    foreach(pl1118_layout logic live)
      add_test(NAME pl1118_multi_drag_${pl1118_layout}_app
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                       -DOUT=${CMAKE_BINARY_DIR}/pl1118_multi_drag_${pl1118_layout} -DLAYOUT=${pl1118_layout} -P ${CMAKE_SOURCE_DIR}/tests/pl1118_multi_drag_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(pl1118_multi_drag_${pl1118_layout}_app PROPERTIES TIMEOUT 600)
    endforeach()
    add_test(NAME pl1118_loop_zone_logic_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/pl1118_loop_zone_logic -P ${CMAKE_SOURCE_DIR}/tests/pl1118_loop_zone_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(pl1118_loop_zone_logic_app PROPERTIES TIMEOUT 600)
    foreach(pl1118_layout studio logic live)
      add_test(NAME pl1118_fade_shade_${pl1118_layout}_app
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                       -DOUT=${CMAKE_BINARY_DIR}/pl1118_fade_shade_${pl1118_layout} -DLAYOUT=${pl1118_layout} -P ${CMAKE_SOURCE_DIR}/tests/pl1118_fade_shade_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(pl1118_fade_shade_${pl1118_layout}_app PROPERTIES TIMEOUT 600)
    endforeach()

    # J-98: Tideline's Split slider keeps its handle under the pointer at 100 / 150 / 200 % (SDL drags).
    add_test(NAME j98_slider_follow
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/j98_slider_follow
                     -P ${CMAKE_SOURCE_DIR}/tests/j98_slider_follow.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j98_slider_follow PROPERTIES TIMEOUT 300)

    # J-165: Tideline's trigger Source list: pick a channel (notes) and a mixer track (audio), undo.
    add_test(NAME j165_tideline_source
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/j165_tideline_source
                     -P ${CMAKE_SOURCE_DIR}/tests/j165_tideline_source.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j165_tideline_source PROPERTIES TIMEOUT 300)

    # Terrace's editor: draw the low band's steps, solo a band, undo each (one step each).
    add_test(NAME terrace_editor
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/terrace_editor
                     -P ${CMAKE_SOURCE_DIR}/tests/terrace_editor.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(terrace_editor PROPERTIES TIMEOUT 300)

    # Terrace's step menu: right-click a step and split it into 3 hits, undo; Alt + wheel sets a
    # step's repeats; the menu's Lane grid sets 3 steps of 1/2T (each one undo step).
    add_test(NAME terrace_steps
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/terrace_steps
                     -P ${CMAKE_SOURCE_DIR}/tests/terrace_steps.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(terrace_steps PROPERTIES TIMEOUT 300)

    # Terrace: every lane shows its readout on its ruler, in every factory sound, 3 and 4 bands.
    add_test(NAME terrace_readout
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/terrace_readout
                     -P ${CMAKE_SOURCE_DIR}/tests/terrace_readout.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(terrace_readout PROPERTIES TIMEOUT 300)

    # J-178: Plasma's preset library: folder clicks (any depth) filter the list, presets select / open.
    add_test(NAME j178_plasma_library
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/j178_plasma_library
                     -P ${CMAKE_SOURCE_DIR}/tests/j178_plasma_library.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j178_plasma_library PROPERTIES TIMEOUT 300)

    # K-397: Plasma's user preset folder (subfolder banks, .plasmapreset/.json, double-click open).
    add_test(NAME k397_plasma_user_folder_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k397_plasma_user_folder_app
                     -P ${CMAKE_SOURCE_DIR}/tests/k397_plasma_user_folder_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k397_plasma_user_folder_app PROPERTIES TIMEOUT 300)

    # J-202: every page and view of Plasma's editor renders at 100 % and 150 % (no assert, no
    # overlapping text in Plasma's own layout check).
    add_test(NAME j202_plasma_pages
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/j202_plasma_pages
                     -P ${CMAKE_SOURCE_DIR}/tests/j202_plasma_pages.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j202_plasma_pages PROPERTIES TIMEOUT 600)
    # Plasma's editor: every parameter has a control; no overlapping text at 60 / 75 / 100 %, at
    # 1440x900 and 1920x1080, dark and light.
    add_test(NAME k164_plasma_editor
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DCLI=$<TARGET_FILE:gridline> -DOUT=${CMAKE_BINARY_DIR}/k164_plasma_editor
                     -P ${CMAKE_SOURCE_DIR}/tests/k164_plasma_editor.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k164_plasma_editor PROPERTIES TIMEOUT 2700)
    # Plasma's Patch view: every node and connection action is one undo step; Undo and Redo.
    add_test(NAME k164_plasma_patch_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k164_plasma_patch_app
                     -P ${CMAKE_SOURCE_DIR}/tests/k164_plasma_patch_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k164_plasma_patch_app PROPERTIES TIMEOUT 300)
    # K-216: Plasma's keyboard drawer opens from its Keyboard button and from Alt+K, with the editor
    # reduced (its lower rows laid out past the screen) and at 100 %.
    # 0.8.0: Plasma's editor: the wheel never swaps a layer's engine; a filter-graph drag is one undo step; a
    # dial on every page drags, resets on a double click, opens its menu and undoes; a dial turned in the
    # editor reaches the other collaborator.
    foreach(_c080 wheel filterdrag collab)
      add_test(NAME c080_plasma_touchup_${_c080}_app
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/c080_plasma_touchup_${_c080}_app -DPART=${_c080}
                       -P ${CMAKE_SOURCE_DIR}/tests/c080_plasma_touchup_app.cmake)
      set_tests_properties(c080_plasma_touchup_${_c080}_app PROPERTIES TIMEOUT 600)
    endforeach()
    # page|parameter|factory sound (Links needs one with links)
    foreach(_c080p "stage|71|" "synth|369|" "allsettings|76|" "effects|20|" "links|705|Wobble Bass" "play|37|" "setup|28|" "patch|0|")
      string(REPLACE "|" ";" _c080l "${_c080p}")
      list(GET _c080l 0 _c080v)
      list(GET _c080l 1 _c080k)
      list(LENGTH _c080l _c080n)
      set(_c080s "")
      if(_c080n GREATER 2)
        list(GET _c080l 2 _c080s)
      endif()
      add_test(NAME c080_plasma_page_${_c080v}_app
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/c080_plasma_page_${_c080v}_app -DPART=page_${_c080v}
                       -DVIEW=${_c080v} -DK=${_c080k} "-DPRESET=${_c080s}" -P ${CMAKE_SOURCE_DIR}/tests/c080_plasma_touchup_app.cmake)
      set_tests_properties(c080_plasma_page_${_c080v}_app PROPERTIES TIMEOUT 300)
    endforeach()
    # K-219: the drawer over the editor, one test per window size, editor size or popped-out window
    # (all of it in one test ran past its time limit on shared Linux CI runners).
    add_test(NAME k216_plasma_drawer_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k216_plasma_drawer_app -DPART=open
                     -P ${CMAKE_SOURCE_DIR}/tests/k216_plasma_drawer_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k216_plasma_drawer_app PROPERTIES TIMEOUT 300)
    foreach(_k219 "1440x900:0:" "1280x800:0:" "1920x1080:0.5:" "1920x1080:0.67:" "1920x1080:0.75:" "1920x1080:1:" "2560x1600:1.5:" "1920x1080:1:detach")
      string(REGEX REPLACE "[:.]+" "_" _k219n "${_k219}")
      string(REGEX REPLACE "_$" "" _k219n "${_k219n}")
      add_test(NAME k219_plasma_drawer_${_k219n}_app
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k219_plasma_drawer_${_k219n}_app
                       -DPART=${_k219} -P ${CMAKE_SOURCE_DIR}/tests/k216_plasma_drawer_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(k219_plasma_drawer_${_k219n}_app PROPERTIES TIMEOUT 300)
    endforeach()
    # K-223: Plasma opens at its full size on a 1920 x 1080 screen, reduced to fit on smaller ones.
    add_test(NAME k223_plasma_fullsize_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k223_plasma_fullsize_app
                     -P ${CMAKE_SOURCE_DIR}/tests/k223_plasma_fullsize_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k223_plasma_fullsize_app PROPERTIES TIMEOUT 300)
    # A press with any mouse button anywhere on a floating window brings it to the front; a drop
    # on a window under others still lands.
    add_test(NAME k221_focus_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k221_focus_app -P ${CMAKE_SOURCE_DIR}/tests/k221_focus_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k221_focus_app PROPERTIES TIMEOUT 600)
    # The piano roll's chord stamp button: the picker, a stamped chord as one undo step, Esc.
    add_test(NAME k221_stamp_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DSRC=${CMAKE_SOURCE_DIR} -DOUT=${CMAKE_BINARY_DIR}/k221_stamp_app -P ${CMAKE_SOURCE_DIR}/tests/k221_stamp_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k221_stamp_app PROPERTIES TIMEOUT 300)
    # The browser's Collapse all folders button.
    add_test(NAME k221_collapse_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DSRC=${CMAKE_SOURCE_DIR}
                     -DOUT=${CMAKE_BINARY_DIR}/k221_collapse_app -P ${CMAKE_SOURCE_DIR}/tests/k221_collapse_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k221_collapse_app PROPERTIES TIMEOUT 300)
    # Plasma's theme button and the app's own switch with Plasma open: a live switch both ways gives
    # the colours of a fresh start in that mode.
    add_test(NAME k164_plasma_theme_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k164_plasma_theme_app
                     -P ${CMAKE_SOURCE_DIR}/tests/k164_plasma_theme_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k164_plasma_theme_app PROPERTIES TIMEOUT 900)
    # K-170: Voltage In / Voltage Out editors (inset and overlap audit) and the calibration window.
    add_test(NAME k170_cv_editors_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k170_cv_editors
                     -P ${CMAKE_SOURCE_DIR}/tests/k170_cv_editors_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k170_cv_editors_app PROPERTIES TIMEOUT 600)

    # K-42: a zipped project on a "web drive" in the real app: frames keep coming while it reads,
    # nothing lands on the drive, the second open needs no read, offline opens the last copy, the
    # recent list survives a drive that has gone.
    add_test(NAME k42_web_drive_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DSOUNDS=${CMAKE_SOURCE_DIR}/assets/sounds -DOUT=${CMAKE_BINARY_DIR}/k42_web_drive
                     -P ${CMAKE_SOURCE_DIR}/tests/k42_web_drive_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k42_web_drive_app PROPERTIES TIMEOUT 300)

    # K-45: every zip unpacks into the cache, a closed local project's copy goes, a drive's stays, the
    # startup sweep, and the Clear cache control in Settings > Files.
    add_test(NAME k45_cache_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DSOUNDS=${CMAKE_SOURCE_DIR}/assets/sounds -DOUT=${CMAKE_BINARY_DIR}/k45_cache
                     -P ${CMAKE_SOURCE_DIR}/tests/k45_cache_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k45_cache_app PROPERTIES TIMEOUT 300)

    # The Open / Save dialog in the app: places, drives, sorting, a typed path with Tab, favourites
    # kept, keyboard, the remembered folder, and a file accepted in a scratch folder; the layout fits
    # at 1280x800 and 1440x900.
    add_test(NAME k213_file_dialog_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k213_file_dialog
                     -P ${CMAKE_SOURCE_DIR}/tests/k213_file_dialog_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k213_file_dialog_app PROPERTIES TIMEOUT 300)
    # The dialog's path bar: each part sized in the font its label is drawn in (the current folder's
    # in bold), the whole label inside it, at 100, 150 and 200 % interface scale.
    add_test(NAME k280_path_bar_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k280_path_bar
                     -P ${CMAKE_SOURCE_DIR}/tests/k280_path_bar_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k280_path_bar_app PROPERTIES TIMEOUT 300)

    # J-167: opening a slow project through File > Open: the dialog closes at once, frames keep
    # coming, the loading window shows progress and the log, input is blocked, Esc cancels back to
    # the open project exactly; a finished load keeps its warnings on a card; a corrupt file says why.
    add_test(NAME j167_project_load_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DSOUNDS=${CMAKE_SOURCE_DIR}/assets/sounds -DOUT=${CMAKE_BINARY_DIR}/j167_project_load
                     -P ${CMAKE_SOURCE_DIR}/tests/j167_project_load.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j167_project_load_app PROPERTIES TIMEOUT 300)

    # J-105: Convolver EQ / IR envelope point editing at 100 / 200 % (SDL drags): click adds one point, no painting, undo per gesture, save + load.
    add_test(NAME j105_conv_points
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/j105_conv_points
                     -P ${CMAKE_SOURCE_DIR}/tests/j105_conv_points.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j105_conv_points PROPERTIES TIMEOUT 600)

    # J-97: browser / external drops onto channel rack rows replace their content (routing, steps, notes kept), insert between rows, undo.
    add_test(NAME j97_rack_drop
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/j97_rack_drop -P ${CMAKE_SOURCE_DIR}/tests/j97_rack_drop.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j97_rack_drop PROPERTIES TIMEOUT 300)

    # J-173: automation clips in a pattern: the curves on the pattern's playlist clips (a
    # double-click opens one in the editor), the channel rack's clip rows, the view setting.
    add_test(NAME j173_pattern_auto_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/j173_pattern_auto_app -P ${CMAKE_SOURCE_DIR}/tests/j173_pattern_auto_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j173_pattern_auto_app PROPERTIES TIMEOUT 300)
    # K-173: the separator between the rack's channel rows and its automation rows: place, gap,
    # caption, hits, a channel dropped on it, display groups, graph editor, themes, scale, looks, layouts.
    add_test(NAME k173_rack_separator_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k173_rack_separator -P ${CMAKE_SOURCE_DIR}/tests/k173_rack_separator_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k173_rack_separator_app PROPERTIES TIMEOUT 600)
    # Channel rack folder groups: the "Add to group" button, naming/colouring a new group, nesting the
    # selected instruments and expanding/collapsing the folder without touching playback or edits.
    add_test(NAME rack_groups_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/rack_groups_app -P ${CMAKE_SOURCE_DIR}/tests/rack_groups_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(rack_groups_app PROPERTIES TIMEOUT 300)
    # Channel rack group bus: Ctrl+L routes a group through its own mixer bus (members keep their
    # inserts, master send replaced by bus send) and the mixer can expand the bus nested.
    add_test(NAME rack_group_bus_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/rack_group_bus_app -P ${CMAKE_SOURCE_DIR}/tests/rack_group_bus_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(rack_group_bus_app PROPERTIES TIMEOUT 300)
    add_test(NAME rack_group_bus_send_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/rack_group_bus_send_app -P ${CMAKE_SOURCE_DIR}/tests/rack_group_bus_send_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(rack_group_bus_send_app PROPERTIES TIMEOUT 300)

    # K-172: the button language (primary / toggle on / pressed) in every control style and both
    # themes, read from the dev gallery's pixels.
    add_test(NAME k172_button_language_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k172_button_language_app
                     -P ${CMAKE_SOURCE_DIR}/tests/k172_button_language_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k172_button_language_app PROPERTIES TIMEOUT 300)

    # K-171: the piano roll's automation lane: erase, box select + Delete, move, copy / paste, a linear
    # line, simplify, the resizable lane and its draw-curve chip.
    add_test(NAME k171_auto_lane_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k171_auto_lane_app -P ${CMAKE_SOURCE_DIR}/tests/k171_auto_lane_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k171_auto_lane_app PROPERTIES TIMEOUT 300)

    # The channel rack's graph editor shows the piano roll's pattern automation lane: paint,
    # box select + Delete, the stepped / linear / smooth draw curve and the curve chip's menu,
    # while the piano roll draws the same lane.
    add_test(NAME rack_graph_auto_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/rack_graph_auto_app -P ${CMAKE_SOURCE_DIR}/tests/rack_graph_auto_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(rack_graph_auto_app PROPERTIES TIMEOUT 300)

    # K-202: the automation clip editor's draw-curve chooser (shared with the piano roll's lane,
    # remembered) and its menu's "set the selected points to".
    add_test(NAME k202_auto_draw_curve_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k202_auto_draw_curve_app -P ${CMAKE_SOURCE_DIR}/tests/k202_auto_draw_curve_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k202_auto_draw_curve_app PROPERTIES TIMEOUT 300)

    # Issue 58: "Create automation clip" from a channel rack knob's menu keeps the app running
    # (the whole-song edit copied every container; the rack read its freed pattern and channel).
    add_test(NAME issue58_rack_auto_clip_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/issue58_rack_auto_clip_app -P ${CMAKE_SOURCE_DIR}/tests/issue58_rack_auto_clip_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(issue58_rack_auto_clip_app PROPERTIES TIMEOUT 300)
    # Issue 58 follow-up: "Move to the playlist" from a rack automation row (a whole-song edit) keeps the
    # app running; the rows read the pattern they held after it was replaced.
    add_test(NAME issue58_lane_to_playlist_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/issue58_lane_to_playlist_app -P ${CMAKE_SOURCE_DIR}/tests/issue58_lane_to_playlist_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(issue58_lane_to_playlist_app PROPERTIES TIMEOUT 300)

    # K-0: "Make unique" from a playlist clip's menu on a pattern with piano roll notes keeps the app
    # running (a GitHub issue: the menu read the replaced song's pattern).
    add_test(NAME k0_make_unique_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k0_make_unique_app -P ${CMAKE_SOURCE_DIR}/tests/k0_make_unique_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k0_make_unique_app PROPERTIES TIMEOUT 300)

    # K-20: Shift+click in the piano roll draws a note and the drag sets its length.
    add_test(NAME k20_shift_draw
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k20_shift_draw -P ${CMAKE_SOURCE_DIR}/tests/k20_shift_draw.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k20_shift_draw PROPERTIES TIMEOUT 300)

    # K-21: a glissando on the piano roll's keyboard sounds and lights one key at a time.
    add_test(NAME k21_key_gliss
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k21_key_gliss -P ${CMAKE_SOURCE_DIR}/tests/k21_key_gliss.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k21_key_gliss PROPERTIES TIMEOUT 300)
    # The instrument editors' keyboards glide the same way: a drag plays the key under the pointer, one at a time.
    # One test per editor (the nine in one test ran past its time limit on shared Linux CI runners).
    foreach(_glide gl.matrixfm gl.twinva gl.fmduo gl.warmsynth gl.slicer gl.tracker gl.multisampler gl.scratch gl.hat gl.kick gl.snare gl.clap)
      string(REPLACE "gl." "" _gliden "${_glide}")
      add_test(NAME key_glide_${_gliden}_app
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/key_glide_${_gliden}_app -DONLY=${_glide}
                       -P ${CMAKE_SOURCE_DIR}/tests/key_glide_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(key_glide_${_gliden}_app PROPERTIES TIMEOUT 300)
    endforeach()
    # Cloning a pattern from the pattern list's menu, 40 times, then undoing it all (a crash report).
    add_test(NAME pattern_clone_menu_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/pattern_clone_menu_app -P ${CMAKE_SOURCE_DIR}/tests/pattern_clone_menu_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(pattern_clone_menu_app PROPERTIES TIMEOUT 600)

    # K-25: the pitch bend tool: N turns it on, a drag bends one note, the line stays drawn (dimmed) on the pencil.
    add_test(NAME k25_pitch_bend_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k25_pitch_bend_app -P ${CMAKE_SOURCE_DIR}/tests/k25_pitch_bend_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k25_pitch_bend_app PROPERTIES TIMEOUT 300)
    # K-262: the Vibrato tool in the four layouts: a drag up gives one note its depth in one undo step.
    add_test(NAME k262_vibrato_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k262_vibrato_app -P ${CMAKE_SOURCE_DIR}/tests/k262_vibrato_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k262_vibrato_app PROPERTIES TIMEOUT 600)
    # K-254: render MIDI to audio in the four layouts: a row into a slicer, the sheet, a pattern into an audio clip.
    add_test(NAME k254_render_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k254_render_app -P ${CMAKE_SOURCE_DIR}/tests/k254_render_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k254_render_app PROPERTIES TIMEOUT 900)
    # K-22: the hat's rack steps in the piano roll: looking changes nothing, a drag moves them into
    # the notes in one undo step, undo restores the rack row.
    add_test(NAME k22_steps_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k22_steps_app -P ${CMAKE_SOURCE_DIR}/tests/k22_steps_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k22_steps_app PROPERTIES TIMEOUT 300)
    # K-28: bend points follow the piano roll's snap (1/4 step, Line, None; Alt inverts), the curve ring, Alt+right-click.
    add_test(NAME k28_bend_snap_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k28_bend_snap_app -P ${CMAKE_SOURCE_DIR}/tests/k28_bend_snap_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k28_bend_snap_app PROPERTIES TIMEOUT 300)
    # K-39: every failure forced in the real app, judged by the report it wrote; recovery; the pop-up process.
    # (POSIX only: it expects signal names and the forked rescue copy. Windows has the units and the probe.)
    if(UNIX)
      add_test(NAME k39_crash_app
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                       -DOUT=${CMAKE_BINARY_DIR}/k39_crash_app -P ${CMAKE_SOURCE_DIR}/tests/k39_crash_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(k39_crash_app PROPERTIES TIMEOUT 400)
    endif()
    # K-47: the exports off the interface thread, the clipboard and the cache, a lost OpenGL context.
    # K-133: on every platform (it needs no signals and no fork: the graphics report, the recovery
    # copy and the pop-up go the same way on Windows).
    add_test(NAME k47_exports_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DSOUNDS=${CMAKE_SOURCE_DIR}/assets/sounds -DOUT=${CMAKE_BINARY_DIR}/k47_exports -P ${CMAKE_SOURCE_DIR}/tests/k47_exports_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k47_exports_app PROPERTIES TIMEOUT 400)
    # 0.7.8: every progress window (saving, opening, export, render, download, ...) keeps one size
    # and place through 0..100% and any names, in all four layouts and at 2x.
    add_test(NAME progsize_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/progsize -P ${CMAKE_SOURCE_DIR}/tests/progsize_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(progsize_app PROPERTIES TIMEOUT 900)
    # K-133: a lost OpenGL context at the splash and in the crash pop-up; plugin interfaces opened
    # again after a reset; project bones over an earlier export; a render worker that stops moving on;
    # a Track Receipt that fails.
    add_test(NAME k133_recovery_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DCLAP=${GRIDLINE_CLAP_TESTPLUG} -DOUT=${CMAKE_BINARY_DIR}/k133_recovery_app -P ${CMAKE_SOURCE_DIR}/tests/k133_recovery_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k133_recovery_app PROPERTIES TIMEOUT 400)
    # Track Receipt: Calculate reads each Tracklib sample's song page for its licence in the
    # background (a stand-in site, never the network), caches it, and skips it when turned off.
    add_test(NAME k458_tracklib_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DTOOL=$<TARGET_FILE:gridline_test_tracklib_lookup>
                     -DOUT=${CMAKE_BINARY_DIR}/k458_tracklib_app -P ${CMAKE_SOURCE_DIR}/tests/k458_tracklib_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k458_tracklib_app PROPERTIES TIMEOUT 600)
    # GitHub issue #50: the main window opens at the size and state it was left at (layout.ini [Main]).
    add_test(NAME main_window_restore_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/main_window_restore_app -P ${CMAKE_SOURCE_DIR}/tests/main_window_restore_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(main_window_restore_app PROPERTIES TIMEOUT 300 SKIP_REGULAR_EXPRESSION "SKIP: ")
    # GitHub issue #52: keys and typed text that name no window work from the first frames.
    add_test(NAME key_focus_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/key_focus_app -P ${CMAKE_SOURCE_DIR}/tests/key_focus_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(key_focus_app PROPERTIES TIMEOUT 300)
    # GitHub issues #47 and #7: two instances of the same plugin keep their own windows open; a drag
    # in a plugin's own interface reaches it whole.
    add_test(NAME plugin_window_pair_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DCLAP=${GRIDLINE_CLAP_TESTPLUG} -DVST3=${GRIDLINE_TESTPLUG_BUNDLE} -DOUT=${CMAKE_BINARY_DIR}/plugin_window_pair_app
                     -P ${CMAKE_SOURCE_DIR}/tests/plugin_window_pair_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(plugin_window_pair_app PROPERTIES TIMEOUT 300 SKIP_REGULAR_EXPRESSION "SKIP: ")
    # 0.7.8: an installed effect shows loading (never failed) on its way, menus and notices are in
    # front of plugin windows, and a moved effect keeps its instance and window.
    add_test(NAME plugin_fixes_078_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DCLAP=${GRIDLINE_CLAP_TESTPLUG} -DOUT=${CMAKE_BINARY_DIR}/plugin_fixes_078_app
                     -P ${CMAKE_SOURCE_DIR}/tests/plugin_fixes_078_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(plugin_fixes_078_app PROPERTIES TIMEOUT 300 SKIP_REGULAR_EXPRESSION "SKIP: ")
    # Quiet windows: a test run's real plugin windows (CLAP and VST3 test synths, the sandbox's own
    # window) are made, shown and get the keys inside the app, but never show on a display and the
    # app never becomes the active app.
    add_test(NAME quiet_windows_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DCLAP=${GRIDLINE_CLAP_TESTPLUG} -DVST3=${GRIDLINE_TESTPLUG_BUNDLE} -DOUT=${CMAKE_BINARY_DIR}/quiet_windows_app
                     -P ${CMAKE_SOURCE_DIR}/tests/quiet_windows_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(quiet_windows_app PROPERTIES TIMEOUT 300 SKIP_REGULAR_EXPRESSION "SKIP: ")
    # 0.7.8: installed plugins' interfaces inside Gridline (open, hide under a dialog, close and
    # open again, a window of its own and back, popped out and back, keys), and the setting's
    # "In their own windows" as before.
    add_test(NAME plugin_dock_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DCLAP=${GRIDLINE_CLAP_TESTPLUG} -DOUT=${CMAKE_BINARY_DIR}/plugin_dock_app
                     -P ${CMAKE_SOURCE_DIR}/tests/plugin_dock_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(plugin_dock_app PROPERTIES TIMEOUT 400 SKIP_REGULAR_EXPRESSION "SKIP: ")
    # Plugin windows under stress: an interface that loops on resizes, one whose thread is busy, slow
    # to open or never back (in the sandbox: no frame waits, shown as not responding, stopped at last),
    # quick opens and closes with the sandbox on and off, in every layout and the Light theme.
    add_test(NAME plugin_freeze_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DCLAP=${GRIDLINE_CLAP_TESTPLUG} -DOUT=${CMAKE_BINARY_DIR}/plugin_freeze_app
                     -P ${CMAKE_SOURCE_DIR}/tests/plugin_freeze_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(plugin_freeze_app PROPERTIES TIMEOUT 900 SKIP_REGULAR_EXPRESSION "SKIP: ")
    if(UNIX)
      # K-75: a Chromebook's Linux environment (audio defaults of a new installation, a saved choice
      # wins) and OpenGL capped at 2.1 / 3.0 under Mesa (virtual GPUs).
      add_test(NAME k75_chromeos_app
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k75_chromeos_app
                       -P ${CMAKE_SOURCE_DIR}/tests/k75_chromeos_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(k75_chromeos_app PROPERTIES TIMEOUT 300)
      # K-71: a Rescan of a slow folder over a large plugin cache never holds up a frame (POSIX: symlink loops).
      add_test(NAME k71_scan_app
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                       -DOUT=${CMAKE_BINARY_DIR}/k71_scan_app -P ${CMAKE_SOURCE_DIR}/tests/k71_scan_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(k71_scan_app PROPERTIES TIMEOUT 300)
      # K-73: the first scan of 1836 fake plugins (VST3, VST2, CLAP; hung, crashed, slow, shells) with the plugin
      # manager and the browser's full list open: every frame stays short, the scan ends by itself.
      add_test(NAME k73_scan_stress_app
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DSCANNER=$<TARGET_FILE:gridline_fake_plugin_scanner>
                       -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json -DOUT=${CMAKE_BINARY_DIR}/k73_scan_stress_app
                       -P ${CMAKE_SOURCE_DIR}/tests/k73_scan_stress_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(k73_scan_stress_app PROPERTIES TIMEOUT 900)
    endif()
    # K-48: the top bar's tap tempo button: real clicks, tempo follows, one undo step a run, a pause starts over, one tapper, every width.
    add_test(NAME k48_tap_tempo_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k48_tap_tempo_app -P ${CMAKE_SOURCE_DIR}/tests/k48_tap_tempo_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k48_tap_tempo_app PROPERTIES TIMEOUT 400)
    # K-29: double-click a point removes only it, a glide or its ring straightens, the note resets its line; one undo step each, chords too.
    add_test(NAME k29_bend_dblclick_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k29_bend_dblclick_app -P ${CMAKE_SOURCE_DIR}/tests/k29_bend_dblclick_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k29_bend_dblclick_app PROPERTIES TIMEOUT 300)
    # Script window: a slow drag on an integer knob moves it; a double-click goes back to the script's value.
    add_test(NAME script_knob_drag_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/script_knob_drag_app -P ${CMAKE_SOURCE_DIR}/tests/script_knob_drag_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(script_knob_drag_app PROPERTIES TIMEOUT 300)
    # Every knob of the piano roll tools and of one window of each other kind follows a slow drag, a fine drag and a double-click
    # (three parts that run side by side: the note tools, the step tools with the wheel / type-in / undo checks and the
    # channel pages, the other windows).
    foreach(part "tools|quantize,chop,strum,arp,flam,articulate,randomize,lfo,levels,limit,riff,props"
                 "pages|fill,randsteps,extra,chanmisc,chanenv" "windows|mixer,autolfo,plugin,rack")
      string(REPLACE "|" ";" part "${part}")
      list(GET part 0 tag)
      list(GET part 1 only)
      add_test(NAME knob_drag_${tag}_app
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                       -DOUT=${CMAKE_BINARY_DIR}/knob_drag_${tag}_app "-DONLY=${only}" -P ${CMAKE_SOURCE_DIR}/tests/knob_drag_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(knob_drag_${tag}_app PROPERTIES TIMEOUT 1800)
    endforeach()

    # The typing keyboard goes by where keys sit: other layouts play the same notes.
    add_test(NAME typing_key_positions_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/typing_key_positions_app -P ${CMAKE_SOURCE_DIR}/tests/typing_key_positions_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(typing_key_positions_app PROPERTIES TIMEOUT 120)
    # K-113: the typing keyboard's layout choice: Standard by default, names per layout, kept after a quit.
    add_test(NAME typing_layout_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/typing_layout_app -P ${CMAKE_SOURCE_DIR}/tests/typing_layout_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(typing_layout_app PROPERTIES TIMEOUT 300)
    # GitHub #79: My keys say: shortcuts named by the printed key that runs them; the / key on Dvorak.
    add_test(NAME keycaps_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/keycaps_app -P ${CMAKE_SOURCE_DIR}/tests/keycaps_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(keycaps_app PROPERTIES TIMEOUT 300)
    set_property(TEST keycaps_app APPEND PROPERTY ENVIRONMENT GRIDLINE_DEV_KEY_TEXT=1)  # K-452: text notation
    # K-226: recording notes in the app: the record options kept after a quit; typed keys while recording.
    add_test(NAME k226_record_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k226_record_app -P ${CMAKE_SOURCE_DIR}/tests/k226_record_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k226_record_app PROPERTIES TIMEOUT 400)
    # K-123 core B in the app: take ratings, solo and audition; the input filter; Recover; channel arming.
    foreach(row takes filter recover arm)
      add_test(NAME k123_core_b_${row}_app
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                       -DOUT=${CMAKE_BINARY_DIR}/k123_core_b_${row}_app -DROW=${row} -P ${CMAKE_SOURCE_DIR}/tests/k123_core_b_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(k123_core_b_${row}_app PROPERTIES TIMEOUT 400)
    endforeach()
    # K-123 core A (0.7.7) in the app: quick punch, capture while armed, start on the first sound, the loopback
    # latency check, and the Record window in every layout.
    foreach(row quick recover startnote latency layouts)
      add_test(NAME k123_core_a_${row}_app
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app>
                       -DOUT=${CMAKE_BINARY_DIR}/k123_core_a_${row}_app -DROW=${row} -P ${CMAKE_SOURCE_DIR}/tests/k123_core_a_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(k123_core_a_${row}_app PROPERTIES TIMEOUT 400)
    endforeach()
    # The typing keyboard when Gridline starts: as it was left by default, or always on or off.
    add_test(NAME typing_start_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/typing_start_app -P ${CMAKE_SOURCE_DIR}/tests/typing_start_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(typing_start_app PROPERTIES TIMEOUT 300)
    # The typing keyboard keeps its octave over a long random session of real key events.
    add_test(NAME typing_octave_session_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/typing_octave_session_app -P ${CMAKE_SOURCE_DIR}/tests/typing_octave_session_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(typing_octave_session_app PROPERTIES TIMEOUT 900)
    # GitHub #42: presets picked, instruments switched and plugin windows in front never move the
    # typing keyboard's octave or the notes its keys play, in every layout (the Tracker's own count).
    add_test(NAME typing_octave_presets_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DCLI=$<TARGET_FILE:gridline> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/typing_octave_presets_app -P ${CMAKE_SOURCE_DIR}/tests/typing_octave_presets_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(typing_octave_presets_app PROPERTIES TIMEOUT 600)
    # GitHub #88: a held note key is one note-on and one note-off whatever the key repeats, in every layout.
    add_test(NAME gh88_key_repeat_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/gh88_key_repeat_app -P ${CMAKE_SOURCE_DIR}/tests/gh88_key_repeat_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(gh88_key_repeat_app PROPERTIES TIMEOUT 600)
    # GitHub #89: Arm arms the track, opens the default input when none is chosen, and the track records, in every layout.
    add_test(NAME gh89_arm_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/gh89_arm_app -P ${CMAKE_SOURCE_DIR}/tests/gh89_arm_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(gh89_arm_app PROPERTIES TIMEOUT 600)
    # GitHub #92: "Stop returns to the set position" does what its box says in every layout (Smooth: its own box).
    add_test(NAME gh92_stop_return_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/gh92_stop_return_app -P ${CMAKE_SOURCE_DIR}/tests/gh92_stop_return_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(gh92_stop_return_app PROPERTIES TIMEOUT 600)
    # GitHub #92 (follow-up): a hosted effect switching to a second of latency while playing is compensated
    # within a few frames in every layout, with its window open and closed.
    add_test(NAME gh92_live_latency_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DVST3=${GRIDLINE_TESTPLUG_BUNDLE} -DOUT=${CMAKE_BINARY_DIR}/gh92_live_latency_app
                     -P ${CMAKE_SOURCE_DIR}/tests/gh92_live_latency_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(gh92_live_latency_app PROPERTIES TIMEOUT 600)

    # A click on an off-grid clip or note changes nothing; a drag moves it by whole grid steps, keeping its offset.
    add_test(NAME drag_keeps_offset_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/drag_keeps_offset_app -P ${CMAKE_SOURCE_DIR}/tests/drag_keeps_offset_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(drag_keeps_offset_app PROPERTIES TIMEOUT 240)

    # FRZ-1118: a project on a network drive that stops answering (a named pipe for its instrument):
    # edits build the program without the interface ever waiting for the drive.
    add_test(NAME frz1118_remote_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/frz1118_remote_app -P ${CMAKE_SOURCE_DIR}/tests/frz1118_remote_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(frz1118_remote_app PROPERTIES TIMEOUT 180)
    # 0.7.8: a narrow instrument editor sits in the middle of its channel window.
    add_test(NAME k078_plugin_centre_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k078_plugin_centre_app -P ${CMAKE_SOURCE_DIR}/tests/k078_plugin_centre_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k078_plugin_centre_app PROPERTIES TIMEOUT 200)
    # K-442: at 200% on a 1440 x 900 point screen every dialog lies inside the work area and its
    # buttons are visible (Render's Cancel and Start were cut off).
    add_test(NAME k442_dialog_fit_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k442_dialog_fit_app
                     -P ${CMAKE_SOURCE_DIR}/tests/k442_dialog_fit_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k442_dialog_fit_app PROPERTIES TIMEOUT 600)
    # 0.7.8: the SFZ view and the image synth's editor on a stalled share hold no frame.
    add_test(NAME k078_frz_editors_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k078_frz_editors_app -P ${CMAKE_SOURCE_DIR}/tests/k078_frz_editors_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k078_frz_editors_app PROPERTIES TIMEOUT 240)

    # K-114 / K-82: a plain edge drag extends a clip, Ctrl (Cmd) + drag loops it (read live); a clip
    # dragged past the song's start lands on the beat.
    add_test(NAME k114_clip_loop_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k114_clip_loop_app -P ${CMAKE_SOURCE_DIR}/tests/k114_clip_loop_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k114_clip_loop_app PROPERTIES TIMEOUT 300)

    # K-140: Ctrl (Cmd) + edge drag of a cut clip loops the part it showed; back at the cut point it is
    # the clip it was; the loop badge shows only where a loop-key drag loops.
    add_test(NAME k140_cut_loop_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k140_cut_loop_app -P ${CMAKE_SOURCE_DIR}/tests/k140_cut_loop_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k140_cut_loop_app PROPERTIES TIMEOUT 300)

    # Swing presets: the rack's preset chip and menu, a preset in one undo step, the Groove editor's lanes.
    add_test(NAME k151_swing_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k151_swing_app -P ${CMAKE_SOURCE_DIR}/tests/k151_swing_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k151_swing_app PROPERTIES TIMEOUT 400)

    # Deleting a mixer track, channel, playlist track or pattern in the middle of its list from its menu.
    add_test(NAME k156_delete_middle_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k156_delete_middle_app -P ${CMAKE_SOURCE_DIR}/tests/k156_delete_middle_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k156_delete_middle_app PROPERTIES TIMEOUT 400)

    # 0.7.9 Track 6: K-413, K-414, K-422, K-423, K-424, K-425 quiet app verification.
    add_test(NAME k079_piano_channel_clips_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k079_piano_channel_clips_app -P ${CMAKE_SOURCE_DIR}/tests/k079_piano_channel_clips_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k079_piano_channel_clips_app PROPERTIES TIMEOUT 300)

    # A right-click on overlapping notes deletes only the top one, held or with a slight slip.
    add_test(NAME piano_erase_overlap
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/piano_erase_overlap -P ${CMAKE_SOURCE_DIR}/tests/piano_erase_overlap.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(piano_erase_overlap PROPERTIES TIMEOUT 300)

    # The hovered key on the piano roll's keyboard has exactly the accent chosen in Settings.
    add_test(NAME piano_key_accent_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/piano_key_accent_app -P ${CMAKE_SOURCE_DIR}/tests/piano_key_accent_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(piano_key_accent_app PROPERTIES TIMEOUT 300)

    # J-113: detached windows kept across runs and recovered, Space and the typing keyboard from a
    # detached window, focus moving between Gridline's windows keeping held keys, J-97 drops into a
    # detached channel rack, dialogs over it (J-116: detaching, docking back, live resize: j116_detach_app).
    add_test(NAME j113_detach_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/j113_detach -P ${CMAKE_SOURCE_DIR}/tests/j113_detach.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j113_detach_app PROPERTIES TIMEOUT 300 SKIP_REGULAR_EXPRESSION "SKIP: ")

    # J-116 (replaces J-114's detach on drop): only the pop-out button detaches (a panel dragged past
    # the edge and released outside stays inside); moved / resized by the OS, never docked by being
    # moved (OS title bar or its own); docked back by the dock-back button, its OS close button and
    # "Bring all windows back"; live resize draws one frame per size step at the new size (SDL's
    # event watch from a blocked pump); fixed-size editors; the setting off.
    add_test(NAME j116_detach_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/j116_detach -P ${CMAKE_SOURCE_DIR}/tests/j116_detach.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j116_detach_app PROPERTIES TIMEOUT 300 SKIP_REGULAR_EXPRESSION "SKIP: ")

    # Plugin editors: Ctrl+Z / Ctrl+Shift+Z / Ctrl+Y / Cmd+Z undo and redo knob drags, wheel turns and
    # drawn shapes (plugin data) as one step per gesture, in the main window and in a detached plugin window.
    # K-7: Junction's map in the real app: wiring, moving, deleting, zooming, undo per edit, both
    # themes, interface scales 100 % and 200 %.
    add_test(NAME k7_junction_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k7_junction_app -P ${CMAKE_SOURCE_DIR}/tests/k7_junction_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k7_junction_app PROPERTIES TIMEOUT 300)

    # K-7: an installed plugin inside a Junction: its own interface opens, an edit there comes
    # back as an edit of the song, undo restores it in the plugin (the in-tree test plugin).
    add_test(NAME k7_junction_hosted_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DCLAP=${GRIDLINE_CLAP_TESTPLUG} -DOUT=${CMAKE_BINARY_DIR}/k7_junction_hosted_app -P ${CMAKE_SOURCE_DIR}/tests/k7_junction_hosted_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k7_junction_hosted_app PROPERTIES TIMEOUT 120 SKIP_REGULAR_EXPRESSION "SKIP: ")

    # An export of a project with an installed plugin leaves the window alive, and Cancel and quit work.
    add_test(NAME k38_export_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DCLAP=${GRIDLINE_CLAP_TESTPLUG} -DOUT=${CMAKE_BINARY_DIR}/k38_export_app -P ${CMAKE_SOURCE_DIR}/tests/k38_export_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k38_export_app PROPERTIES TIMEOUT 420)

    # A seeded stress run (src/app/DevStress.h): rapid edits, undo, add and remove, play, render while editing.
    add_test(NAME k38_stress_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k38_stress_app -P ${CMAKE_SOURCE_DIR}/tests/k38_stress_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k38_stress_app PROPERTIES TIMEOUT 300)

    # K-37: a bridged plugin's interface that never closes does not stop the app.
    add_test(NAME k37_bridged_close_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DCLAP=${GRIDLINE_CLAP_TESTPLUG} -DOUT=${CMAKE_BINARY_DIR}/k37_bridged_close_app -P ${CMAKE_SOURCE_DIR}/tests/k37_bridged_close_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k37_bridged_close_app PROPERTIES TIMEOUT 200 SKIP_REGULAR_EXPRESSION "SKIP: ")

    add_test(NAME plugin_undo_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/plugin_undo_app -P ${CMAKE_SOURCE_DIR}/tests/plugin_undo_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(plugin_undo_app PROPERTIES TIMEOUT 300 SKIP_REGULAR_EXPRESSION "SKIP: ")
    # K-452 / K-463: undo with a plugin window focused, in all four layouts with their own key sets
    add_test(NAME k452_layout_undo_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k452_layout_undo_app -P ${CMAKE_SOURCE_DIR}/tests/k452_layout_undo_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k452_layout_undo_app PROPERTIES TIMEOUT 400)

    # K-40: Crest's editor as drawn: no overlaps, knobs and controls on their rows and columns, no
    # clipped text, in every view, band, mode and engine, at interface scales 100 and 200 %, in both themes.
    add_test(NAME k40_crest_layout_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app>
                     -DOUT=${CMAKE_BINARY_DIR}/k40_crest_layout_app -P ${CMAKE_SOURCE_DIR}/tests/k40_crest_layout_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k40_crest_layout_app PROPERTIES TIMEOUT 1200)

    # J-117: floating windows inside the main window have an elastic boundary (dragged past an
    # edge they follow with damped overshoot, released they spring back inside; a shrunk main
    # window pulls them back), the pop-out button stays beside the close button whatever the
    # window's position, and docking by dragging still works.
    add_test(NAME j117_rubber_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/j117_rubber -P ${CMAKE_SOURCE_DIR}/tests/j117_rubber.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j117_rubber_app PROPERTIES TIMEOUT 300 SKIP_REGULAR_EXPRESSION "SKIP: ")

    # J-158: big plugin editors (Platter, Seltmann) fit inside the main window: never popped out
    # by themselves (also when saved on a larger main window), the main window keeps its size,
    # capped to the work area with their content scrolling, natural size on big screens.
    add_test(NAME j158_window_fit_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/j158_window_fit -P ${CMAKE_SOURCE_DIR}/tests/j158_window_fit_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j158_window_fit_app PROPERTIES TIMEOUT 300)

    # K-72 (issue 15): the main window's menus, popups and hints stay inside it (a docked rack's
    # "+" menu at the right edge used to open in OS windows made and destroyed per submenu, and
    # the app flickered); a popped-out window's menus may still stick out of it.
    add_test(NAME k72_popups_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k72_popups -P ${CMAKE_SOURCE_DIR}/tests/k72_popups_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k72_popups_app PROPERTIES TIMEOUT 300 SKIP_REGULAR_EXPRESSION "SKIP: ")
    # K-77: the main menus and the context menus in their planned order (open, create, edit,
    # properties, arrange, removals last), with no empty sections and no item listed twice. K-158: no
    # menu taller than a 1440x900 window, submenu rows in place, every row from before still there.
    add_test(NAME k77_menu_order_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DBEFORE=${CMAKE_SOURCE_DIR}/tests/k158_menu_rows_before.txt
                     -DOUT=${CMAKE_BINARY_DIR}/k77_menu_order -P ${CMAKE_SOURCE_DIR}/tests/k77_menu_order_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k77_menu_order_app PROPERTIES TIMEOUT 600)
    # K-456: the playlist clip menus (pattern, audio, automation; every layout) are short, open
    # with the clip's name, hold no value fields or parameter names, and keep every row.
    add_test(NAME k456_clip_menu_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DBEFORE=${CMAKE_SOURCE_DIR}/tests/k456_clip_menu_rows_before.txt
                     -DOUT=${CMAKE_BINARY_DIR}/k456_clip_menu -P ${CMAKE_SOURCE_DIR}/tests/k456_clip_menu_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k456_clip_menu_app PROPERTIES TIMEOUT 600)
    # K-465: Edit in ARA plug-in with the installed Melodyne (skips where it is not installed): the clip
    # menu in every layout, the editor window, layout switch, save / reopen, Print, Remove, delete, undo.
    add_test(NAME k465_ara_real_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DTESTBIN=$<TARGET_FILE:gridline_tests_k465_ara_real>
                     -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k465_ara_real -P ${CMAKE_SOURCE_DIR}/tests/k465_ara_real_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k465_ara_real_app PROPERTIES TIMEOUT 1800 SKIP_REGULAR_EXPRESSION "SKIP: ")
    # K-84 phase 5: the Scribe clip link in every layout with a real pointer (Edit notes, the shared
    # analysis, an edit and its take, bypass, bounce, undo).
    add_test(NAME k84_scribe_link_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DTESTBIN=$<TARGET_FILE:gridline_test_scribe_link>
                     -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k84_scribe_link -P ${CMAKE_SOURCE_DIR}/tests/k84_scribe_link_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k84_scribe_link_app PROPERTIES TIMEOUT 900)
    # K-84 phase 6: the Scribe note canvas in every layout with a real pointer (drag a note +2 semitones
    # and the clip plays it, undo, split, delete and restore, correct to scale; one undo step each).
    add_test(NAME k84_scribe_canvas_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DTESTBIN=$<TARGET_FILE:gridline_test_scribe_link>
                     -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k84_scribe_canvas -P ${CMAKE_SOURCE_DIR}/tests/k84_scribe_canvas_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k84_scribe_canvas_app PROPERTIES TIMEOUT 900)
    # K-87: freeze and hibernate in the running app (renders on disk, plugins unloaded and loaded
    # again, a note by hand plays live, a hibernating track wakes, saved with the project).
    add_test(NAME k87_freeze_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k87_freeze -P ${CMAKE_SOURCE_DIR}/tests/k87_freeze_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k87_freeze_app PROPERTIES TIMEOUT 300)
    # K-86 part 2 (0.7.9): collaboration chat panel visibility, peer sync, unread badge, "Send to chat"
    # prompt, and "View" + element flash in the running app.
    add_test(NAME k86_collab_chat_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k86_collab_chat_app -P ${CMAKE_SOURCE_DIR}/tests/k86_collab_chat_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k86_collab_chat_app PROPERTIES TIMEOUT 300)
    # K-79: the window layout never reaches the project: the same project saved under every
    # layout (chosen in settings or switched while running) is byte-identical, and opening it changes nothing.
    add_test(NAME k79_layout_project_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k79_layout_project -P ${CMAKE_SOURCE_DIR}/tests/k79_layout_project_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k79_layout_project_app PROPERTIES TIMEOUT 600)
    # K-130: the layout chooser: the welcome page (keyboard and mouse), Settings > Interface (a
    # card and the Matching shortcuts option) and View > Window layout each pick and save a layout.
    add_test(NAME k130_layout_chooser_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k130_layout_chooser -P ${CMAKE_SOURCE_DIR}/tests/k130_layout_chooser_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k130_layout_chooser_app PROPERTIES TIMEOUT 600)

    # K-105: First-run setup wizard & interactive guided tour (core unit test + quiet headless app test).
    add_executable(gridline_tests_k105_setup_tour tests/test_k105_setup_tour.cpp)
    target_link_libraries(gridline_tests_k105_setup_tour PRIVATE gridline_core)
    target_include_directories(gridline_tests_k105_setup_tour PRIVATE src tests)
    target_compile_options(gridline_tests_k105_setup_tour PRIVATE ${GL_WARN})
    add_test(NAME test_k105_setup_tour COMMAND gridline_tests_k105_setup_tour WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    add_test(NAME k105_setup_tour_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app>
                     -DOUT=${CMAKE_BINARY_DIR}/k105_setup_tour -P ${CMAKE_SOURCE_DIR}/tests/k105_setup_tour_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k105_setup_tour_app PROPERTIES TIMEOUT 300)

    # K-83: on X11 a popped-out window's menus, lists and hints stay inside it where they fit (an
    # OS window made per submenu or hint made the screen flicker on GNOME); macOS / Windows keep
    # letting them stick out.
    add_test(NAME k83_popups_detached_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k83_popups -P ${CMAKE_SOURCE_DIR}/tests/k83_popups_detached_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k83_popups_detached_app PROPERTIES TIMEOUT 300 SKIP_REGULAR_EXPRESSION "SKIP: ")

    # K-19: plugin editors have their own size on top of the interface scale: automatic on a
    # large workspace, a picked size drawn, remembered and capped to the work area, controls
    # working where they show.
    add_test(NAME k19_editor_zoom_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k19_editor_zoom -P ${CMAKE_SOURCE_DIR}/tests/k19_editor_zoom_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k19_editor_zoom_app PROPERTIES TIMEOUT 300)
    # K-286: the plugin window's own frame: bypass and mix flush right, a narrower editor centred,
    # a menu preset shown in the header, bypass undo, reopened where it was, the editor's focus.
    add_test(NAME k286_plugin_wrapper_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k286_plugin_wrapper -P ${CMAKE_SOURCE_DIR}/tests/k286_plugin_wrapper_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k286_plugin_wrapper_app PROPERTIES TIMEOUT 300)
    # K-147: every built-in plugin window fits its editor (nothing clipped, no spare room) at the
    # default size, 75, 100 and 150 %, at interface scale 1 and 2.
    add_test(NAME k147_plugin_fit_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k147_plugin_fit -P ${CMAKE_SOURCE_DIR}/tests/k147_plugin_fit_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    # B2 header, group 1: one wordmark, the switches or pages on the header, no overlap, no band row under it.
    add_test(NAME hb2_g1_header_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/hb2_g1_header
                     -P ${CMAKE_SOURCE_DIR}/tests/hb2_g1_header_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(hb2_g1_header_app PROPERTIES TIMEOUT 1800 LABELS "gui;catalogue")
    set_tests_properties(k147_plugin_fit_app PROPERTIES TIMEOUT 600)  # five sweeps of 15 to 60 s (up to 2 min on a loaded, software-rendered machine); each is cut at 150 s
    # The one plugin header (B2) on every built-in plugin: the wordmark once, the row's order and centre line,
    # no overlaps, nothing clipped; the fold rules in a narrow window.
    add_test(NAME c080_header_b2_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/c080_header_b2 -P ${CMAKE_SOURCE_DIR}/tests/c080_header_b2_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(c080_header_b2_app PROPERTIES TIMEOUT 700 LABELS gui)
    # B2 header, phase 2: the synths, modulation and Seltmann editors' switches and pages on the plugin header.
    add_test(NAME hb2_g4_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/hb2_g4 -P ${CMAKE_SOURCE_DIR}/tests/hb2_g4_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(hb2_g4_app PROPERTIES TIMEOUT 900 LABELS gui)
    # K-216: the same at 1440x900 and 1280x800, at 50, 75, 100 and 150 %: no control touches the window's edge.
    add_test(NAME k216_plugin_edge_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k216_plugin_edge -DEDGE=1 -P ${CMAKE_SOURCE_DIR}/tests/k147_plugin_fit_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k216_plugin_edge_app PROPERTIES TIMEOUT 1200)
    # cleanup-079: in every layout at 1440x900 and 1920x1080, every plugin window opens at its design size unless the
    # room does not hold it (then it fills the room), and scrolls only at the smallest fit size.
    add_test(NAME k147_plugin_room_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k147_plugin_room -DROOM=1 -P ${CMAKE_SOURCE_DIR}/tests/k147_plugin_fit_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k147_plugin_room_app PROPERTIES TIMEOUT 1500)
    # Plugin header B2, group 2 editors: wordmark once, no band row, switches on the header, no overlap.
    add_test(NAME hb2_g2_app COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/hb2_g2 -P ${CMAKE_SOURCE_DIR}/tests/hb2_g2_app.cmake)
    set_tests_properties(hb2_g2_app PROPERTIES TIMEOUT 900 LABELS gui)
    # K-401 review: the redesigned plugin editors (group A): every editor's switches and knobs open the
    # parameter menu on a right-click; the Compressor's Type switch sets Knee and Character as one step.
    add_test(NAME k401_review_a_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k401_review_a
                     -P ${CMAKE_SOURCE_DIR}/tests/k401_review_a_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k401_review_a_app PROPERTIES TIMEOUT 900 LABELS gui)
    # K-457: every built-in plugin editor, on its first page and in every state a click inside it
    # leads to, has no dark region (24 x 24 px or more under luma 0.30) in the Light theme.
    add_test(NAME k457_light_audit
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DALLOW=${CMAKE_SOURCE_DIR}/tests/k457_light_exceptions.tsv -DOUT=${CMAKE_BINARY_DIR}/k457_light_audit
                     -P ${CMAKE_SOURCE_DIR}/tests/k457_light_audit_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    # (label "catalogue": a walk over every plugin editor, drawn alike on every system; CI's software
    # rendering takes over half an hour for it, so the CI window shards leave it out with -LE catalogue)
    set_tests_properties(k457_light_audit PROPERTIES TIMEOUT 2700 LABELS "gui;catalogue")
    # K-401 batch 10: the synth flagship editors driven by the pointer in every layout (menus, a drag as one
    # undo step, a switch click, no conflicting ID).
    add_test(NAME k401_batch10_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k401_batch10
                     -P ${CMAKE_SOURCE_DIR}/tests/k401_batch10_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k401_batch10_app PROPERTIES TIMEOUT 1800 LABELS gui)
    # K-401 batch 11: Halftone, Facet, Alloy and String Model in all four layouts: a knob dragged and a
    # switch clicked by the pointer (one undo step each, Ctrl+Z), the knob's right-click parameter menu.
    add_test(NAME k401_models_b11_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k401_models_b11
                     -P ${CMAKE_SOURCE_DIR}/tests/k401_models_b11_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k401_models_b11_app PROPERTIES TIMEOUT 1200 LABELS gui)
    # K-401 batch 12: the space and spectral effect editors driven by the pointer in every layout (menus, a
    # drag as one undo step, a switch click, no conflicting ID).
    add_test(NAME k401_batch12_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k401_batch12
                     -P ${CMAKE_SOURCE_DIR}/tests/k401_batch12_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k401_batch12_app PROPERTIES TIMEOUT 1800 LABELS gui)
    # K-401 batch 13: the dynamics and multi-effect editors (Crest, Loudness, Pedal Rack, Multi FX) driven by
    # the pointer in every layout (menus, a drag as one undo step, a switch click, no conflicting ID).
    add_test(NAME k401_batch13_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k401_batch13
                     -P ${CMAKE_SOURCE_DIR}/tests/k401_batch13_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k401_batch13_app PROPERTIES TIMEOUT 1800 LABELS gui)
    # K-401 batch 15: the tool editors (Shaper, Utility, Hardware Insert, MIDI Out, Pixel Tone, Finger Bass,
    # Enhance, Overdrive) driven by the pointer in every layout.
    add_test(NAME k401_batch15_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k401_batch15
                     -P ${CMAKE_SOURCE_DIR}/tests/k401_batch15_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k401_batch15_app PROPERTIES TIMEOUT 3000 LABELS gui)
    # K-401 batch 14: the sampler editors (Folio, Multisampler, Preset Stand-in) the same way, with a
    # switch kept in the plugin data.
    add_test(NAME k401_batch14_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k401_batch14
                     -P ${CMAKE_SOURCE_DIR}/tests/k401_batch14_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k401_batch14_app PROPERTIES TIMEOUT 1800 LABELS gui)
    # K-401 batch 16: the DCO, FM, Hex, Twin VA, Pocket and Sample Keys editors driven by the pointer in every
    # layout (menus, a drag as one undo step, a switch click, no conflicting ID).
    add_test(NAME k401_batch16_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k401_batch16
                     -P ${CMAKE_SOURCE_DIR}/tests/k401_batch16_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k401_batch16_app PROPERTIES TIMEOUT 2400 LABELS gui)
    # K-401 batch 17: the delay, modulation, pitch, stereo, filter and clip editors driven by the pointer in
    # every layout (menus, a drag as one undo step, a switch click, no conflicting ID).
    add_test(NAME k401_batch17_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k401_batch17
                     -P ${CMAKE_SOURCE_DIR}/tests/k401_batch17_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k401_batch17_app PROPERTIES TIMEOUT 3600 LABELS gui)
    # The redrawn drum and string model editors: right-click menus, a real pointer drag as one undo step, the
    # engine switches, and no conflicting ID, in every layout.
    add_test(NAME k401_batch21a_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k401_batch21a
                     -P ${CMAKE_SOURCE_DIR}/tests/k401_batch21a_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k401_batch21a_app PROPERTIES TIMEOUT 3600 LABELS gui)
    # K-401 round 21 batch 2: the Image Synth, Spectra Morph, Grain Scanner, Spline Scratch, Turntable FX (old),
    # Level Meter, Spectrogram and Clock editors driven by the pointer in every layout, plus the morph square and
    # the platter (drag, Shift fine, wheel, double-click reset, readout, one undo step a gesture).
    add_test(NAME k401_batch21b_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k401_batch21b
                     -P ${CMAKE_SOURCE_DIR}/tests/k401_batch21b_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k401_batch21b_app PROPERTIES TIMEOUT 3600 LABELS gui)
    # K-401 round 22, group one: Patch Player, Keyboard Mod, Voltage Out / In, Envelope Mod, Scribe, Turntable and
    # Sidechain Ducker driven by the pointer in every layout, plus the platter and the Ducker's graph.
    add_test(NAME k401_r22g1_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k401_r22g1
                     -P ${CMAKE_SOURCE_DIR}/tests/k401_r22g1_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k401_r22g1_app PROPERTIES TIMEOUT 3600 LABELS gui)
    # K-401 round 21, batch 3: the EQ, filter and dynamics editors driven by the pointer in every layout (menus, a
    # drag as one undo step, a switch click, no conflicting ID) and their graphs (drag, Shift, wheel, reset, readout).
    add_test(NAME k401_b21c_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k401_b21c
                     -P ${CMAKE_SOURCE_DIR}/tests/k401_b21c_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k401_b21c_app PROPERTIES TIMEOUT 3600 LABELS gui)
    # B2 header, group 3: the spacefx, spectral and models editors on the one-row plugin header.
    add_test(NAME hb2_g3_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/hb2_g3
                     -P ${CMAKE_SOURCE_DIR}/tests/hb2_g3_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(hb2_g3_app PROPERTIES TIMEOUT 1800 LABELS gui)
    # The redrawn effect editors of round 21 part four: right-click menus, a real pointer drag as one undo
    # step, the switches, Reverb's room picture and Band Splitter's graph as controls, no conflicting ID.
    add_test(NAME k401_batch21d_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k401_batch21d
                     -P ${CMAKE_SOURCE_DIR}/tests/k401_batch21d_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k401_batch21d_app PROPERTIES TIMEOUT 3600 LABELS gui)
    # The controller and routing editors of round 22: right-click menus, a real pointer drag as one undo step,
    # the switches, the pads, the Z strip, the deck's pad and inspector, the send's picker, no conflicting ID.
    add_test(NAME k401_g2_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k401_g2
                     -P ${CMAKE_SOURCE_DIR}/tests/k401_g2_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k401_g2_app PROPERTIES TIMEOUT 3600 LABELS gui)
    # 0.7.9 cleanup: the wheel over the X-Y, X-Y-Z and Control Deck pads (Y; Shift or sideways: X), one undo step
    # per run, in every layout, and in a collaborative project.
    add_test(NAME c080_pad_wheel_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/c080_pad_wheel
                     -P ${CMAKE_SOURCE_DIR}/tests/c080_pad_wheel_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(c080_pad_wheel_app PROPERTIES TIMEOUT 1800 LABELS gui)
    # 0.7.9 cleanup: Scribe's window opens as tall as the room allows, its note area two octaves or more, in
    # every layout, at 1440 x 900 and 1920 x 1080, at interface scale 1 and 2.
    add_test(NAME c080_scribe_height_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/c080_scribe_height
                     -P ${CMAKE_SOURCE_DIR}/tests/c080_scribe_height_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(c080_scribe_height_app PROPERTIES TIMEOUT 1800 LABELS gui)
    # 0.7.9 cleanup round 2: Kerf, Seltmann and Loupe stretch with their plugin window; the Note Sequencer's
    # pop-out lengthens its lane in a taller window.
    add_test(NAME c080_stretch_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/c080_stretch
                     -P ${CMAKE_SOURCE_DIR}/tests/c080_stretch_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(c080_stretch_app PROPERTIES TIMEOUT 1800 LABELS gui)
    # 0.7.9 Speech fix: Add channel adds one channel in one undo step, and an add the song cannot take
    # (Strict .xm limits) adds nothing and leaves no file.
    add_test(NAME c080_speech_add_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/c080_speech_add
                     -P ${CMAKE_SOURCE_DIR}/tests/c080_speech_add_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(c080_speech_add_app PROPERTIES TIMEOUT 600 LABELS gui)
    # Suite Mini editors (Strip layout): a few Minis driven by a real pointer in every layout (menus, a knob
    # drag as one undo step, a segment or switch click), and Vowel's pad, Weave's cells and Pulse's steps.
    add_test(NAME k401_mini_strip_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k401_mini_strip
                     -P ${CMAKE_SOURCE_DIR}/tests/k401_mini_strip_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k401_mini_strip_app PROPERTIES TIMEOUT 3600 LABELS gui)
    # Round 22: the note processor editors: right-click menus, a real pointer drag as one undo step, the switches,
    # the graphs (sequencer lane, strum graph, velocity curve, key wheel, range bar), no conflicting ID, the pop-out.
    add_test(NAME notefx_r22_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/notefx_r22
                     -P ${CMAKE_SOURCE_DIR}/tests/notefx_r22_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(notefx_r22_app PROPERTIES TIMEOUT 3600 LABELS gui)
    # Note Script editor: completion, Apply live, error marks, templates, the pop-out, menus and IDs, in each layout.
    add_test(NAME notescript_ui_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/notescript_ui
                     -P ${CMAKE_SOURCE_DIR}/tests/notescript_ui_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(notescript_ui_app PROPERTIES TIMEOUT 1800 LABELS gui)
    # K-147: Tracer's synced Time knob holds on divisions, is free between them, one undo per
    # drag; Shift drags past them; the wheel steps from division to division.
    add_test(NAME k147_magnet_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k147_magnet -P ${CMAKE_SOURCE_DIR}/tests/k147_magnet_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k147_magnet_app PROPERTIES TIMEOUT 400)
    # K-136: one size for every built-in plugin window (K-147: 75 % by default, 60 to 150 %), a plugin's
    # own size remembered, controls working at 75 %; the channel rack as tall as its content.
    add_test(NAME k136_plugin_size_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k136_plugin_size -P ${CMAKE_SOURCE_DIR}/tests/k136_plugin_size_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k136_plugin_size_app PROPERTIES TIMEOUT 400)
    add_test(NAME k136_rack_fit_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k136_rack_fit -P ${CMAKE_SOURCE_DIR}/tests/k136_rack_fit_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k136_rack_fit_app PROPERTIES TIMEOUT 300)
    # K-146: a cut-off rack with a long pattern: one sideways scroll control (the step slider), no
    # frame-to-frame size or scroll changes, the wheel and the slider scroll by the expected amounts.
    add_test(NAME k146_rack_scroll_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k146_rack_scroll -P ${CMAKE_SOURCE_DIR}/tests/k146_rack_scroll_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k146_rack_scroll_app PROPERTIES TIMEOUT 400)
    # K-15: Loupe pinned into the main layout (a tab next to the playlist, a split below it, a
    # side column), its geometry in each spot, unpinned again, the pin kept with the layout.
    add_test(NAME k15_loupe_dock_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k15_loupe_dock -P ${CMAKE_SOURCE_DIR}/tests/k15_loupe_dock_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k15_loupe_dock_app PROPERTIES TIMEOUT 300)
    add_test(NAME k079_loupe_playlist_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app>
                     -DTESTBIN=$<TARGET_FILE:gridline_tests_k079_loupe_playlist>
                     -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k079_loupe_playlist
                     -P ${CMAKE_SOURCE_DIR}/tests/k079_loupe_playlist_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k079_loupe_playlist_app PROPERTIES TIMEOUT 300)

    # J-118: the clip brush: click a trimmed audio clip, paint copies of it as it is (length,
    # audio start, fades, gain, pitch, reverse); a sample picked in the picker paints at its
    # natural length; one undo step per paint. Crossfade screenshots at 1x / 2x, light / dark.
    add_test(NAME j118_paint_brush_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/j118_paint_brush -P ${CMAKE_SOURCE_DIR}/tests/j118_paint_brush.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j118_paint_brush_app PROPERTIES TIMEOUT 300)

    # K-37: the Sweep Kick channel's envelope page at 100 % and 200 %, dark and light.
    add_test(NAME k37_sweepkick_env_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k37_sweepkick_env
                     -P ${CMAKE_SOURCE_DIR}/tests/k37_sweepkick_env.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k37_sweepkick_env_app PROPERTIES TIMEOUT 300)

    # K-177: brightness to pitch black and white text: the top bar, browser folders, waveforms and
    # the desktop title bar take their colours from the theme; a live switch matches a fresh start.
    add_test(NAME k177_theme_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k177_theme_app -P ${CMAKE_SOURCE_DIR}/tests/k177_theme_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k177_theme_app PROPERTIES TIMEOUT 600)

    # K-404: Studio inline Device chain (inline built-in editors, Junction FX, collapse/offscreen CPU culling).
    add_test(NAME k404_device_chain_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k404_device_chain_app -P ${CMAKE_SOURCE_DIR}/tests/k404_device_chain_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k404_device_chain_app PROPERTIES TIMEOUT 300)

    # K-405: Braid, the Device chain's graph view, with the real pointer in all four layouts.
    add_test(NAME k405_braid_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k405_braid_app -P ${CMAKE_SOURCE_DIR}/tests/k405_braid_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k405_braid_app PROPERTIES TIMEOUT 900)

    # K-404 part 2 (0.8.0): real macOS native view embedding in Studio's Device chain (CLAP + VST3).
    add_test(NAME k404_native_embed_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DCLAP=${GRIDLINE_CLAP_TESTPLUG} -DVST3=${GRIDLINE_TESTPLUG_BUNDLE}
                     -DOUT=${CMAKE_BINARY_DIR}/k404_native_embed_app -P ${CMAKE_SOURCE_DIR}/tests/k404_native_embed_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k404_native_embed_app PROPERTIES TIMEOUT 300 SKIP_REGULAR_EXPRESSION "SKIP: ")

    # c080-clips-rdel: in Clips' Arrangement a right-click deletes a clip, a right-drag sweeps several
    # (one undo step, only the top of overlapping clips), undo, the menu from the name and the arrow, collab.
    add_test(NAME clips_rdel_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/clips_rdel -P ${CMAKE_SOURCE_DIR}/tests/clips_rdel_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(clips_rdel_app PROPERTIES TIMEOUT 600)

    # J-142: relative volume / fade drags across a selection of audio clips (one undo step each),
    # a single clip edited alone, and right-clicks on a clip's title strip: the name box and the
    # menu arrow open the clip menu, the rest of the strip deletes like the body (right-drag too).
    add_test(NAME j142_clip_edits_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/j142_clip_edits -P ${CMAKE_SOURCE_DIR}/tests/j142_clip_edits.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j142_clip_edits_app PROPERTIES TIMEOUT 300)

    # J-187: the slip tool on a selection slips every selected clip (one undo step); alone, only the clip.
    add_test(NAME j187_multi_slip_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/j187_multi_slip -P ${CMAKE_SOURCE_DIR}/tests/j187_multi_slip.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j187_multi_slip_app PROPERTIES TIMEOUT 300)

    # J-194: the browser search field's clear button empties the field, also while it is being edited.
    add_test(NAME j194_browser_search_clear_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/j194_browser_search_clear
                     -P ${CMAKE_SOURCE_DIR}/tests/j194_browser_search_clear.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j194_browser_search_clear_app PROPERTIES TIMEOUT 300)

    # K-337: browser tabs of your own: add, show, close, rename, reopen, saved per user, in every layout.
    add_test(NAME k337_browser_tabs_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k337_browser_tabs
                     -P ${CMAKE_SOURCE_DIR}/tests/k337_browser_tabs.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k337_browser_tabs_app PROPERTIES TIMEOUT 600)

    # Hidden browser folders, and hidden, narrow and collapsed mixer strips (Studio and Smooth).
    add_test(NAME k078_browser_hidden_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k078_browser_hidden
                     -P ${CMAKE_SOURCE_DIR}/tests/k078_browser_hidden.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k078_browser_hidden_app PROPERTIES TIMEOUT 900)
    add_test(NAME k078_mixer_hide_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k078_mixer_hide
                     -P ${CMAKE_SOURCE_DIR}/tests/k078_mixer_hide.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k078_mixer_hide_app PROPERTIES TIMEOUT 900)
    # An empty slot's effect picker: its own width, inside the window, a whole scrollbar (Studio and Smooth).
    add_test(NAME k078_slot_picker_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k078_slot_picker
                     -P ${CMAKE_SOURCE_DIR}/tests/k078_slot_picker.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k078_slot_picker_app PROPERTIES TIMEOUT 900)

    # K-338: the wide mixer's strips keep to their content, the inspector's width drags and is kept.
    add_test(NAME k338_mixer_zones_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k338_mixer_zones
                     -P ${CMAKE_SOURCE_DIR}/tests/k338_mixer_zones.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k338_mixer_zones_app PROPERTIES TIMEOUT 600)

    # K-345: a quoted dev-input save/shot path with spaces is used whole, and every test script quotes
    # the paths it hands dev-input (the build folder may have a space in its path).
    if(Python3_Interpreter_FOUND)
      add_test(NAME devinput_paths_app
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/devinput_paths
                       -DTESTS=${CMAKE_SOURCE_DIR}/tests -DPYTHON=${Python3_EXECUTABLE}
                       -P ${CMAKE_SOURCE_DIR}/tests/devinput_paths_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(devinput_paths_app PROPERTIES TIMEOUT 300)
    endif()

    # J-198: the tempo display's whole-number and decimal drag zones.
    add_test(NAME j198_tempo_drag_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/j198_tempo_drag
                     -P ${CMAKE_SOURCE_DIR}/tests/j198_tempo_drag.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j198_tempo_drag_app PROPERTIES TIMEOUT 300)
    # GitHub #93: the tempo drag goes on past the window's edge in every layout (the pointer held by a
    # stand-in system), clamps at the limits, shows the pointer where it started, one undo step.
    add_test(NAME gh93_tempo_endless_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/gh93_tempo_endless
                     -P ${CMAKE_SOURCE_DIR}/tests/gh93_tempo_endless_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(gh93_tempo_endless_app PROPERTIES TIMEOUT 900 LABELS gui)

    # J-195: the channel window's "Route to a free mixer track" button and list item (audio clip
    # channel, instrument, installed plugin channel): free insert, track named, one undo step.
    add_test(NAME j195_route_free_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/j195_route_free -P ${CMAKE_SOURCE_DIR}/tests/j195_route_free.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j195_route_free_app PROPERTIES TIMEOUT 300)

    # J-193: a stretch-resized clip keeps its bars on a tempo change; an unstretched one keeps its audio.
    add_test(NAME j193_tempo_follow_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/j193_tempo_follow -P ${CMAKE_SOURCE_DIR}/tests/j193_tempo_follow.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j193_tempo_follow_app PROPERTIES TIMEOUT 300)

    # J-188: smooth snapping glides a dragged clip over several frames (off: jumps; the switch applies
    # live, also mid-drag); a Ctrl+wheel notch zooms smoothly with the point under the pointer fixed.
    add_test(NAME j188_smooth_motion_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/j188_smooth_motion -P ${CMAKE_SOURCE_DIR}/tests/j188_smooth_motion.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j188_smooth_motion_app PROPERTIES TIMEOUT 300)

    # J-192: File > Import > Import from URL with a fake yt-dlp / ffmpeg (no network): open, paste,
    # fetch, import -> an audio clip on a new track (one undo step), playlist items, errors, the
    # tools set up on first use (a fake GitHub); screenshots of each state.
    add_test(NAME j192_import_url_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DTOOL=$<TARGET_FILE:gridline_fake_media_tool>
                     -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/j192_import_url -P ${CMAKE_SOURCE_DIR}/tests/j192_import_url.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j192_import_url_app PROPERTIES TIMEOUT 300)
    # K-408: Import from URL targeting plugins directly (zero network, fake_media_tool).
    add_test(NAME k408_plugin_url_import_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DTOOL=$<TARGET_FILE:gridline_fake_media_tool>
                     -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k408_plugin_url_import -P ${CMAKE_SOURCE_DIR}/tests/k408_plugin_url_import_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k408_plugin_url_import_app PROPERTIES TIMEOUT 300)
    # Import from URL in every plugin that loads audio: each plugin's own load, one undo step,
    # undo, no clip; playlists into multi-file plugins; the Add menu's new sampler (no network).
    add_test(NAME k443_url_everywhere_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DTOOL=$<TARGET_FILE:gridline_fake_media_tool>
                     -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k443_url_everywhere -P ${CMAKE_SOURCE_DIR}/tests/k443_url_everywhere_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k443_url_everywhere_app PROPERTIES TIMEOUT 900)
    # The same in a collaborative project: the file and the edit reach the other person, and so does the undo.
    add_test(NAME k443_url_collab_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DTOOL=$<TARGET_FILE:gridline_fake_media_tool>
                     -DOUT=${CMAKE_BINARY_DIR}/k443_url_collab -P ${CMAKE_SOURCE_DIR}/tests/k443_url_collab_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k443_url_collab_app PROPERTIES TIMEOUT 700)
    # Import from URL by real clicks on the editors' controls (Seltmann, the Tracker layout's Sample editor and
    # entry menu, the Multisampler zone menu, the Plasma wavetable editor); Channel settings "Load sample..." naming.
    add_test(NAME k443_url_clicks_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DTOOL=$<TARGET_FILE:gridline_fake_media_tool>
                     -DOUT=${CMAKE_BINARY_DIR}/k443_url_clicks -P ${CMAKE_SOURCE_DIR}/tests/k443_url_clicks_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k443_url_clicks_app PROPERTIES TIMEOUT 600)
    # K-402: Smooth and Clips SVG icon rendering at 1x/2x and dark/light themes.
    add_test(NAME k402_icons_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app>
                     -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k402_icons -P ${CMAKE_SOURCE_DIR}/tests/k402_icons_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k402_icons_app PROPERTIES TIMEOUT 300)

    # The plugin window's channel strip (volume, pan, pitch, preview keyboard): hidden by default,
    # the header's eye slides it in and out, the window's size is stable after the slide, the
    # keyboard and knobs work while shown, and the choice survives a restart.
    add_test(NAME plugin_strip_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/plugin_strip -P ${CMAKE_SOURCE_DIR}/tests/plugin_strip.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(plugin_strip_app PROPERTIES TIMEOUT 300)

    # J-107: Seltmann's one-step flow: drop a file on the editor -> analysed -> click a layout -> playing.
    add_test(NAME seltmann_flow
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DTESTBIN=$<TARGET_FILE:gridline_test_seltmann>
                     -DOUT=${CMAKE_BINARY_DIR}/seltmann_flow -P ${CMAKE_SOURCE_DIR}/tests/seltmann_flow.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(seltmann_flow PROPERTIES TIMEOUT 300)

    # J-185: Seltmann: drag a pad's pitch readout, right-click a block > Start the sequence here (undo), drag a cut to resize.
    add_test(NAME j185_seltmann_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DTESTBIN=$<TARGET_FILE:gridline_test_seltmann>
                     -DOUT=${CMAKE_BINARY_DIR}/j185_seltmann -P ${CMAKE_SOURCE_DIR}/tests/j185_seltmann_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j185_seltmann_app PROPERTIES TIMEOUT 300)

    # J-208: Seltmann: the wheel over a sequence block pitches its region (Shift: finer), one undo step a run.
    add_test(NAME j208_seltmann_wheel
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DTESTBIN=$<TARGET_FILE:gridline_test_seltmann>
                     -DOUT=${CMAKE_BINARY_DIR}/j208_seltmann_wheel -P ${CMAKE_SOURCE_DIR}/tests/j208_seltmann_wheel.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j208_seltmann_wheel PROPERTIES TIMEOUT 300)

    # J-214: Seltmann: a sequence block's right edge sets that step's length (not its region), one undo step a drag.
    add_test(NAME j214_seltmann_lengths
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DTESTBIN=$<TARGET_FILE:gridline_test_seltmann>
                     -DOUT=${CMAKE_BINARY_DIR}/j214_seltmann_lengths -P ${CMAKE_SOURCE_DIR}/tests/j214_seltmann_lengths.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j214_seltmann_lengths PROPERTIES TIMEOUT 300)

    # J-218: Seltmann records from an input on its start screen (a synthetic input signal, never a microphone).
    add_test(NAME j218_seltmann_record
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DTESTBIN=$<TARGET_FILE:gridline_test_seltmann>
                     -DRECBIN=$<TARGET_FILE:gridline_test_seltmann_rec>
                     -DOUT=${CMAKE_BINARY_DIR}/j218_seltmann_record -P ${CMAKE_SOURCE_DIR}/tests/j218_seltmann_record.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j218_seltmann_record PROPERTIES TIMEOUT 400)

    # 0.7.8: Seltmann's Ribbon editor: heights, tools, layout previews, editor keys, cards, the four layouts.
    add_test(NAME k078_seltmann_ribbon_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DTESTBIN=$<TARGET_FILE:gridline_test_seltmann>
                     -DOUT=${CMAKE_BINARY_DIR}/k078_seltmann_ribbon -P ${CMAKE_SOURCE_DIR}/tests/k078_seltmann_ribbon_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k078_seltmann_ribbon_app PROPERTIES TIMEOUT 900)

    # K-145: a recording's waveform drawn live and fitted to the width, in Loupe and Seltmann's recorder (simulated inputs).
    # One test per part (each Loupe size and scale, Seltmann's recorder).
    foreach(_k145 loupe_1440x900_x1 loupe_1920x1080_x1 loupe_2880x1800_x2 loupe_1440x900_x1_light seltmann)
      add_test(NAME k145_live_wave_${_k145}
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DTESTBIN=$<TARGET_FILE:gridline_test_seltmann>
                       -DOUT=${CMAKE_BINARY_DIR}/k145_live_wave_${_k145} -DPART=${_k145} -P ${CMAKE_SOURCE_DIR}/tests/k145_live_wave.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(k145_live_wave_${_k145} PROPERTIES TIMEOUT 300)
    endforeach()

    # J-208: the playlist picker's "+" (new pattern) and plugins dropped on playlist tracks (instrument tracks).
    add_test(NAME j208_playlist_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/j208_playlist -P ${CMAKE_SOURCE_DIR}/tests/j208_playlist_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j208_playlist_app PROPERTIES TIMEOUT 400)

    # K-17: audio dragged out of Loupe onto playlist tracks (whole file / selection), edited audio in the PROJECT tab.
    add_test(NAME k17_loupe_drag
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k17_loupe_drag -P ${CMAKE_SOURCE_DIR}/tests/k17_loupe_drag.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k17_loupe_drag PROPERTIES TIMEOUT 400)

    # Loupe workflow: selection edges, playback follows the selection and clicks, scrubbing, auto-scroll setting,
    # the drag handle from a channel's sample, a file opened on its own.
    add_test(NAME k166_loupe_workflow
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k166_loupe_workflow -P ${CMAKE_SOURCE_DIR}/tests/k166_loupe_workflow.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k166_loupe_workflow PROPERTIES TIMEOUT 600)
    # Loupe's spectrogram: an image per pixel of the view, levels, zoom, the View menu's settings.
    add_test(NAME k078_loupe_spectrogram_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k078_loupe_spectrogram -P ${CMAKE_SOURCE_DIR}/tests/k078_loupe_spectrogram_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k078_loupe_spectrogram_app PROPERTIES TIMEOUT 600)

    # K-245: the macro panel on a channel's Misc page in every layout, the effect window's track
    # macros, a real drag on a macro knob.
    add_test(NAME k245_macros_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k245_macros_app -P ${CMAKE_SOURCE_DIR}/tests/k245_macros_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k245_macros_app PROPERTIES TIMEOUT 600)

    # K-445: Seltmann's LOOP chip dragged onto the playlist, its menu (Add to the playlist, Show in
    # Finder / Files) and Make loops' notice naming the folder.
    add_test(NAME k445_seltmann_out_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DTESTBIN=$<TARGET_FILE:gridline_test_seltmann>
                     -DOUT=${CMAKE_BINARY_DIR}/k445_seltmann_out_app -P ${CMAKE_SOURCE_DIR}/tests/k445_seltmann_out_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k445_seltmann_out_app PROPERTIES TIMEOUT 600)
    # K-445: Show in Finder / Files in the Tracker's Files page and the Smooth Library.
    add_test(NAME k445_reveal_panes_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DTESTBIN=$<TARGET_FILE:gridline_test_seltmann>
                     -DBANK=$<TARGET_FILE:gridline_test_patchplayer> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k445_reveal_panes_app -P ${CMAKE_SOURCE_DIR}/tests/k445_reveal_panes_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k445_reveal_panes_app PROPERTIES TIMEOUT 600)

    # K-446: automated controls (rack knob, mixer fader, effect and instrument parameters, send)
    # move while the song plays in every layout, show the stored value when stopped, a grab wins.
    add_test(NAME k446_automated_knobs_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/k446_automated.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k446_automated_knobs_app -P ${CMAKE_SOURCE_DIR}/tests/k446_automated_knobs_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k446_automated_knobs_app PROPERTIES TIMEOUT 600)

    # K-247: the LFO board in its home in every layout (Alt+F9 opens and closes it), Studio's pop-out,
    # a handle dragged onto a knob (one undo step) and Alt-drag on that knob for the amount.
    add_test(NAME k247_lfoboard_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k247_lfoboard_app -P ${CMAKE_SOURCE_DIR}/tests/k247_lfoboard_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k247_lfoboard_app PROPERTIES TIMEOUT 600)
    # 0.7.9: drawing LFO shapes (Edit this shape, a pencil stroke is one undo step, a click adds a
    # point) and LFO presets (saved to the user preset folder, listed, loaded, a new source from one).
    add_test(NAME lfo_draw_presets_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/lfo_draw_presets_app -P ${CMAKE_SOURCE_DIR}/tests/lfo_draw_presets_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(lfo_draw_presets_app PROPERTIES TIMEOUT 600)
    # 0.7.9: response curves on mapping rows: a macro target's and an LFO target's curve set from the
    # curve popover and undone in each layout, a drawn curve's point, screenshots in both themes and sizes.
    add_test(NAME k460_curves_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k460_curves_app -P ${CMAKE_SOURCE_DIR}/tests/k460_curves_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k460_curves_app PROPERTIES TIMEOUT 1800)

    # Layer editor: every built-in layer drawn without overlapping text (both themes, two sizes), a zone
    # edge drag as one undo step, a layer preset file saved and loaded back.
    add_test(NAME k169_layer_editor
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k169_layer_editor -P ${CMAKE_SOURCE_DIR}/tests/k169_layer_editor.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k169_layer_editor PROPERTIES TIMEOUT 600)

    # Drum kits (.h2drumkit, a kit folder): loaded as Abacus channels in one undo step, unpacked into
    # the cache, the import report with the kit's author and licence, the browser's kit summary.
    add_test(NAME k162_drum_kits
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DMAKEKIT=$<TARGET_FILE:gridline_test_hydrogen>
                     -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k162_drum_kits -P ${CMAKE_SOURCE_DIR}/tests/k162_drum_kits.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k162_drum_kits PROPERTIES TIMEOUT 600)

    # K-18: rename, new folder, moves and the trash in the browser; the project's references and undo follow.
    add_test(NAME k18_browser_files
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k18_browser_files -P ${CMAKE_SOURCE_DIR}/tests/k18_browser_files.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k18_browser_files PROPERTIES TIMEOUT 400)

    # K-160: browse and preview samples in the browser with the keyboard.
    add_test(NAME k160_browser_keys
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k160_browser_keys -P ${CMAKE_SOURCE_DIR}/tests/k160_browser_keys.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k160_browser_keys PROPERTIES TIMEOUT 400)

    # K-112c: the Delete key in the Live layout's browser asks to move the row's file or folder to the trash.
    add_test(NAME k112_browser_delete_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k112_browser_delete -P ${CMAKE_SOURCE_DIR}/tests/k112_browser_delete_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k112_browser_delete_app PROPERTIES TIMEOUT 300)
    # K-289: a change of folder in the file dialog takes the click that made it; which adds open a
    # window by themselves (the Add menu's instruments do; audio files and mixer drops never).
    add_test(NAME k289_dialog_nav_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k289_dialog_nav -P ${CMAKE_SOURCE_DIR}/tests/k289_dialog_nav_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k289_dialog_nav_app PROPERTIES TIMEOUT 300)
    add_test(NAME k289_browser_dbl_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k289_browser_dbl -P ${CMAKE_SOURCE_DIR}/tests/k289_browser_dbl_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k289_browser_dbl_app PROPERTIES TIMEOUT 300)
    # K-333: the Patch Player from the browser in every layout: editor, search, patch drop, undo, sends.
    add_test(NAME k333_patchplayer_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DBANK=$<TARGET_FILE:gridline_test_patchplayer>
                     -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k333_patchplayer -P ${CMAKE_SOURCE_DIR}/tests/k333_patchplayer_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k333_patchplayer_app PROPERTIES TIMEOUT 600)
    add_test(NAME k289_auto_open_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DCLAP=${GRIDLINE_CLAP_TESTPLUG} -DOUT=${CMAKE_BINARY_DIR}/k289_auto_open -P ${CMAKE_SOURCE_DIR}/tests/k289_auto_open_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k289_auto_open_app PROPERTIES TIMEOUT 400)
    # K-112c: the Live browser's filter rows (the tag index as chips).
    add_test(NAME k112_browser_chips_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k112_browser_chips -P ${CMAKE_SOURCE_DIR}/tests/k112_browser_chips_app.cmake)
    set_tests_properties(k112_browser_chips_app PROPERTIES TIMEOUT 300)
    # K-311: the type-in menu on plugin controls that have no menu of their own.
    add_test(NAME k311_typein_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k311_typein -P ${CMAKE_SOURCE_DIR}/tests/k311_typein_app.cmake)
    set_tests_properties(k311_typein_app PROPERTIES TIMEOUT 300)
    # 0.7.9 Track 1 (K-395A, K-395B, K-409): Clips track delete, theme stability, tempo type-in across all 4 layouts.
    add_test(NAME k079_bugs_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k079_bugs_app -P ${CMAKE_SOURCE_DIR}/tests/k079_bugs_app.cmake)
    set_tests_properties(k079_bugs_app PROPERTIES TIMEOUT 420)
    # K-199: controller buttons and the command pad (SteamDeck=1).
    add_test(NAME k199_gamepad_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k199_gamepad -P ${CMAKE_SOURCE_DIR}/tests/k199_gamepad_app.cmake)
    set_tests_properties(k199_gamepad_app PROPERTIES TIMEOUT 300)

    # J-191: Split stems from the clip menu (a tiny model): four aligned clips on new tracks, one undo step.
    add_test(NAME j191_stems_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DTESTBIN=$<TARGET_FILE:gridline_tests_stems>
                     -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/j191_stems_app -P ${CMAKE_SOURCE_DIR}/tests/j191_stems_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j191_stems_app PROPERTIES TIMEOUT 400)

    # J-151: Platter's two decks: the controller question, both decks playing, the crossfader.
    add_test(NAME platter_flow
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DTESTBIN=$<TARGET_FILE:gridline_test_platter>
                     -DOUT=${CMAKE_BINARY_DIR}/platter_flow -P ${CMAKE_SOURCE_DIR}/tests/platter_flow.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(platter_flow PROPERTIES TIMEOUT 300)

    # Platter's platter under the mouse: the record turned back plays backwards, the rim and the
    # scroll wheel nudge the speed; the rim's nudge ring in Dark and Light, at 100% and 200%.
    add_test(NAME platter_jog_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DTESTBIN=$<TARGET_FILE:gridline_test_platter>
                     -DOUT=${CMAKE_BINARY_DIR}/platter_jog_app -P ${CMAKE_SOURCE_DIR}/tests/platter_jog_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(platter_jog_app PROPERTIES TIMEOUT 900)  # (a slow CI machine: past 400 s; the Zorin laptop 332 s)
    # c080: the mouse on the record end to end, in real time: hand traces at real frame pacing
    # (dropped frames, merged events) through the real interface and audio engine, against the
    # reference scratch loop model (tests/platter_e2e/run.py). GUI test: run it on its own.
    if(Python3_Interpreter_FOUND)
      add_test(NAME platter_mouse_e2e
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/platter_e2e/run.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_BINARY_DIR}/platter_mouse_e2e
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(platter_mouse_e2e PROPERTIES TIMEOUT 900 RUN_SERIAL TRUE)
    endif()
    if(GRIDLINE_COLLAB)
      # Platter in a collaborative project, in every window layout: the jog wheel's encoding change
      # and its undo reach the other person; scratching and nudging stay on this computer.
      add_test(NAME platter_jog_collab_app
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DTESTBIN=$<TARGET_FILE:gridline_test_platter>
                       -DOUT=${CMAKE_BINARY_DIR}/platter_jog_collab_app -P ${CMAKE_SOURCE_DIR}/tests/platter_jog_collab_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(platter_jog_collab_app PROPERTIES TIMEOUT 3000)  # (four layouts of up to 600 s each)
    endif()

    # J-160: audio dragged onto Platter loads on the deck it is dropped on (A or B, lane or panel).
    add_test(NAME platter_drop
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DTESTBIN=$<TARGET_FILE:gridline_test_platter>
                     -DOUT=${CMAKE_BINARY_DIR}/platter_drop -P ${CMAKE_SOURCE_DIR}/tests/platter_drop.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(platter_drop PROPERTIES TIMEOUT 300)

    # J-159: deck passes recorded as automation and notes (pattern and song mode, a new pattern
    # per pass, one undo step each), shown in the piano roll and the playlist.
    add_test(NAME platter_perf_flow
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DTESTBIN=$<TARGET_FILE:gridline_test_platter>
                     -DOUT=${CMAKE_BINARY_DIR}/platter_perf_flow -P ${CMAKE_SOURCE_DIR}/tests/platter_perf_flow.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(platter_perf_flow PROPERTIES TIMEOUT 600)  # (up to 275 s under Weston on CI)

    # J-204: Platter's hot cue pads tapped as fast as the input allows (playing and stopped,
    # alternating pads, Shift, right-click, hot cue keys): every tap lands, nothing sticks.
    add_test(NAME j204_hotcue_taps
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DTESTBIN=$<TARGET_FILE:gridline_test_platter>
                     -DOUT=${CMAKE_BINARY_DIR}/j204_hotcue_taps -P ${CMAKE_SOURCE_DIR}/tests/j204_hotcue_taps.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j204_hotcue_taps PROPERTIES TIMEOUT 400)

    # OSC in the hidden app: messages from a sender beside it change the project; feedback comes back.
    add_test(NAME k201_osc_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DTESTBIN=$<TARGET_FILE:gridline_tests_k201>
                     -DOUT=${CMAKE_BINARY_DIR}/k201_osc_app -P ${CMAKE_SOURCE_DIR}/tests/k201_osc_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k201_osc_app PROPERTIES TIMEOUT 240)

    # J-110: Seltmann's pattern Play button follows every Stop (button, Space, panic, Tools menu,
    # MIDI / remote, focus loss) and plays again with one click.
    add_test(NAME j110_play_state_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DTESTBIN=$<TARGET_FILE:gridline_test_seltmann>
                     -DOUT=${CMAKE_BINARY_DIR}/j110_play_state -P ${CMAKE_SOURCE_DIR}/tests/j110_play_state.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j110_play_state_app PROPERTIES TIMEOUT 300)

    # J-217: audio recorded into the playlist (synthetic input) draws its clip and waveform live; the
    # committed clip equals the last live frame (geometry, peaks), loop passes stack, at 100 % and 200 %.
    add_test(NAME j217_live_take_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/j217_live_take
                     -P ${CMAKE_SOURCE_DIR}/tests/j217_live_take_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j217_live_take_app PROPERTIES TIMEOUT 300)

    # J-181: Kerf's editor: drop zone, loading, tabs and display modes respond, fits at 1280 x 800, layout audit clean.
    add_test(NAME j181_kerf_ui_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DTESTBIN=$<TARGET_FILE:gridline_test_seltmann>
                     -DOUT=${CMAKE_BINARY_DIR}/j181_kerf_ui -P ${CMAKE_SOURCE_DIR}/tests/j181_kerf_ui.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j181_kerf_ui_app PROPERTIES TIMEOUT 600)

    # J-182: Kerf's snap, ruler, marker drag / add on the grid, rename and typed position in the real app.
    add_test(NAME j182_kerf_time_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DTESTBIN=$<TARGET_FILE:gridline_test_seltmann>
                     -DOUT=${CMAKE_BINARY_DIR}/j182_kerf_time -P ${CMAKE_SOURCE_DIR}/tests/j182_kerf_time.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j182_kerf_time_app PROPERTIES TIMEOUT 600)

    # J-190: Kerf slices on the beat grid: the grid menu, region counts and starts on the detected grid, layout audit.
    add_test(NAME j190_kerf_grid_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DTESTBIN=$<TARGET_FILE:gridline_test_seltmann>
                     -DOUT=${CMAKE_BINARY_DIR}/j190_kerf_grid -P ${CMAKE_SOURCE_DIR}/tests/j190_kerf_grid.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j190_kerf_grid_app PROPERTIES TIMEOUT 600)

    # J-184: Pixel Tone pictures: file dialog + undo, drop on the picture (highlight), rack rows, corrupt file.
    add_test(NAME j184_pixeltone_pictures_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DTESTBIN=$<TARGET_FILE:gridline_test_pixeltone>
                     -DOUT=${CMAKE_BINARY_DIR}/j184_pixeltone_pictures -P ${CMAKE_SOURCE_DIR}/tests/j184_pixeltone_pictures.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j184_pixeltone_pictures_app PROPERTIES TIMEOUT 600)

    # J-183: Kerf's layout: no overlapping controls, rows aligned, no clipped or tiny text (1440x960, 1280x800, UI scale 1.5).
    add_test(NAME j183_kerf_layout_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DTESTBIN=$<TARGET_FILE:gridline_test_seltmann>
                     -DOUT=${CMAKE_BINARY_DIR}/j183_kerf_layout -P ${CMAKE_SOURCE_DIR}/tests/j183_kerf_layout.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j183_kerf_layout_app PROPERTIES TIMEOUT 900)

    # J-186: play lights in the real app: channel rack rows light while their channel plays (steps on two
    # channels, a silent and a muted row stay dark); Kerf lights the region a note plays.
    add_test(NAME j186_play_lights_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DTESTBIN=$<TARGET_FILE:gridline_test_seltmann>
                     -DOUT=${CMAKE_BINARY_DIR}/j186_play_lights -P ${CMAKE_SOURCE_DIR}/tests/j186_play_lights.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j186_play_lights_app PROPERTIES TIMEOUT 600)

    # J-112: Space / the Play button / the remote Play while Seltmann's pattern plays (transport stopped) stop the
    # pattern and leave the transport stopped; the next Play plays the song. Window focused or not.
    add_test(NAME j112_play_stops_plugins_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DTESTBIN=$<TARGET_FILE:gridline_test_seltmann>
                     -DOUT=${CMAKE_BINARY_DIR}/j112_play_stops_plugins -P ${CMAKE_SOURCE_DIR}/tests/j112_play_stops_plugins.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j112_play_stops_plugins_app PROPERTIES TIMEOUT 300)

    # J-111: two app windows (hidden, own configs, the app's network settings) collaborate through
    # dev-input "collab" commands: join after a delay, edits converge, both quit and reopen
    # (project file / folder) and reconnect by themselves; a join whose ICE connects late still works.
    if(GRIDLINE_COLLAB)
      add_test(NAME j111_collab_app
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/j111_collab_app
                       -P ${CMAKE_SOURCE_DIR}/tests/j111_collab_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(j111_collab_app PROPERTIES TIMEOUT 900)
      # Installed plugins in a collaborative project: a collaborator without the plugin keeps the
      # channel silent with its state untouched, is listed as lacking it, and after a scan plays it
      # with the shared state and parameters.
      add_test(NAME k078_collab_plugins_app
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DCLAP=${GRIDLINE_CLAP_TESTPLUG}
                       -DOUT=${CMAKE_BINARY_DIR}/k078_collab_plugins_app -P ${CMAKE_SOURCE_DIR}/tests/k078_collab_plugins_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(k078_collab_plugins_app PROPERTIES TIMEOUT 700)
      # K-141: undo / redo through the real shortcuts in two app windows, in each window layout:
      # each person's undo takes back only their own step, redo puts it back.
      add_test(NAME k141_collab_undo_app
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k141_collab_undo_app
                       -P ${CMAKE_SOURCE_DIR}/tests/k141_collab_undo_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(k141_collab_undo_app PROPERTIES TIMEOUT 1500)
      # K-112: collaborators in different window layouts: one song, each other's target, go to it.
      add_test(NAME k112_collab_layouts
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k112_collab_layouts
                       -P ${CMAKE_SOURCE_DIR}/tests/k112_collab_layouts_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(k112_collab_layouts PROPERTIES TIMEOUT 1500)
      # A reset from the Audio clip window's right-click parameter menu, and its undo, reach the collaborator.
      add_test(NAME k462_collab_param_menu
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                       -DOUT=${CMAKE_BINARY_DIR}/k462_collab_param_menu -P ${CMAKE_SOURCE_DIR}/tests/k462_collab_param_menu_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(k462_collab_param_menu PROPERTIES TIMEOUT 900)
      # K-405: Braid edits (islands, splits, Front panel, a modulator moved across, undo) reach a
      # collaborator in another layout.
      add_test(NAME k405_braid_collab
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                       -DOUT=${CMAKE_BINARY_DIR}/k405_braid_collab -P ${CMAKE_SOURCE_DIR}/tests/k405_braid_collab_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(k405_braid_collab PROPERTIES TIMEOUT 900)
      # K-112D (D6, R12-03): a Smart Control mapped in Smooth reaches a collaborator in Studio; saves equal.
      add_test(NAME k112d_smart_collab
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DSONG=${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json
                       -DOUT=${CMAKE_BINARY_DIR}/k112d_smart_collab -P ${CMAKE_SOURCE_DIR}/tests/k112d_smart_collab_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(k112d_smart_collab PROPERTIES TIMEOUT 1000)
      # K-112B (checkpoint 53, R13-02): two Smooth collaborators share the cycle area, the view running on both.
      add_test(NAME k112b_cycle_collab
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DSONG=${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json
                       -DOUT=${CMAKE_BINARY_DIR}/k112b_cycle_collab -P ${CMAKE_SOURCE_DIR}/tests/k112b_cycle_collab_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(k112b_cycle_collab PROPERTIES TIMEOUT 1000)
      # K-106: the tracker and another layout edit one pattern at once (nothing lost) and see each other's cursors.
      add_test(NAME k106_collab
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k106_collab
                       -DWAV=${CMAKE_SOURCE_DIR}/assets/sounds/classic/startup.wav
                       -P ${CMAKE_SOURCE_DIR}/tests/k106_collab_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(k106_collab PROPERTIES TIMEOUT 1600)
      # K-106: the Tracker's Collaboration page: opens from the menu, fits at 1024x640, its actions work (two windows).
      add_test(NAME k106_collab_page_app
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                       -DOUT=${CMAKE_BINARY_DIR}/k106_collab_page_app -P ${CMAKE_SOURCE_DIR}/tests/k106_collab_page_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(k106_collab_page_app PROPERTIES TIMEOUT 900)
      # J-111e: an admin removes someone whose project is open; private copy; leave > keep / delete.
      add_test(NAME j111e_collab_remove_app
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/j111e_collab_remove_app
                       -P ${CMAKE_SOURCE_DIR}/tests/j111e_collab_remove_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(j111e_collab_remove_app PROPERTIES TIMEOUT 1800)
      # J-111d: collaborators' cursors: a simulated collaborator's cursor drawn on top of a floating
      # window (pixel read back) and faded where its spot is not shown; two app windows of other
      # sizes and interface scales map a cursor to the same playlist spot and the same button.
      add_test(NAME j111d_collab_cursors
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/j111d_collab_cursors
                       -P ${CMAKE_SOURCE_DIR}/tests/j111d_collab_cursors.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(j111d_collab_cursors PROPERTIES TIMEOUT 600)
      # J-111f: a live rename reaches the other window (name, title, file, Recent collaborative
      # projects); a rename made while the other Gridline was closed arrives when both are open again.
      add_test(NAME j111_rename_app
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/j111_rename_app
                       -P ${CMAKE_SOURCE_DIR}/tests/j111_rename_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(j111_rename_app PROPERTIES TIMEOUT 900)
      # J-111h: no window changes size after it opened (Share this project, renaming in place,
      # Project info, a window sizing itself to a full-width section), at a large and a small size.
      add_test(NAME j111h_dialog_stable
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/j111h_dialog_stable
                       -P ${CMAKE_SOURCE_DIR}/tests/j111h_dialog_stable.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(j111h_dialog_stable PROPERTIES TIMEOUT 600)
    endif()

    # J-103: a session (demo copy, playing, an editor open) quit by the user, and the layout audit
    # without --screenshot, exit with code 0: no background thread runs into static destruction.
    add_test(NAME j103_clean_exit
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/j103_clean_exit -P ${CMAKE_SOURCE_DIR}/tests/j103_clean_exit.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j103_clean_exit PROPERTIES TIMEOUT 900)
    # J-141: the welcome launcher: logo shows it, Esc returns, tiles open projects, unsaved changes ask first.
    add_test(NAME j141_launcher_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/j141_launcher_app -P ${CMAKE_SOURCE_DIR}/tests/j141_launcher_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j141_launcher_app PROPERTIES TIMEOUT 600)
    # K-119: files the system asks to open (macOS open requests while starting and while running, the
    # argument opened once), projects and tracker modules, unsaved changes asked first.
    if(Python3_Interpreter_FOUND)
      add_test(NAME k119_os_open
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                       -DPY=${Python3_EXECUTABLE} -DOUT=${CMAKE_BINARY_DIR}/k119_os_open -P ${CMAKE_SOURCE_DIR}/tests/k119_os_open.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(k119_os_open PROPERTIES TIMEOUT 600)
      # K-121: a later launch hands its files to the running Gridline (two hidden instances on a
      # private test endpoint): opened with the unsaved-changes prompt, opt-out, stale socket, hidden runs.
      add_test(NAME k121_single_instance
               COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/k121_single_instance.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k121_single_instance
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(k121_single_instance PROPERTIES TIMEOUT 600)
      # K-142 (0.7.8): a hidden Gridline that draws nothing still takes a later launch's request at once.
      add_test(NAME k142_ui_wake_app
               COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/k142_ui_wake_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k142_ui_wake_app
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(k142_ui_wake_app PROPERTIES TIMEOUT 300)
      # K-93: the command palette in each layout and translated: every menu item once, every keymap
      # command once, the shortcut, typing + Enter runs commands, settings, plugins; recent rows.
      add_test(NAME k93_palette_app
               COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/k93_palette_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k93_palette_app
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(k93_palette_app PROPERTIES TIMEOUT 900)
      # 0.7.8: the Settings key on one palette row in every layout.
      add_test(NAME k078_palette_settings_app
               COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/k078_palette_settings_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k078_palette_settings_app
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(k078_palette_settings_app PROPERTIES TIMEOUT 300)
      # 0.7.8: the Stage page in the Tracker (its tab after Mix, its keys, its look and column, the same edits as Studio).
      add_test(NAME k078_tracker_stage_app
               COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/k078_tracker_stage_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k078_tracker_stage_app
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(k078_tracker_stage_app PROPERTIES TIMEOUT 600)
      # 0.7.9: audio dropped on the channel rack becomes a Sampler (browser files, file manager files,
      # a playlist clip with its trims) in Studio, Smooth and the Tracker; other instruments' rows stay.
      add_test(NAME rack_audio_drop_app
               COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/rack_audio_drop_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/rack_audio_drop_app
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(rack_audio_drop_app PROPERTIES TIMEOUT 600)
    endif()
    # J-146: the welcome screen's Collaborative view: rail, tiles, Join, live presence (simulated collaborators).
    add_test(NAME j146_launcher_collab_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/j146_launcher_collab_app
                     -P ${CMAKE_SOURCE_DIR}/tests/j146_launcher_collab_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j146_launcher_collab_app PROPERTIES TIMEOUT 600)
    # K-189: Chater's editor never traps the user: every page and overlay opens and closes back to the main page.
    add_test(NAME k189_chater_pages
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k189_chater_pages
                     -P ${CMAKE_SOURCE_DIR}/tests/k189_chater_pages.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k189_chater_pages PROPERTIES TIMEOUT 600)
    # K-153: every test above opens application windows: label "gui", so a display server's CI job
    # (Xvfb, Weston, mutter, KWin in either window system mode) runs just these: ctest -L gui.
    get_property(_glGuiAfter DIRECTORY PROPERTY TESTS)
    if(_glGuiBefore)
      list(REMOVE_ITEM _glGuiAfter ${_glGuiBefore})
    endif()
    set_property(TEST ${_glGuiAfter} APPEND PROPERTY LABELS gui)
  endif()

  # MIDI through the real system back end (ALSA on Linux, sndio on the BSDs), devices plugged in and
  # out while the app runs. It loads kernel modules or restarts sndiod, so it is registered only when
  # GRIDLINE_MIDI_REAL=1 is set at configure time, on a throwaway CI machine
  # (.github/workflows/midi-real.yml, tools/ci/midi-real.sh); normal builds never see it.
  if("$ENV{GRIDLINE_MIDI_REAL}" STREQUAL "1" AND Python3_Interpreter_FOUND)
    set(_glMidiRealHelper "")
    separate_arguments(_glMidiRealArgs UNIX_COMMAND "$ENV{GRIDLINE_MIDI_REAL_ARGS}")  # --require-kernel, --require-sndiod
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND ALSA_FOUND)
      add_executable(midi-seq-port tools/ci/midi-seq-port.c)
      target_link_libraries(midi-seq-port PRIVATE PkgConfig::ALSA)
      set(_glMidiRealHelper --helper $<TARGET_FILE:midi-seq-port>)
    endif()
    add_test(NAME midi_real_app
             COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/ci/midi-real.py --app $<TARGET_FILE:gridline-app>
                     --demo ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json --out ${CMAKE_BINARY_DIR}/midi_real_app
                     ${_glMidiRealHelper} ${_glMidiRealArgs}
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(midi_real_app PROPERTIES TIMEOUT 900 LABELS midi-real ENVIRONMENT "GRIDLINE_MIDI_REAL=1")
    message(STATUS "MIDI real-device test registered (GRIDLINE_MIDI_REAL=1)")
  endif()

  include(cmake/GridlinePlugins.cmake)  # PH-09: Gridline.clap / Gridline.vst3

  if(WIN32)
    # A window program (no console window); --version / --help print to the console it was
    # started from (main.cpp).
    set_target_properties(gridline-app PROPERTIES WIN32_EXECUTABLE TRUE)
    # Windows layout: the programs with assets\ beside them (main.cpp finds <exe dir>/assets).
    install(TARGETS gridline-app gridline RUNTIME DESTINATION .)
    install(DIRECTORY assets/ DESTINATION assets PATTERN "sounds/src" EXCLUDE)
  else()
    install(TARGETS gridline-app gridline RUNTIME DESTINATION bin)
    install(DIRECTORY assets/ DESTINATION share/gridline/assets PATTERN "sounds/src" EXCLUDE)  # J-48: sound sources stay in the tree
  endif()
  # J-192: the release packages carry yt-dlp and ffmpeg for Import from URL (a folder made by
  # tools/release/fetch-media-tools.py; empty in normal builds, which install them on first use).
  set(GRIDLINE_MEDIA_TOOLS_DIR "" CACHE PATH "Folder with yt-dlp and ffmpeg to install beside the programs (release packages)")
  if(GRIDLINE_MEDIA_TOOLS_DIR)
    if(WIN32)
      install(DIRECTORY "${GRIDLINE_MEDIA_TOOLS_DIR}/" DESTINATION tools USE_SOURCE_PERMISSIONS)
    elseif(NOT APPLE)
      install(DIRECTORY "${GRIDLINE_MEDIA_TOOLS_DIR}/" DESTINATION share/gridline/tools USE_SOURCE_PERMISSIONS)
    endif()
  endif()
  if(UNIX AND NOT APPLE)
    install(FILES assets/linux/gridline.desktop DESTINATION share/applications)
    install(FILES assets/linux/gridline.xml DESTINATION share/mime/packages)
    install(FILES assets/linux/com.lolitemaultes.Gridline.metainfo.xml DESTINATION share/metainfo)  # J-134: software centres
    # K-14: the icon theme sizes plus the scalable one (tools/ci/check-linux-icons.sh checks them).
    foreach(sz 16 24 32 48 64 96 128 256 512)
      install(FILES assets/icons/gridline-app-${sz}.png DESTINATION share/icons/hicolor/${sz}x${sz}/apps RENAME gridline.png)
    endforeach()
    install(FILES assets/icons/gridline-app.svg DESTINATION share/icons/hicolor/scalable/apps RENAME gridline.svg)
  endif()
else()
  message(STATUS "SDL2/OpenGL not found (SDL2: ${SDL2_FOUND}${SDL2PC_FOUND}, OpenGL: ${OPENGL_FOUND}): building the engine, CLI and tests only (no gridline-app)")
endif()

# ---- Windows: version resources, icons and the application manifest ----
# Every executable gets cmake/windows/gridline.manifest (UTF-8 process code page, per-monitor DPI,
# long paths); the programs and the plugins get version information, the programs the icon.
if(WIN32)
  function(gridline_windows_resources target description filename filetype icon)
    set(GL_RC_DESCRIPTION "${description}")
    set(GL_RC_NAME "${target}")
    set(GL_RC_FILENAME "${filename}")
    set(GL_RC_FILETYPE "${filetype}")
    if(icon)
      file(TO_CMAKE_PATH "${CMAKE_SOURCE_DIR}/assets/icons/Gridline.ico" _ico)
      set(GL_RC_ICON "1 ICON \"${_ico}\"")
    else()
      set(GL_RC_ICON "")
    endif()
    configure_file(${CMAKE_SOURCE_DIR}/cmake/windows/gridline.rc.in ${CMAKE_BINARY_DIR}/generated/${target}.rc @ONLY)
    target_sources(${target} PRIVATE ${CMAKE_BINARY_DIR}/generated/${target}.rc)
  endfunction()
  gridline_windows_resources(gridline "Gridline command line" "gridline.exe" "VFT_APP" ON)
  if(TARGET gridline-app)
    gridline_windows_resources(gridline-app "Gridline" "gridline-app.exe" "VFT_APP" ON)
  endif()
  if(TARGET gridline_vst3)
    gridline_windows_resources(gridline_vst3 "Gridline (VST3 plugin)" "Gridline.vst3" "VFT_DLL" OFF)
    gridline_windows_resources(gridline_clap "Gridline (CLAP plugin)" "Gridline.clap" "VFT_DLL" OFF)
  endif()
  if(TARGET gridline_suite_gridline_vst3)  # J-131
    gridline_windows_resources(gridline_suite_gridline_vst3 "Gridline Suite (VST3 plugins)" "Gridline Suite.vst3" "VFT_DLL" OFF)
    gridline_windows_resources(gridline_suite_gridline_clap "Gridline Suite (CLAP plugins)" "Gridline Suite.clap" "VFT_DLL" OFF)
  endif()
  if(TARGET gridline_suite_mini_vst3)  # J-132
    gridline_windows_resources(gridline_suite_mini_vst3 "Gridline Suite Mini (VST3 plugins)" "Gridline Suite Mini.vst3" "VFT_DLL" OFF)
    gridline_windows_resources(gridline_suite_mini_clap "Gridline Suite Mini (CLAP plugins)" "Gridline Suite Mini.clap" "VFT_DLL" OFF)
  endif()
  get_property(_gl_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
  foreach(_t ${_gl_targets})
    get_target_property(_type ${_t} TYPE)
    if(_type STREQUAL "EXECUTABLE")
      target_sources(${_t} PRIVATE ${CMAKE_SOURCE_DIR}/cmake/windows/gridline.manifest)
    elseif(_type STREQUAL "MODULE_LIBRARY")
      # Plugins share output names (Gridline, GridlineTest): their import libraries and export
      # files (.lib / .exp) go to a folder of their own.
      set_target_properties(${_t} PROPERTIES ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/implib/${_t})
    endif()
  endforeach()
endif()

# ---- Linux packages (cpack in the build folder): .tar.gz, .deb, .rpm ----
# Installed under /usr: programs in bin, assets in share/gridline, the desktop entry, icons and
# MIME type; with GRIDLINE_INSTALL_PLUGINS=ON also lib/vst3/Gridline.vst3 and lib/clap/Gridline.clap.
if(UNIX AND NOT APPLE)
  set(CPACK_PACKAGE_NAME gridline)
  set(CPACK_PACKAGE_VENDOR "Gridline")
  # Package versions: numbers for CPack, 0.7.0~beta.1 for Debian (sorts before 0.7.0), Version
  # 0.7.0 + Release 0.1.beta.1 for rpm; the file names carry the full version.
  set(CPACK_PACKAGE_VERSION ${GRIDLINE_VERSION_NUMERIC})
  set(CPACK_DEBIAN_PACKAGE_VERSION ${GRIDLINE_VERSION_DEB})
  set(CPACK_RPM_PACKAGE_VERSION ${GRIDLINE_VERSION_NUMERIC})
  set(CPACK_RPM_PACKAGE_RELEASE ${GRIDLINE_VERSION_RPM_RELEASE})
  set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Pattern-based music workstation")
  set(CPACK_PACKAGE_DESCRIPTION "Gridline is a pattern-based digital audio workstation: channel rack, piano roll, playlist, mixer, built-in instruments and effects, VST3 / CLAP / VST2 / LV2 plugin hosting, and FL Studio project import and export.")
  set(CPACK_PACKAGE_HOMEPAGE_URL "https://github.com/lolitemaultes/Gridline")
  set(CPACK_PACKAGE_CONTACT "Gridline <188165912+lolitemaultes@users.noreply.github.com>")
  set(CPACK_PACKAGING_INSTALL_PREFIX /usr)
  set(CPACK_STRIP_FILES ON)
  if(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
    set(_gl_deb_arch arm64)
    set(_gl_rpm_arch aarch64)
  else()
    set(_gl_deb_arch amd64)
    set(_gl_rpm_arch x86_64)
  endif()
  set(CPACK_PACKAGE_FILE_NAME "Gridline-${GRIDLINE_VERSION_FULL}-linux-${_gl_rpm_arch}")
  set(CPACK_DEBIAN_PACKAGE_ARCHITECTURE ${_gl_deb_arch})
  set(CPACK_DEBIAN_FILE_NAME "Gridline-${GRIDLINE_VERSION_FULL}-linux-${_gl_deb_arch}.deb")
  set(CPACK_DEBIAN_PACKAGE_SECTION sound)
  set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
  set(CPACK_RPM_PACKAGE_ARCHITECTURE ${_gl_rpm_arch})
  set(CPACK_RPM_FILE_NAME "Gridline-${GRIDLINE_VERSION_FULL}-linux-${_gl_rpm_arch}.rpm")
  set(CPACK_RPM_PACKAGE_LICENSE "GPL-3.0-or-later")
  set(CPACK_RPM_PACKAGE_GROUP "Applications/Multimedia")
  set(CPACK_RPM_PACKAGE_URL "https://github.com/lolitemaultes/Gridline")
  set(CPACK_RPM_EXCLUDE_FROM_AUTO_FILELIST_ADDITION /usr/share/applications /usr/share/icons /usr/share/icons/hicolor /usr/share/mime
      /usr/share/mime/packages /usr/share/metainfo /usr/lib/vst3 /usr/lib/clap)
  # K-119: the file type and desktop entry caches. The .deb needs no script: dpkg's triggers of
  # shared-mime-info and desktop-file-utils refresh them. The .rpm runs one where no trigger does.
  set(CPACK_RPM_POST_INSTALL_SCRIPT_FILE ${CMAKE_SOURCE_DIR}/cmake/linux/rpm-refresh-caches.sh)
  set(CPACK_RPM_POST_UNINSTALL_SCRIPT_FILE ${CMAKE_SOURCE_DIR}/cmake/linux/rpm-refresh-caches.sh)
  if(NOT CPACK_GENERATOR)
    set(CPACK_GENERATOR "TGZ;DEB;RPM")
  endif()
  include(CPack)
endif()


# K-172: no button keeps the toggle-on look switched on for good (a main action is a primary button).
add_test(NAME k172_primary_audit COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_SOURCE_DIR}/src -P ${CMAKE_SOURCE_DIR}/tests/k172_primary_audit.cmake)

# K-136: built-in plugin windows open at 85 % by default (Settings > Interface). The tests that
# drive editors by their design coordinates run them at 100 %; the plugin window size tests
# (k136_plugin_size_app, k19_editor_zoom_app) clear this to test the real setting.
get_property(GL_ALL_TESTS DIRECTORY PROPERTY TESTS)
if(GL_ALL_TESTS)
  set_property(TEST ${GL_ALL_TESTS} APPEND PROPERTY ENVIRONMENT "GRIDLINE_PLUGIN_WINDOW_SIZE=1")
  # Tests never play through the speakers: every test uses SDL's silent audio driver (the engine
  # still runs, nothing reaches the sound card). The app's --hidden runs default to it as well.
  set_property(TEST ${GL_ALL_TESTS} APPEND PROPERTY ENVIRONMENT "SDL_AUDIODRIVER=dummy")
  # Tests never show a window on the user's screen or take the keyboard (src/host/ui/QuietWindows.h,
  # docs/quiet-windows.md): quiet windows in every process a test starts, and SDL's start-up
  # activation off in test programs that start SDL themselves. -DGRIDLINE_TEST_QUIET_WINDOWS=OFF
  # shows the windows again (a developer watching a test).
  option(GRIDLINE_TEST_QUIET_WINDOWS "Tests keep their windows off the screen and never activate" ON)
  if(GRIDLINE_TEST_QUIET_WINDOWS)
    set_property(TEST ${GL_ALL_TESTS} APPEND PROPERTY ENVIRONMENT "GRIDLINE_QUIET_WINDOWS=1")
    if(APPLE)
      set_property(TEST ${GL_ALL_TESTS} APPEND PROPERTY ENVIRONMENT "SDL_MAC_BACKGROUND_APP=1")
    endif()
  else()
    set_property(TEST ${GL_ALL_TESTS} APPEND PROPERTY ENVIRONMENT "GRIDLINE_QUIET_WINDOWS=0")
  endif()
endif()

# Slow test machines (software-rendered frames on small ARM runners, as in the Chromebook container
# on CI): -DGRIDLINE_TEST_TIMEOUT_SCALE=<n> multiplies every test's own time limit by n.
set(GRIDLINE_TEST_TIMEOUT_SCALE 1 CACHE STRING "Multiply each test's own TIMEOUT by this whole number (slow test machines)")
if(GL_ALL_TESTS AND NOT GRIDLINE_TEST_TIMEOUT_SCALE EQUAL 1)
  foreach(t IN LISTS GL_ALL_TESTS)
    get_test_property(${t} TIMEOUT limit)
    if(limit)
      math(EXPR limit "${limit} * ${GRIDLINE_TEST_TIMEOUT_SCALE}")
      set_tests_properties(${t} PROPERTIES TIMEOUT ${limit})
    endif()
  endforeach()
endif()
