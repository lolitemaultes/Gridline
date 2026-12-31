# K-831: libX11 as Gridline's plugins link it (target gridline_x11; after find_package(X11)).
#
# CMake's X11::X11 hands the linker the library's file. A library that carries a name of its own (SONAME) is asked for by that
# name when the plugin loads. One without is asked for by exactly that path and version (/usr/X11R6/lib/libX11.so.18.2): with
# the next small update of the system's libX11 the plugin no longer loads. CMake can link such a library by name, but only an
# imported target of the kind SHARED, and X11::X11 is none. So a small program is linked first: when its file holds the
# library's path, the plugins link it by name. Nothing is run, so a cross build does the same; one that can not link a program
# here, or links X11 statically, keeps X11::X11.
if(TARGET X11::X11 AND NOT TARGET gridline_x11)
  add_library(gridline_x11 INTERFACE)
  get_target_property(_x11_file X11::X11 IMPORTED_LOCATION)
  set(_x11_dir ${CMAKE_BINARY_DIR}/generated/x11-probe)
  file(WRITE ${_x11_dir}/probe.cpp "extern \"C\" void* XOpenDisplay(const char*);\nint main() { return XOpenDisplay(\"\") != nullptr; }\n")
  file(REMOVE ${_x11_dir}/probe)
  try_compile(_x11_linked ${_x11_dir}/build ${_x11_dir}/probe.cpp LINK_LIBRARIES X11::X11 COPY_FILE ${_x11_dir}/probe)
  set(_x11_at -1)
  if(_x11_linked AND _x11_file AND EXISTS ${_x11_dir}/probe)
    file(STRINGS ${_x11_dir}/probe _x11_text LENGTH_MINIMUM 8)
    string(FIND "${_x11_text}" "${_x11_file}" _x11_at)
  endif()
  if(_x11_at GREATER -1)
    get_filename_component(_x11_folder ${_x11_file} DIRECTORY)
    message(STATUS "libX11 has no name of its own: the plugins link it by name (${_x11_file})")
    target_link_libraries(gridline_x11 INTERFACE "-L${_x11_folder}" -lX11)
    # (and is found where it is found today: CMake adds the folder of a library it links by file, unless the system looks there)
    if(NOT CMAKE_SKIP_RPATH AND NOT CMAKE_SKIP_BUILD_RPATH AND NOT _x11_folder IN_LIST CMAKE_CXX_IMPLICIT_LINK_DIRECTORIES AND
       NOT _x11_folder IN_LIST CMAKE_PLATFORM_IMPLICIT_LINK_DIRECTORIES)
      target_link_options(gridline_x11 INTERFACE "LINKER:-rpath,${_x11_folder}")
    endif()
    get_target_property(_x11_headers X11::X11 INTERFACE_INCLUDE_DIRECTORIES)
    if(_x11_headers)
      target_include_directories(gridline_x11 SYSTEM INTERFACE ${_x11_headers})
    endif()
  else()
    target_link_libraries(gridline_x11 INTERFACE X11::X11)
  endif()
endif()
