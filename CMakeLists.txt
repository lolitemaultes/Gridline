cmake_minimum_required(VERSION 3.16)
project(gridline VERSION 0.8.0 LANGUAGES C CXX)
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
  # Identical audio and exports on every CPU: GCC, and Clang since 14 (Xcode 14), fuse a*b+c into one
  # rounding (FMA) wherever the CPU has it (Apple Silicon and other aarch64, and x86 with -march), unlike
  # MSVC; the reference captures expect separate roundings. tests/test_float_rounding.cpp shows it.
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options(-ffp-contract=off)
  endif()
  if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    # GCC 11.0 to 11.4, 12.0 to 12.3 and 13.0 to 13.1 generate wrong code at -O3: when two filters run one
    # behind the other on left and right, the pair is computed together and the rounding to float between
    # them is left out, so the sound differs in its last bit (found in Plasma's Utility effect with 11.4;
    # tests/test_float_rounding.cpp shows it). 11.5, 12.4, 13.2 and 14 are right.
    if((CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 11 AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 11.5)
       OR (CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 12 AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 12.4)
       OR (CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 13 AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 13.2))
      add_compile_options(-fno-tree-slp-vectorize)
    endif()
    # GCC 11 and 12 inline more than 13, and the single plugins have a size budget (tests/k484_singles_lean.cmake).
    # Measured with 11.4, JunctionFX (budget 47,104 KB): 47,264 KB as is, 45,392 with the interface at -O2 and the line
    # above. With 12.3: 44,224. No audio code is in that library.
    if(CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 11 AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 13)
      set(GRIDLINE_UI_OPTIMISE $<$<CONFIG:Release>:-O2>)  # the gridline_ui library: windows and editors
    endif()
    # K-724: GCC 16 makes bigger files than 10 to 15, and the single plugins have a size budget (tests/k484_singles_lean.cmake).
    # Measured, JunctionFX (budget 47,104 KB): 50,591 KB as is; 48,155 with the interface at -O2; 46,851 with the relocation
    # table packed as well. The engine's code keeps its optimisation. GCC 10 and 13 to 15 get none of this.
    # K-751: Alpine's GCC (musl; it protects the stack and checks buffers by default) makes them 2 MB too big as well.
    set(GL_MUSL OFF)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
      include(CheckSymbolExists)
      check_symbol_exists(__GLIBC__ features.h GL_HAVE_GLIBC)
      if(NOT GL_HAVE_GLIBC)
        set(GL_MUSL ON)
      endif()
    endif()
    if(CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 16 OR GL_MUSL)
      include(CheckCXXCompilerFlag)
      include(CheckCXXSourceRuns)
      # It also calls the one function it finds in a table of functions directly: that pulled the plugin scan into Trim and
      # Plasma, which never scan.
      check_cxx_compiler_flag(-fspeculatively-call-stored-functions GL_HAVE_SPECULATIVE_STORED_CALLS)
      if(GL_HAVE_SPECULATIVE_STORED_CALLS)
        add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-fno-speculatively-call-stored-functions>)
      endif()
      set(GRIDLINE_UI_OPTIMISE $<$<CONFIG:Release>:-O2>)  # the gridline_ui library: windows and editors, no audio
      if(NOT CMAKE_CROSSCOMPILING)  # runs only where the system can load such a file (glibc 2.36 or newer)
        set(CMAKE_REQUIRED_LINK_OPTIONS -Wl,-z,pack-relative-relocs)
        check_cxx_source_runs("int main() { return 0; }" GL_HAVE_PACKED_RELOCS)
        unset(CMAKE_REQUIRED_LINK_OPTIONS)
        if(GL_HAVE_PACKED_RELOCS)
          set(GRIDLINE_SINGLE_LINK "LINKER:-z,pack-relative-relocs")  # cmake/GridlineSingles.cmake
        endif()
      endif()
    endif()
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
if(UNIX AND NOT APPLE AND CMAKE_SIZEOF_VOID_P EQUAL 4)
  add_compile_definitions(_FILE_OFFSET_BITS=64)  # K-779: files past 2 GB (off_t, fseeko) on 32-bit Linux too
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
# Every test program, probe and test-only library, about 1,000 build steps. OFF for packages, which run none of them: what is
# installed stays the same (tests/k852_no_tests.py). CMake's own -DBUILD_TESTING=OFF does it too.
option(GRIDLINE_BUILD_TESTS "Build and register the tests" ON)
set(GL_TESTS ${GRIDLINE_BUILD_TESTS})
if(DEFINED BUILD_TESTING AND NOT BUILD_TESTING)
  set(GL_TESTS OFF)
endif()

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
# K-475 A7: host/a11y (the screen-reader bridge's caller) belongs to the app alone (cmake/GridlineA11y.cmake).
list(FILTER GRIDLINE_CORE_SRC EXCLUDE REGEX "/src/host/a11y/")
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
  # K-559: dragging files out of Gridline on macOS was written on Linux and has never been compiled or run on a Mac: off
  # until handoff/k552-mac-keys/MAC-CHECKS.md (its K-559 part) has been gone through.
  option(GRIDLINE_MAC_DRAG_OUT "Files can be dragged out of Gridline on macOS (not tried on a Mac yet)" OFF)
  if(GRIDLINE_MAC_DRAG_OUT)
    add_compile_definitions(GRIDLINE_MAC_DRAG_OUT=1)
  else()
    list(FILTER GRIDLINE_CORE_MM EXCLUDE REGEX "/DragOutMac\\.mm$")
  endif()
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
# Networking: libjuice 1.7.4 (MPL-2.0, ICE / STUN / TURN, one change: its VERSION.txt), libplum 0.6.0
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
  # K-535 A14: picohash (hash.c, hmac.c) calls its functions through pointers of another type; clang's function-type
  # check (-fsanitize=function, part of undefined) stopped every sanitizer collaboration run there. The vendored library
  # is built without that one check (no effect without sanitizers; GCC has no such check).
  target_compile_options(gridline_juice PRIVATE $<$<C_COMPILER_ID:Clang,AppleClang>:-fno-sanitize=function>)
  set_target_properties(gridline_juice PROPERTIES POSITION_INDEPENDENT_CODE ON C_STANDARD 11)
  target_link_libraries(gridline_juice PRIVATE Threads::Threads)
  if(WIN32)
    target_link_libraries(gridline_juice PUBLIC ws2_32 bcrypt)
  endif()
  # libplum 0.6.0 (MPL-2.0, vendored with two small changes, see its VERSION.txt): router port mapping (PCP / NAT-PMP / UPnP-IGD).
  file(GLOB GRIDLINE_PLUM_SRC CONFIGURE_DEPENDS third_party/libplum/src/*.c)
  add_library(gridline_plum STATIC ${GRIDLINE_PLUM_SRC})
  target_include_directories(gridline_plum SYSTEM PUBLIC third_party/libplum/include)
  target_include_directories(gridline_plum PRIVATE third_party/libplum/include/plum third_party/libplum/src)
  target_compile_definitions(gridline_plum PUBLIC PLUM_STATIC PRIVATE PLUM_EXPORTS $<$<CONFIG:Release>:RELEASE=1>)
  # libjuice and libplum share internal helper names (addr.c, udp.c, timestamp.c): the plum copies
  # are renamed at compile time so both link into one program (by the definitions below, not in the sources).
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
                        "-framework AppKit" "-framework CoreGraphics" "-framework Foundation" "-framework Security" "-framework IOKit"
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

add_executable(gridline src/cli/main.cpp src/cli/Bench.cpp src/cli/BenchMod.cpp src/cli/FlpTools.cpp src/cli/McpCli.cpp src/cli/CollabCli.cpp src/cli/SuiteCli.cpp
               src/cli/SuiteReleaseCheck.cpp src/cli/StemsCli.cpp)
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

find_package(Python3 COMPONENTS Interpreter QUIET)  # (the screen-reader bridge's licence check needs it too)

if(GL_TESTS)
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
# K-482 H1 (GSF step 0): the path grammar and the static path registry (windows, commands, plugin parameters, settings).
add_executable(gridline_tests_k482_paths tests/test_k482_paths.cpp)
target_link_libraries(gridline_tests_k482_paths PRIVATE gridline_core)
target_include_directories(gridline_tests_k482_paths PRIVATE src tests)
target_compile_options(gridline_tests_k482_paths PRIVATE ${GL_WARN})
add_test(NAME k482_paths COMMAND gridline_tests_k482_paths WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-482 H3: the .gsfhelp help-topic parser and resolution (core/GsfHelp), the runtime half of tools/help/gsfhelp.py.
add_executable(gridline_tests_k482_help tests/test_k482_help.cpp)
target_link_libraries(gridline_tests_k482_help PRIVATE gridline_core)
target_include_directories(gridline_tests_k482_help PRIVATE src tests)
target_compile_options(gridline_tests_k482_help PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_k482_help PRIVATE GL_SOURCE_DIR="${CMAKE_SOURCE_DIR}")  # reads help/
add_test(NAME k482_help COMMAND gridline_tests_k482_help WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-861: the help search finds what it found, in the same order, without copying every text.
add_executable(gridline_tests_k861_help_search tests/test_k861_help_search.cpp)
target_link_libraries(gridline_tests_k861_help_search PRIVATE gridline_core)
target_include_directories(gridline_tests_k861_help_search PRIVATE src tests)
target_compile_options(gridline_tests_k861_help_search PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_k861_help_search PRIVATE GL_SOURCE_DIR="${CMAKE_SOURCE_DIR}")  # reads help/
add_test(NAME k861_help_search COMMAND gridline_tests_k861_help_search WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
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
add_executable(gridline_tests_k581_cliplock tests/test_k581_cliplock.cpp)
target_link_libraries(gridline_tests_k581_cliplock PRIVATE gridline_core)
target_include_directories(gridline_tests_k581_cliplock PRIVATE src tests)
target_compile_options(gridline_tests_k581_cliplock PRIVATE ${GL_WARN})
add_test(NAME k581_cliplock COMMAND gridline_tests_k581_cliplock WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_k581_recording tests/test_k581_recording.cpp)
target_link_libraries(gridline_tests_k581_recording PRIVATE gridline_core)
target_include_directories(gridline_tests_k581_recording PRIVATE src tests)
target_compile_options(gridline_tests_k581_recording PRIVATE ${GL_WARN})
add_test(NAME k581_recording COMMAND gridline_tests_k581_recording WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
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
foreach(t c080_safety c080_undo_memory k495_export_session k495_crash_stage)
  add_executable(gridline_tests_${t} tests/test_${t}.cpp)
  target_link_libraries(gridline_tests_${t} PRIVATE gridline_core)
  target_include_directories(gridline_tests_${t} PRIVATE src tests)
  target_compile_options(gridline_tests_${t} PRIVATE ${GL_WARN})
  add_test(NAME ${t} COMMAND gridline_tests_${t} WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
endforeach()
# K-472 V1-V2: the versions store (names, ids, crash and power-loss safety, thinning, budgets, the
# free-space floor, the worker, settings migration, the crash report's live copy).
add_executable(gridline_tests_versions_store tests/test_versions_store.cpp)
target_link_libraries(gridline_tests_versions_store PRIVATE gridline_core)
target_include_directories(gridline_tests_versions_store PRIVATE src tests)
target_compile_options(gridline_tests_versions_store PRIVATE ${GL_WARN})
add_test(NAME versions_store COMMAND gridline_tests_versions_store WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-474 M1/M3 (0.8.0): the dropout counter (device callbacks against their deadline), the realtime path
# bit-identical over 1-8 threads with every block shared out, and the paced engine driver.
add_executable(gridline_tests_k474_paced tests/test_k474_paced.cpp)
target_link_libraries(gridline_tests_k474_paced PRIVATE gridline_core)
target_include_directories(gridline_tests_k474_paced PRIVATE src tests)
target_compile_options(gridline_tests_k474_paced PRIVATE ${GL_WARN})
add_test(NAME k474_dropouts COMMAND gridline_tests_k474_paced dropouts WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k474_dropouts PROPERTIES RUN_SERIAL TRUE)  # (it times real callbacks: a busy CI machine held one 128 ms)
add_test(NAME k474_rt_identity COMMAND gridline_tests_k474_paced identity WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_test(NAME k474_paced COMMAND gridline_tests_k474_paced paced WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-474 T-8: the bus set in real time with its latencies changing; T-4: the workers follow the device buffer.
add_test(NAME k474_latency_changes COMMAND gridline_tests_k474_paced latency WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_test(NAME k474_worker_period COMMAND gridline_tests_k474_paced period WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-474 T-3: critical path first changes the order of work only, never the sound.
add_test(NAME k474_critical_path COMMAND gridline_tests_k474_paced critical WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-474 T-2: the parallel gate's lines per buffer class (pure logic).
add_test(NAME k474_gate_classes COMMAND gridline_tests_k474_paced gate WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k474_rt_identity PROPERTIES TIMEOUT 600)
set_tests_properties(k474_paced PROPERTIES TIMEOUT 300 RUN_SERIAL TRUE LABELS "perf")
# K-471 P2 (0.8.0): parameter edits patched into the playing program (bit-identical to a build), no build per drag frame.
add_executable(gridline_tests_k471_params_patch tests/test_k471_params_patch.cpp)
target_link_libraries(gridline_tests_k471_params_patch PRIVATE gridline_core)
target_include_directories(gridline_tests_k471_params_patch PRIVATE src tests)
target_compile_options(gridline_tests_k471_params_patch PRIVATE ${GL_WARN})
add_test(NAME k471_params_doc COMMAND gridline_tests_k471_params_patch doc WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_test(NAME k471_params_drag COMMAND gridline_tests_k471_params_patch drag WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_test(NAME k471_rows COMMAND gridline_tests_k471_params_patch rows WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_test(NAME k471_layers COMMAND gridline_tests_k471_params_patch layers WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_test(NAME k471_params_identity COMMAND gridline_tests_k471_params_patch identity WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k471_params_identity PROPERTIES TIMEOUT 1800)

# K-471 P2/P3 (0.8.0): quick wins counted (no allocation per known translation, the collaboration panel's plugin
# list without the song's text, serializations on the interface thread counted).
add_executable(gridline_tests_k471_quick tests/test_k471_quick.cpp)
target_link_libraries(gridline_tests_k471_quick PRIVATE gridline_core)
target_include_directories(gridline_tests_k471_quick PRIVATE src tests)
target_compile_options(gridline_tests_k471_quick PRIVATE ${GL_WARN})
add_test(NAME k471_quick COMMAND gridline_tests_k471_quick WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-471 P4: the song's id look-ups on the interface thread (an index), and a mutation fuzz against a plain search.
add_executable(gridline_tests_k471_id_index tests/test_k471_id_index.cpp)
target_link_libraries(gridline_tests_k471_id_index PRIVATE gridline_core)
target_include_directories(gridline_tests_k471_id_index PRIVATE src tests)
target_compile_options(gridline_tests_k471_id_index PRIVATE ${GL_WARN})
add_test(NAME k471_id_visits COMMAND gridline_tests_k471_id_index visits WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_test(NAME k471_id_fuzz COMMAND gridline_tests_k471_id_index fuzz WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_test(NAME k471_id_macros COMMAND gridline_tests_k471_id_index macros WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-471 S1b: an FL import's origin data shared by every copy of the song (copy on write).
add_executable(gridline_tests_k471_cow_origin tests/test_k471_cow_origin.cpp)
target_link_libraries(gridline_tests_k471_cow_origin PRIVATE gridline_core)
target_include_directories(gridline_tests_k471_cow_origin PRIVATE src tests)
target_compile_options(gridline_tests_k471_cow_origin PRIVATE ${GL_WARN})
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 11)
  target_compile_options(gridline_tests_k471_cow_origin PRIVATE -Wno-mismatched-new-delete)  # (its operator new is malloc)
endif()
add_test(NAME k471_cow_origin COMMAND gridline_tests_k471_cow_origin WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

# K-471 P0 (0.8.0), benchmark B0: the core's costs on the benchmark projects; counting gates fail it
# (undo bytes per edit, load/save round trip, the projects' sizes), times are reported only.
add_executable(gridline_tests_perf_core tests/test_perf_core.cpp)
target_link_libraries(gridline_tests_perf_core PRIVATE gridline_core)
target_include_directories(gridline_tests_perf_core PRIVATE src tests)
target_compile_options(gridline_tests_perf_core PRIVATE ${GL_WARN})
add_test(NAME perf_core COMMAND gridline_tests_perf_core WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(perf_core PROPERTIES TIMEOUT 900 RUN_SERIAL TRUE LABELS "perf")

# K-471: L's effects come to rest within 40 s of engine time, whatever the machine's speed (about 40 s on one core).
add_executable(gridline_tests_k471_rest_L tests/test_k471_rest_L.cpp)
target_link_libraries(gridline_tests_k471_rest_L PRIVATE gridline_core)
target_include_directories(gridline_tests_k471_rest_L PRIVATE src tests)
target_compile_options(gridline_tests_k471_rest_L PRIVATE ${GL_WARN})
add_test(NAME k471_rest_L COMMAND gridline_tests_k471_rest_L WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k471_rest_L PROPERTIES TIMEOUT 900 RUN_SERIAL TRUE LABELS "perf")

# K-321 (0.8.0): the Track Receipt's recorder adds at most 3 % to an export (worst case, median of 5).
add_executable(gridline_tests_perf_receipt_recorder tests/test_perf_receipt_recorder.cpp)
target_link_libraries(gridline_tests_perf_receipt_recorder PRIVATE gridline_core)
target_include_directories(gridline_tests_perf_receipt_recorder PRIVATE src tests)
target_compile_options(gridline_tests_perf_receipt_recorder PRIVATE ${GL_WARN})
add_test(NAME perf_receipt_recorder COMMAND gridline_tests_perf_receipt_recorder WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(perf_receipt_recorder PROPERTIES TIMEOUT 900 SKIP_RETURN_CODE 77 RUN_SERIAL TRUE LABELS "perf")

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
set_tests_properties(k112_dbus_menu PROPERTIES RUN_SERIAL TRUE)  # (it times single calls, 5 ms at most: tests beside it take the processor away)
add_executable(gridline_tests_key_sets tests/test_key_sets.cpp)
target_link_libraries(gridline_tests_key_sets PRIVATE gridline_core)
target_include_directories(gridline_tests_key_sets PRIVATE src tests)
target_compile_options(gridline_tests_key_sets PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_key_sets PRIVATE GL_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
add_test(NAME k112_keys COMMAND gridline_tests_key_sets WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-532 (e, f): the Clips view lists are saved; a damaged settings file is kept and never overwritten unseen.
add_executable(gridline_tests_k532_settings tests/test_k532_settings.cpp)
target_link_libraries(gridline_tests_k532_settings PRIVATE gridline_core)
target_include_directories(gridline_tests_k532_settings PRIVATE src tests)
target_compile_options(gridline_tests_k532_settings PRIVATE ${GL_WARN})
add_test(NAME k532_settings COMMAND gridline_tests_k532_settings WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_k533_settings tests/test_k533_settings.cpp)
target_link_libraries(gridline_tests_k533_settings PRIVATE gridline_core)
target_include_directories(gridline_tests_k533_settings PRIVATE src tests)
target_compile_options(gridline_tests_k533_settings PRIVATE ${GL_WARN})
add_test(NAME k533_settings COMMAND gridline_tests_k533_settings WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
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
  # K-498: every shipped Linux binary's debug info moves into the symbols zip (tools/release/split-symbols.sh,
  # and the release workflow runs it before packing).
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_test(NAME k498_split_symbols COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k498_split_symbols.py ${CMAKE_SOURCE_DIR}
             ${CMAKE_BINARY_DIR}/k498_split_symbols WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  endif()
  # K-731: the single plugins' assets are embedded on Windows too (its shell keeps the backslash of an escaped semicolon).
  add_test(NAME k731_embed_lists COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k731_embed_lists.py ${CMAKE_SOURCE_DIR} ${CMAKE_COMMAND})
  # K-452: Studio's menu rows reachable in Smooth and Clips (or on the test's written keep list).
  # K-535 (A3, A4): every file that marks text is read by the extractor, and gridline.pot is up to date.
  add_test(NAME k598_colour_rule_self COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/test_colour_rule.py)  # K-598: the hue test itself
  add_test(NAME k535_i18n_sources COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k535_i18n_sources.py ${CMAKE_SOURCE_DIR})
  # K-321o: no CMake test script reads a match's group where it is empty (such a check can never fail).
  add_test(NAME cmake_match_groups COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/cmake_match_groups.py ${CMAKE_SOURCE_DIR})
  # No source nests its blocks deeper than half of what MSVC takes (C1061): it counts every else-if as one more.
  add_test(NAME nesting_depth COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/nesting_depth.py ${CMAKE_SOURCE_DIR})
  # K-779: no fseek or ftell: their position has 32 bits on Windows, so a file past 2 GB fails there only.
  add_test(NAME k779_file_positions COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k779_file_positions.py ${CMAKE_SOURCE_DIR})
  # K-545: a name with a context mark (C_) is shown through i18n::tr, never written raw.
  add_test(NAME k545_context_names COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k545_context_names.py ${CMAKE_SOURCE_DIR})
  # K-321 c: every audio file writer in src/ says how the file keeps its Track Receipt trail.
  add_test(NAME k321_writers COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k321_writers.py ${CMAKE_SOURCE_DIR})
  # K-570: a table with a bordered or shaded row starts through ui::BeginRowTable, so no text touches its edge.
  add_test(NAME k570_row_tables COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k570_row_tables.py ${CMAKE_SOURCE_DIR})
  # K-515: "struct X;" and "class X;" say what X's definition says (Microsoft's compiler puts the word into the link name).
  add_test(NAME k515_declarations COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k515_declarations.py ${CMAKE_SOURCE_DIR})
  add_test(NAME k515_declarations_selftest COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k515_declarations.py --self-test)
  # K-535: counted sentences go through i18n::plural; the baseline of the rest only shrinks.
  add_test(NAME k535_count_sentences COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k535_count_sentences.py ${CMAKE_SOURCE_DIR})
  # K-545: no translation names a label in English once the label itself is translated.
  add_test(NAME k545_stale_label_names COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k545_stale_label_names.py
           WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
  # K-545: every menu text is in gridline.pot, whichever helper or table it comes from.
  add_test(NAME k545_menu_texts COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k545_menu_texts.py ${CMAKE_SOURCE_DIR})
  # K-482 H3: the help checker's rules on fixtures (tools/help/check_help.py), then the repo's help/ tree against
  # the app's registry (help.missing may only fall: help/baseline.tsv) and assets/help/help.json up to date.
  # GSF: a button that shows a name of the user's has an id of its own (its text would name its path, and paths go into crash reports).
  add_test(NAME gsf_button_names COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/gsf_button_names.py ${CMAKE_SOURCE_DIR} --test)
  add_test(NAME k482_help_check COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k482_help_check.py ${CMAKE_SOURCE_DIR})
  # K-482 H10: help.pot holds every topic text; help catalogues keep placeholders; German covers the F1 wave.
  add_test(NAME k482_help_po COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k482_help_po.py ${CMAKE_SOURCE_DIR})
  add_test(NAME k482_help_repo COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tools/help/check_help.py --gridline $<TARGET_FILE:gridline>)
  # K-482 H9: the in-app Coverage view's numbers (gridline help-coverage) are check_help --coverage's.
  add_test(NAME k482_help_coverage COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k482_help_coverage.py ${CMAKE_SOURCE_DIR} $<TARGET_FILE:gridline>)
  add_test(NAME k482_help_build COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tools/help/help_build.py --check)
  # Q-17: Gridline's own code compiles warning-free with the sanitizer flags too (compile-only, no second build).
  # Runs only when asked for: GRIDLINE_SANITIZER_CHECK=1 ctest -L sanitizer (skipped otherwise, and without a compdb).
  add_test(NAME q17_sanitizer_warnings
           COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/q17_sanitizer_warnings.py ${CMAKE_BINARY_DIR} ${CMAKE_SOURCE_DIR} -j 4)
  set_tests_properties(q17_sanitizer_warnings PROPERTIES LABELS sanitizer SKIP_RETURN_CODE 77 TIMEOUT 7200 RUN_SERIAL TRUE)
  # K-535 triage item 1: controls kept only for FL projects say so; help and the parameter audit match the code.
  add_test(NAME k535_kept_for_fl COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k535_kept_for_fl.py ${CMAKE_SOURCE_DIR})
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
  # K-792: what the release tool writes for every system, read by the installer the app uses (stand-in plugins).
  add_test(NAME k792_release_downloads COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k792_release_downloads.py
           $<TARGET_FILE:gridline> ${CMAKE_SOURCE_DIR} WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  # K-474 T-9 / K-471 P0 (0.8.0): the benchmark tools themselves: `gridline bench --realtime` gives a complete
  # JSON for a short paced run, --make-project writes a project that loads, --micro reports its measures,
  # and tools/perf/compare.py judges two runs (format checks, never timing).
  add_test(NAME perf_bench_smoke COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/perf/perf_bench_smoke.py $<TARGET_FILE:gridline>
                                         ${CMAKE_SOURCE_DIR}/tools/perf ${CMAKE_BINARY_DIR}/perf_bench_smoke ${CMAKE_BINARY_DIR}/test-clap/GridlineTest.clap)  # (the CLAP test plugin: set further down)
  set_tests_properties(perf_bench_smoke PROPERTIES TIMEOUT 300 RUN_SERIAL TRUE LABELS "perf")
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
# K-524: record with no track ready asks to set one up: the decision and the set-up edit.
add_executable(gridline_tests_k524 tests/test_k524.cpp)
target_link_libraries(gridline_tests_k524 PRIVATE gridline_core)
target_include_directories(gridline_tests_k524 PRIVATE tests)
target_compile_options(gridline_tests_k524 PRIVATE ${GL_WARN})
add_test(NAME k524_record_setup COMMAND gridline_tests_k524 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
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
# K-479 P1: the played log (everything played kept for a while): ring, thinning, two feeders, the last phrase,
# settings, the score logger on it.
# K-479 P3: Capture what I just played: replay, placement, loops and punch, the mark and undo, R6 / R12.
add_executable(gridline_tests_k479_capture tests/test_k479_capture.cpp)
target_link_libraries(gridline_tests_k479_capture PRIVATE gridline_core)
target_include_directories(gridline_tests_k479_capture PRIVATE src tests)
target_compile_options(gridline_tests_k479_capture PRIVATE ${GL_WARN})
add_test(NAME k479_capture COMMAND gridline_tests_k479_capture WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-479 P4: the tempo guess on a generated corpus.
add_executable(gridline_tests_k477_context tests/test_k477_context.cpp)
target_link_libraries(gridline_tests_k477_context PRIVATE gridline_core)
target_include_directories(gridline_tests_k477_context PRIVATE src tests)
target_compile_options(gridline_tests_k477_context PRIVATE ${GL_WARN})
add_test(NAME k477_context COMMAND gridline_tests_k477_context WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

# K-477 H1: the chord lane in the engine allocates nothing and renders the same at any block size.
add_executable(gridline_tests_k477_realtime tests/test_k477_realtime.cpp)
target_link_libraries(gridline_tests_k477_realtime PRIVATE gridline_core)
target_include_directories(gridline_tests_k477_realtime PRIVATE src tests)
target_compile_options(gridline_tests_k477_realtime PRIVATE ${GL_WARN})
add_test(NAME k477_realtime COMMAND gridline_tests_k477_realtime WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

# K-477 H2: chord snap, tone roles, the lane chord stamp's voicing, the engine's MIDI chord snap.
add_executable(gridline_tests_k477_piano tests/test_k477_piano.cpp)
target_link_libraries(gridline_tests_k477_piano PRIVATE gridline_core)
target_include_directories(gridline_tests_k477_piano PRIVATE src tests)
target_compile_options(gridline_tests_k477_piano PRIVATE ${GL_WARN})
add_test(NAME k477_piano COMMAND gridline_tests_k477_piano WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

# K-560 S0: the piano roll's list is the one a selection counts in (chat references, rendering selected notes).
add_executable(gridline_tests_k560_selection tests/test_k560_selection.cpp)
target_link_libraries(gridline_tests_k560_selection PRIVATE gridline_core)
target_include_directories(gridline_tests_k560_selection PRIVATE src tests)
target_compile_options(gridline_tests_k560_selection PRIVATE ${GL_WARN})
add_test(NAME k560_selection COMMAND gridline_tests_k560_selection WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-560 S1-S3: written music from a pattern's notes: rhythm, played timing, spelling, the page (voices, stems, accidentals).
foreach(t notation played spell engrave plate clef score)
  add_executable(gridline_tests_k560_${t} tests/test_k560_${t}.cpp)
  target_link_libraries(gridline_tests_k560_${t} PRIVATE gridline_core)
  target_include_directories(gridline_tests_k560_${t} PRIVATE src tests)
  target_compile_options(gridline_tests_k560_${t} PRIVATE ${GL_WARN})
  add_test(NAME k560_${t} COMMAND gridline_tests_k560_${t} WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
endforeach()

# K-560: sheet music: a song as written music, on paper, as a PDF file.
add_executable(gridline_tests_k560_musicxml tests/test_k560_musicxml.cpp)
target_link_libraries(gridline_tests_k560_musicxml PRIVATE gridline_core)
target_include_directories(gridline_tests_k560_musicxml PRIVATE src tests)
target_compile_options(gridline_tests_k560_musicxml PRIVATE ${GL_WARN})
add_test(NAME k560_musicxml COMMAND gridline_tests_k560_musicxml WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_k560_sheet tests/test_k560_sheet.cpp)
target_link_libraries(gridline_tests_k560_sheet PRIVATE gridline_core)
target_include_directories(gridline_tests_k560_sheet PRIVATE src tests)
target_compile_options(gridline_tests_k560_sheet PRIVATE ${GL_WARN})
add_test(NAME k560_sheet COMMAND gridline_tests_k560_sheet ${CMAKE_SOURCE_DIR}/assets/fonts WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

# K-477 H3: Fit to chords (pitches worked out by hand, every mode, selection, placement, ranges).
add_executable(gridline_tests_k477_fit tests/test_k477_fit.cpp)
target_link_libraries(gridline_tests_k477_fit PRIVATE gridline_core)
target_include_directories(gridline_tests_k477_fit PRIVATE src tests)
target_compile_options(gridline_tests_k477_fit PRIVATE ${GL_WARN})
add_test(NAME k477_fit COMMAND gridline_tests_k477_fit WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

# K-477 H3: the MCP tool fit_to_chords.
add_executable(gridline_tests_k477_mcp tests/test_k477_mcp.cpp)
target_link_libraries(gridline_tests_k477_mcp PRIVATE gridline_core)
target_include_directories(gridline_tests_k477_mcp PRIVATE src tests)
target_compile_options(gridline_tests_k477_mcp PRIVATE ${GL_WARN})
add_test(NAME k477_mcp COMMAND gridline_tests_k477_mcp WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-657: how a person chose a note to be written: the page, the project, freeze, scripts, shared projects and the assistants' tools
add_executable(gridline_tests_k657_written_as tests/test_k657_written_as.cpp)
target_link_libraries(gridline_tests_k657_written_as PRIVATE gridline_core)
target_include_directories(gridline_tests_k657_written_as PRIVATE src tests)
target_compile_options(gridline_tests_k657_written_as PRIVATE ${GL_WARN})
add_test(NAME k657_written_as COMMAND gridline_tests_k657_written_as WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

# K-477 H4: note effects that follow the chord lane (arp "Notes from", the lane chord, Key Remap's key source).
add_executable(gridline_tests_k477_notefx tests/test_k477_notefx.cpp)
target_link_libraries(gridline_tests_k477_notefx PRIVATE gridline_core)
target_include_directories(gridline_tests_k477_notefx PRIVATE src tests)
target_compile_options(gridline_tests_k477_notefx PRIVATE ${GL_WARN})
add_test(NAME k477_notefx COMMAND gridline_tests_k477_notefx WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

# K-477 H5: Autox, Plasma and Scribe take their key from the song.
add_executable(gridline_tests_k477_keys tests/test_k477_keys.cpp)
target_link_libraries(gridline_tests_k477_keys PRIVATE gridline_core)
target_include_directories(gridline_tests_k477_keys PRIVATE src tests)
target_compile_options(gridline_tests_k477_keys PRIVATE ${GL_WARN})
add_test(NAME k477_keys COMMAND gridline_tests_k477_keys WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

# K-477 H6: next-chord suggestions (ops::suggestNextChords).
add_executable(gridline_tests_k477_hints tests/test_k477_hints.cpp)
target_link_libraries(gridline_tests_k477_hints PRIVATE gridline_core)
target_include_directories(gridline_tests_k477_hints PRIVATE src tests)
target_compile_options(gridline_tests_k477_hints PRIVATE ${GL_WARN})
add_test(NAME k477_hints COMMAND gridline_tests_k477_hints WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

# K-477 H7: FL Studio export counts the settings that follow the song's chords and key (no FL equivalent).
add_executable(gridline_tests_k477_flp tests/test_k477_flp.cpp)
target_link_libraries(gridline_tests_k477_flp PRIVATE gridline_core)
target_include_directories(gridline_tests_k477_flp PRIVATE src tests)
target_compile_options(gridline_tests_k477_flp PRIVATE ${GL_WARN})
add_test(NAME k477_flp COMMAND gridline_tests_k477_flp WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-538 (K-482 row): the FL export's report counts Scribe's "from the song" key (its model, not a parameter).
add_executable(gridline_tests_k538_scribe_follow tests/test_k538_scribe_follow.cpp)
target_link_libraries(gridline_tests_k538_scribe_follow PRIVATE gridline_core)
target_include_directories(gridline_tests_k538_scribe_follow PRIVATE src tests)
target_compile_options(gridline_tests_k538_scribe_follow PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_k538_scribe_follow PRIVATE K538_I18N_DIR="${CMAKE_SOURCE_DIR}/assets/i18n")
add_test(NAME k538_scribe_follow COMMAND gridline_tests_k538_scribe_follow WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

# K-358 R1: markers as locations (numbers, ranges, recall, both save paths, old files, FL / DAWproject export).
add_executable(gridline_tests_k358_locations tests/test_k358_locations.cpp)
target_link_libraries(gridline_tests_k358_locations PRIVATE gridline_core)
target_include_directories(gridline_tests_k358_locations PRIVATE src tests)
target_compile_options(gridline_tests_k358_locations PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_k358_locations PRIVATE GRIDLINE_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
add_test(NAME k358_locations COMMAND gridline_tests_k358_locations WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

# K-358 R2: record groups (Arm together, one undo step, record safe skipped, folded state, file, collaboration).
add_executable(gridline_tests_k358_groups tests/test_k358_groups.cpp)
target_link_libraries(gridline_tests_k358_groups PRIVATE gridline_core)
target_include_directories(gridline_tests_k358_groups PRIVATE src tests)
target_compile_options(gridline_tests_k358_groups PRIVATE ${GL_WARN})
add_test(NAME k358_groups COMMAND gridline_tests_k358_groups WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

# K-358 R4: comp versions (new, switch round trip, undo, removeUnused keeps versions, flatten, moved group, missing audio, file).
add_executable(gridline_tests_k358_comps tests/test_k358_comps.cpp)
target_link_libraries(gridline_tests_k358_comps PRIVATE gridline_core)
target_include_directories(gridline_tests_k358_comps PRIVATE src tests)
target_compile_options(gridline_tests_k358_comps PRIVATE ${GL_WARN})
add_test(NAME k358_comps COMMAND gridline_tests_k358_comps WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-358 R4: comp versions in a collaboration (shared like the clips; concurrent switches converge).
add_executable(gridline_tests_k358_comps_collab tests/test_k358_comps_collab.cpp)
target_link_libraries(gridline_tests_k358_comps_collab PRIVATE gridline_core)
target_include_directories(gridline_tests_k358_comps_collab PRIVATE tests src)
target_compile_options(gridline_tests_k358_comps_collab PRIVATE ${GL_WARN})
add_test(NAME k358_comps_collab COMMAND gridline_tests_k358_comps_collab WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-581: a locked track in a collaboration (the lock is shared; an edit made before it arrives is applied).
add_executable(gridline_tests_k581_collab tests/test_k581_collab.cpp)
target_link_libraries(gridline_tests_k581_collab PRIVATE gridline_core)
target_include_directories(gridline_tests_k581_collab PRIVATE tests src)
target_compile_options(gridline_tests_k581_collab PRIVATE ${GL_WARN})
add_test(NAME k581_collab COMMAND gridline_tests_k581_collab WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-358 R3: record setups (save, recall, record safe and deleted tracks skipped, names, file, per computer in a collaboration).
add_executable(gridline_tests_k358_recsets tests/test_k358_recsets.cpp)
target_link_libraries(gridline_tests_k358_recsets PRIVATE gridline_core)
target_include_directories(gridline_tests_k358_recsets PRIVATE src tests)
target_compile_options(gridline_tests_k358_recsets PRIVATE ${GL_WARN})
add_test(NAME k358_recsets COMMAND gridline_tests_k358_recsets WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

add_executable(gridline_tests_k479_tempo tests/test_k479_tempo.cpp)
target_link_libraries(gridline_tests_k479_tempo PRIVATE gridline_core)
target_include_directories(gridline_tests_k479_tempo PRIVATE src tests)
target_compile_options(gridline_tests_k479_tempo PRIVATE ${GL_WARN})
add_test(NAME k479_tempo COMMAND gridline_tests_k479_tempo WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_k479 tests/test_k479.cpp)
target_link_libraries(gridline_tests_k479 PRIVATE gridline_core)
target_include_directories(gridline_tests_k479 PRIVATE src tests)
target_compile_options(gridline_tests_k479 PRIVATE ${GL_WARN})
add_test(NAME k479 COMMAND gridline_tests_k479 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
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
# K-629: the mixer at every width and height (strips, inspector, toolbar, what gives way first).
add_executable(gridline_tests_mixer_resize tests/test_mixer_resize.cpp)
target_link_libraries(gridline_tests_mixer_resize PRIVATE gridline_core)
target_include_directories(gridline_tests_mixer_resize PRIVATE tests)
target_compile_options(gridline_tests_mixer_resize PRIVATE ${GL_WARN})
add_test(NAME mixer_resize COMMAND gridline_tests_mixer_resize WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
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
add_executable(gridline_tests_k471_delay_clears tests/test_k471_delay_clears.cpp)  # K-471 P7: no needless zeroing
target_link_libraries(gridline_tests_k471_delay_clears PRIVATE gridline_core)
target_include_directories(gridline_tests_k471_delay_clears PRIVATE tests src)
target_compile_options(gridline_tests_k471_delay_clears PRIVATE ${GL_WARN})
add_test(NAME k471_delay_clears COMMAND gridline_tests_k471_delay_clears)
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
add_executable(gridline_tests_k627_preview_jump tests/test_k627_preview_jump.cpp)
target_link_libraries(gridline_tests_k627_preview_jump PRIVATE gridline_core)
target_include_directories(gridline_tests_k627_preview_jump PRIVATE tests)
target_compile_options(gridline_tests_k627_preview_jump PRIVATE ${GL_WARN})
add_test(NAME k627_preview_jump COMMAND gridline_tests_k627_preview_jump WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-612: what a preview plays, by name, and a sound as the song plays it.
add_executable(gridline_tests_k612_preview_source tests/test_k612_preview_source.cpp)
target_link_libraries(gridline_tests_k612_preview_source PRIVATE gridline_core)
target_include_directories(gridline_tests_k612_preview_source PRIVATE tests)
target_compile_options(gridline_tests_k612_preview_source PRIVATE ${GL_WARN})
add_test(NAME k612_preview_source COMMAND gridline_tests_k612_preview_source WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_k612_preview_render tests/test_k612_preview_render.cpp)
target_link_libraries(gridline_tests_k612_preview_render PRIVATE gridline_core)
target_include_directories(gridline_tests_k612_preview_render PRIVATE tests)
target_compile_options(gridline_tests_k612_preview_render PRIVATE ${GL_WARN})
add_test(NAME k612_preview_render COMMAND gridline_tests_k612_preview_render WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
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

# GitHub #97: the X11 pinch selection keeps the XInput 2 events SDL3 (sdl2-compat) selects on the window (Xvfb).
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  add_executable(gridline_tests_k494_x11_xi_selection tests/test_k494_x11_xi_selection.cpp src/app/LinuxGestures.cpp)
  target_link_libraries(gridline_tests_k494_x11_xi_selection PRIVATE gridline_core ${CMAKE_DL_LIBS})
  target_include_directories(gridline_tests_k494_x11_xi_selection PRIVATE src tests)
  target_compile_definitions(gridline_tests_k494_x11_xi_selection PRIVATE GRIDLINE_LINUX_GESTURES_NO_SDL=1)
  target_compile_options(gridline_tests_k494_x11_xi_selection PRIVATE ${GL_WARN})
  add_test(NAME test_k494_x11_xi_selection COMMAND gridline_tests_k494_x11_xi_selection WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
endif()

# A crash report's id is shown with its incident's date and time (FreeBSD report: one id for every incident).
add_executable(gridline_tests_k501_crash_incident tests/test_k501_crash_incident.cpp)
target_link_libraries(gridline_tests_k501_crash_incident PRIVATE gridline_core)
target_include_directories(gridline_tests_k501_crash_incident PRIVATE tests)
target_compile_options(gridline_tests_k501_crash_incident PRIVATE ${GL_WARN})
add_test(NAME test_k501_crash_incident COMMAND gridline_tests_k501_crash_incident WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

# GitHub #73: the guide to the instruments covers every instrument the pickers offer, in the page's order, each with a picture.
add_executable(gridline_tests_instrument_guide tests/test_instrument_guide.cpp)
target_link_libraries(gridline_tests_instrument_guide PRIVATE gridline_core)
target_include_directories(gridline_tests_instrument_guide PRIVATE tests)
target_compile_options(gridline_tests_instrument_guide PRIVATE ${GL_WARN})
add_test(NAME instrument_guide COMMAND gridline_tests_instrument_guide WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# The credits: the README's section and the About window name the same people.
add_executable(gridline_tests_credits tests/test_credits.cpp)
target_link_libraries(gridline_tests_credits PRIVATE gridline_core)
target_include_directories(gridline_tests_credits PRIVATE tests)
target_compile_options(gridline_tests_credits PRIVATE ${GL_WARN})
add_test(NAME credits COMMAND gridline_tests_credits WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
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
foreach(t update_verify update_install update_apply update_flow k789_update_watcher)
  add_executable(gridline_tests_${t} tests/test_${t}.cpp)
  target_link_libraries(gridline_tests_${t} PRIVATE gridline_core)
  target_include_directories(gridline_tests_${t} PRIVATE tests)
  target_compile_options(gridline_tests_${t} PRIVATE ${GL_WARN})
  add_test(NAME ${t} COMMAND gridline_tests_${t} WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  set_tests_properties(${t} PROPERTIES ENVIRONMENT "GRIDLINE_NO_UPDATE_CHECK=1" TIMEOUT 600)
endforeach()
# (the flow's offline, slow-server and stall cases are timed in seconds against a local server)
set_tests_properties(update_flow k789_update_watcher PROPERTIES RUN_SERIAL TRUE)
# J-125: the forms of the version (0.7.0-beta.1, 0.7.0, 0.7.0~beta.1, rpm Release) agree in CMake,
# tools/release/version.sh, GridlineVersion.h, `gridline --version`, the Info.plists and .rc files.
add_test(NAME version_forms COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_SOURCE_DIR} -DBIN=${CMAKE_BINARY_DIR} -DCLI=$<TARGET_FILE:gridline>
                                    -P ${CMAKE_SOURCE_DIR}/tests/version_forms.cmake)
# The JSON reader: lists inside lists to a limit, not to the end of the stack.
add_executable(gridline_tests_json_depth tests/test_json_depth.cpp)
target_link_libraries(gridline_tests_json_depth PRIVATE gridline_core)
target_include_directories(gridline_tests_json_depth PRIVATE tests)
target_compile_options(gridline_tests_json_depth PRIVATE ${GL_WARN})
add_test(NAME json_depth COMMAND gridline_tests_json_depth)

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
# K-807: what libplum asks a router for and how it reads a router's description (127.0.0.1 only, no router is asked)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND TARGET gridline_plum)
  add_executable(gridline_tests_k807_plum tests/test_k807_plum.c)
  target_include_directories(gridline_tests_k807_plum PRIVATE $<TARGET_PROPERTY:gridline_plum,INCLUDE_DIRECTORIES>)
  target_compile_definitions(gridline_tests_k807_plum PRIVATE $<TARGET_PROPERTY:gridline_plum,COMPILE_DEFINITIONS>)
  set_target_properties(gridline_tests_k807_plum PROPERTIES C_STANDARD 11)
  target_link_libraries(gridline_tests_k807_plum PRIVATE gridline_plum Threads::Threads)
  add_test(NAME k807_plum COMMAND gridline_tests_k807_plum WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  set_tests_properties(k807_plum PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77)
endif()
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
  # K-839: address servers whose names are never looked up (internet gone): the interface does not wait
  add_executable(gridline_tests_k839_lookup tests/test_k839_lookup.cpp)
  target_link_libraries(gridline_tests_k839_lookup PRIVATE gridline_core ${CMAKE_DL_LIBS})
  target_include_directories(gridline_tests_k839_lookup PRIVATE tests)
  target_compile_options(gridline_tests_k839_lookup PRIVATE ${GL_WARN})
  add_test(NAME k839_lookup COMMAND gridline_tests_k839_lookup WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  set_tests_properties(k839_lookup PROPERTIES TIMEOUT 120)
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
# K-499 (GitHub #93): a group of notes stretched in time (core, Tracker rows, Document, collab).
add_executable(gridline_tests_k499_scale_time tests/test_k499_scale_time.cpp)
target_link_libraries(gridline_tests_k499_scale_time PRIVATE gridline_core)
target_include_directories(gridline_tests_k499_scale_time PRIVATE src tests)
target_compile_options(gridline_tests_k499_scale_time PRIVATE ${GL_WARN})
add_test(NAME k499_scale_time COMMAND gridline_tests_k499_scale_time WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_k499_bar_parts tests/test_k499_bar_parts.cpp)
target_link_libraries(gridline_tests_k499_bar_parts PRIVATE gridline_core)
target_include_directories(gridline_tests_k499_bar_parts PRIVATE src tests)
target_compile_options(gridline_tests_k499_bar_parts PRIVATE ${GL_WARN})
add_test(NAME k499_bar_parts COMMAND gridline_tests_k499_bar_parts WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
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
# GitHub #94: a lane's grid from a note value (straight, triplets, quintuplets) in the pattern's meter.
add_executable(gridline_tests_k497_note_value_grid tests/test_k497_note_value_grid.cpp)
target_link_libraries(gridline_tests_k497_note_value_grid PRIVATE gridline_core)
target_include_directories(gridline_tests_k497_note_value_grid PRIVATE tests)
target_compile_options(gridline_tests_k497_note_value_grid PRIVATE ${GL_WARN})
add_test(NAME k497_note_value_grid COMMAND gridline_tests_k497_note_value_grid WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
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
# K-480 S1: the surround data model (saved only when used, pan seeding, undo labels, collab, old readers, shortest-arc automation).
add_executable(gridline_tests_k480_model tests/test_k480_model.cpp)
target_link_libraries(gridline_tests_k480_model PRIVATE gridline_core)
target_include_directories(gridline_tests_k480_model PRIVATE src tests)
target_compile_options(gridline_tests_k480_model PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_k480_model PRIVATE GRIDLINE_SOURCE_DIR="${CMAKE_SOURCE_DIR}")  # project fixtures
add_test(NAME k480_model COMMAND gridline_tests_k480_model WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k480_model PROPERTIES TIMEOUT 300)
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
# K-545k: the interface language changes what is shown, never stored names, value texts or saved projects
add_executable(gridline_tests_k545_stored_names tests/test_k545_stored_names.cpp)
target_link_libraries(gridline_tests_k545_stored_names PRIVATE gridline_core)
target_compile_options(gridline_tests_k545_stored_names PRIVATE ${GL_WARN})
add_test(NAME k545_stored_names COMMAND gridline_tests_k545_stored_names WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
add_executable(gridline_tests_k88_i18n_languages tests/test_k88_i18n_languages.cpp)
target_link_libraries(gridline_tests_k88_i18n_languages PRIVATE gridline_core)
target_compile_options(gridline_tests_k88_i18n_languages PRIVATE ${GL_WARN})
add_test(NAME k88_i18n_languages COMMAND gridline_tests_k88_i18n_languages WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# K-545b: a word with two senses gets a context per sense: C_("context", "text") through tr() (msgctxt entry,
# else the plain word, English shows the word).
add_executable(gridline_tests_k545b_context tests/test_k545b_context.cpp)
target_link_libraries(gridline_tests_k545b_context PRIVATE gridline_core)
target_compile_options(gridline_tests_k545b_context PRIVATE ${GL_WARN})
add_test(NAME k545b_context COMMAND gridline_tests_k545b_context WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
set_property(TEST k545b_context APPEND PROPERTY ENVIRONMENT GRIDLINE_DEV_KEY_TEXT=1)
# K-486 (coordinator 12-18): the browser's Project audio node only for a folder with audio in it (not Scribe's .glpitch).
add_executable(gridline_tests_k486_project_audio tests/test_k486_project_audio.cpp)
target_link_libraries(gridline_tests_k486_project_audio PRIVATE gridline_core)
target_compile_options(gridline_tests_k486_project_audio PRIVATE ${GL_WARN})
add_test(NAME k486_project_audio COMMAND gridline_tests_k486_project_audio WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# K-94 step 1: core/Timecode (rates, drop-frame labels, parsing, sample <-> frame), the same labels as today's copies.
add_executable(gridline_tests_k094_timecode tests/test_k094_timecode.cpp)
target_link_libraries(gridline_tests_k094_timecode PRIVATE gridline_core)
target_compile_options(gridline_tests_k094_timecode PRIVATE ${GL_WARN})
add_test(NAME k094_timecode COMMAND gridline_tests_k094_timecode WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# K-94: the song's video is held back from 0.8.0 (core/HeldFeatures.h): kept in the project, offered nowhere.
add_executable(gridline_tests_k094_video_held tests/test_k094_video_held.cpp)
target_link_libraries(gridline_tests_k094_video_held PRIVATE gridline_core)
target_include_directories(gridline_tests_k094_video_held PRIVATE tests src)
target_compile_options(gridline_tests_k094_video_held PRIVATE ${GL_WARN})
add_test(NAME k094_video_held COMMAND gridline_tests_k094_video_held WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# K-94 V1: the song's video and timecode as project data (saved only when there is one, undo, exports, two collaborators).
add_executable(gridline_tests_k094_video_model tests/test_k094_video_model.cpp)
target_link_libraries(gridline_tests_k094_video_model PRIVATE gridline_core)
target_include_directories(gridline_tests_k094_video_model PRIVATE tests src)
target_compile_options(gridline_tests_k094_video_model PRIVATE ${GL_WARN})
add_test(NAME k094_video_model COMMAND gridline_tests_k094_video_model WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-483: every window can be opened by an assistant, or has a reason why not.
add_executable(gridline_tests_k483_windows tests/test_k483_windows.cpp)
target_link_libraries(gridline_tests_k483_windows PRIVATE gridline_core)
target_include_directories(gridline_tests_k483_windows PRIVATE tests src)
target_compile_options(gridline_tests_k483_windows PRIVATE ${GL_WARN})
add_test(NAME k483_windows COMMAND gridline_tests_k483_windows WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# K-483: every row of the context menus has a way for an assistant, or a reason why not.
add_executable(gridline_tests_k483_rows tests/test_k483_rows.cpp)
target_link_libraries(gridline_tests_k483_rows PRIVATE gridline_core)
target_include_directories(gridline_tests_k483_rows PRIVATE tests src)
target_compile_options(gridline_tests_k483_rows PRIVATE ${GL_WARN})
add_test(NAME k483_rows COMMAND gridline_tests_k483_rows WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# K-94 V6: the song's own timecode in the top bar and in MIDI timecode.
add_executable(gridline_tests_k094_song_timecode tests/test_k094_song_timecode.cpp)
target_link_libraries(gridline_tests_k094_song_timecode PRIVATE gridline_core)
target_include_directories(gridline_tests_k094_song_timecode PRIVATE tests src)
target_compile_options(gridline_tests_k094_song_timecode PRIVATE ${GL_WARN})
add_test(NAME k094_song_timecode COMMAND gridline_tests_k094_song_timecode WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# K-94 V7b-2: "Separate audio", without its menu.
add_executable(gridline_tests_k094_separate tests/test_k094_separate.cpp)
target_link_libraries(gridline_tests_k094_separate PRIVATE gridline_core)
target_include_directories(gridline_tests_k094_separate PRIVATE tests src)
target_compile_options(gridline_tests_k094_separate PRIVATE ${GL_WARN})
add_test(NAME k094_separate COMMAND gridline_tests_k094_separate WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# K-483 / K-94: the song's video for assistants.
add_executable(gridline_tests_k483_video tests/test_k483_video.cpp)
target_link_libraries(gridline_tests_k483_video PRIVATE gridline_core)
target_include_directories(gridline_tests_k483_video PRIVATE tests src)
target_compile_options(gridline_tests_k483_video PRIVATE ${GL_WARN})
add_test(NAME k483_video COMMAND gridline_tests_k483_video WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# K-483: render_in_place for assistants.
add_executable(gridline_tests_k483_render tests/test_k483_render.cpp)
target_link_libraries(gridline_tests_k483_render PRIVATE gridline_core)
target_include_directories(gridline_tests_k483_render PRIVATE tests src)
target_compile_options(gridline_tests_k483_render PRIVATE ${GL_WARN})
add_test(NAME k483_render COMMAND gridline_tests_k483_render WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# K-94 V7a: a video's own sound: the reader from disk, and the engine that plays it in its place.
# V7b: clips that stay with the picture, whoever counts tracks by number after an insert, long WAVs without a second copy.
foreach(t k094_video_sound k094_video_engine k094_video_clips)
  add_executable(gridline_tests_${t} tests/test_${t}.cpp)
  target_link_libraries(gridline_tests_${t} PRIVATE gridline_core)
  target_include_directories(gridline_tests_${t} PRIVATE tests src)
  target_compile_options(gridline_tests_${t} PRIVATE ${GL_WARN})
  add_test(NAME ${t} COMMAND gridline_tests_${t} WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
endforeach()
# K-545e: Plasma's hints reach translators as whole sentences (no English joined to a name).
add_executable(gridline_tests_k545e_hints tests/test_k545e_hints.cpp)
target_compile_options(gridline_tests_k545e_hints PRIVATE ${GL_WARN})
add_test(NAME k545e_hints COMMAND gridline_tests_k545e_hints WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# K-535 (Q-17): an envelope's Step mode paints every cell a fast drag passes over.
add_executable(gridline_tests_k535_env_step tests/test_k535_env_step.cpp)
target_link_libraries(gridline_tests_k535_env_step PRIVATE gridline_core)
target_compile_options(gridline_tests_k535_env_step PRIVATE ${GL_WARN})
add_test(NAME k535_env_step COMMAND gridline_tests_k535_env_step WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# K-535 (A3, A5): strict .xm refusals and the hidden count in the interface language.
add_executable(gridline_tests_k535_xm_strings tests/test_k535_xm_strings.cpp)
target_link_libraries(gridline_tests_k535_xm_strings PRIVATE gridline_core)
target_compile_options(gridline_tests_k535_xm_strings PRIVATE ${GL_WARN})
add_test(NAME k535_xm_strings COMMAND gridline_tests_k535_xm_strings WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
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
# K-477 H1: the song's chord lane in a hosted VST3 plug-in's ProcessContext::chord.
add_executable(gridline_tests_k477_vst3 tests/test_k477_vst3.cpp)
target_link_libraries(gridline_tests_k477_vst3 PRIVATE gridline_core)
target_include_directories(gridline_tests_k477_vst3 PRIVATE src tests)
target_compile_options(gridline_tests_k477_vst3 PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_k477_vst3 PRIVATE GRIDLINE_TESTPLUG_BUNDLE="${GRIDLINE_TESTPLUG_BUNDLE}")
add_dependencies(gridline_tests_k477_vst3 gridline_vst3_testplug)
add_test(NAME k477_vst3 COMMAND gridline_tests_k477_vst3 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-477 H5 (R13): the per-plugin "Send song chords" switch (on by default; off: no chord field).
add_executable(gridline_tests_k477_r13 tests/test_k477_r13.cpp)
target_link_libraries(gridline_tests_k477_r13 PRIVATE gridline_core)
target_include_directories(gridline_tests_k477_r13 PRIVATE src tests)
target_compile_options(gridline_tests_k477_r13 PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_k477_r13 PRIVATE GRIDLINE_TESTPLUG_BUNDLE="${GRIDLINE_TESTPLUG_BUNDLE}")
add_dependencies(gridline_tests_k477_r13 gridline_vst3_testplug)
add_test(NAME k477_r13 COMMAND gridline_tests_k477_r13 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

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
elseif(NOT WIN32)
  # K-659: on Linux an X11 window, offered only with GRIDLINE_TEST_X11_GUI set.
  find_path(GRIDLINE_XCB_INCLUDE xcb/xcb.h)
  find_library(GRIDLINE_XCB_LIB xcb)
  if(GRIDLINE_XCB_INCLUDE AND GRIDLINE_XCB_LIB)
    foreach(t gridline_vst3_testplug gridline_clap_testplug)
      target_sources(${t} PRIVATE tests/common/TestViewX11.cpp)
      target_compile_definitions(${t} PRIVATE GRIDLINE_TEST_X11_VIEW)
      target_include_directories(${t} SYSTEM PRIVATE ${GRIDLINE_XCB_INCLUDE})
      target_link_libraries(${t} PRIVATE ${GRIDLINE_XCB_LIB} Threads::Threads)
      set_target_properties(${t} PROPERTIES CXX_VISIBILITY_PRESET hidden)  # (two of them in one process: each keeps its own view)
    endforeach()
  endif()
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
# K-546: the heavy-model CLAP test plugin (a bundle of its own: the GridlineTest.clap class counts the
# hosting tests pin stay as they are), for the plugin CPU cost measurements.
add_library(gridline_clap_heavyplug MODULE tests/clap/HeavyPlugin.cpp)
target_include_directories(gridline_clap_heavyplug SYSTEM PRIVATE third_party/clap/include)
target_compile_options(gridline_clap_heavyplug PRIVATE ${GL_WARN})
if(APPLE)
  set(GRIDLINE_CLAP_HEAVYPLUG ${CMAKE_BINARY_DIR}/test-clap-heavy/GridlineHeavy.clap)
  set_target_properties(gridline_clap_heavyplug PROPERTIES PREFIX "" SUFFIX "" OUTPUT_NAME GridlineHeavy
                        LIBRARY_OUTPUT_DIRECTORY ${GRIDLINE_CLAP_HEAVYPLUG}/Contents/MacOS)
  file(WRITE ${GRIDLINE_CLAP_HEAVYPLUG}/Contents/Info.plist
       "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n<plist version=\"1.0\"><dict>\n<key>CFBundleExecutable</key><string>GridlineHeavy</string>\n<key>CFBundleIdentifier</key><string>org.gridline.clap.heavy</string>\n<key>CFBundlePackageType</key><string>BNDL</string>\n</dict></plist>\n")
else()
  set(GRIDLINE_CLAP_HEAVYPLUG ${CMAKE_BINARY_DIR}/test-clap-heavy/GridlineHeavy.clap)
  set_target_properties(gridline_clap_heavyplug PROPERTIES PREFIX "" SUFFIX ".clap" OUTPUT_NAME GridlineHeavy
                        LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/test-clap-heavy)
endif()
add_executable(gridline_tests_hosting tests/test_hosting.cpp)
target_link_libraries(gridline_tests_hosting PRIVATE gridline_core)
target_compile_options(gridline_tests_hosting PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_hosting PRIVATE GRIDLINE_CLAP_TESTPLUG="${GRIDLINE_CLAP_TESTPLUG}"
                           GRIDLINE_VST2_TESTPLUG="${GRIDLINE_VST2_TESTPLUG}" GRIDLINE_TESTPLUG_BUNDLE="${GRIDLINE_TESTPLUG_BUNDLE}"
                           GRIDLINE_CLI_EXE="$<TARGET_FILE:gridline>")
add_dependencies(gridline_tests_hosting gridline_clap_testplug gridline_vst2_testplug gridline_vst3_testplug gridline)
add_test(NAME plugin_hosting COMMAND gridline_tests_hosting WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-567: cut groups on installed plugins (messages, fade, reopening, latency, sandbox).
add_executable(gridline_tests_k567 tests/test_k567.cpp)
target_link_libraries(gridline_tests_k567 PRIVATE gridline_core)
target_compile_options(gridline_tests_k567 PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_k567 PRIVATE GRIDLINE_CLAP_TESTPLUG="${GRIDLINE_CLAP_TESTPLUG}"
                           GRIDLINE_TESTPLUG_BUNDLE="${GRIDLINE_TESTPLUG_BUNDLE}" GRIDLINE_CLI_EXE="$<TARGET_FILE:gridline>")
add_dependencies(gridline_tests_k567 gridline_clap_testplug gridline_vst3_testplug gridline)
add_test(NAME k567_cut_groups COMMAND gridline_tests_k567 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k567_cut_groups PROPERTIES TIMEOUT 300)
# K-476 M3: board sources on installed plugins' parameters (CLAP soft modulation, the song's value back).
add_executable(gridline_tests_k476_hosted tests/test_k476_hosted.cpp)
target_link_libraries(gridline_tests_k476_hosted PRIVATE gridline_core)
target_compile_options(gridline_tests_k476_hosted PRIVATE ${GL_WARN} $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wno-mismatched-new-delete>)  # (its operator new is malloc)
target_compile_definitions(gridline_tests_k476_hosted PRIVATE GRIDLINE_CLAP_TESTPLUG="${GRIDLINE_CLAP_TESTPLUG}"
                           GRIDLINE_TESTPLUG_BUNDLE="${GRIDLINE_TESTPLUG_BUNDLE}" GRIDLINE_CLI_EXE="$<TARGET_FILE:gridline>")
add_dependencies(gridline_tests_k476_hosted gridline_clap_testplug gridline_vst3_testplug gridline)
add_test(NAME k476_hosted COMMAND gridline_tests_k476_hosted WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k476_hosted PROPERTIES TIMEOUT 300)
# K-321: an installed plugin's interface-thread calls while "Measure what is heard" renders on several threads.
add_executable(gridline_tests_k321_heard_plugins tests/test_k321_heard_plugins.cpp)
target_link_libraries(gridline_tests_k321_heard_plugins PRIVATE gridline_core)
target_include_directories(gridline_tests_k321_heard_plugins PRIVATE src tests)
target_compile_options(gridline_tests_k321_heard_plugins PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_k321_heard_plugins PRIVATE GRIDLINE_CLAP_TESTPLUG="${GRIDLINE_CLAP_TESTPLUG}")
add_dependencies(gridline_tests_k321_heard_plugins gridline_clap_testplug)
add_test(NAME k321_heard_plugins COMMAND gridline_tests_k321_heard_plugins WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k321_heard_plugins PROPERTIES TIMEOUT 300)
# K-506 (GitHub #46): host callbacks a plugin's interface makes the wrong way (the test effects' ui-...
# faults), in this process and in the sandbox.
add_executable(gridline_tests_k506_callbacks tests/test_k506_callbacks.cpp)
target_link_libraries(gridline_tests_k506_callbacks PRIVATE gridline_core)
target_compile_options(gridline_tests_k506_callbacks PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_k506_callbacks PRIVATE GRIDLINE_CLAP_TESTPLUG="${GRIDLINE_CLAP_TESTPLUG}"
                           GRIDLINE_TESTPLUG_BUNDLE="${GRIDLINE_TESTPLUG_BUNDLE}" GRIDLINE_CLI_EXE="$<TARGET_FILE:gridline>")
add_dependencies(gridline_tests_k506_callbacks gridline_clap_testplug gridline_vst3_testplug gridline)
add_test(NAME k506_callbacks COMMAND gridline_tests_k506_callbacks WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k506_callbacks PROPERTIES TIMEOUT 300)
# K-432 (GL-8006CE18): Linux Wayland/XWayland X11 error safety policy and static/global std::thread teardown safety.
add_executable(gridline_tests_k432_x11_wayland_crash tests/test_k432_x11_wayland_crash.cpp)
target_link_libraries(gridline_tests_k432_x11_wayland_crash PRIVATE gridline_core)
target_include_directories(gridline_tests_k432_x11_wayland_crash PRIVATE src tests)
target_compile_options(gridline_tests_k432_x11_wayland_crash PRIVATE ${GL_WARN})
add_test(NAME k432_x11_wayland_crash COMMAND gridline_tests_k432_x11_wayland_crash WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# Windows: a press on an installed plugin's interface inside Gridline's own window is seen (its text
# fields keep the keyboard). The window is never shown; the presses are posted to it.
if(WIN32)
  add_executable(gridline_tests_k515_win_press tests/test_k515_win_press.cpp)
  target_link_libraries(gridline_tests_k515_win_press PRIVATE gridline_core)
  target_include_directories(gridline_tests_k515_win_press PRIVATE src tests)
  target_compile_options(gridline_tests_k515_win_press PRIVATE ${GL_WARN})
  add_test(NAME k515_win_press COMMAND gridline_tests_k515_win_press WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  # K-516: a plugin that leaves the interface thread's DPI awareness changed has it put back.
  add_executable(gridline_tests_k516_win_dpi tests/test_k516_win_dpi.cpp)
  target_link_libraries(gridline_tests_k516_win_dpi PRIVATE gridline_core)
  target_include_directories(gridline_tests_k516_win_dpi PRIVATE src tests)
  target_compile_options(gridline_tests_k516_win_dpi PRIVATE ${GL_WARN})
  add_test(NAME k516_win_dpi COMMAND gridline_tests_k516_win_dpi WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
endif()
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
# K-643: a file path that arrives in a shared session names no file here.
add_executable(gridline_tests_k643_shared_paths tests/test_k643_shared_paths.cpp)
target_link_libraries(gridline_tests_k643_shared_paths PRIVATE gridline_core)
target_include_directories(gridline_tests_k643_shared_paths PRIVATE src tests)
target_compile_options(gridline_tests_k643_shared_paths PRIVATE ${GL_WARN})
add_test(NAME k643_shared_paths COMMAND gridline_tests_k643_shared_paths WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k643_shared_paths PROPERTIES TIMEOUT 600)
# K-86 part 2 (0.7.9): collaboration chat sync, ordering, all attachment types, rename/delete
# resilience, persistence round-trip, empty-project byte-identity, and undo-stack isolation.
add_executable(gridline_tests_k86_collab_chat tests/test_k86_collab_chat.cpp)
target_link_libraries(gridline_tests_k86_collab_chat PRIVATE gridline_core)
target_include_directories(gridline_tests_k86_collab_chat PRIVATE src tests)
target_compile_options(gridline_tests_k86_collab_chat PRIVATE ${GL_WARN})
add_test(NAME k86_collab_chat COMMAND gridline_tests_k86_collab_chat WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# The channel pitch knob in cents on every instrument kind (built-in and hosted), rendered and measured.
# GSF G1 (K-530): the GSF controls' value model (param / ref bindings), headless.
add_executable(gridline_tests_gsf_g1_binding tests/test_gsf_g1_binding.cpp)
target_link_libraries(gridline_tests_gsf_g1_binding PRIVATE gridline_core)
target_include_directories(gridline_tests_gsf_g1_binding PRIVATE tests src)
target_compile_options(gridline_tests_gsf_g1_binding PRIVATE ${GL_WARN})
add_test(NAME gsf_g1_binding COMMAND gridline_tests_gsf_g1_binding)
# GSF G3 (K-530): commands (by GSF path, one undo step each) and undo groups, headless.
add_executable(gridline_tests_gsf_g3_commands tests/test_gsf_g3_commands.cpp)
target_link_libraries(gridline_tests_gsf_g3_commands PRIVATE gridline_core)
target_include_directories(gridline_tests_gsf_g3_commands PRIVATE tests src)
target_compile_options(gridline_tests_gsf_g3_commands PRIVATE ${GL_WARN})
add_test(NAME gsf_g3_commands COMMAND gridline_tests_gsf_g3_commands)
# GSF G5 (K-530): the layout model (880 / 600 px breakpoints with a 16 px band, parts in columns or stacked), headless.
add_executable(gridline_tests_gsf_g5_layout tests/test_gsf_g5_layout.cpp)
target_link_libraries(gridline_tests_gsf_g5_layout PRIVATE gridline_core)
target_include_directories(gridline_tests_gsf_g5_layout PRIVATE tests src)
target_compile_options(gridline_tests_gsf_g5_layout PRIVATE ${GL_WARN})
add_test(NAME gsf_g5_layout COMMAND gridline_tests_gsf_g5_layout)
add_executable(gridline_tests_channel_pitch tests/test_channel_pitch.cpp)
target_link_libraries(gridline_tests_channel_pitch PRIVATE gridline_core)
target_include_directories(gridline_tests_channel_pitch PRIVATE tests src)
target_compile_options(gridline_tests_channel_pitch PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_channel_pitch PRIVATE GRIDLINE_CLAP_TESTPLUG="${GRIDLINE_CLAP_TESTPLUG}"
                           GRIDLINE_VST2_TESTPLUG="${GRIDLINE_VST2_TESTPLUG}" GRIDLINE_TESTPLUG_BUNDLE="${GRIDLINE_TESTPLUG_BUNDLE}")
add_dependencies(gridline_tests_channel_pitch gridline_clap_testplug gridline_vst2_testplug gridline_vst3_testplug)
add_test(NAME channel_pitch_cents COMMAND gridline_tests_channel_pitch WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# Automation of a hosted plugin's parameter renders in blocks of 256 with its changes inside them.
add_executable(gridline_tests_hosted_automation_blocks tests/test_hosted_automation_blocks.cpp)
target_link_libraries(gridline_tests_hosted_automation_blocks PRIVATE gridline_core)
target_include_directories(gridline_tests_hosted_automation_blocks PRIVATE tests src)
target_compile_options(gridline_tests_hosted_automation_blocks PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_hosted_automation_blocks PRIVATE GRIDLINE_CLAP_TESTPLUG="${GRIDLINE_CLAP_TESTPLUG}" GRIDLINE_CLI_EXE="$<TARGET_FILE:gridline>"
                           GRIDLINE_VST2_TESTPLUG="${GRIDLINE_VST2_TESTPLUG}" GRIDLINE_TESTPLUG_BUNDLE="${GRIDLINE_TESTPLUG_BUNDLE}")
add_dependencies(gridline_tests_hosted_automation_blocks gridline gridline_clap_testplug gridline_vst2_testplug gridline_vst3_testplug)
add_test(NAME hosted_automation_blocks COMMAND gridline_tests_hosted_automation_blocks WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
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
# K-321m: a Track Receipt timeline in the real app: the waveform reads on the well (Dark and Light), the tooltip covers
# neither the part nor its row, and going to a part selects its clip, or its channel, pattern and rack.
add_test(NAME k321_receipt_timeline_app COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DFIXTURE=$<TARGET_FILE:gridline_track_receipt_fixture>
                                     -DOUT=${CMAKE_BINARY_DIR}/k321_receipt_timeline_app -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/k321_receipt_timeline_app.cmake)
set_tests_properties(k321_receipt_timeline_app PROPERTIES TIMEOUT 600 LABELS gui)
# K-321j: Track Receipt versions (keep, compare, Save as in each format) in the real app.
add_test(NAME k321_receipt_compare_app COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DFIXTURE=$<TARGET_FILE:gridline_track_receipt_fixture>
                                     -DOUT=${CMAKE_BINARY_DIR}/k321_receipt_compare_app -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/k321_receipt_compare_app.cmake)
set_tests_properties(k321_receipt_compare_app PROPERTIES TIMEOUT 600 LABELS gui)
# K-321k: "Include how each sample is used" in Save as (the detail columns, Not measured, Changes).
add_test(NAME k321_receipt_export_detail_app COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DFIXTURE=$<TARGET_FILE:gridline_track_receipt_fixture>
                                     -DOUT=${CMAKE_BINARY_DIR}/k321_receipt_export_detail_app -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/k321_receipt_export_detail_app.cmake)
set_tests_properties(k321_receipt_export_detail_app PROPERTIES TIMEOUT 600 LABELS gui)
add_test(NAME k321_cli_detail COMMAND ${CMAKE_COMMAND} -DCLI=$<TARGET_FILE:gridline> -DFIXTURE=$<TARGET_FILE:gridline_track_receipt_fixture>
                                     -DOUT=${CMAKE_BINARY_DIR}/k321_cli_detail -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/k321_cli_detail.cmake)
set_tests_properties(k321_cli_detail PROPERTIES TIMEOUT 600)
# K-321h: Heard (listen, a licence based on it, Calculate in two steps) in the real app.
add_test(NAME k321_receipt_heard_app COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DFIXTURE=$<TARGET_FILE:gridline_track_receipt_fixture>
                                     -DOUT=${CMAKE_BINARY_DIR}/k321_receipt_heard_app -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/k321_receipt_heard_app.cmake)
set_tests_properties(k321_receipt_heard_app PROPERTIES TIMEOUT 600 LABELS gui)
# K-321: every Track Receipt time range through receipt::rangeText (one format on every page).
add_test(NAME k321_range_format COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_CURRENT_SOURCE_DIR} -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/k321_range_format.cmake)
# K-321 (coordinator 12-18): the results list's bottom edge fades, so a cut row reads as "more below".
add_test(NAME k321_receipt_list_edge_app COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DFIXTURE=$<TARGET_FILE:gridline_track_receipt_fixture>
                                     -DOUT=${CMAKE_BINARY_DIR}/k321_receipt_list_edge_app -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/k321_receipt_list_edge_app.cmake)
set_tests_properties(k321_receipt_list_edge_app PROPERTIES TIMEOUT 900 LABELS gui)
# K-321i: listening for licensed samples (off by default; proposed, used, turned down) in the real app.
add_test(NAME k321_receipt_listen_app COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DFIXTURE=$<TARGET_FILE:gridline_track_receipt_fixture>
                                     -DOUT=${CMAKE_BINARY_DIR}/k321_receipt_listen_app -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/k321_receipt_listen_app.cmake)
set_tests_properties(k321_receipt_listen_app PROPERTIES TIMEOUT 600 LABELS gui)
# K-321: the fields, the lists and the waveform have their names for a screen reader (English and German).
add_test(NAME k321_receipt_names_app COMMAND ${CMAKE_COMMAND} -E env GRIDLINE_NO_NETWORK=1 ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/k321_receipt_names_app.py
                                            $<TARGET_FILE:gridline-app> $<TARGET_FILE:gridline_track_receipt_fixture> ${CMAKE_BINARY_DIR}/k321_receipt_names_app)
set_tests_properties(k321_receipt_names_app PROPERTIES TIMEOUT 600 LABELS gui)
# K-900: a click in the Files page's list, a typed part and a point's Delete, each with rows below it: nothing old is read
add_test(NAME k900_receipt_clicks_app COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/k900_receipt_clicks_app.py
                                             $<TARGET_FILE:gridline-app> $<TARGET_FILE:gridline_track_receipt_fixture> ${CMAKE_BINARY_DIR}/k900_receipt_clicks_app)
set_tests_properties(k900_receipt_clicks_app PROPERTIES TIMEOUT 600 LABELS gui)
# K-321o: every Track Receipt page fits its text (Studio / Tracker at 100 / 200 %, each in Dark / Light, English / German).
foreach(layout studio tracker)
  foreach(scale 1 2)
    set(tn k321_receipt_pages_app_${layout}_${scale}x)
    add_test(NAME ${tn} COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DFIXTURE=$<TARGET_FILE:gridline_track_receipt_fixture>
                                -DOUT=${CMAKE_BINARY_DIR}/${tn} -DLAYOUT=${layout} -DSCALE=${scale} -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/k321_receipt_pages_app.cmake)
    set_tests_properties(${tn} PROPERTIES TIMEOUT 3000 LABELS gui)
  endforeach()
endforeach()
# K-537 (Reddit 12-13): no window folds to its title bar on a double-click, and a layout saved folded opens whole.
add_test(NAME k537_no_collapse_app COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k537_no_collapse_app
                                     -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/k537_no_collapse_app.cmake)
set_tests_properties(k537_no_collapse_app PROPERTIES TIMEOUT 600 LABELS gui)
add_test(NAME k102_collab_app COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k102_collab_app
                                     -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/k102_collab_app.cmake)
set_tests_properties(k102_collab_app PROPERTIES TIMEOUT 600 LABELS gui)
add_test(NAME k102_lane_app COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k102_lane_app
                                    -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/k102_lane_app.cmake)
set_tests_properties(k102_lane_app PROPERTIES TIMEOUT 900 LABELS gui)
endif()
# c080-hype-bugs: marker chips at one place, the song's key, the load meter's first reading (unit), and the
# the Tracker's chord column and the dummy driver's CPU readout in the real app.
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
# K-544: the crowding / centre-line check (CrowdCheck.h) on made-up rows.
add_executable(gridline_tests_k544_crowd_check tests/test_k544_crowd_check.cpp)
target_compile_options(gridline_tests_k544_crowd_check PRIVATE ${GL_WARN})
add_test(NAME k544_crowd_check COMMAND gridline_tests_k544_crowd_check WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-536: the plugin editor guideline check (LookLint.h) on made-up editors.
add_executable(gridline_tests_k536_look_lint tests/test_k536_look_lint.cpp)
target_compile_options(gridline_tests_k536_look_lint PRIVATE ${GL_WARN})
add_test(NAME k536_look_lint_rules COMMAND gridline_tests_k536_look_lint WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-619: margins, gaps and sizes in plugin editors (LookMargins.h) on made-up editors.
add_executable(gridline_tests_k619_look_margins tests/test_k619_look_margins.cpp)
target_compile_options(gridline_tests_k619_look_margins PRIVATE ${GL_WARN})
target_include_directories(gridline_tests_k619_look_margins PRIVATE src)
add_test(NAME k619_look_margins COMMAND gridline_tests_k619_look_margins WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-522: the channel window's Misc page layout check (MiscPageCheck.h) on made-up pages.
add_executable(gridline_tests_k522_misc_check tests/test_k522_misc_check.cpp)
target_compile_options(gridline_tests_k522_misc_check PRIVATE ${GL_WARN})
add_test(NAME k522_misc_check COMMAND gridline_tests_k522_misc_check WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-525 (GitHub #101, #93 item 4): more than 10 effect slots on a mixer track (edits, tools, file, engine, FL export).
add_executable(gridline_tests_k525_slots tests/test_k525_slots.cpp)
target_link_libraries(gridline_tests_k525_slots PRIVATE gridline_core)
target_include_directories(gridline_tests_k525_slots PRIVATE src tests)
target_compile_options(gridline_tests_k525_slots PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_k525_slots PRIVATE GL_SOURCE_DIR="${CMAKE_SOURCE_DIR}")  # the templates and the demo song
add_test(NAME k525_slots COMMAND gridline_tests_k525_slots WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k525_slots PROPERTIES TIMEOUT 300)
# K-525: more than 10 effect slots in a collaboration session (sync, move, undo, protocol version).
add_executable(gridline_tests_k525_collab tests/test_k525_collab.cpp)
target_link_libraries(gridline_tests_k525_collab PRIVATE gridline_core)
target_include_directories(gridline_tests_k525_collab PRIVATE src tests)
target_compile_options(gridline_tests_k525_collab PRIVATE ${GL_WARN})
add_test(NAME k525_collab COMMAND gridline_tests_k525_collab WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-641: what names an effect by its slot (automation, links, Front panel knobs, cards) goes with it when it moves.
add_executable(gridline_tests_k641_slot_refs tests/test_k641_slot_refs.cpp)
target_link_libraries(gridline_tests_k641_slot_refs PRIVATE gridline_core)
target_include_directories(gridline_tests_k641_slot_refs PRIVATE src tests)
target_compile_options(gridline_tests_k641_slot_refs PRIVATE ${GL_WARN})
add_test(NAME k641_slot_refs COMMAND gridline_tests_k641_slot_refs WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-631: the Braid board's places: where a card is drawn and which place lies under the pointer.
add_executable(gridline_tests_k631_braid_place tests/test_k631_braid_place.cpp)
target_include_directories(gridline_tests_k631_braid_place PRIVATE src tests)
target_compile_options(gridline_tests_k631_braid_place PRIVATE ${GL_WARN})
add_test(NAME k631_braid_place COMMAND gridline_tests_k631_braid_place WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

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
# K-479 P6b: the Capture tools for assistants (capture_played, capture_state, capture_use_tempo, capture_forget).
add_executable(gridline_tests_k479_mcp tests/test_k479_mcp.cpp)
target_link_libraries(gridline_tests_k479_mcp PRIVATE gridline_core)
target_include_directories(gridline_tests_k479_mcp PRIVATE tests src)
target_compile_options(gridline_tests_k479_mcp PRIVATE ${GL_WARN})
add_test(NAME k479_mcp COMMAND gridline_tests_k479_mcp WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# GSF G7 (K-530): the assistant tools for the controls on screen (ui_controls, ui_set) over AppBridge::ui.
add_executable(gridline_tests_gsf_g7_mcp tests/test_gsf_g7_mcp.cpp)
target_link_libraries(gridline_tests_gsf_g7_mcp PRIVATE gridline_core)
target_include_directories(gridline_tests_gsf_g7_mcp PRIVATE tests src)
target_compile_options(gridline_tests_gsf_g7_mcp PRIVATE ${GL_WARN})
add_test(NAME gsf_g7_mcp COMMAND gridline_tests_gsf_g7_mcp WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})

# K-534: the Studio / Tracker snapshot's core part (keys, settings, assistant tools, fixture projects);
# tools/k534_snapshot.py runs it and the app for the before / after comparison.
add_executable(gridline_tests_k534_snapshot tests/test_k534_snapshot.cpp)
target_link_libraries(gridline_tests_k534_snapshot PRIVATE gridline_core)
target_include_directories(gridline_tests_k534_snapshot PRIVATE tests src)
target_compile_options(gridline_tests_k534_snapshot PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_k534_snapshot PRIVATE GL_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
add_test(NAME k534_snapshot_core COMMAND gridline_tests_k534_snapshot WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-534: the snapshot's dev-only switches (GRIDLINE_DEV_STILL, GRIDLINE_DEV_I18N_TRACE): unset, nothing changes.
add_executable(gridline_tests_k534_dev_switches tests/test_k534_dev_switches.cpp)
target_link_libraries(gridline_tests_k534_dev_switches PRIVATE gridline_core)
target_include_directories(gridline_tests_k534_dev_switches PRIVATE tests src)
target_compile_options(gridline_tests_k534_dev_switches PRIVATE ${GL_WARN})
add_test(NAME k534_dev_switches COMMAND gridline_tests_k534_dev_switches WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-534 step 2: core/TrackModel (moved out of app/LogicPlugins.cpp unchanged).
add_executable(gridline_tests_k534_track_model tests/test_k534_track_model.cpp)
target_link_libraries(gridline_tests_k534_track_model PRIVATE gridline_core)
target_include_directories(gridline_tests_k534_track_model PRIVATE tests src)
target_compile_options(gridline_tests_k534_track_model PRIVATE ${GL_WARN})
add_test(NAME k534_track_model COMMAND gridline_tests_k534_track_model WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-534 R1 / R4 / R7: Clips and Smooth open Studio (the saved setting, a choice); the card once.
add_executable(gridline_tests_k534_redirect tests/test_k534_redirect.cpp)
target_link_libraries(gridline_tests_k534_redirect PRIVATE gridline_core)
target_include_directories(gridline_tests_k534_redirect PRIVATE tests src)
target_compile_definitions(gridline_tests_k534_redirect PRIVATE GL_SOURCE_DIR="${CMAKE_SOURCE_DIR}")  # reads tests/fixtures/k616_settings_079_*.json
target_compile_options(gridline_tests_k534_redirect PRIVATE ${GL_WARN})
add_test(NAME k534_redirect COMMAND gridline_tests_k534_redirect WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-534 T: Clips and Smooth stay retired; no switch brings them back (kept for good, the coordinator's rule).
if(Python3_Interpreter_FOUND)
  add_test(NAME k534_switch_gone COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k534_switch_gone.py ${CMAKE_SOURCE_DIR})
  # ... and no test script, tool or registration runs the app in Clips or Smooth (kept for good).
  add_test(NAME k534_no_old_runs COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k534_no_old_runs.py ${CMAKE_SOURCE_DIR})
endif()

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
# K-535 (A6): FL export keeps an audio clip channel's root note and fine tune (in each clip's pitch).
add_executable(gridline_tests_k535_flp_audio_root tests/test_k535_flp_audio_root.cpp)
target_link_libraries(gridline_tests_k535_flp_audio_root PRIVATE gridline_core)
target_compile_options(gridline_tests_k535_flp_audio_root PRIVATE ${GL_WARN})
add_test(NAME k535_flp_audio_root COMMAND gridline_tests_k535_flp_audio_root WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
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
# K-471 P7: the loader warms built-in effects up on threads of its own; Ready only after all of them.
add_executable(gridline_tests_k471_load_warm tests/test_k471_load_warm.cpp)
target_link_libraries(gridline_tests_k471_load_warm PRIVATE gridline_core Threads::Threads)
target_include_directories(gridline_tests_k471_load_warm PRIVATE tests src)
target_compile_options(gridline_tests_k471_load_warm PRIVATE ${GL_WARN})
add_test(NAME k471_load_warm COMMAND gridline_tests_k471_load_warm WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_k471_swap tests/test_k471_swap.cpp)
target_link_libraries(gridline_tests_k471_swap PRIVATE gridline_core Threads::Threads)
target_include_directories(gridline_tests_k471_swap PRIVATE tests src)
target_compile_options(gridline_tests_k471_swap PRIVATE ${GL_WARN})
add_test(NAME k471_swap COMMAND gridline_tests_k471_swap WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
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
endif()  # GL_TESTS

# backtrace() for the allocation-stack aid lives in libexecinfo on the BSDs (and musl with it installed).
include(CheckSymbolExists)
find_library(GL_EXECINFO_LIB execinfo)
if(GL_EXECINFO_LIB)
  set(CMAKE_REQUIRED_LIBRARIES ${GL_EXECINFO_LIB})
endif()
check_symbol_exists(backtrace execinfo.h GL_HAVE_BACKTRACE)
unset(CMAKE_REQUIRED_LIBRARIES)
# K-748: whatever holds the interface code needs it, the plugins too: without it a host that binds everything at
# once refused Gridline's plugin on FreeBSD (Undefined symbol "backtrace").
if(GL_EXECINFO_LIB AND GL_HAVE_BACKTRACE)
  target_link_libraries(gridline_core INTERFACE ${GL_EXECINFO_LIB})
endif()
if(GL_TESTS)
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
# K-475: accessibility (A1 reduced motion: the motion:: gate and its lint over src/app and src/packs).
add_executable(gridline_tests_k475 tests/test_k475.cpp)
target_link_libraries(gridline_tests_k475 PRIVATE gridline_core)
target_include_directories(gridline_tests_k475 PRIVATE tests src)
target_compile_options(gridline_tests_k475 PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_k475 PRIVATE GL_SOURCE_DIR="${CMAKE_SOURCE_DIR}")  # reads src/app, src/packs
add_test(NAME k475 COMMAND gridline_tests_k475 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-475 A4: the keyboard model's pure parts (reading order shared with K-476's pick, pane order, knob keys).
add_executable(gridline_tests_k475_keys tests/test_k475_keys.cpp)
target_link_libraries(gridline_tests_k475_keys PRIVATE gridline_core)
target_include_directories(gridline_tests_k475_keys PRIVATE tests src)
target_compile_options(gridline_tests_k475_keys PRIVATE ${GL_WARN})
add_test(NAME k475_keys COMMAND gridline_tests_k475_keys WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-475 A5: the grid editors' keyboard cursors (arrows between controls, piano roll notes, playlist cells).
add_executable(gridline_tests_k475_grid tests/test_k475_grid.cpp)
target_link_libraries(gridline_tests_k475_grid PRIVATE gridline_core)
target_include_directories(gridline_tests_k475_grid PRIVATE tests src)
target_compile_options(gridline_tests_k475_grid PRIVATE ${GL_WARN})
add_test(NAME k475_grid COMMAND gridline_tests_k475_grid WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_k475_points tests/test_k475_points.cpp)
target_link_libraries(gridline_tests_k475_points PRIVATE gridline_core)
target_include_directories(gridline_tests_k475_points PRIVATE tests src)
target_compile_options(gridline_tests_k475_points PRIVATE ${GL_WARN})
add_test(NAME k475_points COMMAND gridline_tests_k475_points WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-475 A6: the accessibility tree's model (core/A11y.h).
add_executable(gridline_tests_k475_tree tests/test_k475_tree.cpp)
target_link_libraries(gridline_tests_k475_tree PRIVATE gridline_core)
target_include_directories(gridline_tests_k475_tree PRIVATE tests src)
target_compile_options(gridline_tests_k475_tree PRIVATE ${GL_WARN})
add_test(NAME k475_tree COMMAND gridline_tests_k475_tree WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-475 A7: the tree as a platform screen-reader adapter takes it (core/A11yPlatform.h: ids, updates, live nodes).
add_executable(gridline_tests_k475_platform tests/test_k475_platform.cpp)
target_link_libraries(gridline_tests_k475_platform PRIVATE gridline_core)
target_include_directories(gridline_tests_k475_platform PRIVATE tests src)
target_compile_options(gridline_tests_k475_platform PRIVATE ${GL_WARN})
add_test(NAME k475_platform COMMAND gridline_tests_k475_platform WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-475 A7c: the startup window waits for the screen-reader bridge only in a bridge build on Windows or macOS.
foreach(v startup startup_bridge)
  add_executable(gridline_tests_k475_${v} tests/test_k475_startup.cpp)
  target_include_directories(gridline_tests_k475_${v} PRIVATE tests src)
  target_compile_options(gridline_tests_k475_${v} PRIVATE ${GL_WARN})
  add_test(NAME k475_${v} COMMAND gridline_tests_k475_${v} WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
endforeach()
target_compile_definitions(gridline_tests_k475_startup_bridge PRIVATE GRIDLINE_A11Y_BRIDGE=1)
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
add_executable(gridline_tests_k476_baseline tests/test_k476_baseline.cpp)  # K-476 M0: the pre-K-476 modulation project, file + export golden
target_link_libraries(gridline_tests_k476_baseline PRIVATE gridline_core)
target_include_directories(gridline_tests_k476_baseline PRIVATE tests src)
target_compile_options(gridline_tests_k476_baseline PRIVATE ${GL_WARN})
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 11)
  target_compile_options(gridline_tests_k476_baseline PRIVATE -Wno-mismatched-new-delete)  # (its operator new is malloc)
endif()
target_compile_definitions(gridline_tests_k476_baseline PRIVATE GL_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
add_test(NAME k476_mod_baseline COMMAND gridline_tests_k476_baseline WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k476_mod_baseline PROPERTIES TIMEOUT 300)
add_executable(gridline_tests_k476_mod tests/test_k476_mod.cpp)  # K-476 M1: the modulation layer (core/ModLayer.h)
target_link_libraries(gridline_tests_k476_mod PRIVATE gridline_core)
target_include_directories(gridline_tests_k476_mod PRIVATE tests src)
target_compile_options(gridline_tests_k476_mod PRIVATE ${GL_WARN})
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 11)
  target_compile_options(gridline_tests_k476_mod PRIVATE -Wno-mismatched-new-delete)  # (its operator new is malloc)
endif()
target_compile_definitions(gridline_tests_k476_mod PRIVATE GL_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
add_test(NAME k476_mod_layer COMMAND gridline_tests_k476_mod WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_k476_env tests/test_k476_env.cpp)  # K-476 M2: the Envelope source
target_link_libraries(gridline_tests_k476_env PRIVATE gridline_core)
target_include_directories(gridline_tests_k476_env PRIVATE tests src)
target_compile_options(gridline_tests_k476_env PRIVATE ${GL_WARN})
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 11)
  target_compile_options(gridline_tests_k476_env PRIVATE -Wno-mismatched-new-delete)  # (its operator new is malloc)
endif()
add_test(NAME k476_envelope COMMAND gridline_tests_k476_env WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_k476_m4 tests/test_k476_m4.cpp)  # K-476 M4: a source's home
target_link_libraries(gridline_tests_k476_m4 PRIVATE gridline_core)
target_include_directories(gridline_tests_k476_m4 PRIVATE tests src)
target_compile_options(gridline_tests_k476_m4 PRIVATE ${GL_WARN})
add_test(NAME k476_m4 COMMAND gridline_tests_k476_m4 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_k476_mcp tests/test_k476_mcp.cpp)  # K-476 M5: modulate / unmodulate / modulatedBy
target_link_libraries(gridline_tests_k476_mcp PRIVATE gridline_core)
target_include_directories(gridline_tests_k476_mcp PRIVATE tests src)
target_compile_options(gridline_tests_k476_mcp PRIVATE ${GL_WARN})
add_test(NAME k476_mcp COMMAND gridline_tests_k476_mcp WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
add_executable(gridline_tests_k476_collab tests/test_k476_collab.cpp)  # K-476 M6: keyed links and collaboration
target_link_libraries(gridline_tests_k476_collab PRIVATE gridline_core)
target_include_directories(gridline_tests_k476_collab PRIVATE tests src)
target_compile_options(gridline_tests_k476_collab PRIVATE ${GL_WARN})
add_test(NAME k476_collab COMMAND gridline_tests_k476_collab WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k476_collab PROPERTIES TIMEOUT 600)
add_executable(gridline_tests_time_tick_gaps tests/test_time_tick_gaps.cpp)  # time knobs: ticks closer than 8 % (K-477 audit)
target_link_libraries(gridline_tests_time_tick_gaps PRIVATE gridline_core)
target_include_directories(gridline_tests_time_tick_gaps PRIVATE tests src)
target_compile_options(gridline_tests_time_tick_gaps PRIVATE ${GL_WARN})
add_test(NAME time_tick_gaps COMMAND gridline_tests_time_tick_gaps WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
add_executable(gridline_tests_time_rule_invariance tests/test_time_rule_invariance.cpp)  # K-477 time-knob rule: presets' values and renders unchanged
target_link_libraries(gridline_tests_time_rule_invariance PRIVATE gridline_core)
target_include_directories(gridline_tests_time_rule_invariance PRIVATE tests src)
target_compile_options(gridline_tests_time_rule_invariance PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_time_rule_invariance PRIVATE GL_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
add_test(NAME time_rule_invariance COMMAND gridline_tests_time_rule_invariance WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(time_rule_invariance PROPERTIES TIMEOUT 1800)
add_executable(gridline_tests_k476_focus tests/test_k476_focus.cpp)  # K-476 M3: touch to link's keyboard rule
target_include_directories(gridline_tests_k476_focus PRIVATE tests src)
target_compile_options(gridline_tests_k476_focus PRIVATE ${GL_WARN})
add_test(NAME k476_focus COMMAND gridline_tests_k476_focus WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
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
# 0.8.0 Scribe phases B-E with a collaborator: every way in and out of a Scribe reaches the other person, undo too.
add_executable(gridline_tests_c080_scribe_collab tests/test_c080_scribe_collab.cpp)
target_link_libraries(gridline_tests_c080_scribe_collab PRIVATE gridline_core)
target_include_directories(gridline_tests_c080_scribe_collab PRIVATE tests src)
target_compile_options(gridline_tests_c080_scribe_collab PRIVATE ${GL_WARN})
add_test(NAME c080_scribe_collab COMMAND gridline_tests_c080_scribe_collab WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-538 (K-482 row): Scribe's key "from the song" with a collaborator (the setting, the song's key on both sides, undo).
add_executable(gridline_tests_k538_scribe_collab tests/test_k538_scribe_collab.cpp)
target_link_libraries(gridline_tests_k538_scribe_collab PRIVATE gridline_core)
target_include_directories(gridline_tests_k538_scribe_collab PRIVATE tests src)
target_compile_options(gridline_tests_k538_scribe_collab PRIVATE ${GL_WARN})
add_test(NAME k538_scribe_collab COMMAND gridline_tests_k538_scribe_collab WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# The plugin header (B2) with a collaborator: a preset or A/B switch on one side reaches the other.
add_executable(gridline_tests_c080_header_collab tests/test_c080_header_collab.cpp)
target_link_libraries(gridline_tests_c080_header_collab PRIVATE gridline_core)
target_include_directories(gridline_tests_c080_header_collab PRIVATE tests src)
target_compile_options(gridline_tests_c080_header_collab PRIVATE ${GL_WARN})
add_test(NAME c080_header_collab COMMAND gridline_tests_c080_header_collab WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-472 V6: a version lists the files its project refers to; a restore compares them with the disk.
add_executable(gridline_tests_k538_version_files tests/test_k538_version_files.cpp)
target_link_libraries(gridline_tests_k538_version_files PRIVATE gridline_core)
target_include_directories(gridline_tests_k538_version_files PRIVATE tests src)
target_compile_options(gridline_tests_k538_version_files PRIVATE ${GL_WARN})
add_test(NAME k538_version_files COMMAND gridline_tests_k538_version_files WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_executable(gridline_tests_k538_version_xl tests/test_k538_version_xl.cpp)
target_link_libraries(gridline_tests_k538_version_xl PRIVATE gridline_core)
target_include_directories(gridline_tests_k538_version_xl PRIVATE tests src)
target_compile_options(gridline_tests_k538_version_xl PRIVATE ${GL_WARN})
add_test(NAME k538_version_xl COMMAND gridline_tests_k538_version_xl WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# Writes the XL bench song's 300 MB of samples: out of the default run, like the other benchmarks.
set_tests_properties(k538_version_xl PROPERTIES TIMEOUT 900 RUN_SERIAL TRUE LABELS "perf")
# K-472 V8 bench: store size and version write time before (whole files) and after (shared blobs), a 5 MB plugin
# state's 100 versions and the XL song's 20 (perf: the XL fixture writes 300 MB of samples).
add_executable(gridline_tests_k538_version_blobs_bench tests/test_k538_version_blobs_bench.cpp)
target_link_libraries(gridline_tests_k538_version_blobs_bench PRIVATE gridline_core)
target_include_directories(gridline_tests_k538_version_blobs_bench PRIVATE tests src)
target_compile_options(gridline_tests_k538_version_blobs_bench PRIVATE ${GL_WARN})
add_test(NAME k538_version_blobs_bench COMMAND gridline_tests_k538_version_blobs_bench WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k538_version_blobs_bench PROPERTIES TIMEOUT 1800 RUN_SERIAL TRUE LABELS "perf")
add_executable(gridline_tests_k538_record_spill tests/test_k538_record_spill.cpp)
target_link_libraries(gridline_tests_k538_record_spill PRIVATE gridline_core)
target_include_directories(gridline_tests_k538_record_spill PRIVATE tests src)
target_compile_options(gridline_tests_k538_record_spill PRIVATE ${GL_WARN})
add_test(NAME k538_record_spill COMMAND gridline_tests_k538_record_spill WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-597: the start's clean-up never deletes a recovery copy that was not answered.
add_executable(gridline_tests_k597_crash_sweep tests/test_k597_crash_sweep.cpp)
target_link_libraries(gridline_tests_k597_crash_sweep PRIVATE gridline_core)
target_include_directories(gridline_tests_k597_crash_sweep PRIVATE tests src)
target_compile_options(gridline_tests_k597_crash_sweep PRIVATE ${GL_WARN})
add_test(NAME k597_crash_sweep COMMAND gridline_tests_k597_crash_sweep WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-561: a project's .zip is on the disk before it takes the old one's place.
add_executable(gridline_tests_k561_zip_synced tests/test_k561_zip_synced.cpp)
target_link_libraries(gridline_tests_k561_zip_synced PRIVATE gridline_core)
target_include_directories(gridline_tests_k561_zip_synced PRIVATE tests src)
target_compile_options(gridline_tests_k561_zip_synced PRIVATE ${GL_WARN})
add_test(NAME k561_zip_synced COMMAND gridline_tests_k561_zip_synced WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-583: a renamed parameter is still found by its old name (assistants).
add_executable(gridline_tests_k583_param_names tests/test_k583_param_names.cpp)
target_link_libraries(gridline_tests_k583_param_names PRIVATE gridline_core)
target_include_directories(gridline_tests_k583_param_names PRIVATE tests src)
target_compile_options(gridline_tests_k583_param_names PRIVATE ${GL_WARN})
add_test(NAME k583_param_names COMMAND gridline_tests_k583_param_names WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# (its interface-cost bound, 4 ms worst frame, runs alone: a timing check must not share the machine with -j tests)
add_test(NAME k538_record_spill_perf COMMAND gridline_tests_k538_record_spill --perf WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k538_record_spill_perf PROPERTIES RUN_SERIAL TRUE LABELS "perf")
# K-472 V8: shared blobs in the versions store (split/join, 100 versions of a 5 MB state, clean-up, damage, killed
# writes, a store written by the V7 code: tests/fixtures/k538_v7_store)
add_executable(gridline_tests_k538_version_blobs tests/test_k538_version_blobs.cpp)
target_link_libraries(gridline_tests_k538_version_blobs PRIVATE gridline_core)
target_include_directories(gridline_tests_k538_version_blobs PRIVATE tests src)
target_compile_options(gridline_tests_k538_version_blobs PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_k538_version_blobs PRIVATE GL_TEST_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
add_test(NAME k538_version_blobs COMMAND gridline_tests_k538_version_blobs WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-472 V9: the durable-file layer on every system (sync hook: lost-data syncs, new folders synced in their parents,
# sides.json synced, a spill kept until its takes are on the disk, Windows' classic path limit for stores by projects)
add_executable(gridline_tests_k538_v9_platform tests/test_k538_v9_platform.cpp)
target_link_libraries(gridline_tests_k538_v9_platform PRIVATE gridline_core)
target_include_directories(gridline_tests_k538_v9_platform PRIVATE tests src)
target_compile_options(gridline_tests_k538_v9_platform PRIVATE ${GL_WARN})
add_test(NAME k538_v9_platform COMMAND gridline_tests_k538_v9_platform WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

add_executable(gridline_tests_k538_v9_covered tests/test_k538_v9_covered.cpp)
target_link_libraries(gridline_tests_k538_v9_covered PRIVATE gridline_core)
target_include_directories(gridline_tests_k538_v9_covered PRIVATE tests src)
target_compile_options(gridline_tests_k538_v9_covered PRIVATE ${GL_WARN})
add_test(NAME k538_v9_covered COMMAND gridline_tests_k538_v9_covered WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-535: a plot's position dot keeps its centre a radius inside the plot (the LFO board's graphs at the wrap).
add_executable(gridline_tests_k535_plot_dot tests/test_k535_plot_dot.cpp)
target_include_directories(gridline_tests_k535_plot_dot PRIVATE tests src)
target_compile_options(gridline_tests_k535_plot_dot PRIVATE ${GL_WARN})
add_test(NAME k535_plot_dot COMMAND gridline_tests_k535_plot_dot)
# K-535 (Scribe follow-up): the rack's Scribe drop badge sits inside its own side's box, box and badge inside the row.
add_executable(gridline_tests_k535_scribe_drop_badge tests/test_k535_scribe_drop_badge.cpp)
target_include_directories(gridline_tests_k535_scribe_drop_badge PRIVATE tests src)
target_compile_options(gridline_tests_k535_scribe_drop_badge PRIVATE ${GL_WARN})
add_test(NAME k535_scribe_drop_badge COMMAND gridline_tests_k535_scribe_drop_badge)
# K-535 A14: libjuice's SHA-256 under a clang sanitizer build (and its digest in every build).
if(GRIDLINE_COLLAB)
  add_executable(gridline_tests_a14_juice_hash tests/test_a14_juice_hash.c)
  target_link_libraries(gridline_tests_a14_juice_hash PRIVATE gridline_juice)
  target_include_directories(gridline_tests_a14_juice_hash PRIVATE third_party/libjuice/src)
  add_test(NAME a14_juice_hash COMMAND gridline_tests_a14_juice_hash)
endif()

# K-472 V5: versions in a shared project: own stores, the admin's restore one shared step (digests, undo), local fields kept.
add_executable(gridline_tests_k538_collab_versions tests/test_k538_collab_versions.cpp)
target_link_libraries(gridline_tests_k538_collab_versions PRIVATE gridline_core)
target_include_directories(gridline_tests_k538_collab_versions PRIVATE tests src)
target_compile_options(gridline_tests_k538_collab_versions PRIVATE ${GL_WARN})
add_test(NAME k538_collab_versions COMMAND gridline_tests_k538_collab_versions WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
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
# Three tests, each with every third plugin: in one it ran 25 minutes on a slow CI machine.
foreach(share 1 2 3)
  add_test(NAME k142_rested_same_${share} COMMAND gridline_tests_k142_rested --share ${share}/3 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  set_tests_properties(k142_rested_same_${share} PROPERTIES TIMEOUT 1500 LABELS k142)
endforeach()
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
# K-473: plugin safety. Units (which plugin a thread calls, reading reports back), and a probe that
# crashes inside plugin calls (the in-tree CLAP test gain through Gridline's hosting too).
add_executable(gridline_tests_k473 tests/test_k473.cpp)
target_link_libraries(gridline_tests_k473 PRIVATE gridline_core)
target_include_directories(gridline_tests_k473 PRIVATE tests src)
target_compile_options(gridline_tests_k473 PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_k473 PRIVATE GRIDLINE_CLAP_TESTPLUG="${GRIDLINE_CLAP_TESTPLUG}")
add_dependencies(gridline_tests_k473 gridline_clap_testplug)
add_test(NAME k473_plugin_safety_units COMMAND gridline_tests_k473 ${CMAKE_BINARY_DIR}/k473_units WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-473 S3: a sandboxed plugin keeps time (latency changes and PDC, the budget at 64/128/256 frames,
# offline export identical, the real-time request over the pipe).
add_executable(gridline_tests_k473_timing tests/test_k473_timing.cpp)
target_link_libraries(gridline_tests_k473_timing PRIVATE gridline_core)
target_include_directories(gridline_tests_k473_timing PRIVATE tests src)
target_compile_options(gridline_tests_k473_timing PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_k473_timing PRIVATE GRIDLINE_CLAP_TESTPLUG="${GRIDLINE_CLAP_TESTPLUG}" GRIDLINE_CLI_EXE="$<TARGET_FILE:gridline>")
add_dependencies(gridline_tests_k473_timing gridline_clap_testplug gridline)
add_test(NAME k473_sandbox_timing COMMAND gridline_tests_k473_timing WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")  # K-830: the same with time-outs that end on 10 ms ticks, as on NetBSD and OpenBSD
  add_test(NAME k830_sandbox_ticks COMMAND gridline_tests_k473_timing ticks WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  set_tests_properties(k830_sandbox_ticks PROPERTIES RUN_SERIAL TRUE)
endif()
# K-474 M9: sandboxed plugins and the engine's threads (waiting is not working; early dispatch).
add_executable(gridline_tests_k474_m9 tests/test_k474_m9.cpp)
target_link_libraries(gridline_tests_k474_m9 PRIVATE gridline_core)
target_include_directories(gridline_tests_k474_m9 PRIVATE tests src)
target_compile_options(gridline_tests_k474_m9 PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_k474_m9 PRIVATE GRIDLINE_CLAP_TESTPLUG="${GRIDLINE_CLAP_TESTPLUG}" GRIDLINE_CLI_EXE="$<TARGET_FILE:gridline>")
add_dependencies(gridline_tests_k474_m9 gridline_clap_testplug gridline)
add_test(NAME k474_m9_wait COMMAND gridline_tests_k474_m9 wait WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_test(NAME k474_m9_gate COMMAND gridline_tests_k474_m9 gate WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_test(NAME k474_m9_dispatch COMMAND gridline_tests_k474_m9 dispatch WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# T-E1t: two plugin processes computing at the same time needs two free cores (perf label, alone).
add_test(NAME k474_m9_dispatchtime COMMAND gridline_tests_k474_m9 dispatchtime WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-476 report: a sandboxed plugin's parameters read back as the plugin has them.
add_test(NAME k474_m9_readback COMMAND gridline_tests_k474_m9 readback WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-703: shared memory a killed Gridline left stops no plugin, and is taken away.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  add_executable(gridline_tests_k703 tests/test_k703_leftovers.cpp)
  target_link_libraries(gridline_tests_k703 PRIVATE gridline_core ${CMAKE_DL_LIBS})
  target_include_directories(gridline_tests_k703 PRIVATE tests src)
  target_compile_options(gridline_tests_k703 PRIVATE ${GL_WARN})
  target_compile_definitions(gridline_tests_k703 PRIVATE GRIDLINE_CLAP_HEAVYPLUG="${GRIDLINE_CLAP_HEAVYPLUG}" GRIDLINE_CLI_EXE="$<TARGET_FILE:gridline>")
  add_dependencies(gridline_tests_k703 gridline_clap_heavyplug gridline)
  add_test(NAME k703_leftovers COMMAND gridline_tests_k703 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
endif()
# K-546 Phase 2: the fixes' tests (heavy CLAP test plugin). parkcpu measures real CPU: perf label, alone.
add_executable(gridline_tests_k546 tests/test_k546.cpp)
target_link_libraries(gridline_tests_k546 PRIVATE gridline_core ${CMAKE_DL_LIBS})
target_include_directories(gridline_tests_k546 PRIVATE tests src)
target_compile_options(gridline_tests_k546 PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_k546 PRIVATE GRIDLINE_CLAP_HEAVYPLUG="${GRIDLINE_CLAP_HEAVYPLUG}" GRIDLINE_CLI_EXE="$<TARGET_FILE:gridline>"
                                                   GRIDLINE_TESTPLUG_BUNDLE="${GRIDLINE_TESTPLUG_BUNDLE}")
add_dependencies(gridline_tests_k546 gridline_clap_heavyplug gridline gridline_vst3_testplug)
add_test(NAME k546_park COMMAND gridline_tests_k546 park WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_test(NAME k546_parkcpu COMMAND gridline_tests_k546 parkcpu WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_test(NAME k546_sandbox COMMAND gridline_tests_k546 sandbox WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_test(NAME k546_sandboxcpu COMMAND gridline_tests_k546 sandboxcpu WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_test(NAME k546_rest COMMAND gridline_tests_k546 rest WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_test(NAME k546_restcpu COMMAND gridline_tests_k546 restcpu WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_test(NAME k546_rpc COMMAND gridline_tests_k546 rpc WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_test(NAME k546_rpc_oldhelper COMMAND gridline_tests_k546 rpcold WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_test(NAME k546_params COMMAND gridline_tests_k546 params WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_test(NAME k546_vst3loop COMMAND gridline_tests_k546 vst3loop WORKING_DIRECTORY ${CMAKE_BINARY_DIR})  # K-546: a minimised VST3 interface's run-loop timers slow (X11)
add_test(NAME k546_paramscpu COMMAND gridline_tests_k546 paramscpu WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_test(NAME k546_flood COMMAND gridline_tests_k546 flood WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_test(NAME k546_paramsrace COMMAND gridline_tests_k546 paramsrace WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# K-546 (user decision 12-18 (4)): project L rests within 10 s of the open; a delay rests only below -120 dBFS.
add_test(NAME k546_faint COMMAND gridline_tests_k546 faint WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k546_faint PROPERTIES TIMEOUT 900 RUN_SERIAL TRUE)
set_tests_properties(k546_params k546_paramscpu k546_flood k546_paramsrace PROPERTIES TIMEOUT 300 RUN_SERIAL TRUE)
# K-547: freezing / hibernating installed plugins frees their instances and memory (heavy CLAP test plugin).
add_executable(gridline_tests_k547 tests/test_k547.cpp)
target_link_libraries(gridline_tests_k547 PRIVATE gridline_core ${CMAKE_DL_LIBS})
target_include_directories(gridline_tests_k547 PRIVATE tests src)
target_compile_options(gridline_tests_k547 PRIVATE ${GL_WARN})
target_compile_definitions(gridline_tests_k547 PRIVATE GRIDLINE_CLAP_HEAVYPLUG="${GRIDLINE_CLAP_HEAVYPLUG}" GRIDLINE_CLI_EXE="$<TARGET_FILE:gridline>"
                                                   GRIDLINE_I18N_DIR="${CMAKE_SOURCE_DIR}/assets/i18n")
add_dependencies(gridline_tests_k547 gridline_clap_heavyplug gridline)
add_test(NAME k547_unload COMMAND gridline_tests_k547 unload WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_test(NAME k547_rendermem COMMAND gridline_tests_k547 rendermem WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_test(NAME k547_rate COMMAND gridline_tests_k547 rate WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_test(NAME k547_label COMMAND gridline_tests_k547 label WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_test(NAME k547_each COMMAND gridline_tests_k547 each WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_test(NAME k547_mono COMMAND gridline_tests_k547 mono WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
add_test(NAME k547_batch COMMAND gridline_tests_k547 batch WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k547_unload k547_rendermem k547_rate k547_label k547_each k547_mono k547_batch PROPERTIES TIMEOUT 300 RUN_SERIAL TRUE)
set_tests_properties(k546_paramscpu PROPERTIES LABELS "perf")
set_tests_properties(k546_rpc_oldhelper PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77 RUN_SERIAL TRUE)
set_tests_properties(k546_park k546_parkcpu k546_sandbox k546_sandboxcpu k546_rest k546_restcpu k546_rpc PROPERTIES TIMEOUT 300 RUN_SERIAL TRUE)
set_tests_properties(k546_parkcpu k546_sandboxcpu k546_restcpu PROPERTIES LABELS "perf")
# K-546: what hosting a third-party plugin costs (a measuring tool for the findings report and the fix
# benchmarks; not run by ctest).
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  add_executable(gridline_k546_cost tests/k546_cost.cpp)
  target_link_libraries(gridline_k546_cost PRIVATE gridline_core ${CMAKE_DL_LIBS})
  target_include_directories(gridline_k546_cost PRIVATE tests src)
  target_compile_options(gridline_k546_cost PRIVATE ${GL_WARN})
  target_compile_definitions(gridline_k546_cost PRIVATE GRIDLINE_CLAP_TESTPLUG="${GRIDLINE_CLAP_TESTPLUG}"
                             GRIDLINE_CLAP_HEAVYPLUG="${GRIDLINE_CLAP_HEAVYPLUG}" GRIDLINE_VST2_TESTPLUG="${GRIDLINE_VST2_TESTPLUG}"
                             GRIDLINE_TESTPLUG_BUNDLE="${GRIDLINE_TESTPLUG_BUNDLE}" GRIDLINE_CLI_EXE="$<TARGET_FILE:gridline>")
  add_dependencies(gridline_k546_cost gridline_clap_testplug gridline_clap_heavyplug gridline_vst2_testplug gridline_vst3_testplug gridline)
endif()
set_tests_properties(k474_m9_wait k474_m9_gate k474_m9_dispatch k474_m9_dispatchtime k474_m9_readback PROPERTIES TIMEOUT 300 RUN_SERIAL TRUE)
set_tests_properties(k474_m9_dispatchtime PROPERTIES LABELS "perf")
# T-W3 measures real CPU work against the gate's line: run it on an idle machine (the perf label).
set_tests_properties(k474_m9_gate PROPERTIES LABELS "perf")
# (timing: alone, so other tests' load does not hold its threads back)
set_tests_properties(k473_sandbox_timing PROPERTIES RUN_SERIAL TRUE)
add_executable(gridline_k473_probe tests/k473_probe.cpp)
target_link_libraries(gridline_k473_probe PRIVATE gridline_core)
target_include_directories(gridline_k473_probe PRIVATE tests src)
target_compile_options(gridline_k473_probe PRIVATE ${GL_WARN})
add_dependencies(gridline_k473_probe gridline_clap_testplug)
add_test(NAME k473_attribution
         COMMAND ${CMAKE_COMMAND} -DPROBE=$<TARGET_FILE:gridline_k473_probe> -DCLAP=${GRIDLINE_CLAP_TESTPLUG} -DOUT=${CMAKE_BINARY_DIR}/k473_attribution
                 -P ${CMAKE_SOURCE_DIR}/tests/k473_attribution.cmake
         WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(k473_attribution PROPERTIES TIMEOUT 300)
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
# K-349: every way the engine places audio on the playlist leaves a channel the rack lists.
add_executable(gridline_tests_k349_audio_rack tests/test_k349_audio_rack.cpp)
target_link_libraries(gridline_tests_k349_audio_rack PRIVATE gridline_core)
target_include_directories(gridline_tests_k349_audio_rack PRIVATE tests src)
target_compile_options(gridline_tests_k349_audio_rack PRIVATE ${GL_WARN})
add_test(NAME k349_audio_rack COMMAND gridline_tests_k349_audio_rack WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# Audio dropped on the channel rack: the drop table and plan, and an audio clip as a Sampler channel.
# K-529: Stop returning to the set position: the position reads it from the moment stop() returns
# (an audio block under way never publishes the spot it stopped at over it).
add_executable(gridline_tests_k529_stop_race tests/test_k529_stop_race.cpp)
target_link_libraries(gridline_tests_k529_stop_race PRIVATE gridline_core)
target_include_directories(gridline_tests_k529_stop_race PRIVATE tests src)
target_compile_options(gridline_tests_k529_stop_race PRIVATE ${GL_WARN})
add_test(NAME k529_stop_race COMMAND gridline_tests_k529_stop_race WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
set_tests_properties(k529_stop_race PROPERTIES TIMEOUT 300)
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
# K-629: some GCC versions leave out the rounding to float between two filters (see -fno-tree-slp-vectorize above).
add_executable(gridline_tests_float_rounding tests/test_float_rounding.cpp)
target_include_directories(gridline_tests_float_rounding PRIVATE tests)
target_compile_options(gridline_tests_float_rounding PRIVATE ${GL_WARN})
add_test(NAME float_rounding COMMAND gridline_tests_float_rounding WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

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
# K-478: they time the ranking of 80 000 sounds: tests beside them make that longer.
set_tests_properties(test_k478_like test_k478_query PROPERTIES RUN_SERIAL TRUE)
# It times single calls, 8 ms at most, in the thread's own time; alone, because it writes 6000 files first.
set_tests_properties(test_c080_plasma_user_scan PROPERTIES RUN_SERIAL TRUE)
# K-541: what Furrow costs with everything on, in the thread's own time.
set_tests_properties(test_furrow_cpu PROPERTIES LABELS "perf" RUN_SERIAL TRUE)
# K-321o: timed acceptance checks of the Track Receipt (out of the non-GUI gate; skip on a loaded machine).
set_tests_properties(test_track_receipt_big PROPERTIES LABELS "perf" RUN_SERIAL TRUE SKIP_RETURN_CODE 77 TIMEOUT 1800)
# K-321o: five renders of the whole demo song on every core: alone, so that a slow computer is done in time.
set_tests_properties(test_track_receipt_heard_windows PROPERTIES RUN_SERIAL TRUE)
# K-321i: the fingerprint code refers to nothing that reaches the network (its object's symbols; .obj on Windows).
if(CMAKE_NM)
  add_test(NAME k321_fingerprint_offline COMMAND ${CMAKE_COMMAND} -DNM=${CMAKE_NM}
           -DOBJ=${CMAKE_BINARY_DIR}/CMakeFiles/gridline_core.dir/src/engine/Fingerprint.cpp${CMAKE_CXX_OUTPUT_EXTENSION} -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/k321_fingerprint_offline.cmake)
endif()
# K-321m: the projects of the Track Receipt window's app test (k321_receipt_timeline_app) and screenshots.
add_executable(gridline_track_receipt_fixture tests/packs/track_receipt_fixture.cpp)
target_link_libraries(gridline_track_receipt_fixture PRIVATE gridline_core)
target_compile_options(gridline_track_receipt_fixture PRIVATE ${GL_WARN})
# These two time the warp worker against a real-time audio thread: alone, not beside other tests
# on a shared machine.
set_tests_properties(test_seltmann_restretch test_seltmann_lifetime PROPERTIES RUN_SERIAL TRUE)

endif()  # GL_TESTS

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
# Linux and the BSDs: libGL.so.1, which every desktop has. With libOpenGL's development file about (Debian 11, Ubuntu 20.04) CMake would
# choose libOpenGL.so.0, which many systems do not have: a downloaded plugin could then not be opened.
if(CMAKE_SYSTEM_NAME MATCHES "Linux|BSD|DragonFly")
  set(OpenGL_GL_PREFERENCE LEGACY)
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

  # GitHub #105: sdl2-compat is asked for the display scale on native Wayland while SDL starts.
  if(GL_TESTS AND NOT APPLE AND NOT WIN32)
    add_executable(gridline_tests_wayland_scale tests/test_wayland_scale.cpp src/app/VideoDriver.cpp)
    target_link_libraries(gridline_tests_wayland_scale PRIVATE gridline_core imgui)
    target_include_directories(gridline_tests_wayland_scale PRIVATE src tests)
    target_compile_options(gridline_tests_wayland_scale PRIVATE ${GL_WARN})
    add_test(NAME test_wayland_scale COMMAND gridline_tests_wayland_scale WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  endif()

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
              src/app/icons/Wordmark.cpp
              src/app/icons/Prewarm.cpp)  # K-471 P6
  target_include_directories(gridline_icons PRIVATE src/app/icons)
  target_link_libraries(gridline_icons PRIVATE imgui_core)
  target_compile_options(gridline_icons PRIVATE ${GL_WARN})
  set_target_properties(gridline_icons PROPERTIES POSITION_INDEPENDENT_CODE ON)
  # Every plugin's wordmark, apart: a single-plugin file has a table of its own (K-484, cmake/GridlineSingles.cmake).
  add_library(gridline_wordmarks OBJECT ${GRIDLINE_WORDMARK_DATA})
  target_include_directories(gridline_wordmarks PRIVATE src/app/icons)
  target_link_libraries(gridline_wordmarks PRIVATE imgui_core)
  target_compile_options(gridline_wordmarks PRIVATE ${GL_WARN})
  set_target_properties(gridline_wordmarks PROPERTIES POSITION_INDEPENDENT_CODE ON)
  set(GRIDLINE_ICON_OBJS_NO_WORDMARKS $<TARGET_OBJECTS:gridline_icons> $<TARGET_OBJECTS:gridline_nanosvg>)
  set(GRIDLINE_ICON_OBJS ${GRIDLINE_ICON_OBJS_NO_WORDMARKS} $<TARGET_OBJECTS:gridline_wordmarks>)
  if(GL_TESTS)
  # Q-13 tests: the atlas builds, every icon has its SVG, re-rasterisation on a scale change only.
  add_executable(gridline_tests_icons tests/test_icons.cpp ${GRIDLINE_ICON_OBJS})
  target_link_libraries(gridline_tests_icons PRIVATE imgui_core Threads::Threads)
  target_include_directories(gridline_tests_icons PRIVATE src tests)
  target_compile_options(gridline_tests_icons PRIVATE ${GL_WARN})
  add_test(NAME q13_icons COMMAND gridline_tests_icons WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
  # K-619: the flat knob face (KnobFace.h) at every size, both ring kinds.
  add_executable(gridline_tests_k619_knob_face tests/test_k619_knob_face.cpp)
  target_link_libraries(gridline_tests_k619_knob_face PRIVATE imgui_core)
  target_compile_options(gridline_tests_k619_knob_face PRIVATE ${GL_WARN})
  add_test(NAME k619_knob_face COMMAND gridline_tests_k619_knob_face WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  # K-626: what the flat knobs show at every value, the caps' contrast, the symbols, and the two columns of a strip.
  add_executable(gridline_tests_k626_mixer_knobs tests/test_k626_mixer_knobs.cpp src/app/KnobKinds.cpp src/app/Theme.cpp
                 src/app/ThemeSettings.cpp ${GRIDLINE_ICON_OBJS})
  target_compile_definitions(gridline_tests_k626_mixer_knobs PRIVATE GL_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
  target_link_libraries(gridline_tests_k626_mixer_knobs PRIVATE imgui_core gridline_core)
  target_include_directories(gridline_tests_k626_mixer_knobs PRIVATE src tests)
  target_compile_options(gridline_tests_k626_mixer_knobs PRIVATE ${GL_WARN})
  add_test(NAME k626_mixer_knobs COMMAND gridline_tests_k626_mixer_knobs WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  # K-536: the recessed face's soft inner shadow (InsetShadow.h) stays inside its rounded corners.
  add_executable(gridline_tests_k536_inset_shadow tests/test_k536_inset_shadow.cpp)
  target_link_libraries(gridline_tests_k536_inset_shadow PRIVATE imgui_core)
  target_compile_options(gridline_tests_k536_inset_shadow PRIVATE ${GL_WARN})
  add_test(NAME k536_inset_shadow COMMAND gridline_tests_k536_inset_shadow WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  # K-536: the level of a value field (BarFace.h): a tint and two marks, never a bar along the bottom edge.
  add_executable(gridline_tests_k536_bar_face tests/test_k536_bar_face.cpp src/app/Theme.cpp src/app/ThemeSettings.cpp)
  target_link_libraries(gridline_tests_k536_bar_face PRIVATE imgui gridline_core)
  target_include_directories(gridline_tests_k536_bar_face PRIVATE src tests)
  target_compile_options(gridline_tests_k536_bar_face PRIVATE ${GL_WARN})
  add_test(NAME k536_bar_face COMMAND gridline_tests_k536_bar_face WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  # K-471 P6: icons rasterised ahead on worker threads: the list file (fuzzed), the hand-over, stop().
  add_executable(gridline_tests_k471_icon_prewarm tests/test_k471_icon_prewarm.cpp ${GRIDLINE_ICON_OBJS})
  target_link_libraries(gridline_tests_k471_icon_prewarm PRIVATE imgui_core Threads::Threads)
  target_include_directories(gridline_tests_k471_icon_prewarm PRIVATE src tests)
  target_compile_options(gridline_tests_k471_icon_prewarm PRIVATE ${GL_WARN})
  add_test(NAME k471_icon_prewarm COMMAND gridline_tests_k471_icon_prewarm)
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
  # K-570 g: a slider's handle never touches its number (Gridline patch in SliderScalar).
  add_executable(gridline_tests_k570_slider_value tests/test_k570_slider_value.cpp)
  target_link_libraries(gridline_tests_k570_slider_value PRIVATE imgui_core)
  target_include_directories(gridline_tests_k570_slider_value PRIVATE src tests)
  target_compile_options(gridline_tests_k570_slider_value PRIVATE ${GL_WARN})
  add_test(NAME k570_slider_value COMMAND gridline_tests_k570_slider_value)
  # GSF (K-476 M9): tooltips shown during a drag are opaque (Gridline patch in BeginTooltipEx).
  add_executable(gridline_tests_drag_tooltip_opaque tests/test_drag_tooltip_opaque.cpp)
  target_link_libraries(gridline_tests_drag_tooltip_opaque PRIVATE imgui_core)
  target_include_directories(gridline_tests_drag_tooltip_opaque PRIVATE src tests)
  target_compile_options(gridline_tests_drag_tooltip_opaque PRIVATE ${GL_WARN})
  add_test(NAME gsf_drag_tooltip_opaque COMMAND gridline_tests_drag_tooltip_opaque)
  # K-631: no line under a floating window's title bar above 100 % (Gridline patch in RenderWindowDecorations).
  add_executable(gridline_tests_k631_window_seam tests/test_k631_window_seam.cpp)
  target_link_libraries(gridline_tests_k631_window_seam PRIVATE imgui_core)
  target_include_directories(gridline_tests_k631_window_seam PRIVATE src tests)
  target_compile_options(gridline_tests_k631_window_seam PRIVATE ${GL_WARN})
  add_test(NAME k631_window_seam COMMAND gridline_tests_k631_window_seam)
  # K-539: the overlap crawl's line check: a line planted through a word is found, one a pixel beside it is not.
  add_executable(gridline_tests_k539_line_ink tests/test_k539_line_ink.cpp src/app/LineInk.cpp)
  target_link_libraries(gridline_tests_k539_line_ink PRIVATE imgui_core)
  target_include_directories(gridline_tests_k539_line_ink PRIVATE src tests)
  target_compile_options(gridline_tests_k539_line_ink PRIVATE ${GL_WARN})
  add_test(NAME k539_line_ink COMMAND gridline_tests_k539_line_ink)
  # K-142: plugin editors copy an unchanged knob's triangles from the frame before: the same vertices, never stale.
  add_executable(gridline_tests_k142_draw_memo tests/test_k142_draw_memo.cpp src/app/PluginSkinMemo.cpp)
  target_link_libraries(gridline_tests_k142_draw_memo PRIVATE imgui_core)
  target_include_directories(gridline_tests_k142_draw_memo PRIVATE src tests)
  target_compile_options(gridline_tests_k142_draw_memo PRIVATE ${GL_WARN})
  add_test(NAME k142_draw_memo COMMAND gridline_tests_k142_draw_memo)
  set_tests_properties(k142_draw_memo PROPERTIES LABELS k142)
  # K-606: a graph's line keeps its width where two of its points lie on each other.
  add_executable(gridline_tests_k606_plot_line tests/test_k606_plot_line.cpp)
  target_link_libraries(gridline_tests_k606_plot_line PRIVATE imgui_core)
  target_include_directories(gridline_tests_k606_plot_line PRIVATE src tests)
  target_compile_options(gridline_tests_k606_plot_line PRIVATE ${GL_WARN})
  add_test(NAME k606_plot_line COMMAND gridline_tests_k606_plot_line)
  # J-130: every catalogue plugin has a wordmark that parses, rasterises and carries its name.
  add_executable(gridline_tests_wordmarks tests/test_wordmarks.cpp ${GRIDLINE_ICON_OBJS})
  target_link_libraries(gridline_tests_wordmarks PRIVATE imgui_core gridline_core)
  target_include_directories(gridline_tests_wordmarks PRIVATE src tests)
  target_compile_options(gridline_tests_wordmarks PRIVATE ${GL_WARN})
  add_test(NAME j130_wordmarks COMMAND gridline_tests_wordmarks WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
  # GSF G2 (K-530): the plugin family theme roles agree with the wordmark tiles and the generator's table.
  add_executable(gridline_tests_gsf_g2_family tests/test_gsf_g2_family.cpp src/app/Theme.cpp src/app/ThemeSettings.cpp ${GRIDLINE_ICON_OBJS})
  target_link_libraries(gridline_tests_gsf_g2_family PRIVATE imgui_core gridline_core)
  target_include_directories(gridline_tests_gsf_g2_family PRIVATE src tests)
  target_compile_options(gridline_tests_gsf_g2_family PRIVATE ${GL_WARN})
  add_test(NAME gsf_g2_family COMMAND gridline_tests_gsf_g2_family WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
  # GSF G2b (user 12-18): text roles and chord-tone shading at WCAG AA in both themes.
  add_executable(gridline_tests_gsf_g2b_contrast tests/test_gsf_g2b_contrast.cpp src/app/Theme.cpp src/app/ThemeSettings.cpp ${GRIDLINE_ICON_OBJS})
  target_link_libraries(gridline_tests_gsf_g2b_contrast PRIVATE imgui_core gridline_core)
  target_include_directories(gridline_tests_gsf_g2b_contrast PRIVATE src tests)
  target_compile_options(gridline_tests_gsf_g2b_contrast PRIVATE ${GL_WARN})
  add_test(NAME gsf_g2b_contrast COMMAND gridline_tests_gsf_g2b_contrast WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
  # K-640: the current row of the Tracker's lists stands clear of its well in Light too (it was 1.03:1).
  add_executable(gridline_tests_k640_tracker_row tests/test_k640_tracker_row.cpp src/app/Theme.cpp src/app/ThemeSettings.cpp ${GRIDLINE_ICON_OBJS})
  target_link_libraries(gridline_tests_k640_tracker_row PRIVATE imgui_core gridline_core)
  target_include_directories(gridline_tests_k640_tracker_row PRIVATE src tests)
  target_compile_options(gridline_tests_k640_tracker_row PRIVATE ${GL_WARN})
  add_test(NAME k640_tracker_row COMMAND gridline_tests_k640_tracker_row ${CMAKE_SOURCE_DIR})
  add_executable(gridline_tests_hunt1119_disabled_ink tests/test_hunt1119_disabled_ink.cpp src/app/Theme.cpp src/app/ThemeSettings.cpp ${GRIDLINE_ICON_OBJS})
  target_link_libraries(gridline_tests_hunt1119_disabled_ink PRIVATE imgui_core gridline_core)
  target_include_directories(gridline_tests_hunt1119_disabled_ink PRIVATE src tests)
  target_compile_options(gridline_tests_hunt1119_disabled_ink PRIVATE ${GL_WARN})
  add_test(NAME hunt1119_disabled_ink COMMAND gridline_tests_hunt1119_disabled_ink WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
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
  # K-491: bar button states (action / toggle / primary / disabled) and AA label contrast, headless.
  add_executable(gridline_tests_k491_button_states tests/test_k491_button_states.cpp src/app/Theme.cpp src/app/ThemeSettings.cpp)
  target_link_libraries(gridline_tests_k491_button_states PRIVATE imgui gridline_core)
  target_include_directories(gridline_tests_k491_button_states PRIVATE src tests)
  target_compile_options(gridline_tests_k491_button_states PRIVATE ${GL_WARN})
  add_test(NAME k491_button_states COMMAND gridline_tests_k491_button_states WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  # K-542: one button style everywhere: the chosen segment and an on switch are a soft accent tint, no underline or lit
  # edge, every enabled label at AA in Dark and Light (and the theme tweaks, and section colours), headless.
  add_executable(gridline_tests_k542_button_style tests/test_k542_button_style.cpp src/app/Theme.cpp src/app/ThemeSettings.cpp)
  target_link_libraries(gridline_tests_k542_button_style PRIVATE imgui gridline_core)
  target_include_directories(gridline_tests_k542_button_style PRIVATE src tests)
  target_compile_options(gridline_tests_k542_button_style PRIVATE ${GL_WARN})
  add_test(NAME k542_button_style COMMAND gridline_tests_k542_button_style WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  # K-545: switches under each other in one block share one pair width, right from the first frame, headless.
  add_executable(gridline_tests_k545_switch_block tests/test_k545_switch_block.cpp src/app/Theme.cpp src/app/ThemeSettings.cpp
                 src/app/ToggleLog.cpp src/app/PairWidth.cpp ${GRIDLINE_ICON_OBJS})
  target_link_libraries(gridline_tests_k545_switch_block PRIVATE imgui_core gridline_core)
  target_include_directories(gridline_tests_k545_switch_block PRIVATE src tests)
  target_compile_options(gridline_tests_k545_switch_block PRIVATE ${GL_WARN_LOOSE})
  add_test(NAME k545_switch_block COMMAND gridline_tests_k545_switch_block WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
  # K-619: two lists in one field (TwoLineField.h) for the modulation slots: whole names, each line its own list, headless.
  add_executable(gridline_tests_k619_two_line_field tests/test_k619_two_line_field.cpp src/app/Theme.cpp src/app/ThemeSettings.cpp
                 src/app/ToggleLog.cpp ${GRIDLINE_ICON_OBJS})
  target_link_libraries(gridline_tests_k619_two_line_field PRIVATE imgui_core gridline_core)
  target_include_directories(gridline_tests_k619_two_line_field PRIVATE src tests)
  target_compile_options(gridline_tests_k619_two_line_field PRIVATE ${GL_WARN_LOOSE})
  add_test(NAME k619_two_line_field COMMAND gridline_tests_k619_two_line_field WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
  # K-542 (user 12-17): no new LED-dot switch (an on/off setting is an [Off | On] pair): LED-dot lines per file may only
  # fall (tests/k542_led_baseline.tsv, shrink-only); the self-test proves a new one fails and a removed one asks for the lower count.
  if(Python3_Interpreter_FOUND)
    add_test(NAME k542_led_lint COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k542_led_lint.py ${CMAKE_SOURCE_DIR}
             ${CMAKE_SOURCE_DIR}/tests/k542_led_baseline.tsv)
    add_test(NAME k542_led_lint_selftest COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k542_led_lint.py --self-test)
    # No pointer into ImGui's window storage (Get...Ref): the next entry added can move the block it points into.
    add_test(NAME imgui_storage_lint COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/imgui_storage_lint.py ${CMAKE_SOURCE_DIR})
    add_test(NAME imgui_storage_lint_selftest COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/imgui_storage_lint.py --self-test)
    # GSF G5 (K-530): baselines and allowlists only shrink against the integration merge-base (a rise or a new entry needs an
    # Approved-Loosening trailer, a moved row a Baseline-Refresh trailer); the self-test covers both cases.
    add_test(NAME gsf_baseline_shrink COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/gsf_baseline_shrink.py ${CMAKE_SOURCE_DIR})
    add_test(NAME gsf_baseline_shrink_selftest COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/gsf_baseline_shrink.py --self-test)
    # The layout audit's frame clock (GSF G5 (b)): two audit runs of one binary are pixel-identical but for the masked
    # live-engine elements (tests/audit_live_states.tsv); the self-test covers the checker (masks, its PNG reader).
    add_test(NAME audit_still_check_selftest COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/audit_still_check.py --self-test)
    if(GRIDLINE_GUI_TESTS)  # the real app's window: only where the GUI tests run (GitHub's Windows machines have no OpenGL for it)
      add_test(NAME audit_still_app
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DPY=${Python3_EXECUTABLE} -DSRC=${CMAKE_SOURCE_DIR}
                       -DOUT=${CMAKE_BINARY_DIR}/audit_still_app -P ${CMAKE_SOURCE_DIR}/tests/audit_still_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(audit_still_app PROPERTIES TIMEOUT 3600 LABELS gui)
    endif()
    # K-600: a picture on a button, tab, menu, list or header is an SVG file, never drawn in code. The list of what is
    # still drawn only shrinks; shapes that follow a value stay, each with its reason.
    add_test(NAME k600_drawn_icon_lint COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k600_drawn_icon_lint.py ${CMAKE_SOURCE_DIR}
             ${CMAKE_SOURCE_DIR}/tests/k600_drawn_icons.tsv)
    add_test(NAME k600_drawn_icon_lint_selftest COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k600_drawn_icon_lint.py --self-test)
    # K-542 sweep gate (a): no hand-drawn old toggle face (an underline or lit border for an "on" state) in pack or
    # window code; lines per file may only fall (tests/k542_oldface_baseline.tsv, shrink-only; fail-first 58 lines in 35 files).
    add_test(NAME k542_oldface_lint COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k542_oldface_lint.py ${CMAKE_SOURCE_DIR}
             ${CMAKE_SOURCE_DIR}/tests/k542_oldface_baseline.tsv)
    add_test(NAME k542_oldface_lint_selftest COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k542_oldface_lint.py --self-test)
    # K-536: no value bar along a field's bottom edge, no lit rim round a value that is only shown (plugin editors).
    add_test(NAME k536_bar_lint COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k536_bar_lint.py ${CMAKE_SOURCE_DIR})
    add_test(NAME k536_bar_lint_self COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k536_bar_lint.py --self-test)
    # K-648: a one-pixel outline is one crisp pixel: AddRect insets by half a pixel itself, a call that does so again blurs it.
    add_test(NAME k648_double_inset_lint COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k648_double_inset_lint.py ${CMAKE_SOURCE_DIR}
             ${CMAKE_SOURCE_DIR}/tests/k648_double_inset.tsv)
    add_test(NAME k648_double_inset_lint_selftest COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k648_double_inset_lint.py --self-test)
  endif()
  # Light primary buttons take dark text: every primary face's label reads at AA (user 2026-12-12).
  add_executable(gridline_tests_theme_primary_aa tests/test_theme_primary_aa.cpp src/app/Theme.cpp src/app/ThemeSettings.cpp)
  target_link_libraries(gridline_tests_theme_primary_aa PRIVATE imgui gridline_core)
  target_include_directories(gridline_tests_theme_primary_aa PRIVATE src tests)
  target_compile_options(gridline_tests_theme_primary_aa PRIVATE ${GL_WARN})
  add_test(NAME theme_primary_aa COMMAND gridline_tests_theme_primary_aa WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  # K-475 A3: the high-contrast theme (WCAG 7:1 text, 3:1 lines and states, a focus colour of its own).
  add_executable(gridline_tests_k475_theme tests/test_k475_theme.cpp src/app/Theme.cpp src/app/ThemeSettings.cpp)
  target_link_libraries(gridline_tests_k475_theme PRIVATE imgui gridline_core)
  target_include_directories(gridline_tests_k475_theme PRIVATE src tests)
  target_compile_options(gridline_tests_k475_theme PRIVATE ${GL_WARN})
  add_test(NAME k475_theme COMMAND gridline_tests_k475_theme WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  # K-321o: the layout audit compares what a clip lets through: text scrolled out under a heading does not meet it.
  add_executable(gridline_tests_k321_audit_scrolled tests/test_k321_audit_scrolled.cpp src/app/LayoutAudit.cpp)
  target_link_libraries(gridline_tests_k321_audit_scrolled PRIVATE imgui gridline_core)
  target_include_directories(gridline_tests_k321_audit_scrolled PRIVATE src tests)
  target_compile_options(gridline_tests_k321_audit_scrolled PRIVATE ${GL_WARN})
  add_test(NAME k321_audit_scrolled COMMAND gridline_tests_k321_audit_scrolled WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  # K-492: no theme tweak makes text or the lit colour less readable than the stock theme (up to AA)
  add_executable(gridline_tests_k492_theme_guard tests/test_k492_theme_guard.cpp src/app/Theme.cpp src/app/ThemeSettings.cpp)
  target_link_libraries(gridline_tests_k492_theme_guard PRIVATE imgui gridline_core)
  target_include_directories(gridline_tests_k492_theme_guard PRIVATE src tests)
  target_compile_options(gridline_tests_k492_theme_guard PRIVATE ${GL_WARN})
  add_test(NAME k492_theme_guard COMMAND gridline_tests_k492_theme_guard WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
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
  # Q-16: gl::clampSafe (std::clamp that tolerates crossed bounds), and the guard that keeps std::clamp with
  # computed bounds out of src/ (shrink-only allowlist; also the scanner behind tools/q16_clamp_sweep.py).
  add_executable(gridline_tests_q16_clamp_safe tests/test_q16_clamp_safe.cpp)
  target_include_directories(gridline_tests_q16_clamp_safe PRIVATE src tests)
  target_compile_options(gridline_tests_q16_clamp_safe PRIVATE ${GL_WARN})
  add_test(NAME q16_clamp_safe COMMAND gridline_tests_q16_clamp_safe)
  add_executable(gridline_tests_q16_clamp_audit tests/test_q16_clamp_audit.cpp)
  target_include_directories(gridline_tests_q16_clamp_audit PRIVATE tests)
  target_compile_options(gridline_tests_q16_clamp_audit PRIVATE ${GL_WARN})
  add_test(NAME q16_clamp_audit COMMAND gridline_tests_q16_clamp_audit ${CMAKE_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/tests/q16_clamp_allowlist.tsv)

  # K-404: Studio inline Device chain layout math, height-fit scaling, culling, Junction FX & undo.
  add_executable(gridline_tests_k404_device_chain tests/test_k404_device_chain.cpp)
  target_link_libraries(gridline_tests_k404_device_chain PRIVATE gridline_core)
  target_include_directories(gridline_tests_k404_device_chain PRIVATE src tests)
  target_compile_options(gridline_tests_k404_device_chain PRIVATE ${GL_WARN})
  add_test(NAME k404_device_chain COMMAND gridline_tests_k404_device_chain WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  # Device chain cards fill the panel (or keep Natural size), top-aligned; a tall installed
  # interface embeds with a scrolling card body.
  add_executable(gridline_tests_k513_device_fill tests/test_k513_device_fill.cpp)
  target_include_directories(gridline_tests_k513_device_fill PRIVATE src tests)
  target_compile_options(gridline_tests_k513_device_fill PRIVATE ${GL_WARN})
  add_test(NAME k513_device_fill COMMAND gridline_tests_k513_device_fill WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  # K-630: a plugin picker opens beside its button and ends under a whole row.
  add_executable(gridline_tests_k630_picker_place tests/test_k630_picker_place.cpp)
  target_include_directories(gridline_tests_k630_picker_place PRIVATE src tests)
  target_compile_options(gridline_tests_k630_picker_place PRIVATE ${GL_WARN})
  add_test(NAME k630_picker_place COMMAND gridline_tests_k630_picker_place)
  add_executable(gridline_tests_k630_notefx_chain tests/test_k630_notefx_chain.cpp)
  target_include_directories(gridline_tests_k630_notefx_chain PRIVATE src tests)
  target_compile_options(gridline_tests_k630_notefx_chain PRIVATE ${GL_WARN})
  add_test(NAME k630_notefx_chain COMMAND gridline_tests_k630_notefx_chain)

  # K-457: the Light mapping of the plugin editors (Dark untouched, Light roles, 9 pt captions).
  add_executable(gridline_tests_k457_light_roles tests/test_k457_light_roles.cpp src/app/PluginSkinLight.cpp src/app/Theme.cpp)
  target_link_libraries(gridline_tests_k457_light_roles PRIVATE imgui gridline_core)
  target_include_directories(gridline_tests_k457_light_roles PRIVATE src tests)
  target_compile_options(gridline_tests_k457_light_roles PRIVATE ${GL_WARN})
  add_test(NAME k457_light_roles COMMAND gridline_tests_k457_light_roles)
  # K-518: the dusk kit's knob rail reads on the Light cards (Dark untouched).
  add_executable(gridline_tests_k518_light_rails tests/test_k518_light_rails.cpp src/app/Theme.cpp)
  target_link_libraries(gridline_tests_k518_light_rails PRIVATE imgui gridline_core)
  target_include_directories(gridline_tests_k518_light_rails PRIVATE src tests)
  target_compile_options(gridline_tests_k518_light_rails PRIVATE ${GL_WARN})
  add_test(NAME k518_light_rails COMMAND gridline_tests_k518_light_rails)
  # K-518 phase 2: Turntable FX (old): the tonearm reads on the record in Light (3:1).
  add_executable(gridline_tests_k518_turntable_contrast tests/test_k518_turntable_contrast.cpp src/app/Theme.cpp)
  target_link_libraries(gridline_tests_k518_turntable_contrast PRIVATE imgui gridline_core)
  target_include_directories(gridline_tests_k518_turntable_contrast PRIVATE src tests)
  target_compile_options(gridline_tests_k518_turntable_contrast PRIVATE ${GL_WARN})
  add_test(NAME k518_turntable_contrast COMMAND gridline_tests_k518_turntable_contrast)
  # K-481: every factory preset of the Gridline Suite renders cleanly (engine/PresetCheck.h); known failures may only shrink.
  add_test(NAME k481_presets_check COMMAND $<TARGET_FILE:gridline> preset-check --known ${CMAKE_SOURCE_DIR}/tests/k481_presets_known.tsv
           --tsv ${CMAKE_BINARY_DIR}/k481_presets_check.tsv WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  set_tests_properties(k481_presets_check PROPERTIES TIMEOUT 900)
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
  # Automation points on the same few pixels are drawn once (app/PointThin.h), headless.
  add_executable(gridline_tests_point_thin tests/test_point_thin.cpp)
  target_include_directories(gridline_tests_point_thin PRIVATE src tests)
  target_compile_options(gridline_tests_point_thin PRIVATE ${GL_WARN})
  add_test(NAME automation_point_thin COMMAND gridline_tests_point_thin WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
  # K-112c: the Live session grid's gaps are one width across columns and rows, on whole device
  # pixels at every interface scale (app/LiveGrid.h on app/PixelGrid.h), headless.
  add_executable(gridline_tests_k112_grid_gaps tests/test_k112_grid_gaps.cpp)
  target_link_libraries(gridline_tests_k112_grid_gaps PRIVATE imgui_core)
  target_include_directories(gridline_tests_k112_grid_gaps PRIVATE src tests)
  target_compile_options(gridline_tests_k112_grid_gaps PRIVATE ${GL_WARN})
  add_test(NAME k112_grid_gaps COMMAND gridline_tests_k112_grid_gaps WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

  endif()  # GL_TESTS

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
       ${CMAKE_SOURCE_DIR}/src/app/DragOut.cpp ${CMAKE_SOURCE_DIR}/src/app/DragOutX11.cpp  # K-559: file drags out of the program's windows
       ${CMAKE_SOURCE_DIR}/src/app/LinuxGestures.cpp)  # the Linux pinch gestures read the program's SDL window
  add_library(gridline_ui OBJECT ${GRIDLINE_APP_SRC})
  target_link_libraries(gridline_ui PRIVATE gridline_core imgui_core rtmidi gridline_sdl_headers)
  gridline_wait_for_sdl_headers(gridline_ui)
  target_compile_options(gridline_ui PRIVATE ${GL_WARN_LOOSE} ${GRIDLINE_UI_OPTIMISE})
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
  if(GL_TESTS)
  add_executable(gridline_tests_app_icon tests/test_app_icon.cpp $<TARGET_OBJECTS:gridline_appicon>)
  target_link_libraries(gridline_tests_app_icon PRIVATE gridline_stbimage)
  target_include_directories(gridline_tests_app_icon PRIVATE src tests)
  target_compile_options(gridline_tests_app_icon PRIVATE ${GL_WARN})
  add_test(NAME k14_app_icon COMMAND gridline_tests_app_icon WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
  endif()  # GL_TESTS
  add_executable(gridline-app src/app/main.cpp src/app/PluginWindow.cpp src/app/Viewports.cpp src/app/LiveResize.cpp src/app/GlRecovery.cpp src/app/VideoDriver.cpp src/app/OpenDocuments.cpp src/app/WindowActivate.cpp src/app/GamepadSdl.cpp src/app/AraWindowSdl.cpp src/app/CpuReport.cpp src/app/EndlessDragSdl.cpp src/app/DragOut.cpp src/app/DragOutX11.cpp $<TARGET_OBJECTS:gridline_ui> ${GRIDLINE_ICON_OBJS}
                              src/app/AppIcon.cpp src/app/LinuxGestures.cpp $<TARGET_OBJECTS:gridline_appicon>)
  target_link_libraries(gridline-app PRIVATE gridline_core imgui rtmidi)
  include(cmake/GridlineA11y.cmake)  # K-475 A7: screen readers (AccessKit), the app only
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
  endif()

  if(GL_TESTS)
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
    if(NOT APPLE AND NOT WIN32 AND X11_FOUND)  # K-559: files dragged out to windows of the test, which answer as plugins do
      add_executable(gridline_tests_k559_x11 tests/test_k559_drag_x11.cpp src/app/DragOutX11.cpp)
      target_link_libraries(gridline_tests_k559_x11 PRIVATE gridline_core X11::X11 ${CMAKE_DL_LIBS} Threads::Threads)
      target_include_directories(gridline_tests_k559_x11 PRIVATE src tests)
      target_compile_options(gridline_tests_k559_x11 PRIVATE ${GL_WARN})
      add_test(NAME k559_drag_x11 COMMAND gridline_tests_k559_x11)
      set_tests_properties(k559_drag_x11 PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60 RUN_SERIAL TRUE)
    endif()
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
                         FAIL_REGULAR_EXPRESSION "terminating due to|mutex lock failed|libc\\+\\+abi|combo fit: [1-9]")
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
    # K-450: every surface that lists or opens a built-in plugin shows its own icon (Studio and the Tracker, Dark and Light, 100% and 200%).
    add_test(NAME k450_plugin_icons_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k450_plugin_icons_app
                     -P ${CMAKE_SOURCE_DIR}/tests/k450_plugin_icons_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k450_plugin_icons_app PROPERTIES TIMEOUT 900)
    # K-255: the rack's lane column (grid chips, the length handle: one undo step) and the same rows in the Tracker.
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
    # GitHub #93: the wheel over a channel's mixer track number (rack, Tracker's Output row), one undo step a run, collab.
    add_test(NAME gh93_rack_mixer_wheel_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/gh93_rack_mixer_wheel
                     -P ${CMAKE_SOURCE_DIR}/tests/gh93_rack_mixer_wheel_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(gh93_rack_mixer_wheel_app PROPERTIES TIMEOUT 900 LABELS gui)
    # GitHub #58 and #74: the channel menu's Clone without notes, Copy / Move to a new pattern and
    # Hide from the rack (the toolbar count, Show all), in every layout that shows the rack.
    add_test(NAME rack_hide_clone_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/rack_hide_clone
                     -P ${CMAKE_SOURCE_DIR}/tests/rack_hide_clone_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(rack_hide_clone_app PROPERTIES TIMEOUT 900)
    # K-232 / K-233: the rack's select buttons toggle, typing plays every selected channel, a
    # double-click on a name opens the piano roll.
    add_test(NAME k232_rack_select_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k232_rack_select
                     -P ${CMAKE_SOURCE_DIR}/tests/k232_rack_select_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k232_rack_select_app PROPERTIES TIMEOUT 600)
    # K-235: pressing a row of the playlist's clip sources list auditions it while held.
    add_test(NAME k235_picker_audition_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k235_picker_audition
                     -P ${CMAKE_SOURCE_DIR}/tests/k235_picker_audition_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k235_picker_audition_app PROPERTIES TIMEOUT 600)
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
    # K-848 (GitHub #115): Shift + wheel over a fader or effect list scrolls the strips; over a knob it stays the fine step.
    if(Python3_FOUND)
      add_test(NAME k848_shift_wheel
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k848_shift_wheel_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k848_shift_wheel)
      set_tests_properties(k848_shift_wheel PROPERTIES TIMEOUT 300)
    endif()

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
      # gap-1118: every window docked into a region of the Tracker opened and closed: its
      # region collapses in the frame its last window closes (no empty node, the neighbours take the room
      # back), comes back at its size, stays while another window holds it.
      add_test(NAME k297_region_collapse
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k297_region_collapse_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k297_region_collapse)
      set_tests_properties(k297_region_collapse PROPERTIES TIMEOUT 900)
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
      # K-542: a menu, a list or a window over the Tracker's scopes takes the click: the channel behind it is not
      # muted, soloed or taken out of multichannel edit; a click beside an open menu only closes the menu.
      add_test(NAME k542_scope_click
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k542_scope_click_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_BINARY_DIR}/k542_scope_click ${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json)
      set_tests_properties(k542_scope_click PROPERTIES TIMEOUT 900)
      # The Tracker's band with 150 channels and a long file name: the scopes' three-digit numbers clear of their cells'
      # edges, the sample list's name whole or with "...".
      add_test(NAME k321_tracker_big_song_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k321_tracker_big_song_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k321_tracker_big_song_app)
      set_tests_properties(k321_tracker_big_song_app PROPERTIES TIMEOUT 600)
      # The Browser in the Tracker, drawn in the Tracker's look: search, tabs, preview, keys, a mouse drag, a drop on
      # an instrument, double-click, the file menu and the + menu all work there; the look is the Tracker's only.
      add_test(NAME k078_tracker_browser
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k078_tracker_browser_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k078_tracker_browser)
      set_tests_properties(k078_tracker_browser PROPERTIES TIMEOUT 600)
      # K-499 (GitHub #93): the piano roll's time-scale handle in the four layouts (readout, result, one undo step,
      # Alt around the end, Shift off the grid); the Browser's small pop-ups in the app's menu style (160 px
      # at least, the menus' padding, captions as headings) in the four layouts, both themes, 100 and 200 %.
      add_test(NAME k499_scale_handle_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k499_scale_handle_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k499_scale_handle_app)
      set_tests_properties(k499_scale_handle_app PROPERTIES TIMEOUT 900 LABELS gui)
      add_test(NAME k534_snapshot_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k534_snapshot_app.py $<TARGET_FILE:gridline-app>
                       $<TARGET_FILE:gridline_tests_k534_snapshot> ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                       ${CMAKE_BINARY_DIR}/k534_snapshot_app)
      set_tests_properties(k534_snapshot_app PROPERTIES TIMEOUT 1800 LABELS gui)
      # K-534: the Score editor (homes row N15) stays in Studio and the Tracker after Smooth's panels go.
      add_test(NAME k534_score_app
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                       -DOUT=${CMAKE_BINARY_DIR}/k534_score_app -P ${CMAKE_SOURCE_DIR}/tests/k534_score_app.cmake)
      set_tests_properties(k534_score_app PROPERTIES TIMEOUT 600 LABELS gui)
      # K-560 S0: the Score and the piano roll share one selection: Delete, drag, draw and undo on a channel with rack steps.
      add_test(NAME k560_selection_app
               COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/k560_selection_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k560_selection_app)
      set_tests_properties(k560_selection_app PROPERTIES TIMEOUT 600 LABELS gui)
      # K-560 S0: its ruler, play line, follow, drag under the pointer, scrolling, zoom and clef.
      add_executable(gridline_tests_k560_musicfont tests/test_k560_musicfont.cpp src/app/ScoreGlyphs.cpp src/app/SignFont.cpp)
      target_link_libraries(gridline_tests_k560_musicfont PRIVATE imgui_core)
      target_include_directories(gridline_tests_k560_musicfont PRIVATE src tests)
      target_compile_options(gridline_tests_k560_musicfont PRIVATE ${GL_WARN})
      add_test(NAME k560_musicfont COMMAND gridline_tests_k560_musicfont ${CMAKE_SOURCE_DIR}/assets/fonts WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      add_executable(gridline_tests_k560_textsigns tests/test_k560_textsigns.cpp)
      target_link_libraries(gridline_tests_k560_textsigns PRIVATE imgui_core)
      target_include_directories(gridline_tests_k560_textsigns PRIVATE src tests)
      target_compile_options(gridline_tests_k560_textsigns PRIVATE ${GL_WARN})
      add_test(NAME k560_textsigns COMMAND gridline_tests_k560_textsigns ${CMAKE_SOURCE_DIR}/assets/fonts WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      # K-560 S8: the page view: rows, editing in and between them, playing from them, scrolling, the page turn and zoom.
      add_test(NAME k560_page_app
               COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/k560_page_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k560_page_app)
      set_tests_properties(k560_page_app PROPERTIES TIMEOUT 600 LABELS gui)
      # K-560: a song with a chord in its chord lane: the scrollbar and the ruler still take the pointer.
      add_test(NAME k560_chords_app
               COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/k560_chords_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k560_chords_app)
      set_tests_properties(k560_chords_app PROPERTIES TIMEOUT 600 LABELS gui)
      # K-560: the words under the notes.
      add_test(NAME k560_words_app
               COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/k560_words_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k560_words_app)
      set_tests_properties(k560_words_app PROPERTIES TIMEOUT 600 LABELS gui)
      # K-560: the Sheet music window.
      add_test(NAME k560_sheet_app
               COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/k560_sheet_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k560_sheet_app)
      set_tests_properties(k560_sheet_app PROPERTIES TIMEOUT 600 LABELS gui)
      # K-560 S9: the drum staff, the alto and tenor clefs.
      add_test(NAME k560_drums_app
               COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/k560_drums_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k560_drums_app)
      set_tests_properties(k560_drums_app PROPERTIES TIMEOUT 600 LABELS gui)
      # K-560 S9: a part written for a transposing instrument; all channels with notes under each other.
      foreach(part written names signs)
        add_test(NAME k560_parts_${part}_app
                 COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/k560_parts_app.py $<TARGET_FILE:gridline-app>
                         ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k560_parts_${part}_app part:${part})
        set_tests_properties(k560_parts_${part}_app PROPERTIES TIMEOUT 600 LABELS gui)
      endforeach()
      # K-560 S10: every entry of the Score's menu, chosen with the pointer.
      foreach(part notes clefs view)
        add_test(NAME k560_menu_${part}_app
                 COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/k560_menu_app.py $<TARGET_FILE:gridline-app>
                         ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k560_menu_${part}_app part:${part})
        set_tests_properties(k560_menu_${part}_app PROPERTIES TIMEOUT 600 LABELS gui)
      endforeach()
      # K-560 S10: the Score on both sides of a shared project, with an assistant writing, a missing plugin and 5,000 notes.
      add_test(NAME k560_shared_app
               COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/k560_shared_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k560_shared_app)
      set_tests_properties(k560_shared_app PROPERTIES TIMEOUT 900 LABELS gui)
      # K-560 S7: step record and the keyboard's cursor in the Score.
      add_test(NAME k560_step_app
               COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/k560_step_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k560_step_app)
      set_tests_properties(k560_step_app PROPERTIES TIMEOUT 600 LABELS gui)
      # K-707: a note command from the command search ran in the Score and in the piano roll it opened.
      add_test(NAME k707_command_once_app
               COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/k707_command_once_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k707_command_once_app)
      set_tests_properties(k707_command_once_app PROPERTIES TIMEOUT 900 PROCESSORS 2 LABELS gui)
      add_test(NAME k560_ways_app
               COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/k560_ways_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k560_ways_app)
      set_tests_properties(k560_ways_app PROPERTIES TIMEOUT 300 LABELS gui)
      add_test(NAME k560_score_app
               COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/k560_score_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k560_score_app)
      set_tests_properties(k560_score_app PROPERTIES TIMEOUT 600 LABELS gui)
      foreach(part write drag menu)
        add_test(NAME k560_edit_${part}_app
                 COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/k560_edit_app.py $<TARGET_FILE:gridline-app>
                         ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k560_edit_${part}_app part:${part})
        set_tests_properties(k560_edit_${part}_app PROPERTIES TIMEOUT 600 LABELS gui)
      endforeach()
      # K-581: every clip command and clip menu row on a locked track.
      foreach(part commands audio pattern auto window)
        add_test(NAME k581_locked_${part}_app
                 COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/k581_locked_walk_app.py $<TARGET_FILE:gridline-app>
                         ${CMAKE_BINARY_DIR}/k581_locked_${part}_app part:${part})
        set_tests_properties(k581_locked_${part}_app PROPERTIES TIMEOUT 1800 LABELS gui)
      endforeach()
      add_test(NAME k581_new_clip_app
               COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/k581_new_clip_app.py $<TARGET_FILE:gridline-app> $<TARGET_FILE:gridline_tests_stems>
                       $<TARGET_FILE:gridline_test_seltmann> $<TARGET_FILE:gridline_fake_media_tool> ${CMAKE_BINARY_DIR}/k581_new_clip_app)
      set_tests_properties(k581_new_clip_app PROPERTIES TIMEOUT 1200 LABELS gui)
      add_test(NAME k581_recording_app
               COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/k581_recording_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_BINARY_DIR}/k581_recording_app)
      set_tests_properties(k581_recording_app PROPERTIES TIMEOUT 600 LABELS gui)
      # K-534 R1 / R4: a saved Clips/Smooth choice, --layout and --switch-layout open Studio; the card once.
      add_test(NAME k534_redirect_app
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json -DOUT=${CMAKE_BINARY_DIR}/k534_redirect_app
                       -P ${CMAKE_SOURCE_DIR}/tests/k534_redirect_app.cmake)
      set_tests_properties(k534_redirect_app PROPERTIES TIMEOUT 900 LABELS gui)
      # K-534 sweep A: Studio and the Tracker leave Clips' view sets and row heights alone (no whole-file fingerprint
      # read on open, nothing written on save); the keys pass through byte for byte.
      add_test(NAME k534_rowheights_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k534_rowheights_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k534_rowheights_app)
      set_tests_properties(k534_rowheights_app PROPERTIES TIMEOUT 900 LABELS gui)
      # K-534 sweep: the Tracker's Settings > Layouts > Panels has no Pane column and no footnote about moving tabs.
      add_test(NAME k534_tracker_panels_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k534_tracker_panels_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k534_tracker_panels_app)
      set_tests_properties(k534_tracker_panels_app PROPERTIES TIMEOUT 900 LABELS gui)
      # K-534 sweep: the Tracker's side pane cuts no text off (Clip panel, Sync review; first-open and narrowest
      # width, 1x and 2x); the Clip panel shows a clip's real length; the Inspector says clip, not region.
      # K-478 L6: a dry run of the user's read-only library check (tools/k478/user_check.sh, gridline-app
      # --headless-index) on a generated folder: nothing outside its --out folder is written.
      if(NOT WIN32)
        add_test(NAME k478_user_check COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k478_user_check.py $<TARGET_FILE:gridline-app>
                 ${CMAKE_BINARY_DIR}/k478_user_check)
      endif()
      add_test(NAME k534_side_pane_fit_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k534_side_pane_fit_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k534_side_pane_fit_app)
      set_tests_properties(k534_side_pane_fit_app PROPERTIES TIMEOUT 900 LABELS gui)
      # Light primary buttons take dark text: every control style's primary (rest, hovered, held), Dark and Light,
      # measured from the frame (the style gallery) at 4.5:1 or more.
      add_test(NAME theme_primary_aa_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/theme_primary_aa_app.py $<TARGET_FILE:gridline-app> ${CMAKE_BINARY_DIR}/theme_primary_aa_app)
      set_tests_properties(theme_primary_aa_app PROPERTIES TIMEOUT 600 LABELS gui)
      add_test(NAME k499_b2_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k499_b2_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k499_b2_app)
      set_tests_properties(k499_b2_app PROPERTIES TIMEOUT 1800 LABELS gui)
      add_test(NAME k499_browser_menus_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k499_browser_menus_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k499_browser_menus_app)
      set_tests_properties(k499_browser_menus_app PROPERTIES TIMEOUT 1200 LABELS gui)
      add_test(NAME k499_bar_parts_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k499_bar_parts_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k499_bar_parts_app)
      set_tests_properties(k499_bar_parts_app PROPERTIES TIMEOUT 1200 LABELS gui)
      # K-428: right-click pattern context menu & inline rename everywhere patterns appear (top bar,
      # top bar dropdown, browser Current project > Patterns, playlist breadcrumb, tracker pattern bank).
      # A new pattern never repeats a name: F4 and the + counted the patterns, the menu took the next free name.
      add_test(NAME pattern_new_name_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/pattern_new_name_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/pattern_new_name)
      set_tests_properties(pattern_new_name_app PROPERTIES TIMEOUT 600)
      # A menu row does what the key it shows does: Quick quantize, Mute, the Tracker's View menu.
      foreach(_part quantize mute tracker)
        add_test(NAME menu_row_key_${_part}_app
                 COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/menu_row_key_app.py $<TARGET_FILE:gridline-app>
                         ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/menu_row_key_${_part} ${_part})
        set_tests_properties(menu_row_key_${_part}_app PROPERTIES TIMEOUT 600)
      endforeach()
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
      # GitHub #91: every knob of the mixer and the channel rack is at least 22 px and none overlap (4 layouts,
      # 3 strip sizes, Dark / Light, 100 / 200 %).
      add_test(NAME gh91_knob_size_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/gh91_knob_size_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/gh91_knob_size_app)
      set_tests_properties(gh91_knob_size_app PROPERTIES TIMEOUT 900)
      # K-629: the mixer's edge pulled through real mouse events, out and back: strips equal and whole, toolbar inside,
      # the same width gives the same picture, a scrolled mixer keeps its first strip.
      add_test(NAME k629_mixer_resize_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k629_mixer_resize_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k629_mixer_resize_app)
      set_tests_properties(k629_mixer_resize_app PROPERTIES TIMEOUT 900)
      # K-626: equal distances and margins around the Mixer's knobs (3 strip sizes, 100 to 200 %, Dark / Light,
      # surround, six languages).
      add_test(NAME k626_mixer_knobs_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k626_mixer_knobs_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k626_mixer_knobs_app)
      set_tests_properties(k626_mixer_knobs_app PROPERTIES TIMEOUT 900)
      # K-626: the Stage panel's "Add" and the knob that takes its place stand in the middle of their column.
      add_test(NAME k626_stage_space_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k626_stage_space_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k626_stage_space_app)
      set_tests_properties(k626_stage_space_app PROPERTIES TIMEOUT 600)
      # K-626: a modulated Mixer knob: a clear pixel between arc and symbol, one arc where there is no room for a stack.
      add_test(NAME k626_mod_arc_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k626_mod_arc_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k626_mod_arc_app)
      set_tests_properties(k626_mod_arc_app PROPERTIES TIMEOUT 900)
      # GSF A2: two runs of one build draw the same picture (Dark / Light, 100 / 200 %, 0 pixels), and a planted pixel is found.
      add_test(NAME gsf_still_pictures_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/gsf_still_pictures_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/gsf_still_pictures_app)
      set_tests_properties(gsf_still_pictures_app PROPERTIES TIMEOUT 900)
      # GSF A2: the text audit takes one more frame when the font texture was replaced within the audited one.
      add_test(NAME gsf_audit_font_texture_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/gsf_audit_font_texture_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/gsf_audit_font_texture_app)
      set_tests_properties(gsf_audit_font_texture_app PROPERTIES TIMEOUT 900)
      # A path never holds a name the user gave (paths go into crash reports).
      add_test(NAME gsf_path_privacy_app
               COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/gsf_path_privacy_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json ${CMAKE_BINARY_DIR}/gsf_path_privacy_app
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(gsf_path_privacy_app PROPERTIES TIMEOUT 1500)
      # K-673: the Stage's first-run card and the lines under its knobs fit, in every language.
      add_test(NAME k673_stage_fit_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k673_stage_fit_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k673_stage_fit_app)
      set_tests_properties(k673_stage_fit_app PROPERTIES TIMEOUT 1800)
      # K-634: keyboard focus on the Channel rack's small knobs: on the cap, off the value ring and off the neighbours.
      add_test(NAME k634_knob_focus_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k634_knob_focus_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k634_knob_focus_app)
      set_tests_properties(k634_knob_focus_app PROPERTIES TIMEOUT 900)
      # K-644: the values beside the Mixer's equalizer are whole in the narrowest inspector.
      add_test(NAME k644_eq_values_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k644_eq_values_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k644_eq_values_app)
      set_tests_properties(k644_eq_values_app PROPERTIES TIMEOUT 600)
      # K-644: the bands' marks stand on the Mixer equalizer's curve, over an even area.
      add_test(NAME k644_eq_curve_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k644_eq_curve_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k644_eq_curve_app)
      set_tests_properties(k644_eq_curve_app PROPERTIES TIMEOUT 1200)
      # K-626: every flat knob's disc stands out from the face it stands on, measured in all four themes.
      add_test(NAME k626_knob_ground_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k626_knob_ground_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k626_knob_ground_app)
      set_tests_properties(k626_knob_ground_app PROPERTIES TIMEOUT 900)
      # K-634: the Channel rack's pan knob has a symbol and no name: turned, the text at the pointer says "Pan: ...".
      add_test(NAME k634_pan_words_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k634_pan_words_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k634_pan_words_app)
      set_tests_properties(k634_pan_words_app PROPERTIES TIMEOUT 300)
      # K-656: the Master chain window's margins, card heights, stacking and smallest width.
      add_test(NAME k656_master_chain_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k656_master_chain_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k656_master_chain_app)
      set_tests_properties(k656_master_chain_app PROPERTIES TIMEOUT 900)
      # K-475 A4: the focused pane gets exactly one outline (high contrast, 100% and 200%; the app's own frame).
      add_test(NAME k475_outline_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k475_outline_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k475_outline_app)
      set_tests_properties(k475_outline_app PROPERTIES TIMEOUT 900)
      # K-475 A2: states not by colour alone (the select lamp filled or hollow; read from the app's frame and tree).
      add_test(NAME k475_shapes_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k475_shapes_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k475_shapes_app)
      set_tests_properties(k475_shapes_app PROPERTIES TIMEOUT 900 LABELS gui)
      # K-475 A7b: one focus in the accessibility tree (the keyboard model's pane and control; ImGui's own navigation holds
      # nothing in another pane), by keys and by a screen reader's request.
      add_test(NAME k475_a7_focus_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k475_a7_focus_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k475_a7_focus_app)
      set_tests_properties(k475_a7_focus_app PROPERTIES TIMEOUT 600)
      # K-475: every ImGui drag or slider carries its text as shown (Studio, the Tracker, each Settings page).
      add_test(NAME k475_scalars_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k475_scalars_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k475_scalars_app)
      set_tests_properties(k475_scalars_app PROPERTIES TIMEOUT 900)
      # K-532: Smooth's Ctrl+B, region Delete and ghost notes; Clips' duplicate, paste and Make unique; a damaged settings file.
      add_test(NAME k532_audit_bugs_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k532_audit_bugs_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k532_audit_bugs_app)
      set_tests_properties(k532_audit_bugs_app PROPERTIES TIMEOUT 900)
      add_test(NAME k533_newer_settings_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k533_newer_settings_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k533_newer_settings_app)
      set_tests_properties(k533_newer_settings_app PROPERTIES TIMEOUT 300)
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
      # K-678: every control of a built-in plugin's window has a menu, a type-in field and a list of its own.
      add_test(NAME k678_param_menus_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k678_param_menus_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json ${CMAKE_BINARY_DIR}/k678_param_menus_app)
      set_tests_properties(k678_param_menus_app PROPERTIES TIMEOUT 1500)  # about 5 min on 4 cores with other tests beside it
      # K-680: rows for the same parameter of two channels (rack automation, macro targets, the layer editor) share no id: one menu, one drag each.
      add_test(NAME k680_param_rows_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k680_param_rows_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json ${CMAKE_BINARY_DIR}/k680_param_rows_app)
      set_tests_properties(k680_param_rows_app PROPERTIES TIMEOUT 600)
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
      # K-691: Seltmann's panels (Sound, Region, Step, Grid, Loops, Chop, Steps, Takes) opened with a loop loaded, in six languages: no word on
      # another, cut or covered, and the Sound panel's switches 8 px from their neighbours. The editors' crawl opens it empty.
      add_test(NAME seltmann_sound_panel_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/seltmann_sound_panel_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/seltmann_sound_panel_app)
      set_tests_properties(seltmann_sound_panel_app PROPERTIES TIMEOUT 1800 LABELS gui)
      # K-691: words in the graphs of Convolver, Kerf and Sampler with no curve, line or flag running through them.
      add_test(NAME k691_words_over_graphs_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k691_words_over_graphs_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k691_words_over_graphs_app)
      set_tests_properties(k691_words_over_graphs_app PROPERTIES TIMEOUT 900 LABELS gui)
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
      # K-546 fix 3: a plugin interface in use keeps its own rate (timers between frames) while Gridline draws at
      # its idle pace, and keeps running while Gridline is minimised. Timing-based: perf label.
      add_test(NAME k546_editor_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k546_editor_app.py $<TARGET_FILE:gridline-app>
                       ${GRIDLINE_CLAP_HEAVYPLUG} ${CMAKE_SOURCE_DIR}/tools/cpu ${CMAKE_BINARY_DIR}/k546_editor_app)
      set_tests_properties(k546_editor_app PROPERTIES TIMEOUT 300 RUN_SERIAL TRUE LABELS "perf")
      # K-547: freezing / hibernating (with Keep hibernating plugins asleep until Play) channels of a 64 MB installed
      # plugin in the running app frees the instances and the memory; the switch off keeps today's behaviour.
      add_test(NAME k547_unload_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k547_unload_app.py $<TARGET_FILE:gridline-app>
                       ${GRIDLINE_CLAP_HEAVYPLUG} ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k547_unload_app)
      set_tests_properties(k547_unload_app PROPERTIES TIMEOUT 600 RUN_SERIAL TRUE)
      # K-547 (a): Render to audio > Each as its own audio clip in the running app: one clip per selected row, one undo.
      add_test(NAME k547_each_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k547_each_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k547_each_app)
      set_tests_properties(k547_each_app PROPERTIES TIMEOUT 300)
      # K-547: Tools > Freeze and hibernate on the selected channels, found by the command palette.
      add_test(NAME k547_rate_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k547_rate_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k547_rate_app)
      set_tests_properties(k547_rate_app PROPERTIES TIMEOUT 300)
      # K-547: the render sheet's rate while the sound device changes, goes, or never came.
      add_test(NAME k547_rate_device_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k547_rate_device_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k547_rate_device_app)
      set_tests_properties(k547_rate_device_app PROPERTIES TIMEOUT 300)
      add_test(NAME k547_menurows_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k547_menurows_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k547_menurows_app)
      set_tests_properties(k547_menurows_app PROPERTIES TIMEOUT 300)
      # K-547: every dropdown in the render sheet, Export, Settings, Master, the plugin manager, Groove and Live pads
      # shows its value whole at 100% and 200% (the combofit audit; editors: editor_layout_audit's combofit.tsv).
      add_test(NAME k547_combofit_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k547_combofit_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k547_combofit_app)
      set_tests_properties(k547_combofit_app PROPERTIES TIMEOUT 600)
      # K-545: the same in the other shipped languages
      foreach(_k547l es ja pt_BR)
        add_test(NAME k547_combofit_app_${_k547l} COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k547_combofit_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k547_combofit_app_${_k547l} ${_k547l})
        set_tests_properties(k547_combofit_app_${_k547l} PROPERTIES TIMEOUT 600)
      endforeach()
      # K-142 (0.7.8): the demo song idle in every layout, visible and hidden: frames at most the idle pace (none
      # hidden), no DSP on silent instruments and effects, no worker waking without work, process CPU within the
      # 0.7.8 budget (with a margin; hidden capped at 1.0 % on macOS for 0.7.8, the interface thread alone at 0.15 %). A real gate since K-142z.
      add_test(NAME k142_idle_budget_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k142_idle_budget_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tools/cpu ${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json ${CMAKE_BINARY_DIR}/k142_idle_budget_app)
      set_tests_properties(k142_idle_budget_app PROPERTIES TIMEOUT 900 RUN_SERIAL TRUE LABELS "k142")
      # K-471 P9: the same idle checks on the benchmark project L (made at test time; CPU reported, not judged).
      add_test(NAME k471_idle_budget_L
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/perf/k471_idle_L.py $<TARGET_FILE:gridline-app> $<TARGET_FILE:gridline>
                       ${CMAKE_SOURCE_DIR}/tools/cpu ${CMAKE_SOURCE_DIR}/tests/k142_idle_budget_app.py ${CMAKE_BINARY_DIR}/k471_idle_budget_L)
      set_tests_properties(k471_idle_budget_L PROPERTIES TIMEOUT 1200 RUN_SERIAL TRUE LABELS "perf;k142")
      # K-471 P6: the CJK fallback font mapped, not read; Japanese names still draw in English (skips without a CJK font).
      add_test(NAME k471_cjk_app COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/perf/k471_cjk_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_BINARY_DIR}/k471_cjk_app)
      set_tests_properties(k471_cjk_app PROPERTIES TIMEOUT 600 SKIP_RETURN_CODE 77 LABELS "perf")
      # K-471: the splash draws at the interface scale (twice as large at --ui-scale 2).
      add_test(NAME k471_splash_scale_app COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/perf/k471_splash_scale_app.py
                       $<TARGET_FILE:gridline-app> ${CMAKE_BINARY_DIR}/k471_splash_scale_app)
      set_tests_properties(k471_splash_scale_app PROPERTIES TIMEOUT 600 LABELS "perf;gui")
      # K-471 P6: icons rasterised ahead on worker threads (icons/Prewarm.h): counted, bit-identical atlas.
      add_test(NAME k471_icon_prewarm_app COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/perf/k471_icon_prewarm_app.py
                       $<TARGET_FILE:gridline-app> ${CMAKE_BINARY_DIR}/k471_icon_prewarm_app)
      set_tests_properties(k471_icon_prewarm_app PROPERTIES TIMEOUT 1200 LABELS "perf;gui")
      # K-471 P0 (0.8.0): the app benchmarks (tools/perf: start, open, frame time, memory). Short by default,
      # the full matrix with GRIDLINE_PERF_FULL=1; they check that every report is complete and print the
      # times, which are judged against tests/perf/baseline-<machine>.json only with GRIDLINE_PERF_GATE=1.
      # K-471 P2/P3 (0.8.0): background duties (recovery copy, versions, autosave) never serialize the song on the
      # interface thread, with the collaboration panel open; the history timeline builds once per history change.
      add_test(NAME k471_p2p3_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k471_p2p3_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json ${CMAKE_BINARY_DIR}/k471_p2p3_app)
      set_tests_properties(k471_p2p3_app PROPERTIES TIMEOUT 900)
      foreach(perf_b startup open frames memory)
        add_test(NAME perf_${perf_b}_app
                 COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/perf/perf_app.py $<TARGET_FILE:gridline-app> $<TARGET_FILE:gridline>
                         ${CMAKE_SOURCE_DIR}/tools/perf ${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json ${CMAKE_BINARY_DIR}/perf_${perf_b}_app ${perf_b})
        set_tests_properties(perf_${perf_b}_app PROPERTIES TIMEOUT 3600 RUN_SERIAL TRUE LABELS "perf")
      endforeach()
      # K-142 (0.7.8 follow-up): hidden with OSC and the AI assistant's server on, nothing is drawn while idle, and an
      # OSC message, an assistant request and a MIDI controller's message (from its own thread) each wake it at once.
      add_test(NAME k142_wake_sources_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k142_wake_sources_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json ${CMAKE_BINARY_DIR}/k142_wake_sources_app)
      set_tests_properties(k142_wake_sources_app PROPERTIES TIMEOUT 300 RUN_SERIAL TRUE LABELS k142)
      # Studio's Select tool: Cmd+drag (Ctrl+drag) on a note draws a box and copies nothing.
      foreach(k078p2_group pointer)
        add_test(NAME k078p2_${k078p2_group}_app
                 COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k078p2_edit_app.py $<TARGET_FILE:gridline-app>
                         ${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                         ${CMAKE_SOURCE_DIR}/assets/sounds/classic/startup.wav ${CMAKE_BINARY_DIR}/k078p2_${k078p2_group} ${k078p2_group})
        set_tests_properties(k078p2_${k078p2_group}_app PROPERTIES TIMEOUT 900)
      endforeach()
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
    # K-256 / K-340: bars, pins, what a workspace keeps, Studio's dock plan and zone keys, in the app.
    add_test(NAME k256_workspaces
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k256_workspaces -P ${CMAKE_SOURCE_DIR}/tests/k256_workspaces_app.cmake)
    set_tests_properties(k256_workspaces PROPERTIES TIMEOUT 1200)
    # K-512: a workspace keeps Studio's Playlist closed when it was closed there.
    add_test(NAME k512_workspace_playlist_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k512_workspace_playlist_app -P ${CMAKE_SOURCE_DIR}/tests/k512_workspace_playlist_app.cmake)
    set_tests_properties(k512_workspace_playlist_app PROPERTIES TIMEOUT 600)
    # Studio opened from the Tracker: its panes are where a start has them, to the pixel.
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
      add_test(NAME studio_after_tracker_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/studio_after_tracker_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/studio_after_tracker_app)
      set_tests_properties(studio_after_tracker_app PROPERTIES TIMEOUT 300)
    endif()
    # K-517: View > Workspaces > Rename workspace... (one workspace, the strip hidden; Escape keeps the name).
    add_test(NAME k517_workspace_rename_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k517_workspace_rename_app -P ${CMAKE_SOURCE_DIR}/tests/k517_workspace_rename_app.cmake)
    set_tests_properties(k517_workspace_rename_app PROPERTIES TIMEOUT 600)
    # K-519: the Playlist zooms out until a long song is whole on screen (Ctrl+wheel and the fit key).
    add_test(NAME k519_playlist_zoom_out_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k519_playlist_zoom_out_app -P ${CMAKE_SOURCE_DIR}/tests/k519_playlist_zoom_out_app.cmake)
    set_tests_properties(k519_playlist_zoom_out_app PROPERTIES TIMEOUT 300)
    # K-520: a selection rectangle dragged past the Playlist's edges scrolls the view and keeps selecting.
    add_test(NAME k520_playlist_select_edge_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k520_playlist_select_edge_app -P ${CMAKE_SOURCE_DIR}/tests/k520_playlist_select_edge_app.cmake)
    set_tests_properties(k520_playlist_select_edge_app PROPERTIES TIMEOUT 300)
    # K-509 (#99): a Braid card dragged across the seam moves its device to that zone (or is refused).
    add_test(NAME k509_braid_seam_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k509_braid_seam_app -P ${CMAKE_SOURCE_DIR}/tests/k509_braid_seam_app.cmake)
    set_tests_properties(k509_braid_seam_app PROPERTIES TIMEOUT 300 LABELS gui)
    # K-505 (#49): Kerf's Tools menu > Send to Seltmann: a Seltmann channel with Kerf's regions, one undo step.
    add_test(NAME k505_kerf_seltmann_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DSELT=$<TARGET_FILE:gridline_test_seltmann>
                     -DTESTBIN=$<TARGET_FILE:gridline_test_seltmann_kerf> -DOUT=${CMAKE_BINARY_DIR}/k505_kerf_seltmann_app
                     -P ${CMAKE_SOURCE_DIR}/tests/k505_kerf_seltmann_app.cmake)
    set_tests_properties(k505_kerf_seltmann_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-504 (#49): Kerf's Tools menu > Send to Shuttle: a Shuttle following Kerf's regions, one undo step.
    add_test(NAME k504_kerf_shuttle_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DSELT=$<TARGET_FILE:gridline_test_seltmann>
                     -DTESTBIN=$<TARGET_FILE:gridline_test_k504_shuttle_kerf> -DOUT=${CMAKE_BINARY_DIR}/k504_kerf_shuttle_app
                     -P ${CMAKE_SOURCE_DIR}/tests/k504_kerf_shuttle_app.cmake)
    set_tests_properties(k504_kerf_shuttle_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-511: an OpenGL context left current by someone else (a plugin's interface) is not a lost display.
    add_test(NAME k511_gl_foreign_context_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k511_gl_foreign_context_app
                     -P ${CMAKE_SOURCE_DIR}/tests/k511_gl_foreign_context_app.cmake)
    set_tests_properties(k511_gl_foreign_context_app PROPERTIES TIMEOUT 600)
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
    # K-534 D1b: the Cycle command from the palette in the Tracker (its key handler was Smooth's only).
    add_test(NAME k534_tracker_cycle
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k534_tracker_cycle -P ${CMAKE_SOURCE_DIR}/tests/k534_tracker_cycle_app.cmake)
    set_tests_properties(k534_tracker_cycle PROPERTIES TIMEOUT 300)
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
    # K-94: a Playlist recording whose track is deleted meanwhile keeps its take.
    add_test(NAME k094_record_deleted_track_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k094_record_deleted_track_app -P ${CMAKE_SOURCE_DIR}/tests/k094_record_deleted_track_app.cmake)
    set_tests_properties(k094_record_deleted_track_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-94: nothing in the Export window runs over its panel's edge, in every language.
    add_test(NAME k094_export_edges_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k094_export_edges_app -P ${CMAKE_SOURCE_DIR}/tests/k094_export_edges_app.cmake)
    set_tests_properties(k094_export_edges_app PROPERTIES TIMEOUT 1800)
    if(Python3_Interpreter_FOUND)
      add_test(NAME k094_export_box_app
               COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/k094_export_box_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k094_export_box_app)
      set_tests_properties(k094_export_box_app PROPERTIES TIMEOUT 600 LABELS gui)
      add_test(NAME k094_dialog_rows_app
               COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/k094_dialog_rows_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_SOURCE_DIR}/assets/sounds/classic/startup.wav
                       ${CMAKE_BINARY_DIR}/k094_dialog_rows_app)
      set_tests_properties(k094_dialog_rows_app PROPERTIES TIMEOUT 900 LABELS gui)
    endif()
    # K-94 V6: the time display's menu in a song with a timecode of its own.
    add_test(NAME k094_timecode_menu_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k094_timecode_menu_app -P ${CMAKE_SOURCE_DIR}/tests/k094_timecode_menu_app.cmake)
    set_tests_properties(k094_timecode_menu_app PROPERTIES TIMEOUT 300 LABELS gui)
    # K-670: recording into a slot of the clip grid.
    add_test(NAME k670_slot_record_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DWAV=${CMAKE_SOURCE_DIR}/assets/sounds/classic/startup.wav
                     -DOUT=${CMAKE_BINARY_DIR}/k670_slot_record_app -P ${CMAKE_SOURCE_DIR}/tests/k670_slot_record_app.cmake)
    set_tests_properties(k670_slot_record_app PROPERTIES TIMEOUT 900)
    # K-94: what is kept by track number goes with its track.
    add_test(NAME k094_tracks_place_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DWAV=${CMAKE_SOURCE_DIR}/assets/sounds/classic/startup.wav
                     -DOUT=${CMAKE_BINARY_DIR}/k094_tracks_place_app -P ${CMAKE_SOURCE_DIR}/tests/k094_tracks_place_app.cmake)
    set_tests_properties(k094_tracks_place_app PROPERTIES TIMEOUT 600)
    # K-94: the same between two people in one song.
    add_test(NAME k094_tracks_place_collab_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k094_tracks_place_collab_app -P ${CMAKE_SOURCE_DIR}/tests/k094_tracks_place_collab_app.cmake)
    set_tests_properties(k094_tracks_place_collab_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-94 V7c: the Export window's line for the video's own sound.
    add_test(NAME k094_export_sound_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k094_export_sound_app -P ${CMAKE_SOURCE_DIR}/tests/k094_export_sound_app.cmake)
    set_tests_properties(k094_export_sound_app PROPERTIES TIMEOUT 900)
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
    # K-483: no command of the shortcut list, run by an assistant, moves a setting that is the user's.
    add_test(NAME k483_mcp_keys_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k483_mcp_keys_app -P ${CMAKE_SOURCE_DIR}/tests/k483_mcp_keys_app.cmake)
    set_tests_properties(k483_mcp_keys_app PROPERTIES TIMEOUT 1200 LABELS gui)
    # K-483: nothing an assistant runs closes Gridline or replaces the project, also below the list of refused names.
    add_test(NAME k483_mcp_guard_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k483_mcp_guard_app -P ${CMAKE_SOURCE_DIR}/tests/k483_mcp_guard_app.cmake)
    set_tests_properties(k483_mcp_guard_app PROPERTIES TIMEOUT 1200 LABELS gui)
    # K-483: while changes are only proposed, no command of an assistant changes the song, its undo steps or a file.
    add_test(NAME k483_propose_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k483_propose_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k483_propose_app
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k483_propose_app PROPERTIES TIMEOUT 600 LABELS gui)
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
    # and effect, in Studio and the Tracker), nor in the dialogs or any menu (user report: Isoline's two wavetable graphs).
    foreach(part studio tracker)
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
    # K-544 batch 4: the shared Notes toolbar clicked in the plugin's editor and the docked Notes panel (Bold, Bullet
    # list, highlight menu): coverage for its one-track cells, and the edit is saved without typing afterwards
    # (fail-first 12-18: noteedit::page dropped a toolbar edit made before it in the frame).
    add_test(NAME k544_notes_toolbar_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k544_notes_toolbar -P ${CMAKE_SOURCE_DIR}/tests/k544_notes_toolbar_app.cmake)
    set_tests_properties(k544_notes_toolbar_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-112B (checkpoint 52): the old Smooth arrange's fields survive Studio and Tracker saves byte for
    # byte, and a new project keeps its default rows in Studio and saves the same from the Tracker.
    add_test(NAME k112b_compat_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${GRIDLINE_DEMO_JSON}
                     -DOUT=${CMAKE_BINARY_DIR}/k112b_compat_app -P ${CMAKE_SOURCE_DIR}/tests/k112b_compat_app.cmake)
    set_tests_properties(k112b_compat_app PROPERTIES TIMEOUT 600)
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
    # K-284: a layout switch opens the layout's designed arrangement, whatever was saved for it.
    add_test(NAME k112_switch_default
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k112_switch_default -P ${CMAKE_SOURCE_DIR}/tests/k112_switch_default_app.cmake)
    set_tests_properties(k112_switch_default PROPERTIES TIMEOUT 600)
    # K-100: the Pads view (grid and rail) in Studio, Smooth, Clips and the Tracker: launch, scene, stop,
    # crossfader side and drag, a macro, the ring box on hover, a loop layer recorded and merged, Make a grid.
    add_test(NAME k100_pads_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k100_pads_app -P ${CMAKE_SOURCE_DIR}/tests/k100_pads_app.cmake)
    set_tests_properties(k100_pads_app PROPERTIES TIMEOUT 1200 RUN_SERIAL TRUE)
    # K-476: a choice in a menu that lists channels, layers or LFOs edits the song inside the menu's loop: the rest of the frame
    # reads the list as it was, not freed memory (Voltage In, Tideline, Terrace, Pads, the LFO panel).
    add_test(NAME k476_replaced_song_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k476_replaced_song_app -P ${CMAKE_SOURCE_DIR}/tests/k476_replaced_song_app.cmake)
    set_tests_properties(k476_replaced_song_app PROPERTIES TIMEOUT 900 LABELS gui)
    # K-489: Make a clip grid from this song keeps the grid apart: the Playlist as before (Studio, Smooth, Tracker),
    # undo, redo, save and open in all four layouts (the song plays from its start), the Pads still play.
    add_test(NAME k489_pads_grid_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k489_pads_grid_app -P ${CMAKE_SOURCE_DIR}/tests/k489_pads_grid_app.cmake)
    set_tests_properties(k489_pads_grid_app PROPERTIES TIMEOUT 1200 RUN_SERIAL TRUE)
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
    # The Stage: drag, multi-drag, width handles, wheel, double-click reset, rubber band, keys, live automation, detached.
    add_test(NAME k188_stage_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k188_stage -P ${CMAKE_SOURCE_DIR}/tests/k188_stage_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k188_stage_app PROPERTIES TIMEOUT 300)
    # K-563: the palette's rows of the other layout's commands are grey.
    add_test(NAME k563_palette_rows_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k563_palette_rows -P ${CMAKE_SOURCE_DIR}/tests/k563_palette_rows_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k563_palette_rows_app PROPERTIES TIMEOUT 1200 LABELS gui)
    # K-563: the palette at its narrowest in every language, and help rows that say which topic they are.
    add_test(NAME k563_palette_fit_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k563_palette_fit_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k563_palette_fit
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k563_palette_fit_app PROPERTIES TIMEOUT 1200 LABELS gui)
    # K-585: WASAPI Exclusive with more than two outputs, on a simulated device.
    add_test(NAME k585_exclusive_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k585_exclusive -P ${CMAKE_SOURCE_DIR}/tests/k585_exclusive_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k585_exclusive_app PROPERTIES TIMEOUT 500 LABELS gui)
    # K-480 S4: the round (360 degree) stage with surround on, the listener without a beak (also stereo),
    # a drag behind the listener, keys turning and moving, Light.
    add_test(NAME k480_stage_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k480_stage -P ${CMAKE_SOURCE_DIR}/tests/k480_stage_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k480_stage_app PROPERTIES TIMEOUT 300)
    # K-480 S7: the Export audio dialog's Surround row (speakers / headphones / fold-down) and the files it writes.
    add_test(NAME k480_export_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k480_export -P ${CMAKE_SOURCE_DIR}/tests/k480_export_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k480_export_app PROPERTIES TIMEOUT 1200)
    # K-480 S5: the mixer in surround (puck and Spread on the strips, channel meters, surround-bus label, Tracker angle cells).
    add_test(NAME k480_mixer_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k480_mixer -P ${CMAKE_SOURCE_DIR}/tests/k480_mixer_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k480_mixer_app PROPERTIES TIMEOUT 600)
    # K-636: the strips' first row (icon above the name, number in the corner, frozen sign, surround layout and input between).
    add_test(NAME k636_strip_head_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k636_strip_head -P ${CMAKE_SOURCE_DIR}/tests/k636_strip_head_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k636_strip_head_app PROPERTIES TIMEOUT 600)
    # K-480: Settings > Audio > Head: Measured is kept and used by the headphone export; without its file it is not offered.
    add_test(NAME k480_head_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k480_head_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_SOURCE_DIR}/assets ${CMAKE_BINARY_DIR}/k480_head
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k480_head_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-480 Q6: the Sampler window's Fold to stereo button on a 5.1 file (one undo step; none for a stereo file).
    add_test(NAME k480_filefold_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DTESTBIN=$<TARGET_FILE:gridline_test_k480_filefold>
                     -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k480_filefold -DPY=${Python3_EXECUTABLE} -P ${CMAKE_SOURCE_DIR}/tests/k480_filefold_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k480_filefold_app PROPERTIES TIMEOUT 600 LABELS gui)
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
    # drag-1119: a clip of a new set dragged in one go across three tracks in Studio.
    foreach(drag1119_layout studio)
      add_test(NAME drag1119_new_set_drag_${drag1119_layout}_app
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app>
                       -DOUT=${CMAKE_BINARY_DIR}/drag1119_new_set_drag_${drag1119_layout} -DLAYOUT=${drag1119_layout} -P ${CMAKE_SOURCE_DIR}/tests/drag1119_new_set_drag_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(drag1119_new_set_drag_${drag1119_layout}_app PROPERTIES TIMEOUT 600)
    endforeach()
    # PL-1118: fade shades without seams.
    foreach(pl1118_layout studio)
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
    # K-523: the Phrases page's text fits (left column labels, the keyboard's key labels unfolded and
    # folded) in Dark and Light at 100 / 150 %.
    add_test(NAME k523_plasma_phrases_fit
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k523_plasma_phrases_fit
                     -P ${CMAKE_SOURCE_DIR}/tests/k523_plasma_phrases_fit.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k523_plasma_phrases_fit PROPERTIES TIMEOUT 600)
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
    # K-823: the settings at the right of the Patch view (a link's, and every box's "All ... settings"): whole names on
    # every field, nothing cut, nothing on something else, at two window sizes.
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
      add_test(NAME k823_plasma_patch_panel_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k823_plasma_patch_panel_app.py $<TARGET_FILE:gridline-app> ${CMAKE_BINARY_DIR}/k823_plasma_patch_panel_app)
      set_tests_properties(k823_plasma_patch_panel_app PROPERTIES TIMEOUT 900 PROCESSORS 3)
    endif()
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
    # K-479 P3: Capture what I just played in the app, in Studio and the Tracker: the notes, one undo step, the dot.
    # K-479 P5c: the Capture popover, Dark and Light: every segmented control's frame drawn all round, every row
    # label at AA.
    add_test(NAME k479_popover_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k479_popover_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k479_popover_app)
    set_tests_properties(k479_popover_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-573: what Capture's button would take is worked out while its tooltip or options are shown, not every frame.
    add_test(NAME k573_capture_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k573_capture_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k573_capture_app)
    set_tests_properties(k573_capture_app PROPERTIES TIMEOUT 300 RUN_SERIAL TRUE LABELS gui)  # K-754: its notes are timed by the clock
    # K-477 H0: the piano roll's chord lane entries (View menu, by the real pointer) and the placement it reads (A9).
    add_test(NAME k477_h0_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k477_h0_app -P ${CMAKE_SOURCE_DIR}/tests/k477_h0_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k477_h0_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-477 H2: the piano roll's chord help by the real pointer (keyboard dots, role hint, snaps, lane stamp).
    add_test(NAME k477_h2_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k477_h2_app -P ${CMAKE_SOURCE_DIR}/tests/k477_h2_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k477_h2_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-477 H3: Fit to chords by the real pointer and keyboard (Studio menu, palette, reused-pattern copy, Tracker block menu).
    add_test(NAME k477_h3_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k477_h3_app -P ${CMAKE_SOURCE_DIR}/tests/k477_h3_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k477_h3_app PROPERTIES TIMEOUT 900 LABELS gui)
    # K-477 H6: next-chord hints (lane outline, keyboard hollow dots, Tracker cell, suggestions) by the real pointer.
    add_test(NAME k477_h6_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k477_h6_app -P ${CMAKE_SOURCE_DIR}/tests/k477_h6_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k477_h6_app PROPERTIES TIMEOUT 900 LABELS gui)
    # K-358 R1: locations by the real pointer and keys (store, recall, a recall waiting for the take, the Record
    # window's Locations page, the Tracker Song page's Location stepper).
    add_test(NAME k358_locations_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k358_locations_app -P ${CMAKE_SOURCE_DIR}/tests/k358_locations_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k358_locations_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-358 R2: record groups by the real pointer (the Inputs page's and the collapsed strip's group arm button, record safe, undo).
    add_test(NAME k358_groups_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k358_groups_app -P ${CMAKE_SOURCE_DIR}/tests/k358_groups_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k358_groups_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-358 R3: record setups by the real pointer (save with a name, recall, undo, delete; both layouts).
    # K-358 R4: comp versions by the real pointer (the Studio comp chip, undo, the command, Flatten asks, the Tracker's Takes page).
    add_test(NAME k358_comps_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k358_comps_app -P ${CMAKE_SOURCE_DIR}/tests/k358_comps_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k358_comps_app PROPERTIES TIMEOUT 600 LABELS gui)
    add_test(NAME k358_recsets_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k358_recsets_app -P ${CMAKE_SOURCE_DIR}/tests/k358_recsets_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k358_recsets_app PROPERTIES TIMEOUT 600 LABELS gui)
    add_test(NAME k479_capture_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k479_capture_app -P ${CMAKE_SOURCE_DIR}/tests/k479_capture_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k479_capture_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-479 P2: the played log's feeders in the app: a MIDI keyboard's notes once (driver + interface mark), notes
    # played inside Gridline, notes sent while a project loads, listening off.
    add_test(NAME k479_played_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DSOUNDS=${CMAKE_SOURCE_DIR}/assets/sounds -DOUT=${CMAKE_BINARY_DIR}/k479_played_app
                     -P ${CMAKE_SOURCE_DIR}/tests/k479_played_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k479_played_app PROPERTIES TIMEOUT 600 LABELS gui)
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

    # K-538: graphs in editors: a dragged point stays under the pointer (75 / 100 / 150 % windows, scale 2), live dots ride their lines.
    add_test(NAME k538_graphs_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k538_graphs_app
                     -P ${CMAKE_SOURCE_DIR}/tests/k538_graphs_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k538_graphs_app PROPERTIES TIMEOUT 1500 RUN_SERIAL TRUE)  # (~13 min alone; serial under -j load)
    # K-538 part 2: the long runs (Tideline's wrap, 961 frames) and Kerf's Alt drag at deep zoom (a synthetic loop).
    add_test(NAME k538_graphs_more_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DTESTBIN=$<TARGET_FILE:gridline_test_seltmann> -DPART=2
                     -DOUT=${CMAKE_BINARY_DIR}/k538_graphs_more_app -P ${CMAKE_SOURCE_DIR}/tests/k538_graphs_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k538_graphs_more_app PROPERTIES TIMEOUT 1500)
    # K-538 (user 2026-12-17): Plasma's filter point on the response line at the cutoff, under the pointer while dragged.
    add_test(NAME k538_graphs_plasma_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DONLY=plasma_filter
                     -DOUT=${CMAKE_BINARY_DIR}/k538_graphs_plasma_app -P ${CMAKE_SOURCE_DIR}/tests/k538_graphs_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k538_graphs_plasma_app PROPERTIES TIMEOUT 900)
    # K-535: Octafilter's Type combo resets a default Low on a switch to a peak / shelf / Reference ladder (one undo step).
    add_test(NAME k535_octafilter_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k535_octafilter_app
                     -P ${CMAKE_SOURCE_DIR}/tests/k535_octafilter_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k535_octafilter_app PROPERTIES TIMEOUT 600)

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
    # The last session's crash report stays whole in the main window (a window made smaller after it
    # appeared left its buttons out of reach) and answers Escape and Enter.
    add_test(NAME k501_crash_report_fit_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k501_crash_report_fit_app
                     -P ${CMAKE_SOURCE_DIR}/tests/k501_crash_report_fit_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k501_crash_report_fit_app PROPERTIES TIMEOUT 400 LABELS gui)
    # K-495 (GitHub #96): a session killed while an export writes its file says so at the next start.
    if(UNIX)
      add_test(NAME k495_export_end_app
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                       -DOUT=${CMAKE_BINARY_DIR}/k495_export_end_app -P ${CMAKE_SOURCE_DIR}/tests/k495_export_end_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(k495_export_end_app PROPERTIES TIMEOUT 400 LABELS gui)
    endif()
    # `cmake --install` of a build without the plugin suites (only the programs built) goes through and says so.
    if(UNIX AND NOT APPLE)
      # K-480: the measured head and its licence and notice are in what is installed.
      add_test(NAME k480_hrir_install
               COMMAND ${CMAKE_COMMAND} -DBIN=${CMAKE_BINARY_DIR} -DSRC=${CMAKE_SOURCE_DIR} -DOUT=${CMAKE_BINARY_DIR}/k480_hrir_install
                       -P ${CMAKE_SOURCE_DIR}/tests/k480_hrir_install.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      add_test(NAME k503_install_without_suite
               COMMAND ${CMAKE_COMMAND} -DBIN=${CMAKE_BINARY_DIR} -DOUT=${CMAKE_BINARY_DIR}/k503_install_without_suite
                       -P ${CMAKE_SOURCE_DIR}/tests/k503_install_without_suite.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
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
    # K-373: a text kept to a number of rows is whole down to its letters' tails (100%, 150%, 200%).
    if(Python3_Interpreter_FOUND)
      add_test(NAME k373_wrapped_rows_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k373_wrapped_rows_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_BINARY_DIR}/k373_wrapped_rows_app ${CMAKE_SOURCE_DIR}/assets
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(k373_wrapped_rows_app PROPERTIES TIMEOUT 600 LABELS gui)
    endif()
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
    # K-552: a text field of Gridline's that opens while a plugin's interface inside the window has the keyboard takes it.
    add_test(NAME k552_field_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k552_field_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${GRIDLINE_CLAP_TESTPLUG} ${CMAKE_BINARY_DIR}/k552_field_app)
    set_tests_properties(k552_field_app PROPERTIES TIMEOUT 300 SKIP_RETURN_CODE 77 LABELS gui)
    # K-562: a user preset holds an installed plugin's state as it is, whether it told of the change or not.
    add_test(NAME k562_live_preset_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k562_live_preset_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${GRIDLINE_CLAP_TESTPLUG} ${CMAKE_BINARY_DIR}/k562_live_preset_app)
    set_tests_properties(k562_live_preset_app PROPERTIES TIMEOUT 300 SKIP_RETURN_CODE 77 LABELS gui)
    # 0.7.8: installed plugins' interfaces inside Gridline (open, hide under a dialog, close and
    # open again, a window of its own and back, popped out and back, keys), and the setting's
    # "In their own windows" as before.
    add_test(NAME plugin_dock_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DCLAP=${GRIDLINE_CLAP_TESTPLUG} -DOUT=${CMAKE_BINARY_DIR}/plugin_dock_app
                     -P ${CMAKE_SOURCE_DIR}/tests/plugin_dock_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(plugin_dock_app PROPERTIES TIMEOUT 400 RUN_SERIAL TRUE SKIP_REGULAR_EXPRESSION "SKIP: ")
    # Plugin windows under stress: an interface that loops on resizes, one whose thread is busy, slow
    # to open or never back (in the sandbox: no frame waits, shown as not responding, stopped at last),
    # quick opens and closes with the sandbox on and off, in every layout and the Light theme.
    add_test(NAME plugin_freeze_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DCLAP=${GRIDLINE_CLAP_TESTPLUG} -DOUT=${CMAKE_BINARY_DIR}/plugin_freeze_app
                     -P ${CMAKE_SOURCE_DIR}/tests/plugin_freeze_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(plugin_freeze_app PROPERTIES TIMEOUT 900 SKIP_REGULAR_EXPRESSION "SKIP: ")
    # K-473: a plugin that closed Gridline runs in its own process from the next start (the notice, its
    # undo, a freeze that asks, "don't load it for now").
    add_test(NAME k473_autosandbox_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DCLAP=${GRIDLINE_CLAP_TESTPLUG} -DOUT=${CMAKE_BINARY_DIR}/k473_autosandbox_app
                     -P ${CMAKE_SOURCE_DIR}/tests/k473_autosandbox_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k473_autosandbox_app PROPERTIES TIMEOUT 600)
    # K-473 S6: repeat crashes in a plugin's own process (turn it off for now, never by itself) and a plugin
    # updated since it was moved there (asked once whether to try it inside again).
    add_test(NAME k473_repeat_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DCLAP=${GRIDLINE_CLAP_TESTPLUG} -DOUT=${CMAKE_BINARY_DIR}/k473_repeat_app
                     -P ${CMAKE_SOURCE_DIR}/tests/k473_repeat_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k473_repeat_app PROPERTIES TIMEOUT 600 SKIP_REGULAR_EXPRESSION "SKIP: ")
    # K-473: the plugin report (Performance > Plugins, MCP plugin_report) and safe mode.
    add_test(NAME k473_report_safemode_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DCLAP=${GRIDLINE_CLAP_TESTPLUG} -DOUT=${CMAKE_BINARY_DIR}/k473_report_safemode_app
                     -P ${CMAKE_SOURCE_DIR}/tests/k473_report_safemode_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k473_report_safemode_app PROPERTIES TIMEOUT 600)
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
    # K-535: Ctrl/Cmd+click puts a library knob or fader back on its default; a Ctrl+drag still drags.
    add_test(NAME k535_ctrl_click_reset_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k535_ctrl_click_reset_app -P ${CMAKE_SOURCE_DIR}/tests/k535_ctrl_click_reset_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k535_ctrl_click_reset_app PROPERTIES TIMEOUT 1800 LABELS gui)
    # K-535: with an SFZ instrument loaded, the Multisampler's VEL wheel is greyed (the SFZ sets velocity).
    add_test(NAME k535_sfz_vel_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k535_sfz_vel_app -P ${CMAKE_SOURCE_DIR}/tests/k535_sfz_vel_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k535_sfz_vel_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-535: in "Pad 1 pitched" mode, Drum Model's pad tiles 2-16 select without playing.
    add_test(NAME k535_drum_pitched_tiles_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k535_drum_pitched_tiles_app -P ${CMAKE_SOURCE_DIR}/tests/k535_drum_pitched_tiles_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k535_drum_pitched_tiles_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-538: the Track and Navigate commands of the Shortcuts list work again when bound (K-534 D2 removed them).
    add_test(NAME k538_keymap_cmds_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k538_keymap_cmds_app -P ${CMAKE_SOURCE_DIR}/tests/k538_keymap_cmds_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k538_keymap_cmds_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-472 V3: the live copy's view sidecar (live pass and fork rescue), recovery puts the view back; old copies recover.
    add_test(NAME k538_recovery_view_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k538_recovery_view_app -P ${CMAKE_SOURCE_DIR}/tests/k538_recovery_view_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k538_recovery_view_app PROPERTIES TIMEOUT 900 LABELS gui)
    # K-592: the crash copy outlives the opening of the recovered project (loading slowly, ended, cancelled, damaged).
    foreach(part open ended cancel damaged)
      add_test(NAME k592_recovery_load_${part}
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                       -DOUT=${CMAKE_BINARY_DIR}/k592_recovery_load_${part} -DPART=${part} -P ${CMAKE_SOURCE_DIR}/tests/k592_recovery_load_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(k592_recovery_load_${part} PROPERTIES TIMEOUT 600 LABELS gui)
    endforeach()
    # K-472 V4: the History window's Versions section: rows, worker diffs, scrubber marks, keep, Delete, Preview, Restore.
    add_test(NAME k538_versions_history_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k538_versions_history_app -P ${CMAKE_SOURCE_DIR}/tests/k538_versions_history_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k538_versions_history_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-472 V4: the protection glyph (Studio's status line, the Tracker's header band): hidden, protected, failed, its clicks.
    add_test(NAME k538_versions_guard_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k538_versions_guard_app -P ${CMAKE_SOURCE_DIR}/tests/k538_versions_guard_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k538_versions_guard_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-472 V5: a shared project's versions in a store keyed by the collaboration (found again on reopen); collab-leave.
    add_test(NAME k538_versions_collab_store_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k538_versions_collab_store_app -P ${CMAKE_SOURCE_DIR}/tests/k538_versions_collab_store_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k538_versions_collab_store_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-472 V6: Restore and Preview say which samples changed or went missing since the version (checked off the interface).
    add_test(NAME k538_versions_files_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k538_versions_files_app -P ${CMAKE_SOURCE_DIR}/tests/k538_versions_files_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k538_versions_files_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-472 V6: versions of a zipped project: origin zip; restore relinks into a new copy or unpacks the zip again; zip gone: missing listed.
    add_test(NAME k538_versions_zip_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k538_versions_zip_app -P ${CMAKE_SOURCE_DIR}/tests/k538_versions_zip_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k538_versions_zip_app PROPERTIES TIMEOUT 600 LABELS gui)
    add_test(NAME k538_recording_spill_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app>
                     -DOUT=${CMAKE_BINARY_DIR}/k538_recording_spill_app -P ${CMAKE_SOURCE_DIR}/tests/k538_recording_spill_app.cmake)
    set_tests_properties(k538_recording_spill_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-472 V3: every crashed session with a copy is offered; Not now keeps them; a recovered one stops being offered.
    add_test(NAME k538_recovery_sessions_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k538_recovery_sessions_app -P ${CMAKE_SOURCE_DIR}/tests/k538_recovery_sessions_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k538_recovery_sessions_app PROPERTIES TIMEOUT 900 LABELS gui)
    # K-472 V3 (plan issue 3): a crash in a shared session reopens it (nothing lost); the local copy is the fallback.
    add_test(NAME k538_recovery_collab_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k538_recovery_collab_app
                     -P ${CMAKE_SOURCE_DIR}/tests/k538_recovery_collab_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k538_recovery_collab_app PROPERTIES TIMEOUT 900 LABELS gui)
    # K-535: a new Limiter's main knobs (the board, Row view, the Tracker's band) turn the Release it uses.
    add_test(NAME k535_limiter_mains_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k535_limiter_mains_app -P ${CMAKE_SOURCE_DIR}/tests/k535_limiter_mains_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k535_limiter_mains_app PROPERTIES TIMEOUT 600 LABELS gui)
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
    # K-524: Record and Play with nothing armed asks to set up a track, in every layout (answers, Escape, Don't ask again, quiet starts).
    add_test(NAME k524_record_setup_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k524_record_setup_app -P ${CMAKE_SOURCE_DIR}/tests/k524_record_setup_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k524_record_setup_app PROPERTIES TIMEOUT 1500)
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

    # K-688: installed plugins in a Junction: its saved data is looked at once per change of the song, not per plugin and frame.
    add_test(NAME k688_junction_reads_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DCLAP=${GRIDLINE_CLAP_TESTPLUG} -DOUT=${CMAKE_BINARY_DIR}/k688_junction_reads_app -P ${CMAKE_SOURCE_DIR}/tests/k688_junction_reads_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k688_junction_reads_app PROPERTIES TIMEOUT 400)

    # ... and nothing holds on to that data when the device or the Junction goes, here or by a collaborator's edit.
    foreach(_t gone collab undo)
      add_test(NAME k688_junction_${_t}_app
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                       -DCLAP=${GRIDLINE_CLAP_TESTPLUG} -DOUT=${CMAKE_BINARY_DIR}/k688_junction_${_t}_app -P ${CMAKE_SOURCE_DIR}/tests/k688_junction_${_t}_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    endforeach()
    set_tests_properties(k688_junction_gone_app PROPERTIES TIMEOUT 600)
    set_tests_properties(k688_junction_collab_app k688_junction_undo_app PROPERTIES TIMEOUT 1800)

    # An installed plugin inside a Junction opens its own interface with the default "inside Gridline"
    # setting (in a window of its own: the Junction's pane holds the Junction).
    add_test(NAME k510_junction_interface_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DCLAP=${GRIDLINE_CLAP_TESTPLUG} -DOUT=${CMAKE_BINARY_DIR}/k510_junction_interface_app -P ${CMAKE_SOURCE_DIR}/tests/k510_junction_interface_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k510_junction_interface_app PROPERTIES TIMEOUT 120)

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

    # K-516: the mouse after a plugin's interface took it (a release elsewhere, clicks made during a slow close).
    add_test(NAME k516_plugin_input_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DCLAP=${GRIDLINE_CLAP_TESTPLUG} -DOUT=${CMAKE_BINARY_DIR}/k516_plugin_input_app -P ${CMAKE_SOURCE_DIR}/tests/k516_plugin_input_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k516_plugin_input_app PROPERTIES TIMEOUT 300 SKIP_REGULAR_EXPRESSION "SKIP: ")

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
    # K-526: one part per theme and scale (the five together ran ~17 min, past the limit under ctest -j4).
    foreach(hb2_theme dark light x2 small x2small)
      add_test(NAME hb2_g1_header_app_${hb2_theme}
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/hb2_g1_header_${hb2_theme}
                       -DTHEMES=${hb2_theme} -P ${CMAKE_SOURCE_DIR}/tests/hb2_g1_header_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(hb2_g1_header_app_${hb2_theme} PROPERTIES TIMEOUT 1800 LABELS "gui;catalogue")
    endforeach()
    set_tests_properties(k147_plugin_fit_app PROPERTIES TIMEOUT 600)  # five sweeps of 15 to 60 s (up to 2 min on a loaded, software-rendered machine); each is cut at 150 s
    # The one plugin header (B2) on every built-in plugin: the wordmark once, the row's order and centre line,
    # no overlaps, nothing clipped; the fold rules in a narrow window.
    add_test(NAME c080_header_b2_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/c080_header_b2 -P ${CMAKE_SOURCE_DIR}/tests/c080_header_b2_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(c080_header_b2_app PROPERTIES TIMEOUT 700 LABELS gui)
    # K-543 (user 12-17): every plugin header is one row (no page-tab or switch strip under it), at the default and the
    # smallest window (fail-first: Maximizer, Plasma and every editor with page tabs drew a strip).
    add_test(NAME k543_header_one_row_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DBANDS=${CMAKE_SOURCE_DIR}/tests/k543_band_rows.tsv
                     -DOUT=${CMAKE_BINARY_DIR}/k543_header_one_row -P ${CMAKE_SOURCE_DIR}/tests/k543_header_one_row_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k543_header_one_row_app PROPERTIES TIMEOUT 700 LABELS gui)
    # K-544 (user 12-17): the app's own windows: no two buttons crowded on one row (gap above 0, under the 8 px group
    # gap) or off one centre line; per-window counts shrink-only (tests/k544_app_crowd_baseline.tsv).
    add_test(NAME k544_app_crowd_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DBASE=${CMAKE_SOURCE_DIR}/tests/k544_app_crowd_baseline.tsv -DOUT=${CMAKE_BINARY_DIR}/k544_app_crowd
                     -P ${CMAKE_SOURCE_DIR}/tests/k544_app_crowd_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k544_app_crowd_app PROPERTIES TIMEOUT 700 LABELS gui)
    # K-544 (K-358 follow-up, 12-18): the Record window on its Inputs page (Studio and Tracker, dark and light): no crowd
    # or centre finding at all (fail-first: the page tabs 2 px apart; input dropdown | Armed and Trim | phase 4 px apart).
    add_test(NAME k544_record_crowd_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k544_record_crowd -P ${CMAKE_SOURCE_DIR}/tests/k544_record_crowd_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k544_record_crowd_app PROPERTIES TIMEOUT 700 LABELS gui)
    # K-544 (coordinator 12-18): no editor's header word cut to fit ("\u2026" in its top band, every editor at width x1).
    add_test(NAME k544_header_ellipsis_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k544_header_ellipsis -P ${CMAKE_SOURCE_DIR}/tests/k544_header_ellipsis_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k544_header_ellipsis_app PROPERTIES TIMEOUT 1600 LABELS gui)
    # K-570 (a): nothing behind a floating window shows under its title bar (pixels, Dark and Light, 100 to 200 %).
    add_test(NAME k570_window_pixels_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k570_window_pixels_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json ${CMAKE_BINARY_DIR}/k570_window_pixels
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k570_window_pixels_app PROPERTIES TIMEOUT 900 LABELS gui)
    # K-582: what is behind a floating window never shows under its title bar (fail-first at 125, 150 and 200 %).
    add_test(NAME k582_title_seam_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k582_title_seam_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json ${CMAKE_BINARY_DIR}/k582_title_seam
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k582_title_seam_app PROPERTIES TIMEOUT 900 LABELS gui)
    # K-321 follow-up: a segmented switch's face holds its letters (Tracker layout, the Track Receipt's file filter).
    add_test(NAME k321_segment_face_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k321_segment_face_app.py $<TARGET_FILE:gridline-app>
                     $<TARGET_FILE:gridline_track_receipt_fixture> ${CMAKE_BINARY_DIR}/k321_segment_face
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k321_segment_face_app PROPERTIES TIMEOUT 900 LABELS gui)
    # K-596: the Mixer inspector's rows end on one right edge beside Compact strips.
    add_test(NAME k596_inspector_edges_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k596_inspector_edges_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json ${CMAKE_BINARY_DIR}/k596_inspector_edges
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k596_inspector_edges_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-596: a plain, a main and a red button set their labels at one height, words and icons.
    add_test(NAME k596_button_row_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k596_button_row_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_BINARY_DIR}/k596_button_row
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k596_button_row_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-544: low joined bars in the Tracker: words on the line of the button beside them, the lit part even in the bar; Loupe's A | B | C.
    add_test(NAME k544_low_bars_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k544_low_bars_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k544_low_bars
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k544_low_bars_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-613 (b18's window details): the remote dialog's footer in every language and its graph's words, the Track Receipt's
    # heard row, even Track scopes columns, Plasma's Playing switches with words of a readable size.
    add_test(NAME k613_window_details_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k613_window_details_app.py $<TARGET_FILE:gridline-app>
                     $<TARGET_FILE:gridline_track_receipt_fixture> ${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k613_window_details
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k613_window_details_app PROPERTIES TIMEOUT 900 LABELS gui)
    # K-614: a minus sign keeps its ink at every scale, in every number font and size.
    add_test(NAME k614_minus_sign_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k614_minus_sign_app.py $<TARGET_FILE:gridline-app> ${CMAKE_BINARY_DIR}/k614_minus_sign
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k614_minus_sign_app PROPERTIES TIMEOUT 400 LABELS gui)
    # K-607: a bright window right behind each floating window shows nowhere inside it.
    foreach(_k607 studio:dark:1 studio:dark:1.25 studio:dark:1.5 studio:dark:2 studio:light:2 tracker:dark:1.25 tracker:light:2)
      string(REPLACE ":" ";" _k607_args ${_k607})
      string(REPLACE ":" "_" _k607_name ${_k607})
      add_test(NAME k607_see_through_${_k607_name}_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k607_see_through_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json ${CMAKE_BINARY_DIR}/k607_see_through_${_k607_name} ${_k607_args}
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(k607_see_through_${_k607_name}_app PROPERTIES TIMEOUT 600 LABELS gui)
    endforeach()
    # K-588, K-589: a stereo meter's bars are equally wide and their wells clean; the text cursor clear of a field's hint.
    add_test(NAME k588_meter_hint_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k588_meter_hint_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json ${CMAKE_BINARY_DIR}/k588_meter_hint
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k588_meter_hint_app PROPERTIES TIMEOUT 900 LABELS gui)
    # K-575: Plasma's Arpeggiator card has one Off | On switch (fail-first: two, in opposite order).
    add_test(NAME k575_plasma_switch_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k575_plasma_switch_app.py $<TARGET_FILE:gridline-app> ${CMAKE_BINARY_DIR}/k575_plasma_switch
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k575_plasma_switch_app PROPERTIES TIMEOUT 300 LABELS gui)
    # Plasma's Key zones page: the switches' whole names in six languages and one pair size on the page.
    add_test(NAME plasma_zone_rows_app
             COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/plasma_zone_rows_app.py $<TARGET_FILE:gridline-app> ${CMAKE_BINARY_DIR}/plasma_zone_rows
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(plasma_zone_rows_app PROPERTIES TIMEOUT 600 LABELS gui)
    # Plasma's LFO page: the shapes and Edit, Grid, Points | Steps keep apart in six languages, also with a small editor.
    add_test(NAME plasma_lfo_row_app
             COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/plasma_lfo_row_app.py $<TARGET_FILE:gridline-app> ${CMAKE_BINARY_DIR}/plasma_lfo_row
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(plasma_lfo_row_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-570 b: AI assistant activity's Read only | Propose | Allow changes is one joined bar (fail-first: crowded buttons).
    add_test(NAME k570_assistant_bar_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k570_assistant_bar -P ${CMAKE_SOURCE_DIR}/tests/k570_assistant_bar_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k570_assistant_bar_app PROPERTIES TIMEOUT 300 LABELS gui)
    # K-570 g: with the number beside the track a slider still reaches every value (fail-first: 87 px for 127 pitches).
    add_test(NAME k570_slider_reach_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k570_slider_reach_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     ${CMAKE_BINARY_DIR}/k570_slider_reach
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k570_slider_reach_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-570 g: the Chord progression window's Performance box holds its sliders with their numbers beside them (fail-first:
    # "Strum" and "Gate" were covered, "Velocity" ran out of the box, the handles travelled 56 px instead of 74 to 104).
    add_test(NAME k570_chord_performance_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k570_chord_performance_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json ${CMAKE_BINARY_DIR}/k570_chord_performance
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k570_chord_performance_app PROPERTIES TIMEOUT 300 LABELS gui)
    # GSF: the shown tab is tinted, no orange bar beside it (high contrast keeps it); the Playlist's scroller thumb is seen in Light.
    add_test(NAME k544_shown_tab_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k544_shown_tab_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json ${CMAKE_BINARY_DIR}/k544_shown_tab
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k544_shown_tab_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-628: one flat face for every button, 8 px between neighbours, one joined switch for one choice.
    add_test(NAME k628_flat_buttons_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k628_flat_buttons_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json ${CMAKE_BINARY_DIR}/k628_flat_buttons
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k628_flat_buttons_app PROPERTIES TIMEOUT 1200 LABELS gui)
    # K-628: the lit cell of a joined row has one distance to the row's edge on all sides, and the layout's own corners.
    add_test(NAME k628_joined_inset_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k628_joined_inset_app.py $<TARGET_FILE:gridline-app>
                     $<TARGET_FILE:gridline_track_receipt_fixture> ${CMAKE_BINARY_DIR}/k628_joined_inset
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k628_joined_inset_app PROPERTIES TIMEOUT 900 LABELS gui)
    # K-640: the clip's cards on the Tracker's Sample page: Auto crossfade on the title's line, no wave behind the gain's number.
    add_test(NAME k640_tracker_clip_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k640_tracker_clip_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_SOURCE_DIR}/assets/sounds/classic/startup.wav
                     ${CMAKE_BINARY_DIR}/k640_tracker_clip
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k640_tracker_clip_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-570 g: a value handed to a slider as its format keeps its % (fail-first: Plasma's popups showed "100" for "100%").
    add_test(NAME k570_plasma_values_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k570_plasma_values
                     -P ${CMAKE_SOURCE_DIR}/tests/k570_plasma_values_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k570_plasma_values_app PROPERTIES TIMEOUT 300 LABELS gui)
    # K-570 g: Terrace's sidechain source list is whole on the window (fail-first: its last rows were below the edge).
    add_test(NAME k570_terrace_list_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k570_terrace_list
                     -P ${CMAKE_SOURCE_DIR}/tests/k570_terrace_list_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k570_terrace_list_app PROPERTIES TIMEOUT 300 LABELS gui)
    # Terrace's split tags whole inside the graph, digits in the middle (fail-first: the tag at 20 Hz hung over the card's edge).
    add_test(NAME k539_terrace_tags_app
             COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/k539_terrace_tags_app.py $<TARGET_FILE:gridline-app> ${CMAKE_BINARY_DIR}/k539_terrace_tags
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k539_terrace_tags_app PROPERTIES TIMEOUT 300 LABELS gui)
    # K-544 (sweep batch 3 review, coordinator 12-17): a switch's name starts on its section's column (Vocoder Denoise,
    # Pitcher Bypass all keys, Turntable Hold sat 2 px right of it).
    add_test(NAME k544_columns_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k544_columns
                     -P ${CMAKE_SOURCE_DIR}/tests/k544_columns_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k544_columns_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-536: a field's name and its value stand on one line, and so do the fields of a row (fail-first: up to 1 px apart).
    add_test(NAME k536_field_line_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k536_field_line_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_BINARY_DIR}/k536_field_line)
    set_tests_properties(k536_field_line_app PROPERTIES TIMEOUT 900 LABELS gui)
    # K-536: Sub Focus, Analyzer and Tracer: whole switch names in six languages, one pair height, no separate choice buttons
    add_test(NAME k536_switch_rows_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k536_switch_rows_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_BINARY_DIR}/k536_switch_rows)
    set_tests_properties(k536_switch_rows_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-544 (batch 4 review, coordinator 12-18): a value bar at its minimum (or a bipolar one at zero) draws no accent
    # stub (Morph EQ's "Send --" showed a teal tick at its bottom-left).
    add_test(NAME k544_valuebar_stub_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k544_valuebar_stub_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_BINARY_DIR}/k544_valuebar_stub)
    set_tests_properties(k544_valuebar_stub_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-671: the Limiter's Limit | Comp switch stands under its knobs, on their columns and on the row of the Curve fields.
    add_test(NAME k671_limiter_page_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k671_limiter_page_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_BINARY_DIR}/k671_limiter_page)
    set_tests_properties(k671_limiter_page_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-544 (coordinator 12-18): Crest's band-tab gain-reduction meters read as meters in both themes (the empty track
    # was the field colour: an underline in Dark, gone in Light), and Edison's Playback switches keep one grid.
    add_test(NAME k544_crest_meters_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k544_crest_meters_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_BINARY_DIR}/k544_crest_meters)
    set_tests_properties(k544_crest_meters_app PROPERTIES TIMEOUT 600 LABELS gui)
    add_test(NAME k544_row_labels_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k544_row_labels_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_BINARY_DIR}/k544_row_labels)
    set_tests_properties(k544_row_labels_app PROPERTIES TIMEOUT 600 LABELS gui)
    add_test(NAME k542_envctl_chosen_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k542_envctl_chosen_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_BINARY_DIR}/k542_envctl_chosen)
    set_tests_properties(k542_envctl_chosen_app PROPERTIES TIMEOUT 600 LABELS gui)
    add_test(NAME k544_review_faces_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k544_review_faces_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_BINARY_DIR}/k544_review_faces)
    set_tests_properties(k544_review_faces_app PROPERTIES TIMEOUT 600 LABELS gui)
    add_test(NAME k542_mini_names_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k542_mini_names_app.py $<TARGET_FILE:gridline-app> ${CMAKE_SOURCE_DIR}
                     ${CMAKE_BINARY_DIR}/k542_mini_names)
    set_tests_properties(k542_mini_names_app PROPERTIES TIMEOUT 900 LABELS gui)
    # K-598: a switch's name stands at its own pair, not at the control before it, in all six languages
    add_test(NAME mini_switch_names_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/mini_switch_names_app.py $<TARGET_FILE:gridline-app> ${CMAKE_SOURCE_DIR}
                     ${CMAKE_BINARY_DIR}/mini_switch_names)
    set_tests_properties(mini_switch_names_app PROPERTIES TIMEOUT 900 PROCESSORS 2 LABELS gui)
    # K-536: the names of Transient Split's value fields stay clear of their values in every language.
    add_test(NAME k536_field_names_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k536_field_names_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_BINARY_DIR}/k536_field_names)
    set_tests_properties(k536_field_names_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-536: a value field that goes both ways shows no level at zero, also where the setting is stored as 0..1.
    add_test(NAME k536_level_zero_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k536_level_zero_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_BINARY_DIR}/k536_level_zero)
    set_tests_properties(k536_level_zero_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-542 (sweep 12-21): the switches of one row are all full or all compact pairs, never a worded face where a pair fits.
    add_test(NAME k542_pair_row_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k542_pair_row_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_BINARY_DIR}/k542_pair_row)
    set_tests_properties(k542_pair_row_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-539 (sweep 12-22): graph labels and key names on their own room (Alloy, Halftone, Folio, Multisampler, Stereo Spread, Utility).
    add_test(NAME k539_label_room_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k539_label_room_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_BINARY_DIR}/k539_label_room)
    set_tests_properties(k539_label_room_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-542 (sweep 12-22): one Off/On pair width per card; engine switches and choices as joined controls.
    add_test(NAME k542_one_look_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k542_one_look_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_BINARY_DIR}/k542_one_look)
    set_tests_properties(k542_one_look_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-633: Shuttle's steps (dark wells, lit ones clearly tinted) and slots (no lit edge), the LFO window's joined tabs.
    add_test(NAME k633_joined_cells_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k633_joined_cells_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k633_joined_cells)
    set_tests_properties(k633_joined_cells_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-576: one control per setting in a view.
    add_test(NAME k576_one_switch_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k576_one_switch_app.py $<TARGET_FILE:gridline-app>
                     $<TARGET_FILE:gridline> ${CMAKE_BINARY_DIR}/k576_one_switch)
    set_tests_properties(k576_one_switch_app PROPERTIES TIMEOUT 2400 LABELS gui)
    # K-576: the switch that stays reaches every value of its setting, by clicks.
    add_test(NAME k576_reach_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k576_reach_app.py $<TARGET_FILE:gridline-app>
                     $<TARGET_FILE:gridline> ${CMAKE_BINARY_DIR}/k576_reach)
    set_tests_properties(k576_reach_app PROPERTIES TIMEOUT 900 LABELS gui)
    # K-576: a named switch in an editor's strip stands by its own pair; the card switches at the standard height.
    add_test(NAME k576_strip_switch_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k576_strip_switch_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_BINARY_DIR}/k576_strip_switch)
    set_tests_properties(k576_strip_switch_app PROPERTIES TIMEOUT 900 LABELS gui)
    # K-554: the Browser's preview controls: what applies shows, what does not says why, choices are remembered.
    add_test(NAME k554_preview_controls_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k554_preview_controls_app.py $<TARGET_FILE:gridline-app> ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     ${CMAKE_BINARY_DIR}/k554_preview_controls)
    set_tests_properties(k554_preview_controls_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-645: the search over the Playlist's clip sources; K-647: the small buttons over the track headers.
    add_test(NAME k645_picker_search_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k645_picker_search_app.py $<TARGET_FILE:gridline-app> ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     ${CMAKE_BINARY_DIR}/k645_picker_search)
    set_tests_properties(k645_picker_search_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-646: the Open and Save windows make folders.
    add_test(NAME k646_new_folder_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k646_new_folder_app.py $<TARGET_FILE:gridline-app> ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     ${CMAKE_BINARY_DIR}/k646_new_folder)
    set_tests_properties(k646_new_folder_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-551: the plugin picker's rows are whole in every list that shows them, at 100, 125 and 200 %.
    add_test(NAME k551_picker_rows_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k551_picker_rows_app.py $<TARGET_FILE:gridline-app> ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     ${CMAKE_BINARY_DIR}/k551_picker_rows)
    set_tests_properties(k551_picker_rows_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-539 (sweep 12-21): Mixer Send's pan graph: the curves stay clear of its L and R letters.
    add_test(NAME k539_send_panlaw_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k539_send_panlaw_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_BINARY_DIR}/k539_send_panlaw)
    set_tests_properties(k539_send_panlaw_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-849: a window opens at the size the user gave it (every resizable dialog; also after a restart, on a small screen)
    add_test(NAME k849_settings_size_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k849_settings_size_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_BINARY_DIR}/k849_settings_size)
    set_tests_properties(k849_settings_size_app PROPERTIES TIMEOUT 600 LABELS gui)
    add_test(NAME k544_settings_sections_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k544_settings_sections_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_BINARY_DIR}/k544_settings_sections)
    set_tests_properties(k544_settings_sections_app PROPERTIES TIMEOUT 600 LABELS gui)
    add_test(NAME k544_edison_playback_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k544_edison_playback_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_BINARY_DIR}/k544_edison_playback)
    set_tests_properties(k544_edison_playback_app PROPERTIES TIMEOUT 600 LABELS gui)
    # Step Bass: editing the steps leaves the sequence's name alone
    add_test(NAME stepbass_sequence_name_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/stepbass_sequence_name_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_BINARY_DIR}/stepbass_sequence_name)
    set_tests_properties(stepbass_sequence_name_app PROPERTIES TIMEOUT 300 LABELS gui)
    # K-544 / Q-16 (coordinator 12-17): translated words fit their layouts (the K-539 crawl in that language):
    # pt_BR "1 compasso" in Tideline's rate and Terrace's length row; de "Zurücksetzen" / "Transponieren" in Kerf and
    # Patch Player.
    # (Tideline and Terrace are in the pt_BR case since K-545c's catalogue, which shortens the "Desligado" of every pair.)
    # (en: DCO Synth's effect tabs, whose names a fitted box ellipsized once the status dot joined them; Terrace's
    # Restart / Chain / Retrig names and its sidechain box, cut in every language until batch 3c; coordinator 12-17;
    # batch 4: Transient Split's "Stereo link" / "Look-ahead" and Morph EQ's "Oversample", cut beside full rows)
    # (Q-16 B1/B3, sweep 12-18: Edison's menu row in de/es/fr/pt_BR and the Slicer's in fr, cells sized from the words;
    # Platter's fr "Importer depuis une URL..." button; Edison's de Playback switches "Follow song" / "Auto-scroll";
    # Shaper's bar lengths once "1 bar" is translated (K-545c): a drop-down when the words do not fit the cells; Shaper
    # in the pt_BR case since b15, whose catalogue shortens the "Desligado" its Off | On pairs cut with the tree's)
    # (DCO Synth in de, fr and ja too, after K-545c changed its tabs' words)
    foreach(lc "de|gl.slicer,gl.patchplayer,gl.edison,gl.dcosynth,gl.furrow|gl.slicer,gl.patchplayer:Sound,gl.edison,gl.dcosynth,gl.furrow"
               "es|gl.edison,gl.shaper|gl.edison,gl.shaper"
               "fr|gl.edison,gl.slicer,gl.platter,gl.shaper,gl.dcosynth|gl.edison,gl.slicer,gl.platter,gl.shaper,gl.dcosynth"
               "ja|gl.dcosynth,gl.furrow|gl.dcosynth,gl.furrow"
               "pt_BR|gl.edison,gl.shaper,gl.tideline,gl.terrace|gl.edison,gl.shaper,gl.tideline,gl.terrace"
               "en|gl.dcosynth,gl.terrace,gl.transplit,gl.bankeq,gl.utility|gl.dcosynth,gl.terrace,gl.transplit,gl.bankeq,gl.utility")
      string(REPLACE "|" ";" lc "${lc}")
      list(GET lc 0 lang)
      list(GET lc 1 types)
      list(GET lc 2 pages)
      string(REPLACE "," ";" pages "${pages}")
      string(REPLACE ":" "|" pages "${pages}")
      add_test(NAME k545_lang_layout_${lang}_app
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                       -DALLOW=${CMAKE_SOURCE_DIR}/tests/overlap_allowlist.tsv -DLANG=${lang} -DTYPES=${types} "-DPAGES=${pages}"
                       -DOUT=${CMAKE_BINARY_DIR}/k545_lang_layout_${lang} -P ${CMAKE_SOURCE_DIR}/tests/k545_lang_layout_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(k545_lang_layout_${lang}_app PROPERTIES TIMEOUT 1800 LABELS gui)
    endforeach()
    # K-542 option A (user 12-17): the mixer's power switches: a strip's is S's size on S's edges, an effect slot's is a
    # square the bar's height on the bar's edges, 4 px before it (fail-first: the bare lamp's 18 x 16 / 16 x 24 click areas).
    add_test(NAME k542_power_geometry_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k542_power_geometry
                     -P ${CMAKE_SOURCE_DIR}/tests/k542_power_geometry_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k542_power_geometry_app PROPERTIES TIMEOUT 300 LABELS gui)
    # K-648: the control bar's list shows every name whole and keeps 8 px between a row's switch and its end.
    add_test(NAME k648_bar_list_app
             COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/k648_bar_list_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k648_bar_list
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k648_bar_list_app PROPERTIES TIMEOUT 300 LABELS gui)
    # K-539: the wave in the output displays of Twin VA, Hybrid Synth and Isoline never runs through the word "Output".
    add_test(NAME k539_output_word_app
             COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/k539_output_word_app.py $<TARGET_FILE:gridline-app> ${CMAKE_BINARY_DIR}/k539_output_word
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k539_output_word_app PROPERTIES TIMEOUT 300 LABELS gui)
    # K-660: the pointer on a labelled value of a graph reads that value; a drag puts line and value under the pointer.
    add_test(NAME k660_graph_pointer_app
             COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/k660_graph_pointer_app.py $<TARGET_FILE:gridline-app> ${CMAKE_BINARY_DIR}/k660_graph_pointer
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k660_graph_pointer_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-660: the words of Multi FX's pad stay clear of its set point, path and moving dot, and stand still while it moves.
    add_test(NAME k660_multifx_pad_app
             COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/k660_multifx_pad_app.py $<TARGET_FILE:gridline-app> ${CMAKE_BINARY_DIR}/k660_multifx_pad
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k660_multifx_pad_app PROPERTIES TIMEOUT 300 LABELS gui)
    # K-539: Band Splitter's graph shows which band is silent, and M and S keep a visible plate on it (four themes).
    add_test(NAME k539_silent_band_app
             COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/k539_silent_band_app.py $<TARGET_FILE:gridline-app> ${CMAKE_BINARY_DIR}/k539_silent_band
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k539_silent_band_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-544: the shared value fields draw no sliver at zero and keep one baseline per row with the drop-downs.
    add_test(NAME k544_field_geometry_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k544_field_geometry
                     -P ${CMAKE_SOURCE_DIR}/tests/k544_field_geometry_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k544_field_geometry_app PROPERTIES TIMEOUT 300 LABELS gui)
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
    # In four parts (SHARD=i/4: every fourth editor from the i-th): one run over all of them took over 40 minutes beside
    # other tests. Together the parts check every editor, as the single run did.
    foreach(_k457 RANGE 0 3)
      add_test(NAME k457_light_audit_${_k457}
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                       -DALLOW=${CMAKE_SOURCE_DIR}/tests/k457_light_exceptions.tsv -DOUT=${CMAKE_BINARY_DIR}/k457_light_audit_${_k457}
                       -DSHARD=${_k457}/4 -P ${CMAKE_SOURCE_DIR}/tests/k457_light_audit_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      # (label "catalogue": a walk over every plugin editor, drawn alike on every system; CI's software
      # rendering takes long for it, so the CI window shards leave it out with -LE catalogue)
      set_tests_properties(k457_light_audit_${_k457} PROPERTIES TIMEOUT 2700 LABELS "gui;catalogue")
    endforeach()
    # K-457: the light audit stays in Light: a click that switches the theme (Plasma's theme button, forced here) is named
    # as that editor's failure and Light is put back before the next editor (fail-first: Platter used to be checked in Dark).
    add_test(NAME k457_light_theme_kept_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DALLOW=${CMAKE_SOURCE_DIR}/tests/k457_light_exceptions.tsv -DOUT=${CMAKE_BINARY_DIR}/k457_light_theme_kept
                     -P ${CMAKE_SOURCE_DIR}/tests/k457_light_theme_kept_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k457_light_theme_kept_app PROPERTIES TIMEOUT 1300 LABELS gui)
    # K-539 (user 12-15): no editor draws text over text, cut text or a fill over text, on its first page or in any
    # state a click or a switch inside it leads to (overlap_crawl.tsv; exceptions in tests/overlap_allowlist.tsv need
    # a reason). Four shards (every fourth editor each): the whole catalogue takes over an hour in one run.
    foreach(_k539 0 1 2 3 4 5 6 7 8 9 10 11)
      add_test(NAME k539_overlap_crawl_${_k539}
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                       -DALLOW=${CMAKE_SOURCE_DIR}/tests/overlap_allowlist.tsv -DCROWD=${CMAKE_SOURCE_DIR}/tests/k544_crowd_baseline.tsv -DEDGES=${CMAKE_SOURCE_DIR}/tests/k544_edges_baseline.tsv
                       -DTWICE=${CMAKE_SOURCE_DIR}/tests/k576_twice_left.tsv -DPAGES=${CMAKE_SOURCE_DIR}/tests/k539_crawl_pages.tsv -DLINES=${CMAKE_SOURCE_DIR}/tests/k660_lines_clear.tsv
                       -DOUT=${CMAKE_BINARY_DIR}/k539_overlap_crawl_${_k539}
                       -DSHARD=${_k539}/12 -P ${CMAKE_SOURCE_DIR}/tests/k539_overlap_crawl_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(k539_overlap_crawl_${_k539} PROPERTIES TIMEOUT 3700 LABELS "gui;catalogue")
    endforeach()
    # Release check 0.8.0: Retro Phaser's Legacy model, the Stages switch inside its card.
    add_test(NAME c080_retro_phaser_stages_app
             COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/c080_retro_phaser_stages_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/c080_retro_phaser_stages)
    set_tests_properties(c080_retro_phaser_stages_app PROPERTIES TIMEOUT 300 LABELS gui)
    # Release check 0.8.0: Alloy's delay mode in full, "Inverted ping-pong" too.
    add_test(NAME c080_alloy_delay_mode_app
             COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/c080_alloy_delay_mode_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/c080_alloy_delay_mode)
    set_tests_properties(c080_alloy_delay_mode_app PROPERTIES TIMEOUT 300 LABELS gui)
    # Release check 0.8.0: Plumb's Pitch graph, the live line clear of the legend when the voice jumps.
    add_test(NAME c080_plumb_legend_app
             COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/c080_plumb_legend_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/c080_plumb_legend)
    set_tests_properties(c080_plumb_legend_app PROPERTIES TIMEOUT 300 LABELS gui)
    # Release check 0.8.0: the Sidechain Ducker's graph, its curves clear of the legend and of the threshold's value.
    add_test(NAME c080_ducker_legend_app
             COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/c080_ducker_legend_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_BINARY_DIR}/c080_ducker_legend)
    set_tests_properties(c080_ducker_legend_app PROPERTIES TIMEOUT 300 LABELS gui)
    # Release check 0.8.0: Hit Repeater's levels clear of the names and the dB numbers while a loud sound plays.
    add_test(NAME c080_hit_repeater_words_app
             COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/c080_hit_repeater_words_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/c080_hit_repeater_words)
    set_tests_properties(c080_hit_repeater_words_app PROPERTIES TIMEOUT 300 LABELS gui)
    # Release check 0.8.0: Loudness' level history clear of its legend while a loud sound plays, in both engines and a small window.
    add_test(NAME c080_loudness_legend_app
             COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/c080_loudness_legend_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/c080_loudness_legend)
    set_tests_properties(c080_loudness_legend_app PROPERTIES TIMEOUT 600 LABELS gui)
    # Release check 0.8.0: FM Synth's algorithms 6 and 7, the boxes clear of "OUT BUS".
    add_test(NAME c080_fm_synth_bus_app
             COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/c080_fm_synth_bus_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/c080_fm_synth_bus)
    set_tests_properties(c080_fm_synth_bus_app PROPERTIES TIMEOUT 300 LABELS gui)
    # Release check 0.8.0: Envelope Mod's Simple page, the LFO card's last row inside its card.
    add_test(NAME c080_envelope_mod_row_app
             COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/c080_envelope_mod_row_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/c080_envelope_mod_row)
    set_tests_properties(c080_envelope_mod_row_app PROPERTIES TIMEOUT 300 LABELS gui)
    # K-539: Waveshaper's live dot and line under the pointer's readout, clear of the graph's words at every level.
    add_test(NAME k539_waveshaper_live_app
             COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/k539_waveshaper_live_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k539_waveshaper_live)
    set_tests_properties(k539_waveshaper_live_app PROPERTIES TIMEOUT 900 LABELS gui)
    # Sweep 0.8.0: the title row of every built-in plugin window, read back from the frame, in six languages (needs a tall screen).
    add_test(NAME c080_header_words_app
             COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/c080_header_words_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/c080_header_words en,de,es,fr,ja,pt_BR)
    set_tests_properties(c080_header_words_app PROPERTIES TIMEOUT 900 LABELS gui)
    # K-629: the crawl's clicks reach the editor when it or the one before it opened a window of its own.
    add_test(NAME k629_crawl_windows_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k629_crawl_windows -P ${CMAKE_SOURCE_DIR}/tests/k629_crawl_windows_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k629_crawl_windows_app PROPERTIES TIMEOUT 900 LABELS gui)
    # K-598 (user 12-22): one accent per plugin editor, its family's, in Dark and Light, on every page (tools/colour_rule.py;
    # second colours in tests/colour_allow.tsv; the editors still to do, counts only down, in tests/colour_todo.tsv).
    foreach(_k598t dark light)
      foreach(_k598 0 1 2 3)
        add_test(NAME k598_colour_rule_${_k598t}_${_k598}
                 COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DPY=${Python3_EXECUTABLE} -DSRC=${CMAKE_SOURCE_DIR}
                         -DOUT=${CMAKE_BINARY_DIR}/k598_colour_rule_${_k598t}_${_k598} -DTHEME=${_k598t} -DSHARD=${_k598}/4
                         -P ${CMAKE_SOURCE_DIR}/tests/k598_colour_rule_app.cmake
                 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
        set_tests_properties(k598_colour_rule_${_k598t}_${_k598} PROPERTIES TIMEOUT 1800 LABELS "gui;catalogue")
      endforeach()
    endforeach()
    # K-536: an editor's own dials, value bars and lists by keyboard (fail-first: focus, but no key moved them).
    add_test(NAME k536_editor_keys_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k536_editor_keys_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k536_editor_keys)
    set_tests_properties(k536_editor_keys_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-536 / K-562: the header's joined A | B switch: an installed plugin's live state, a Junction, a Device chain card.
    add_test(NAME k536_compare_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k536_compare_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${GRIDLINE_CLAP_TESTPLUG} ${CMAKE_BINARY_DIR}/k536_compare)
    set_tests_properties(k536_compare_app PROPERTIES TIMEOUT 400 LABELS gui)
    # K-536 point 27: the box beside the pointer stays inside the Parametric EQ's graph at its edges and corners.
    add_test(NAME k536_graph_readout_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k536_graph_readout
                     -P ${CMAKE_SOURCE_DIR}/tests/k536_graph_readout_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k536_graph_readout_app PROPERTIES TIMEOUT 120 LABELS gui)
    # Q-16: panels too small for their content (computed clamp bounds cross): the main windows at 320x240 -> 200x150,
    # UI scale 1 and 2, and every editor at a fifth of its width, clicked through (four shards, as the K-539 crawl).
    # In a build with -D_GLIBCXX_ASSERTIONS these trap on any std::clamp left with crossed bounds.
    add_test(NAME q16_tiny_panels_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/q16_tiny_panels -DMODE=windows -P ${CMAKE_SOURCE_DIR}/tests/q16_tiny_panels_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(q16_tiny_panels_app PROPERTIES TIMEOUT 900 LABELS gui)
    foreach(_q16 0 1 2 3)
      add_test(NAME q16_tiny_editors_${_q16}
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                       -DOUT=${CMAKE_BINARY_DIR}/q16_tiny_editors_${_q16} -DMODE=editors -DSHARD=${_q16}/4
                       -P ${CMAKE_SOURCE_DIR}/tests/q16_tiny_panels_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(q16_tiny_editors_${_q16} PROPERTIES TIMEOUT 3700 LABELS "gui;catalogue")
    endforeach()
    # K-545h: Plasma's labels and other once-English labels are drawn translated, so its fit checks run in every
    # shipped language too (catalogue label: run on demand, like the per-language crawls).
    foreach(_k545l de es fr ja pt_BR)
      add_test(NAME plasma_fit_app_${_k545l}
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DSONG=${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json
                       -DOUT=${CMAKE_BINARY_DIR}/plasma_fit_app_${_k545l} -P ${CMAKE_SOURCE_DIR}/tests/plasma_fit_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(plasma_fit_app_${_k545l} PROPERTIES TIMEOUT 1500 LABELS "gui;catalogue" ENVIRONMENT GRIDLINE_LANG=${_k545l})
      add_test(NAME k523_plasma_phrases_fit_${_k545l}
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k523_plasma_phrases_fit_${_k545l}
                       -P ${CMAKE_SOURCE_DIR}/tests/k523_plasma_phrases_fit.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(k523_plasma_phrases_fit_${_k545l} PROPERTIES TIMEOUT 600 LABELS "gui;catalogue" ENVIRONMENT GRIDLINE_LANG=${_k545l})
      add_test(NAME k542_togglelog_app_${_k545l}
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k542_togglelog_${_k545l}
                       -P ${CMAKE_SOURCE_DIR}/tests/k542_togglelog_app.cmake)
      set_tests_properties(k542_togglelog_app_${_k545l} PROPERTIES TIMEOUT 900 LABELS "gui;catalogue" ENVIRONMENT GRIDLINE_LANG=${_k545l})
    endforeach()
    # K-545j: the Sample editor (the audio clip window) fits its text in every shipped language, on each view and tab.
    if(Python3_Interpreter_FOUND)
      foreach(_k545l en de es fr ja pt_BR pseudo)
        add_test(NAME k545_sample_editor_fit_app_${_k545l}
                 COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k545_sample_editor_fit_app.py $<TARGET_FILE:gridline-app>
                         ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${_k545l} ${CMAKE_BINARY_DIR}/k545_sample_editor_fit_${_k545l})
        set_tests_properties(k545_sample_editor_fit_app_${_k545l} PROPERTIES TIMEOUT 900 PROCESSORS 3 LABELS gui)
      endforeach()
    endif()
    # K-593: labels in the Audio clip window and the Playlist's headers clear of waveform, lines and icons; K-609: the Note
    # window's vibrato fields and switches have their names
    if(Python3_Interpreter_FOUND)
      add_test(NAME k593_labels_clear_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k593_labels_clear_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k593_labels_clear)
      set_tests_properties(k593_labels_clear_app PROPERTIES TIMEOUT 900 LABELS gui)
      foreach(_k609l en de es fr ja pt_BR)
        add_test(NAME k609_vibrato_names_app_${_k609l}
                 COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k609_vibrato_names_app.py $<TARGET_FILE:gridline-app>
                         ${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json ${_k609l} ${CMAKE_BINARY_DIR}/k609_vibrato_names_${_k609l})
        set_tests_properties(k609_vibrato_names_app_${_k609l} PROPERTIES TIMEOUT 600 LABELS gui)
      endforeach()
    endif()
    # K-545: switches under each other keep one pair width and one left edge in every language (the Tracer's two)
    if(Python3_Interpreter_FOUND)
      add_test(NAME k545_switch_column_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k545_switch_column_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_BINARY_DIR}/k545_switch_column)
      set_tests_properties(k545_switch_column_app PROPERTIES TIMEOUT 900 PROCESSORS 3 LABELS gui)
      # K-545k: every text the finished editors ask for is in the template and translated in all five languages
      # (in three parts by editor: one run took 564 of its 600 s)
      foreach(_k545part 0 1 2)
        add_test(NAME k545_editor_labels_app_${_k545part}
                 COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k545_editor_labels_app.py $<TARGET_FILE:gridline-app>
                         ${CMAKE_SOURCE_DIR} ${CMAKE_BINARY_DIR}/k545_editor_labels_${_k545part} ${_k545part}/3)
        set_tests_properties(k545_editor_labels_app_${_k545part} PROPERTIES TIMEOUT 600 PROCESSORS 3 LABELS gui)
      endforeach()
    endif()
    # K-545e: the hint bar speaks the interface language (Plasma's Keyboard button under German, its text read from de.po).
    add_test(NAME k545e_plasma_hints_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DPO=${CMAKE_SOURCE_DIR}/assets/i18n/de.po
                     -DOUT=${CMAKE_BINARY_DIR}/k545e_plasma_hints_app -P ${CMAKE_SOURCE_DIR}/tests/k545e_plasma_hints_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k545e_plasma_hints_app PROPERTIES TIMEOUT 300 LABELS gui)
    # K-545i: every language name shows whole with English active (own script, or its English name without the glyphs)
    add_test(NAME k545i_langnames_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k545i_langnames_app
                     -P ${CMAKE_SOURCE_DIR}/tests/k545i_langnames_app.cmake)
    set_tests_properties(k545i_langnames_app PROPERTIES TIMEOUT 300 LABELS gui)
    # K-545: the chord editor's and the channel rack's lists show their longest name whole in every language.
    if(Python3_Interpreter_FOUND)
      add_test(NAME k545_menu_fields_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k545_menu_fields_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_BINARY_DIR}/k545_menu_fields_app)
      set_tests_properties(k545_menu_fields_app PROPERTIES TIMEOUT 300 LABELS gui)
      # K-545: every menu with its submenus, in the five languages: no row left in English, none gone, none wider than the window.
      add_test(NAME k545_menus_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k545_menus_app.py $<TARGET_FILE:gridline-app> ${CMAKE_BINARY_DIR}/k545_menus_app)
      set_tests_properties(k545_menus_app PROPERTIES TIMEOUT 600 PROCESSORS 3 LABELS gui)
    endif()
    # K-545i: Phrases' wrapped "By velocity" starts at the left column (fr)
    add_test(NAME k545i_phrases_wrap_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DPO=${CMAKE_SOURCE_DIR}/assets/i18n/fr.po
                     -DSONG=${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json -DOUT=${CMAKE_BINARY_DIR}/k545i_phrases_wrap_app -P ${CMAKE_SOURCE_DIR}/tests/k545i_phrases_wrap_app.cmake)
    set_tests_properties(k545i_phrases_wrap_app PROPERTIES TIMEOUT 300 LABELS gui)
    # K-490: the light audit draws only the frames it reads (it ran out of time on ChromeOS's software OpenGL).
    add_test(NAME k490_light_audit_frames
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DSONG=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DALLOW=${CMAKE_SOURCE_DIR}/tests/k457_light_exceptions.tsv -DOUT=${CMAKE_BINARY_DIR}/k490_light_audit_frames
                     -P ${CMAKE_SOURCE_DIR}/tests/k490_light_audit_frames.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k490_light_audit_frames PROPERTIES TIMEOUT 1000 LABELS "gui")
    # K-490b: the light audit's report is the same every run (Pads' and Membrane Kit's flashes were not).
    add_test(NAME k490b_light_audit_repeat
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DSONG=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DALLOW=${CMAKE_SOURCE_DIR}/tests/k457_light_exceptions.tsv -DOUT=${CMAKE_BINARY_DIR}/k490b_light_audit_repeat
                     -P ${CMAKE_SOURCE_DIR}/tests/k490b_light_audit_repeat.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k490b_light_audit_repeat PROPERTIES TIMEOUT 1500 LABELS "gui")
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
    # K-539: Spline Scratch's patch keyboard is one control: a click on a black key picks that key, not the white
    # key under it.
    add_test(NAME k539_keys_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k539_keys
                     -P ${CMAKE_SOURCE_DIR}/tests/k539_keys_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k539_keys_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-539: the Limiter's display, frozen, with the level markers on: the FROZEN tag and the CEILING label apart.
    if(Python3_Interpreter_FOUND)
      add_test(NAME k539_limiter_frozen_app
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DPY=${Python3_EXECUTABLE} -DSRC=${CMAKE_SOURCE_DIR}/tests
                       -DOUT=${CMAKE_BINARY_DIR}/k539_limiter_frozen -P ${CMAKE_SOURCE_DIR}/tests/k539_limiter_frozen_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(k539_limiter_frozen_app PROPERTIES TIMEOUT 600 LABELS gui)
      # K-539: Draw EQ's scale labels over a curve raised past +12 dB at the low end (they were drawn under it).
      # K-542: the toggle draw-log over the main window and the reference editors: no underline, no lit edge, on = the tint.
      add_test(NAME k542_togglelog_app
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k542_togglelog
                       -P ${CMAKE_SOURCE_DIR}/tests/k542_togglelog_app.cmake)
      set_tests_properties(k542_togglelog_app PROPERTIES TIMEOUT 900 LABELS gui)
      # b15 (coordinator): Plasma's on/off chips are as wide as their word and the [Off | On] pair ("Playing", "On" were cut).
      add_test(NAME plasma_chip_fit_app
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DSONG=${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json
                       -DOUT=${CMAKE_BINARY_DIR}/plasma_chip_fit -P ${CMAKE_SOURCE_DIR}/tests/plasma_chip_fit_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(plasma_chip_fit_app PROPERTIES TIMEOUT 600 LABELS gui)
      # The "..." menu button of Plasma's effect chains shows all three dots.
      add_test(NAME plasma_fx_menu_dots_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/plasma_fx_menu_dots_app.py $<TARGET_FILE:gridline-app> ${CMAKE_BINARY_DIR}/plasma_fx_menu_dots)
      set_tests_properties(plasma_fx_menu_dots_app PROPERTIES TIMEOUT 300 LABELS gui)
      add_test(NAME k539_drawneq_labels_app
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DPY=${Python3_EXECUTABLE} -DSRC=${CMAKE_SOURCE_DIR}/tests
                       -DOUT=${CMAKE_BINARY_DIR}/k539_drawneq_labels -P ${CMAKE_SOURCE_DIR}/tests/k539_drawneq_labels_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(k539_drawneq_labels_app PROPERTIES TIMEOUT 600 LABELS gui)
      # K-587: Halftone and Alloy, stepping between the two lists of curves both ways (it read past a list's end).
      add_test(NAME k587_next_curve_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k587_next_curve_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_BINARY_DIR}/k587_next_curve_app
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(k587_next_curve_app PROPERTIES TIMEOUT 1200 LABELS gui)
    endif()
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
    # 0.8.0 Scribe phase A: audio dropped on a Scribe's window or channel row loads into it (one undo step); on a
    # Scribe with note edits the hover offers a new Scribe instead. Every layout.
    add_test(NAME c080_scribe_drop_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DTESTBIN=$<TARGET_FILE:gridline_test_scribe_link>
                     -DSONGBIN=$<TARGET_FILE:gridline_test_scribe_song> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/c080_scribe_drop -P ${CMAKE_SOURCE_DIR}/tests/c080_scribe_drop_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(c080_scribe_drop_app PROPERTIES TIMEOUT 1200 LABELS gui)
    # 0.8.0 Scribe phases B and C (K-486): audio from every source dropped on a Scribe (several files, promised
    # files, clip sources, channel rows, playlist clips with their trims), refused files say why. Every layout.
    add_test(NAME c080_scribe_input_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DTESTBIN=$<TARGET_FILE:gridline_test_scribe_link>
                     -DSONGBIN=$<TARGET_FILE:gridline_test_scribe_song> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/c080_scribe_input -P ${CMAKE_SOURCE_DIR}/tests/c080_scribe_input_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(c080_scribe_input_app PROPERTIES TIMEOUT 1800 LABELS gui)
    # 0.8.0 Scribe phases C-E (K-486): a placed clip dragged onto a Scribe (its trims, fades, gain), recording into a
    # Scribe and the record filter's "Audio, then edit notes", render in place, place on the playlist, notes to a pattern.
    add_test(NAME c080_scribe_io_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DTESTBIN=$<TARGET_FILE:gridline_test_scribe_link>
                     -DSONGBIN=$<TARGET_FILE:gridline_test_scribe_song> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/c080_scribe_io -P ${CMAKE_SOURCE_DIR}/tests/c080_scribe_io_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(c080_scribe_io_app PROPERTIES TIMEOUT 1800 LABELS gui)
    # 0.8.0 Scribe hand-feel (c080-scribe-ux): cursors, drag outline, Select moves in time, a blocked time move
    # said, readouts, scrolling while dragging, the view kept near the clip, range select, key names, the
    # playhead's edge mark, the canvas's undo scope. Every layout, Light, interface scale 2.
    add_test(NAME c080_scribe_ux_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DTESTBIN=$<TARGET_FILE:gridline_test_scribe_link>
                     -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/c080_scribe_ux -P ${CMAKE_SOURCE_DIR}/tests/c080_scribe_ux_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(c080_scribe_ux_app PROPERTIES TIMEOUT 1800 LABELS gui)
    # 0.8.0 Scribe visual sweep (K-486 T0): every layout x theme x scale (and sizes, both hosts) driven through the
    # same canvas steps; frames that must change or must not are compared; a contact sheet per run.
    add_test(NAME k486_scribe_sweep_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DTESTBIN=$<TARGET_FILE:gridline_test_scribe_link>
                     -DBENCH=$<TARGET_FILE:gridline_test_scribe_bench> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k486_scribe_sweep -P ${CMAKE_SOURCE_DIR}/tests/k486_scribe_sweep_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k486_scribe_sweep_app PROPERTIES TIMEOUT 2400 LABELS gui)
    # 0.8.0 Scribe look: the editor's geometry per view (status line, note card, menus, Correct panel, note contrast)
    add_test(NAME c080_scribe_layout_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DTESTBIN=$<TARGET_FILE:gridline_test_scribe_link>
                     -DCHORDBIN=$<TARGET_FILE:gridline_test_scribe_take>
                     -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/c080_scribe_layout -P ${CMAKE_SOURCE_DIR}/tests/c080_scribe_layout_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(c080_scribe_layout_app PROPERTIES TIMEOUT 2400 LABELS gui)
    # 0.7.9 cleanup round 2: Kerf, Seltmann and Loupe stretch with their plugin window; the Note Sequencer's
    # pop-out lengthens its lane in a taller window.
    add_test(NAME c080_stretch_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/c080_stretch
                     -P ${CMAKE_SOURCE_DIR}/tests/c080_stretch_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(c080_stretch_app PROPERTIES TIMEOUT 1800 LABELS gui)
    # 0.7.9 Speech fix: Add channel adds one channel in one undo step, and an add the song cannot take
    # (Strict .xm limits) adds nothing and leaves no file.
    # K-472 V2: versions in the app: a save keeps a version and stamps the id, Revert to last version as one
    # undo step, the versions found again after reopening, a copied file starting versions of its own.
    add_test(NAME c080_versions_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/c080_versions_app -P ${CMAKE_SOURCE_DIR}/tests/c080_versions_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(c080_versions_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-472 V8: shared blobs in the app: 20 versions of a 5 MB state take it once (worst frame printed), a second
    # state a second blob, a version file opens where it is, a damaged blob gives a card offering the nearest good version.
    add_test(NAME k538_version_blobs_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k538_version_blobs_app -P ${CMAKE_SOURCE_DIR}/tests/k538_version_blobs_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k538_version_blobs_app PROPERTIES TIMEOUT 900 LABELS gui)
    # K-524: in a shared project only the person who pressed Record and Play is asked; the set-up edit syncs.
    # K-479 P6b: Capture in a shared project: one undo step that reaches the peer, each person's own played log, the
    # log never in the shared folder.
    add_test(NAME k479_collab_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k479_collab_app
                     -P ${CMAKE_SOURCE_DIR}/tests/k479_collab_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k479_collab_app PROPERTIES TIMEOUT 700 LABELS gui)
    add_test(NAME k524_record_setup_collab_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k524_record_setup_collab_app
                     -P ${CMAKE_SOURCE_DIR}/tests/k524_record_setup_collab_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k524_record_setup_collab_app PROPERTIES TIMEOUT 700 LABELS gui)
    # K-472 V2: in a shared project only the admin restores a version for everyone (it reaches the guest);
    # the guest's Restore is refused and his Open as new project leaves the shared song alone.
    add_test(NAME c080_versions_collab_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/c080_versions_collab_app
                     -P ${CMAKE_SOURCE_DIR}/tests/c080_versions_collab_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(c080_versions_collab_app PROPERTIES TIMEOUT 700 LABELS gui)
    add_test(NAME c080_speech_add_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/c080_speech_add
                     -P ${CMAKE_SOURCE_DIR}/tests/c080_speech_add_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(c080_speech_add_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-487: the Speech dialog's texts and buttons, with a long, a wrong and an empty text, both layouts, themes and sizes.
    add_test(NAME k487_speech_dialog_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k487_speech_dialog
                     -P ${CMAKE_SOURCE_DIR}/tests/k487_speech_dialog_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k487_speech_dialog_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-487: what new channels start with, an old song's speech channel, and the window at every size down to the smallest.
    add_test(NAME k487_speech_window_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DCLI=$<TARGET_FILE:gridline> -DOUT=${CMAKE_BINARY_DIR}/k487_speech_window
                     -P ${CMAKE_SOURCE_DIR}/tests/k487_speech_window_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k487_speech_window_app PROPERTIES TIMEOUT 900 LABELS gui)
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
    # K-630: a note effect's own window stays with its effect when an earlier one of the same kind is removed.
    add_test(NAME k630_notefx_window_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k630_notefx_window -P ${CMAKE_SOURCE_DIR}/tests/k630_notefx_window_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k630_notefx_window_app PROPERTIES TIMEOUT 600 LABELS gui)
    # Note Script editor: completion, Apply live, error marks, templates, the pop-out, menus and IDs, in each layout.
    add_test(NAME notescript_ui_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/notescript_ui
                     -P ${CMAKE_SOURCE_DIR}/tests/notescript_ui_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(notescript_ui_app PROPERTIES TIMEOUT 1800 LABELS gui)
    # K-488: the Note Script editor on one even grid (inline and in its window, every layout, Dark / Light, 100 / 200 %).
    add_test(NAME k488_notescript_align_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k488_notescript_align
                     -P ${CMAKE_SOURCE_DIR}/tests/k488_notescript_align_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k488_notescript_align_app PROPERTIES TIMEOUT 1200 LABELS gui)
    # K-522: the channel window's Misc page on one grid, in a producer's order, for every instrument (every layout, Dark / Light, 100 / 200 %).
    add_test(NAME k522_misc_page_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k522_misc_page
                     -P ${CMAKE_SOURCE_DIR}/tests/k522_misc_page_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k522_misc_page_app PROPERTIES TIMEOUT 3600 LABELS gui)
    # K-522: the Envelope page the same way, on the instruments that have it.
    add_test(NAME k522_envelope_page_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DPAGE=env -DOUT=${CMAKE_BINARY_DIR}/k522_envelope_page
                     -P ${CMAKE_SOURCE_DIR}/tests/k522_misc_page_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k522_envelope_page_app PROPERTIES TIMEOUT 3600 LABELS gui)
    # K-522: every knob of both pages edits the same channel field as before, one undo step, undone.
    add_test(NAME k522_page_edits_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k522_page_edits -P ${CMAKE_SOURCE_DIR}/tests/k522_page_edits_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k522_page_edits_app PROPERTIES TIMEOUT 1800 LABELS gui)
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

    # Studio's Device chain cards fill the panel at three heights; Natural size (100 %) keeps the
    # earlier look and is saved per layout.
    add_test(NAME k513_device_fill_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k513_device_fill_app -P ${CMAKE_SOURCE_DIR}/tests/k513_device_fill_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k513_device_fill_app PROPERTIES TIMEOUT 300)

    # An installed plugin's fixed interface taller than the Device chain panel embeds and its card scrolls.
    add_test(NAME k514_tall_embed_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DCLAP=${GRIDLINE_CLAP_TESTPLUG} -DOUT=${CMAKE_BINARY_DIR}/k514_tall_embed_app -P ${CMAKE_SOURCE_DIR}/tests/k514_tall_embed_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k514_tall_embed_app PROPERTIES TIMEOUT 300 SKIP_REGULAR_EXPRESSION "SKIP: ")
    # K-506 (GitHub #46): a plugin window's header and bar buttons pressed (again and again, and rapidly)
    # while the test effects' interfaces make host calls the wrong way (the ui-... faults), CLAP and VST3.
    add_test(NAME k506_header_buttons_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DCLAP=${GRIDLINE_CLAP_TESTPLUG} -DVST3=${GRIDLINE_TESTPLUG_BUNDLE} -DOUT=${CMAKE_BINARY_DIR}/k506_header_buttons_app
                     -P ${CMAKE_SOURCE_DIR}/tests/k506_header_buttons_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    # 16 app runs of ~35 s each alone (580 s total), but ~2 min each under the full -j4 GUI gate, which
    # overran its 1800 s: it runs on its own (RUN_SERIAL). The time limit is unchanged.
    set_tests_properties(k506_header_buttons_app PROPERTIES TIMEOUT 1800 RUN_SERIAL TRUE SKIP_REGULAR_EXPRESSION "SKIP: ")

    # K-405: Braid, the Device chain's graph view, with the real pointer in all four layouts.
    add_test(NAME k405_braid_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k405_braid_app -P ${CMAKE_SOURCE_DIR}/tests/k405_braid_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k405_braid_app PROPERTIES TIMEOUT 900)

    # K-491: the Device chain's end card buttons (+ Add effect, + Junction) take real clicks in all four layouts.
    add_test(NAME k491_devicechain_add_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k491_devicechain_add_app -P ${CMAKE_SOURCE_DIR}/tests/k491_devicechain_add_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k491_devicechain_add_app PROPERTIES TIMEOUT 600)
    # K-630: the "Note effects" card and the Device chain's strips, with real clicks, drags and keys
    add_test(NAME k630_notefx_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k630_notefx_app -P ${CMAKE_SOURCE_DIR}/tests/k630_notefx_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k630_notefx_app PROPERTIES TIMEOUT 900)
    # K-630: an open list or menu has the keyboard while control focus is on
    add_test(NAME k630_menu_keys_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k630_menu_keys_app -P ${CMAKE_SOURCE_DIR}/tests/k630_menu_keys_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k630_menu_keys_app PROPERTIES TIMEOUT 300)
    # K-630: the same row by keyboard alone, and as a screen reader hears it
    add_test(NAME k630_keys_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k630_keys_app -P ${CMAKE_SOURCE_DIR}/tests/k630_keys_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k630_keys_app PROPERTIES TIMEOUT 600)
    # K-631: the whole Device chain and Braid by keyboard: every stop named and in view, the keys on the focused card
    add_test(NAME k631_keyboard_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k631_keyboard_app -P ${CMAKE_SOURCE_DIR}/tests/k631_keyboard_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k631_keyboard_app PROPERTIES TIMEOUT 600)
    # K-630: the Device chain's "+" list: whole icons, whole rows, beside its button.
    add_test(NAME k630_addlist_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k630_addlist_app -P ${CMAKE_SOURCE_DIR}/tests/k630_addlist_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k630_addlist_app PROPERTIES TIMEOUT 600)
    # K-492: Kerf's window at its natural size, its corner grip, the wave splitter, its text readable under theme tweaks
    add_test(NAME k492_kerf_resize_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k492_kerf_resize_app
                     -P ${CMAKE_SOURCE_DIR}/tests/k492_kerf_resize_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k492_kerf_resize_app PROPERTIES TIMEOUT 1500)
    # K-518: the Sampler's Audio clip window and Loupe fit the editor room at 1280 x 720 (not over the status bar).
    add_test(NAME k518_window_fit_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DSONG=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k518_window_fit_app -P ${CMAKE_SOURCE_DIR}/tests/k518_window_fit_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k518_window_fit_app PROPERTIES TIMEOUT 900)
    # K-518 phase 2: single editors' text reads at 4.5:1 (the audition keyboard's octave labels).
    add_test(NAME k518_editor_ink_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DSONG=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k518_editor_ink_app -P ${CMAKE_SOURCE_DIR}/tests/k518_editor_ink_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k518_editor_ink_app PROPERTIES TIMEOUT 900)
    # K-535 (K-491 follow-up): dim text (ink audit): the Mixer's Mix / Stage switch, the LFO board's rows, the workspace strip.
    add_test(NAME k535_ink_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DSONG=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k535_ink_app -P ${CMAKE_SOURCE_DIR}/tests/k535_ink_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k535_ink_app PROPERTIES TIMEOUT 900)

    # K-404 part 2 (0.8.0): real macOS native view embedding in Studio's Device chain (CLAP + VST3).
    add_test(NAME k404_native_embed_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DCLAP=${GRIDLINE_CLAP_TESTPLUG} -DVST3=${GRIDLINE_TESTPLUG_BUNDLE}
                     -DOUT=${CMAKE_BINARY_DIR}/k404_native_embed_app -P ${CMAKE_SOURCE_DIR}/tests/k404_native_embed_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k404_native_embed_app PROPERTIES TIMEOUT 300 SKIP_REGULAR_EXPRESSION "SKIP: ")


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
    # An empty slot's effect picker: its own width, inside the window, a whole scrollbar (Studio).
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
    # K-475 A1: reduced motion everywhere (a pulsing dot, a spinner, loading stripes hold still).
    add_test(NAME k475_motion_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k475_motion -P ${CMAKE_SOURCE_DIR}/tests/k475_motion_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k475_motion_app PROPERTIES TIMEOUT 300)
    # K-475 A3: the high-contrast theme in both layouts at 100% and 200% (palette drawn, no new layout problems).
    add_test(NAME k475_contrast_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k475_contrast -P ${CMAKE_SOURCE_DIR}/tests/k475_contrast_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k475_contrast_app PROPERTIES TIMEOUT 900)
    # K-507 (GitHub #58): the piano roll grid follows the Contrast setting, Dark and Light, never to full contrast.
    add_test(NAME k507_piano_contrast_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k507_piano_contrast_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k507_piano_contrast
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k507_piano_contrast_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-475 A6: the accessibility tree (--a11y-dump, the unnamed ratchet, MCP ui_tree, grid values).
    add_test(NAME k475_tree_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DBASE=${CMAKE_SOURCE_DIR}/tests/k475_unnamed_baseline.tsv
                     -DOUT=${CMAKE_BINARY_DIR}/k475_tree -P ${CMAKE_SOURCE_DIR}/tests/k475_tree_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k475_tree_app PROPERTIES TIMEOUT 900)
    # K-475 A8b: every built-in plugin editor's unnamed controls against its exact row.
    add_test(NAME k475_editors_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DBASE=${CMAKE_SOURCE_DIR}/tests/k475_unnamed_editors.tsv
                     -DOUT=${CMAKE_BINARY_DIR}/k475_editors -P ${CMAKE_SOURCE_DIR}/tests/k475_editors_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k475_editors_app PROPERTIES TIMEOUT 900)
    # K-475: the same with every page, tab, mode and list of each editor opened (its own shrink-only list). Label
    # "catalogue": a walk over every plugin editor, as k457_light_audit.
    if(Python3_Interpreter_FOUND)
      add_test(NAME k475_editor_pages_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k475_editor_pages_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_SOURCE_DIR}/tests/k475_unnamed_pages.tsv ${CMAKE_BINARY_DIR}/k475_editor_pages)
      set_tests_properties(k475_editor_pages_app PROPERTIES TIMEOUT 3600 PROCESSORS 4 LABELS "gui;catalogue")
      add_test(NAME k475_editor_pages_guard
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k475_editor_pages_guard.py ${CMAKE_SOURCE_DIR}/tests/k475_editor_pages_app.py
                       ${CMAKE_BINARY_DIR}/k475_editor_pages_guard)
      set_tests_properties(k475_editor_pages_guard PROPERTIES TIMEOUT 120)
    endif()
    # K-475: a hidden run says the address of a page or folder instead of opening it.
    if(Python3_Interpreter_FOUND AND NOT WIN32 AND NOT APPLE)
      add_test(NAME k475_hidden_opens_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k475_hidden_opens_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k475_hidden_opens)
      set_tests_properties(k475_hidden_opens_app PROPERTIES TIMEOUT 300 LABELS gui)
      # K-812: the question about plugins for other music programs comes at the start of a new installation, after the
      # first-start setup, again after Not now and no more after Never.
      add_test(NAME k812_suite_question_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k812_suite_question_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_BINARY_DIR}/k812_suite_question)
      set_tests_properties(k812_suite_question_app PROPERTIES TIMEOUT 600 LABELS gui)
    endif()
    # K-475: the knobs the plugin editors draw themselves take the keys, in their windows and in a Braid card.
    if(Python3_Interpreter_FOUND)
      add_test(NAME k475_editor_knobs_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k475_editor_knobs_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k475_editor_knobs)
      set_tests_properties(k475_editor_knobs_app PROPERTIES TIMEOUT 600 LABELS gui)
    endif()
    # K-841: an arrow that moves the focus onto a knob moves the focus only; the next press turns the knob.
    if(Python3_Interpreter_FOUND)
      add_test(NAME k841_arriving_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k841_arriving_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k841_arriving)
      set_tests_properties(k841_arriving_app PROPERTIES TIMEOUT 900 LABELS gui)
    endif()
    # K-544: the Voices card's Poly | Mono bar and Porta in one row on every instrument's page, in all six languages.
    if(Python3_Interpreter_FOUND)
      add_test(NAME k544_voices_row_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k544_voices_row_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k544_voices_row)
      set_tests_properties(k544_voices_row_app PROPERTIES TIMEOUT 900 LABELS gui)
    endif()
    # K-475: the points inside a graph from the keyboard: envelopes, pads, the equalizers and an LFO's shape.
    if(Python3_Interpreter_FOUND)
      add_test(NAME k475_graph_points_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k475_graph_points_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k475_graph_points)
      set_tests_properties(k475_graph_points_app PROPERTIES TIMEOUT 900 LABELS gui)
    endif()
    # K-475 A9: announcements, Settings > Accessibility, key hints, the focus outline's width, collaborators' edits.
    add_test(NAME k475_a9_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k475_a9 -P ${CMAKE_SOURCE_DIR}/tests/k475_a9_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k475_a9_app PROPERTIES TIMEOUT 900)
    # K-475 A9: the sweep: both layouts in all four themes at 100% and 200%, no unnamed control, no cut text.
    add_test(NAME k475_sweep_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k475_sweep -P ${CMAKE_SOURCE_DIR}/tests/k475_sweep_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k475_sweep_app PROPERTIES TIMEOUT 1200)
    # K-475 A4: the keyboard model (pane keys, Tab, knob keys, Esc, F6 unchanged, a click ends it).
    add_test(NAME k475_keys_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k475_keys -P ${CMAKE_SOURCE_DIR}/tests/k475_keys_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k475_keys_app PROPERTIES TIMEOUT 300)
    # K-637: every dialog by keyboard: Tab reaches each control, a modal one keeps the focus, closing gives it back;
    # switched-off controls do nothing; the hint line stays readable over a modal dialog.
    foreach(part dialogs keys values)
      add_test(NAME k637_dialog_focus_app_${part}
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k637_dialog_focus_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k637_dialog_focus_${part} ${part}
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(k637_dialog_focus_app_${part} PROPERTIES TIMEOUT 900)
    endforeach()
    # K-475: Tab goes on from a field of several lines.
    add_test(NAME k475_field_lines_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k475_field_lines_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k475_field_lines
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k475_field_lines_app PROPERTIES TIMEOUT 300)
    # K-475: a crash pop-up that nobody answers sleeps.
    add_test(NAME k475_crash_window_idle_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k475_crash_window_idle_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_BINARY_DIR}/k475_crash_window_idle
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k475_crash_window_idle_app PROPERTIES TIMEOUT 120)
    # K-475: and is used right out of that sleep, by mouse and by key.
    add_test(NAME k475_crash_window_use_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k475_crash_window_use_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_BINARY_DIR}/k475_crash_window_use
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    # (RUN_SERIAL: real keys go to the one window that has them; the pop-up of k475_crash_window_idle_app beside it took its Esc)
    set_tests_properties(k475_crash_window_use_app PROPERTIES TIMEOUT 600 RUN_SERIAL TRUE)
    # K-475: the setup wizard and the guided tour by keyboard.
    add_test(NAME k475_first_windows_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k475_first_windows_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k475_first_windows
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k475_first_windows_app PROPERTIES TIMEOUT 900)
    # K-475: one press of Enter presses one thing, one Esc closes one thing.
    add_test(NAME k475_one_enter_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k475_one_enter_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k475_one_enter
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k475_one_enter_app PROPERTIES TIMEOUT 900)
    # K-475: a question that can lose work starts, by keyboard, on the button that keeps it.
    add_test(NAME k475_question_start_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k475_question_start_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k475_question_start
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k475_question_start_app PROPERTIES TIMEOUT 600)
    # K-869: Space or Enter in the picture in which the focus moves, or a question opens, never presses another button
    add_test(NAME k869_press_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k869_press_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k869_press)
    set_tests_properties(k869_press_app PROPERTIES TIMEOUT 600 PROCESSORS 4)
    # K-808: a damaged DAWproject file is refused with a message; Gridline stays open.
    add_test(NAME k808_damaged_dawproject_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k808_damaged_dawproject_app.py $<TARGET_FILE:gridline-app> ${CMAKE_BINARY_DIR}/k808_damaged_dawproject
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k808_damaged_dawproject_app PROPERTIES TIMEOUT 300)
    # K-475: Enter in Export's box for the name keeps the name and starts no export.
    add_test(NAME k475_export_name_enter_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k475_export_name_enter_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k475_export_name_enter
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k475_export_name_enter_app PROPERTIES TIMEOUT 300)
    # K-475: the small boxes that ask for a name, by keyboard; a Browser tab's menu opens with Shift+F10.
    add_test(NAME k475_rename_boxes_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k475_rename_boxes_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k475_rename_boxes
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k475_rename_boxes_app PROPERTIES TIMEOUT 300)
    # K-475: Export asks before it writes over a file; both files stay unless the answer is Replace.
    add_test(NAME k475_export_existing_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k475_export_existing_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k475_export_existing $<TARGET_FILE:gridline>
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k475_export_existing_app PROPERTIES TIMEOUT 600)
    # K-475: every page of Settings has names for a screen reader.
    add_test(NAME k475_settings_names_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k475_settings_names_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_BINARY_DIR}/k475_settings_names
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k475_settings_names_app PROPERTIES TIMEOUT 600)
    # K-475: a word typed in a plugin picker stays while the accessibility tree reads the menus.
    add_test(NAME k475_plugin_search_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k475_plugin_search_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_BINARY_DIR}/k475_plugin_search search
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k475_plugin_search_app PROPERTIES TIMEOUT 300)
    add_test(NAME k475_plugin_search_app_0
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k475_plugin_search_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_BINARY_DIR}/k475_plugin_search_0 places/0
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k475_plugin_search_app_0 PROPERTIES TIMEOUT 300)
    add_test(NAME k475_plugin_search_app_1
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k475_plugin_search_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_BINARY_DIR}/k475_plugin_search_1 places/1
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k475_plugin_search_app_1 PROPERTIES TIMEOUT 300)
    # K-475: a dialog's first keys: the name of a file to save, a Tab pressed while it opens.
    add_test(NAME k475_file_dialog_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k475_file_dialog_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k475_file_dialog
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k475_file_dialog_app PROPERTIES TIMEOUT 300)
    # K-851 (issue 118): letters in the list: the same one again goes on to the next name.
    add_test(NAME k851_dialog_letters_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k851_dialog_letters_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k851_dialog_letters
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k851_dialog_letters_app PROPERTIES TIMEOUT 300)
    # K-475: a control keeps its id in the accessibility tree while its tooltip, or a popup it opened, is up.
    add_test(NAME k475_tooltip_id_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k475_tooltip_id_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k475_tooltip_id
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k475_tooltip_id_app PROPERTIES TIMEOUT 300)
    # K-475: the top bar, its menus and a submenu by keyboard.
    add_test(NAME k475_menu_bar_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k475_menu_bar_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k475_menu_bar
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k475_menu_bar_app PROPERTIES TIMEOUT 300)
    # K-475: Tab stops only on controls (a toolbar with buttons in it was a stop itself), each with a name.
    add_test(NAME k475_tab_stops_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k475_tab_stops_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json ${CMAKE_BINARY_DIR}/k475_tab_stops_app windows
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k475_tab_stops_app PROPERTIES TIMEOUT 1200 LABELS gui)
    # (the same test's panels that scroll, on their own: together they came near the time limit)
    add_test(NAME k475_tab_panels_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k475_tab_stops_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json ${CMAKE_BINARY_DIR}/k475_tab_panels_app panels
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k475_tab_panels_app PROPERTIES TIMEOUT 1200 LABELS gui)
    # K-475: Plasma, the Stage, Scribe, the Tracker and the zone keys leave Tab to the keyboard focus while it is on.
    add_test(NAME k475_own_tab_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k475_own_tab_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_SOURCE_DIR}/assets/sounds/classic/startup.wav
                     ${CMAKE_BINARY_DIR}/k475_own_tab
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k475_own_tab_app PROPERTIES TIMEOUT 1200 LABELS gui)
    # K-475: the Performance window's sorted list keeps its order, and its row the focus, while the keyboard focus is on it.
    add_test(NAME k475_performance_list_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k475_performance_list_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json ${CMAKE_BINARY_DIR}/k475_performance_list
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k475_performance_list_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-475: a plugin header's "Save as a user preset" pop-up hangs from its button, clear of the A | B row (it covered it).
    add_test(NAME k475_save_popup_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k475_save_popup_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k475_save_popup
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k475_save_popup_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-475: in an editor drawn at another size the tree, the ring, Tab and opened lists are where the picture shows them.
    add_test(NAME k475_zoomed_places_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k475_zoomed_places_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k475_zoomed_places
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k475_zoomed_places_app PROPERTIES TIMEOUT 1200 LABELS gui)
    # K-631: twelve effects, long names and German: nothing cut or out of reach, in a low window too
    add_test(NAME k631_twelve_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k631_twelve_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k631_twelve_app
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k631_twelve_app PROPERTIES TIMEOUT 600)
    # GSF: a window's menu button hangs its menu from itself, wherever the click lands (it covered the toolbar).
    add_test(NAME k544_menu_button_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k544_menu_button_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json ${CMAKE_BINARY_DIR}/k544_menu_button
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k544_menu_button_app PROPERTIES TIMEOUT 900 LABELS gui)
    # K-655: the piano roll draws only the notes in view in its lower lane and for ghost notes (counted, not timed).
    add_test(NAME k655_piano_drawn_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k655_piano_drawn_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k655_piano_drawn
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k655_piano_drawn_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-560: with too little room below and above the button its menu scrolls (it lay over the button).
    add_test(NAME k560_low_menu_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k560_low_menu_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k560_low_menu
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k560_low_menu_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-475: in a popup a control opened: the focus is where one types or chooses, Tab stays in, Esc gives it back.
    add_test(NAME k475_popup_focus_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k475_popup_focus_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k475_popup_focus
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k475_popup_focus_app PROPERTIES TIMEOUT 300)
    # K-475 A5: the grid editors by keyboard (piano roll notes, playlist clips, rack steps).
    add_test(NAME k475_grid_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k475_grid -P ${CMAKE_SOURCE_DIR}/tests/k475_grid_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k475_grid_app PROPERTIES TIMEOUT 300)

    # J-192: File > Import > Import from URL with a fake yt-dlp / ffmpeg (no network): open, paste,
    # fetch, import -> an audio clip on a new track (one undo step), playlist items, errors, the
    # tools set up on first use (a fake GitHub); screenshots of each state.
    add_test(NAME j192_import_url_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DTOOL=$<TARGET_FILE:gridline_fake_media_tool>
                     -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/j192_import_url -P ${CMAKE_SOURCE_DIR}/tests/j192_import_url.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(j192_import_url_app PROPERTIES TIMEOUT 300)
    # K-498: the packages no longer carry yt-dlp / ffmpeg: the start-up check sets them up (offline stand-in),
    # and never downloads when a switch is off or in CI, test and scripted runs.
    if(Python3_Interpreter_FOUND)
      add_test(NAME k498_media_setup_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k498_media_setup_app.py $<TARGET_FILE:gridline-app>
                       $<TARGET_FILE:gridline_fake_media_tool> ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                       ${CMAKE_BINARY_DIR}/k498_media_setup_app
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(k498_media_setup_app PROPERTIES TIMEOUT 900 LABELS gui)
    endif()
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
    # K-321d: Loupe keeps the Track Receipt's trail through a cut, undo and redo (and saves it beside the version).
    add_test(NAME k321d_loupe_trail_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k321d_loupe_trail_app -P ${CMAKE_SOURCE_DIR}/tests/k321d_loupe_trail_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k321d_loupe_trail_app PROPERTIES TIMEOUT 300 LABELS gui)
    # Loupe's spectrogram: an image per pixel of the view, levels, zoom, the View menu's settings.
    add_test(NAME k078_loupe_spectrogram_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k078_loupe_spectrogram -P ${CMAKE_SOURCE_DIR}/tests/k078_loupe_spectrogram_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k078_loupe_spectrogram_app PROPERTIES TIMEOUT 600)

    # K-539: Loupe's time ruler cuts no number at its ends, wherever the crawl takes the view.
    add_test(NAME k539_loupe_ruler_app
             COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/k539_loupe_ruler_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_SOURCE_DIR}/tests/overlap_allowlist.tsv ${CMAKE_BINARY_DIR}/k539_loupe_ruler
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k539_loupe_ruler_app PROPERTIES TIMEOUT 1600 LABELS gui)

    # K-245: the macro panel on a channel's Misc page in every layout, the effect window's track
    # macros, a real drag on a macro knob.
    add_test(NAME k245_macros_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k245_macros_app -P ${CMAKE_SOURCE_DIR}/tests/k245_macros_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k245_macros_app PROPERTIES TIMEOUT 600)
    # K-619: a macro that waits for a control keeps its button inside its tile, in narrow and wide windows.
    add_test(NAME k619_map_button_app COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/k619_map_button_app.py $<TARGET_FILE:gridline-app>
                                              ${CMAKE_BINARY_DIR}/k619_map_button)
    set_tests_properties(k619_map_button_app PROPERTIES TIMEOUT 300 LABELS gui)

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
    # K-476 M1: drag a macro onto a knob (one undo step, +25 percent), rings, stacked arcs, faders covered.
    add_test(NAME k476_modulate_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DFIXTURE=${CMAKE_SOURCE_DIR}/tests/fixtures/k476_mod_baseline.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k476_modulate_app -P ${CMAKE_SOURCE_DIR}/tests/k476_modulate_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k476_modulate_app PROPERTIES TIMEOUT 600)
    # K-476 M9: each board source colour's ring reaches 3:1 on its knob, Dark and Light (measured on rendered frames).
    if(Python3_EXECUTABLE)
      add_test(NAME k476_ring_contrast_app
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DPY=${Python3_EXECUTABLE}
                       -DOUT=${CMAKE_BINARY_DIR}/k476_ring_contrast_app -P ${CMAKE_SOURCE_DIR}/tests/k476_ring_contrast_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(k476_ring_contrast_app PROPERTIES TIMEOUT 900)
    endif()
    # K-476 M9: drag-to-modulate in each layout (Studio, Tracker): one undo step, the ring drawn, undo removes it.
    add_test(NAME k476_layouts_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DFIXTURE=${CMAKE_SOURCE_DIR}/tests/fixtures/k476_mod_baseline.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k476_layouts_app -P ${CMAKE_SOURCE_DIR}/tests/k476_layouts_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k476_layouts_app PROPERTIES TIMEOUT 600)
    # K-476 M9(5): Pick on screen by keyboard (Tab / Shift+Tab / Enter / Esc), the a11y tree's focus and status.
    add_test(NAME k476_keypick_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DFIXTURE=${CMAKE_SOURCE_DIR}/tests/fixtures/k476_mod_baseline.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k476_keypick_app -P ${CMAKE_SOURCE_DIR}/tests/k476_keypick_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k476_keypick_app PROPERTIES TIMEOUT 600)
    # K-476 M9(5): the pick's rings keep clear of each other and of their neighbours, and are cut where their pane cuts.
    add_test(NAME k476_pickring_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DFIXTURE=${CMAKE_SOURCE_DIR}/tests/fixtures/k476_mod_baseline.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k476_pickring_app -P ${CMAKE_SOURCE_DIR}/tests/k476_pickring_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k476_pickring_app PROPERTIES TIMEOUT 600)
    # K-476 M3: touch to link: a source dropped on an installed plugin's own window, then its control moved.
    add_test(NAME k476_touchlink_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DFIXTURE=${CMAKE_SOURCE_DIR}/tests/fixtures/k476_mod_baseline.gridline.json
                     -DCLAP=${GRIDLINE_CLAP_TESTPLUG} -DOUT=${CMAKE_BINARY_DIR}/k476_touchlink_app -P ${CMAKE_SOURCE_DIR}/tests/k476_touchlink_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k476_touchlink_app PROPERTIES TIMEOUT 900 SKIP_REGULAR_EXPRESSION "SKIP: ")
    # K-525: an LFO target's "Show the knob" on an effect control opens that effect (slot 2 and slot 14).
    add_test(NAME k525_lfo_showknob_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k525_lfo_showknob_app -P ${CMAKE_SOURCE_DIR}/tests/k525_lfo_showknob_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k525_lfo_showknob_app PROPERTIES TIMEOUT 300)
    # K-525 polish: the Slots strip view (text floor, no cut or overlapping text in Compact / Normal / Wide,
    # 100 / 200 %, Light), plate tags folded away, the Device chain's add actions once, the Clips end tile.
    add_test(NAME k525_polish_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DSONG=${CMAKE_SOURCE_DIR}/tests/fixtures/k525_fx14.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k525_polish_app -P ${CMAKE_SOURCE_DIR}/tests/k525_polish_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k525_polish_app PROPERTIES TIMEOUT 900)
    # K-525: the Slots view's effect list with the pointer: the wheel scrolls a long list to its add row, the
    # add row puts an effect after the last one, Alt + wheel moves an effect past its neighbour.
    add_test(NAME k525_list_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DSONG=${CMAKE_SOURCE_DIR}/tests/fixtures/k525_fx14.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k525_list_app -P ${CMAKE_SOURCE_DIR}/tests/k525_list_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k525_list_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-482 H1 (GSF step 0): Mixer elements named by GSF path in the real app; pointing by path finds the control.
    foreach(_k482Part 1 2 3)
      add_test(NAME k482_paths_app_${_k482Part}
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DSONG=${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json
                       -DOUT=${CMAKE_BINARY_DIR}/k482_paths_app_${_k482Part} -DPART=${_k482Part} -P ${CMAKE_SOURCE_DIR}/tests/k482_paths_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(k482_paths_app_${_k482Part} PROPERTIES TIMEOUT 300 LABELS gui)
    endforeach()
    # K-538: each docked window's tab carries its own path (the Playlist's tab read dockHost/pianoRoll); F1 there opens its help.
    add_test(NAME k538_dock_tabs_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k538_dock_tabs_app
                     -P ${CMAKE_SOURCE_DIR}/tests/k538_dock_tabs_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k538_dock_tabs_app PROPERTIES TIMEOUT 300 LABELS gui)
    # K-538: every Settings section box is closed at the bottom (Dark and Light, 100% and 200%).
    add_test(NAME k538_settings_section_edge_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k538_settings_section_edge_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_BINARY_DIR}/k538_settings_section_edge_app
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k538_settings_section_edge_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-538 (K-358): the input's unlit clip lamp is an off lamp, darker than the field in Light (Dark/Light, 100/200%).
    add_test(NAME k538_clip_lamp_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k538_clip_lamp_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_BINARY_DIR}/k538_clip_lamp_app
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k538_clip_lamp_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-813: an unlit lamp is unlit in every control style (Settings > MIDI; three looks, 100/200%).
    add_test(NAME unlit_led_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/unlit_led_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_BINARY_DIR}/unlit_led_app
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(unlit_led_app PROPERTIES TIMEOUT 900 LABELS gui)
    # K-677: cut texts, wrong left edges and long lines in seven windows (see the test), Dark/Light, 100/200%, six languages.
    add_test(NAME k677_window_texts_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k677_window_texts_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k677_window_texts_app
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k677_window_texts_app PROPERTIES TIMEOUT 900 LABELS gui)
    # K-677: the folder dialog's line with a long path loses whole folders; the Tracker's classic dialog stays as it was.
    add_test(NAME k677_folder_line_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k677_folder_line_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k677_folder_line_app
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k677_folder_line_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-538 (K-539): the FL Studio export report shows every cell whole (wrapped, no ellipsis), Dark/Light, 100/200%.
    add_test(NAME k538_flp_report_fit_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k538_flp_report_fit_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/k538_scribe_song.gridline.json ${CMAKE_BINARY_DIR}/k538_flp_report_fit_app
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k538_flp_report_fit_app PROPERTIES TIMEOUT 900 LABELS gui)
    # K-597: a recovery copy from 40 days ago, behind 31 newer reports, is offered again after Not now, and opens.
    add_test(NAME k597_old_copy_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k597_old_copy_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k597_old_copy_app
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k597_old_copy_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-570: the controller's list on the Shortcuts page names every command in full.
    add_test(NAME k570_pad_keys_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k570_pad_keys_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_BINARY_DIR}/k570_pad_keys_app
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k570_pad_keys_app PROPERTIES TIMEOUT 300 LABELS gui)
    # K-561: Revert to last version again goes further back, and never opens another unsaved song's old backup.
    add_test(NAME k561_revert_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k561_revert_app.py $<TARGET_FILE:gridline-app> ${CMAKE_BINARY_DIR}/k561_revert_app
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k561_revert_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-583: "Serial" in a Plasma filter's menu follows where Filter 1 really goes.
    add_test(NAME k583_filter_serial_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k583_filter_serial_app.py $<TARGET_FILE:gridline-app> ${CMAKE_BINARY_DIR}/k583_filter_serial_app
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k583_filter_serial_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-583: the marks of Plasma's value fields stay clear of the text: every page, 100 / 125 / 200 %, both looks, six languages.
    add_test(NAME k583_plasma_marks_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k583_plasma_marks_app.py $<TARGET_FILE:gridline-app> ${CMAKE_BINARY_DIR}/k583_plasma_marks_app
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k583_plasma_marks_app PROPERTIES TIMEOUT 3600 PROCESSORS 3 LABELS gui)
    # K-583 (K-542's rule): Plasma's chosen parts are one soft tint with lit text and no lit border.
    add_test(NAME k583_plasma_chosen_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k583_plasma_chosen_app.py $<TARGET_FILE:gridline-app> ${CMAKE_BINARY_DIR}/k583_plasma_chosen_app
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k583_plasma_chosen_app PROPERTIES TIMEOUT 900 LABELS gui)
    # K-583: clean margins on Plasma's pages (card heads, tick boxes, button text, the Arpeggiator page's switch).
    add_test(NAME k583_plasma_margins_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k583_plasma_margins_app.py $<TARGET_FILE:gridline-app> ${CMAKE_BINARY_DIR}/k583_plasma_margins_app
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k583_plasma_margins_app PROPERTIES TIMEOUT 900 LABELS gui)
    # K-583: a page tab opens its own page also from the Filters page (Effects opened an older page there).
    add_test(NAME k583_plasma_tab_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k583_plasma_tab_app.py $<TARGET_FILE:gridline-app> ${CMAKE_BINARY_DIR}/k583_plasma_tab_app
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k583_plasma_tab_app PROPERTIES TIMEOUT 300 LABELS gui)
    # K-583: an effect inside a splitter's band, and the lane's copy, paste and empty, on the Effects page.
    add_test(NAME k583_plasma_bands_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k583_plasma_bands_app.py $<TARGET_FILE:gridline-app> ${CMAKE_BINARY_DIR}/k583_plasma_bands_app
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k583_plasma_bands_app PROPERTIES TIMEOUT 900 LABELS gui)
    # K-668: in Plasma a name stands level with the value or field beside it (Links, Setup, Library).
    add_test(NAME k668_plasma_lines_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k668_plasma_lines_app.py $<TARGET_FILE:gridline-app> ${CMAKE_BINARY_DIR}/k668_plasma_lines_app
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k668_plasma_lines_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-538 (plan step A10): what each curve editor stores for one recorded drag, and that the drag is one undo step.
    add_test(NAME k538_curve_drags_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k538_curve_drags_app.py $<TARGET_FILE:gridline-app> ${CMAKE_SOURCE_DIR}/tests
                     ${CMAKE_SOURCE_DIR}/tests/k538_curve_drags.tsv ${CMAKE_BINARY_DIR}/k538_curve_drags_app
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k538_curve_drags_app PROPERTIES TIMEOUT 1500 LABELS gui)
    # K-595: Performance's open tab looks open, and the assistants' three levels are one joined control.
    add_test(NAME k595_open_choice_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k595_open_choice_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_BINARY_DIR}/k595_open_choice_app ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k595_open_choice_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-579: the Audio clip window's "shared by" pill, captions, scope words and bars read on both themes.
    add_test(NAME k579_clip_scope_contrast_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k579_clip_scope_contrast_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_BINARY_DIR}/k579_clip_scope_contrast_app ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k579_clip_scope_contrast_app PROPERTIES TIMEOUT 600 LABELS gui)
    # K-538 (K-539): the FL export's options dialog shows a long file name and the default's line whole (Dark/Light, 100/200%).
    add_test(NAME k538_flp_ask_fit_app
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k538_flp_ask_fit_app.py $<TARGET_FILE:gridline-app>
                     ${CMAKE_SOURCE_DIR}/tests/fixtures/k538_scribe_song.gridline.json ${CMAKE_BINARY_DIR}/k538_flp_ask_fit_app
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k538_flp_ask_fit_app PROPERTIES TIMEOUT 900 LABELS gui)
    # K-482 / K-538: the help audit is repeatable (two runs give the same live_paths rows; no run's own temp folder in a hint).
    add_test(NAME k482_help_audit_stable
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k482_help_audit_stable.py ${CMAKE_SOURCE_DIR}
                     $<TARGET_FILE:gridline-app> ${CMAKE_BINARY_DIR}/k482_help_audit_stable
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k482_help_audit_stable PROPERTIES TIMEOUT 1800 LABELS gui RUN_SERIAL TRUE)
    # GSF G1 (K-530): controls bound to parameters (choice, On/Off pair, power switch, lamp) in the real app.
    add_test(NAME gsf_g1_controls_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/gsf_g1_controls_app -P ${CMAKE_SOURCE_DIR}/tests/gsf_g1_controls_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(gsf_g1_controls_app PROPERTIES TIMEOUT 300 LABELS gui)
    # GSF G3 (K-530): a part's command by its GSF path through the assistant bridge, one undo step.
    add_test(NAME gsf_g3_commands_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/gsf_g3_commands_app -P ${CMAKE_SOURCE_DIR}/tests/gsf_g3_commands_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(gsf_g3_commands_app PROPERTIES TIMEOUT 300 LABELS gui)
    # GSF G7 (K-530): the reference client: the dev window's controls listed and set by GSF path (MCP ui_controls /
    # ui_set), one undo step each, refusals, the part's command in the same session.
    add_test(NAME gsf_g7_ui_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/gsf_g7_ui_app -P ${CMAKE_SOURCE_DIR}/tests/gsf_g7_ui_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(gsf_g7_ui_app PROPERTIES TIMEOUT 300 LABELS gui)
    # GSF G4 (K-530): the canvas part (names, a multi-frame drag as one undo step, wheel, menu, shut mid-drag).
    add_test(NAME gsf_g4_canvas_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/gsf_g4_canvas_app -P ${CMAKE_SOURCE_DIR}/tests/gsf_g4_canvas_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(gsf_g4_canvas_app PROPERTIES TIMEOUT 300 LABELS gui)
    # GSF G5 (K-530): parts and the 880 / 600 px layouts (wide, narrow, the 16 px band), names, crowding.
    add_test(NAME gsf_g5_layout_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/gsf_g5_layout_app -P ${CMAKE_SOURCE_DIR}/tests/gsf_g5_layout_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(gsf_g5_layout_app PROPERTIES TIMEOUT 300 LABELS gui)
    # GSF G6 (K-530): GSF controls on K-476's modulation layer (drop targets, knob ring, links by the real pointer).
    add_test(NAME gsf_g6_modring_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DFIXTURE=${CMAKE_SOURCE_DIR}/tests/fixtures/k476_mod_baseline.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/gsf_g6_modring_app -P ${CMAKE_SOURCE_DIR}/tests/gsf_g6_modring_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(gsf_g6_modring_app PROPERTIES TIMEOUT 300 LABELS gui)
    # K-544: the voice mode as one joined bar (DCO Synth, Twin VA, Saw Swarm, Hybrid Synth): segments, names and
    # selected state for assistive technology, the mapping onto Mono / Legato in one undo step, and Legato saved
    # without Mono showing Poly with its values kept.
    add_test(NAME k544_voicemode_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DCLI=$<TARGET_FILE:gridline>
                     -DDEMO=${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json -DOUT=${CMAKE_BINARY_DIR}/k544_voicemode_app
                     -P ${CMAKE_SOURCE_DIR}/tests/k544_voicemode_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k544_voicemode_app PROPERTIES TIMEOUT 900 LABELS gui)
    # GSF G6 / K-476 review 12-18: a drop tooltip covers no text (a knob's label and value, its neighbours' labels):
    # the board's inspector knobs in Studio and Tracker, and a plugin editor's knob cell; it stays inside the knob's
    # window and nothing is drawn over it.
    add_test(NAME gsf_g6_droptip_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DPY=${Python3_EXECUTABLE} -DFIXTURE=${CMAKE_SOURCE_DIR}/tests/fixtures/k476_mod_baseline.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/gsf_g6_droptip_app -P ${CMAKE_SOURCE_DIR}/tests/gsf_g6_droptip_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(gsf_g6_droptip_app PROPERTIES TIMEOUT 600 LABELS gui)
    # Plasma's editor fits its text on every page and state (Dark / Light, 100 % and 200 %): no cut, covered,
    # cramped or overlapping text (alignment audit with the "covered" rule).
    add_test(NAME plasma_fit_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DSONG=${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/plasma_fit_app -P ${CMAKE_SOURCE_DIR}/tests/plasma_fit_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(plasma_fit_app PROPERTIES TIMEOUT 1500)
    # Plasma Library, Sounds list (coordinator 12-18): a row cut by the list's bottom edge lies under a soft fade in the
    # list's own colour (no row cut through its words without it), Dark and Light, 100 % and 200 %.
    add_test(NAME plasma_list_edge_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DSONG=${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/plasma_list_edge_app -P ${CMAKE_SOURCE_DIR}/tests/plasma_list_edge_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(plasma_list_edge_app PROPERTIES TIMEOUT 600 LABELS gui)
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

    if(Python3_Interpreter_FOUND)
      # K-646: the New folder button: its place, the menu that asks, the name field, Esc, and the row at the smallest width.
      add_test(NAME k646_browser_folder_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k646_browser_folder_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_SOURCE_DIR}/assets/i18n ${CMAKE_BINARY_DIR}/k646_browser_folder)
      set_tests_properties(k646_browser_folder_app PROPERTIES TIMEOUT 900 LABELS gui)
      # K-544: the Tracker's current row in both High contrast themes: every text on it reads against what lies behind it.
      add_test(NAME k544_current_row_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k544_current_row_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_BINARY_DIR}/k544_current_row ${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json)
      set_tests_properties(k544_current_row_app PROPERTIES TIMEOUT 900 LABELS gui)
      # K-544: the small words at the right of Loupe's cards keep their last letter whole.
      add_test(NAME k544_word_end_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k544_word_end_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_BINARY_DIR}/k544_word_end ${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json)
      set_tests_properties(k544_word_end_app PROPERTIES TIMEOUT 600 LABELS gui)
      # K-544: the names on the Playlist's clips in both High contrast themes, on every clip colour and kind.
      add_test(NAME k544_clip_names_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k544_clip_names_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_BINARY_DIR}/k544_clip_names ${CMAKE_SOURCE_DIR}/assets/demo/Gridline.gridline.json)
      set_tests_properties(k544_clip_names_app PROPERTIES TIMEOUT 600 LABELS gui)
      # K-612: the Tracker's own control form in Light, as in Dark; the outline of joined choices in high contrast.
      add_test(NAME k612_tracker_light_form_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k612_tracker_light_form_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k612_tracker_light_form)
      set_tests_properties(k612_tracker_light_form_app PROPERTIES TIMEOUT 300 LABELS gui)
    endif()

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
    if(Python3_Interpreter_FOUND)
      # K-612: the Tracker's title and other text drawn straight into a window, sharp at 200 %.
      add_test(NAME k612_text_density_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k612_text_density_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k612_text_density)
      set_tests_properties(k612_text_density_app PROPERTIES TIMEOUT 600 LABELS gui)
    endif()
    if(Python3_Interpreter_FOUND)  # K-612: the preview panel shows only what plays; only the newest request plays
      add_test(NAME k612_preview_source_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k612_preview_source_app.py $<TARGET_FILE:gridline-app> $<TARGET_FILE:gridline_test_patchplayer>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k612_preview_source)
      set_tests_properties(k612_preview_source_app PROPERTIES TIMEOUT 900 LABELS gui)
      # K-612: a play button follows its own sound, and nothing stops a preview it did not start.
      add_test(NAME k612_preview_owner_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k612_preview_owner_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_SOURCE_DIR} ${CMAKE_BINARY_DIR}/k612_preview_owner)
      set_tests_properties(k612_preview_owner_app PROPERTIES TIMEOUT 900 LABELS gui)
      # K-612 / K-627: the preview's panel by real clicks and keys, narrow in the Browser and wide in the file dialog.
      add_test(NAME k627_preview_panel_app
               COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k627_preview_panel_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k627_preview_panel)
      set_tests_properties(k627_preview_panel_app PROPERTIES TIMEOUT 900 LABELS gui RUN_SERIAL TRUE)  # (it follows playback in real time)
    endif()
    add_test(NAME k289_auto_open_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DCLAP=${GRIDLINE_CLAP_TESTPLUG} -DOUT=${CMAKE_BINARY_DIR}/k289_auto_open -P ${CMAKE_SOURCE_DIR}/tests/k289_auto_open_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k289_auto_open_app PROPERTIES TIMEOUT 400)
    # K-569: "Show channel plugins in the Device chain": the rack's click and new instruments, and when the window opens all the same.
    add_test(NAME k569_chain_channels_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DCLAP=${GRIDLINE_CLAP_TESTPLUG} -DOUT=${CMAKE_BINARY_DIR}/k569_chain_channels -P ${CMAKE_SOURCE_DIR}/tests/k569_chain_channels_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k569_chain_channels_app PROPERTIES TIMEOUT 400)
    # ... and in a low chain a plugin's card scrolls, so none of it is out of reach.
    add_test(NAME k569_low_chain_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k569_low_chain -P ${CMAKE_SOURCE_DIR}/tests/k569_low_chain_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k569_low_chain_app PROPERTIES TIMEOUT 400)
    # K-568: the channel's pages (Plugin, Envelope, Misc) on the instrument's card in the Device chain.
    add_test(NAME k568_chain_pages_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DCLAP=${GRIDLINE_CLAP_TESTPLUG} -DOUT=${CMAKE_BINARY_DIR}/k568_chain_pages -P ${CMAKE_SOURCE_DIR}/tests/k568_chain_pages_app.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(k568_chain_pages_app PROPERTIES TIMEOUT 600)
    # K-606: the envelope's line on a channel's Envelope page has one width, on the screen.
    add_test(NAME k606_envelope_line_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DMEASURE=$<TARGET_FILE:gridline_tests_k606_plot_line>
                     -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json -DOUT=${CMAKE_BINARY_DIR}/k606_envelope_line
                     -P ${CMAKE_SOURCE_DIR}/tests/k606_envelope_line_app.cmake)
    set_tests_properties(k606_envelope_line_app PROPERTIES TIMEOUT 300)
    # A project with parts of a later Gridline: opening says so and Save asks for a new name.
    add_test(NAME song_parts_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/song_parts -P ${CMAKE_SOURCE_DIR}/tests/song_parts_app.cmake)
    set_tests_properties(song_parts_app PROPERTIES TIMEOUT 300)
    # K-112c: the Live browser's filter rows (the tag index as chips).
    add_test(NAME k112_browser_chips_app
             COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                     -DOUT=${CMAKE_BINARY_DIR}/k112_browser_chips -P ${CMAKE_SOURCE_DIR}/tests/k112_browser_chips_app.cmake)
    set_tests_properties(k112_browser_chips_app PROPERTIES TIMEOUT 300)
    # K-478: the browser's "Fits this song" filter follows the open song.
    if(Python3_FOUND)
      add_test(NAME k478_fits_app COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k478_fits_app.py $<TARGET_FILE:gridline-app>
               ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k478_fits)
      set_tests_properties(k478_fits_app PROPERTIES TIMEOUT 300)
      # K-478 B2: "More like this" from a sound's menu.
      add_test(NAME k478_like_app COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k478_like_app.py $<TARGET_FILE:gridline-app>
               ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k478_like)
      set_tests_properties(k478_like_app PROPERTIES TIMEOUT 300)
      # K-478 B5/B6: the sample library's listening: on battery, switched off, a folder left out, rebuilt.
      add_test(NAME k478_library_app COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k478_library_app.py $<TARGET_FILE:gridline-app>
               ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k478_library)
      set_tests_properties(k478_library_app PROPERTIES TIMEOUT 600)
      # K-685: MIDI controllers in the piano roll's lane menu.
      add_test(NAME k685_cc_menu_app COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k685_cc_menu_app.py $<TARGET_FILE:gridline-app>
               ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k685_cc_menu)
      set_tests_properties(k685_cc_menu_app PROPERTIES TIMEOUT 300)
      add_test(NAME k685_menu_tidy_app COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k685_menu_tidy_app.py $<TARGET_FILE:gridline-app>
               ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k685_menu_tidy)
      set_tests_properties(k685_menu_tidy_app PROPERTIES TIMEOUT 300)
      # K-563: why a Patch Player list is empty.
      add_test(NAME k563_patchplayer_words_app COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k563_patchplayer_words_app.py $<TARGET_FILE:gridline-app>
               ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k563_patchplayer_words)
      set_tests_properties(k563_patchplayer_words_app PROPERTIES TIMEOUT 300)
      # K-480: --video-audio, the sound of the frames --video-out writes.
      add_test(NAME k480_video_audio_app COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k480_video_audio_app.py $<TARGET_FILE:gridline-app>
               ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k480_video_audio)
      set_tests_properties(k480_video_audio_app PROPERTIES TIMEOUT 300)
      # K-611: a frequency shifter added in Plasma's editor is saved with the mark of the clean pair.
      add_test(NAME k611_shifter_app COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k611_shifter_app.py $<TARGET_FILE:gridline-app>
               ${CMAKE_BINARY_DIR}/k611_shifter)
      set_tests_properties(k611_shifter_app PROPERTIES TIMEOUT 300)
      # K-541: Furrow's window in the real app: its menus, the boxes' frames at four scales, the ring on its line, and no
      # control over another.
      add_test(NAME k541_furrow_app COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k541_furrow_app.py $<TARGET_FILE:gridline-app>
               ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k541_furrow)
      set_tests_properties(k541_furrow_app PROPERTIES TIMEOUT 1800 LABELS gui)
      add_test(NAME k541_furrow_mcp_app COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k541_furrow_mcp_app.py $<TARGET_FILE:gridline-app>
               ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k541_furrow_mcp)
      set_tests_properties(k541_furrow_mcp_app PROPERTIES TIMEOUT 300 LABELS gui)
      # 0.8.0: saving a song in format 11 says once that 0.7.9 cannot open it; an autosave and an unchanged song do not.
      add_test(NAME c080_format11_app COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/c080_format11_app.py $<TARGET_FILE:gridline-app>
               ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/c080_format11_app)
      set_tests_properties(c080_format11_app PROPERTIES TIMEOUT 600 LABELS gui)
    endif()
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
    # K-556: Steam Deck Game mode: Steam's keyboard with the text fields, the right stick as the mouse wheel.
    if(Python3_Interpreter_FOUND)
      add_test(NAME k556_gamemode_app
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DPY=${Python3_EXECUTABLE} -DDEMO=${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json
                       -DOUT=${CMAKE_BINARY_DIR}/k556_gamemode -P ${CMAKE_SOURCE_DIR}/tests/k556_gamemode_app.cmake)
      set_tests_properties(k556_gamemode_app PROPERTIES TIMEOUT 600 LABELS gui)
    endif()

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
      # K-654: that test's own clock, on made-up tapes (no app, no window)
      add_test(NAME platter_e2e_clock COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/platter_e2e/clock_check.py
               ${CMAKE_BINARY_DIR}/platter_e2e_clock)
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
      # K-476 M9: a modulation link made in one layout shows its ring in a collaborator's other layout, both ways.
      add_test(NAME k476_collab_layouts_app
               COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:gridline-app> -DOUT=${CMAKE_BINARY_DIR}/k476_collab_layouts_app
                       -P ${CMAKE_SOURCE_DIR}/tests/k476_collab_layouts_app.cmake
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(k476_collab_layouts_app PROPERTIES TIMEOUT 900)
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
      # K-899: "Cancel invite" on the Tracker's page: nothing of the invite is read once it is gone
      if(Python3_Interpreter_FOUND)
        add_test(NAME k899_cancel_invite_app
                 COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k899_cancel_invite_app.py $<TARGET_FILE:gridline-app> ${CMAKE_BINARY_DIR}/k899_cancel_invite_app
                 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
        set_tests_properties(k899_cancel_invite_app PROPERTIES TIMEOUT 300 LABELS gui)
      endif()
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
      # A command chosen in the command search while a dialog's text field has the keys runs (it was lost).
      add_test(NAME palette_over_dialog_app
               COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/palette_over_dialog_app.py $<TARGET_FILE:gridline-app>
                       ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/palette_over_dialog_app
               WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
      set_tests_properties(palette_over_dialog_app PROPERTIES TIMEOUT 300)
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
      if(TARGET gridline_tests_k559_x11)  # K-559: a browser file dragged into another window and back, with a real pointer
        add_test(NAME k559_drag_out_app
                 COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/k559_drag_out_app.py $<TARGET_FILE:gridline-app> $<TARGET_FILE:gridline_tests_k559_x11>
                         ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k559_drag_out_app ${GRIDLINE_CLAP_TESTPLUG}
                 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
        set_tests_properties(k559_drag_out_app PROPERTIES TIMEOUT 300 RUN_SERIAL TRUE SKIP_RETURN_CODE 77)
        # ... and with the system taking the pointer meanwhile, as Windows and macOS do: no click is lost after it.
        add_test(NAME k559_drag_out_system_app
                 COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/k559_drag_out_app.py $<TARGET_FILE:gridline-app> $<TARGET_FILE:gridline_tests_k559_x11>
                         ${CMAKE_SOURCE_DIR}/tests/fixtures/test_song.gridline.json ${CMAKE_BINARY_DIR}/k559_drag_out_system_app --system
                 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
        set_tests_properties(k559_drag_out_system_app PROPERTIES TIMEOUT 300 RUN_SERIAL TRUE SKIP_RETURN_CODE 77)
      endif()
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

  endif()  # GL_TESTS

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
  if(UNIX AND NOT APPLE)
    # K-763: Gridline's licence and those of the bundled libraries (cmake/GridlineA11y.cmake adds the Rust ones on Linux;
    # tools/release/licences.sh does the same for the Windows and macOS downloads).
    install(FILES LICENSE DESTINATION share/gridline/licences)
    file(GLOB_RECURSE licenceTexts RELATIVE ${CMAKE_SOURCE_DIR}/third_party ${CMAKE_SOURCE_DIR}/third_party/NOTICE*
         ${CMAKE_SOURCE_DIR}/third_party/LICEN?E* ${CMAKE_SOURCE_DIR}/third_party/COPYING*)
    foreach(f IN LISTS licenceTexts)
      get_filename_component(d "${f}" DIRECTORY)
      install(FILES third_party/${f} DESTINATION share/gridline/licences/third_party/${d})
    endforeach()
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


if(GL_TESTS)
# K-852: a build without tests (GRIDLINE_BUILD_TESTS=OFF) has none left in it and makes the installed files the same way.
if(CMAKE_GENERATOR STREQUAL "Ninja" AND Python3_Interpreter_FOUND)
  add_test(NAME k852_no_tests COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k852_no_tests.py ${CMAKE_SOURCE_DIR}
           ${CMAKE_BINARY_DIR} ${CMAKE_BINARY_DIR}/k852_no_tests ${CMAKE_MAKE_PROGRAM})
  set_tests_properties(k852_no_tests PROPERTIES TIMEOUT 600 SKIP_RETURN_CODE 77)
endif()
# K-172: no button keeps the toggle-on look switched on for good (a main action is a primary button).
add_test(NAME k172_primary_audit COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_SOURCE_DIR}/src -P ${CMAKE_SOURCE_DIR}/tests/k172_primary_audit.cmake)

# K-136: built-in plugin windows open at 85 % by default (Settings > Interface). The tests that
# drive editors by their design coordinates run them at 100 %; the plugin window size tests
# (k136_plugin_size_app, k19_editor_zoom_app) clear this to test the real setting.
# K-475 A7: the screen-reader bridge reaches no target but the app (every plugin file checked for its symbols too).
if(COMMAND gridline_a11y_link_check)
  gridline_a11y_link_check()
  if(Python3_EXECUTABLE)
    add_test(NAME k475_a7_plugins COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k475_a7_plugins.py
             --report ${CMAKE_BINARY_DIR}/a11y_link_report.tsv --files ${CMAKE_BINARY_DIR}/a11y_plugin_files.txt
             --app $<TARGET_FILE:gridline-app> --bridge $<BOOL:${GL_A11Y_BRIDGE}>)
    add_test(NAME k475_a7_plugins_selftest COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tests/k475_a7_plugins.py --self-test)
  endif()
endif()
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
endif()  # GL_TESTS
