# Gridline - K-321i: recognising licensed samples is local only. The fingerprint code (its object
# file: what it calls, its inline headers included) refers to nothing that reaches the network: no
# HTTP, sockets, name lookups, TLS or Gridline's own net:: layer.
# Names are read as C, demangled C++ and raw MSVC names (?get@net@gl@@...: GNU nm on Windows leaves them so).
#   cmake -DNM=<nm> -DOBJ=<Fingerprint.cpp.o, or .obj on Windows> -P k321_fingerprint_offline.cmake
cmake_minimum_required(VERSION 3.18)
if(NOT EXISTS "${OBJ}")
  message(FATAL_ERROR "no object file ${OBJ}")
endif()
execute_process(COMMAND "${NM}" -u -C "${OBJ}" OUTPUT_VARIABLE syms RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "nm failed (${rc})")
endif()
string(REGEX MATCHALL "[^\n]*(curl_|getaddrinfo|gethostbyname|socket|connect\\(|send\\(|recv\\(|[ _](connect|send|recv)[\r\n]|WSA[A-Z][a-z]|SSL_|gl::net::|gl::http|@net@gl@@|@http@gl@@|Http)[^\n]*" bad "${syms}")
string(REGEX MATCHALL "\n" lines "${syms}")
list(LENGTH lines n)
if(n LESS 10)
  message(FATAL_ERROR "nm listed too little (${n} symbols): the check would prove nothing")
endif()
if(bad)
  message(FATAL_ERROR "the fingerprint code refers to the network: ${bad}")
endif()
message(STATUS "ok - ${n} symbols the fingerprint code refers to, none of them the network")
