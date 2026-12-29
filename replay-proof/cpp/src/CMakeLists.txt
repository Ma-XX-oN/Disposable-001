cmake_minimum_required(VERSION 3.20)
project(replay_proof CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# frida-gum.lib is built against the static runtime (/MT).
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")

set(REPLAY_HOME "" CACHE PATH "Replay's C++ files")
set(FRIDA_DEVKIT "" CACHE PATH "Directory of the unpacked frida-gum devkit")
set(FRIDA_SHIM "" CACHE PATH "MinGW: directory of fridashim.dll and its import library, which build.py makes")
set(GENERATED_DIR "" CACHE PATH "Where build.py writes the headers generated from the recording")

foreach(config "" _DEBUG _RELEASE _RELWITHDEBINFO _MINSIZEREL)
  set(CMAKE_RUNTIME_OUTPUT_DIRECTORY${config} ${CMAKE_SOURCE_DIR}/bin)
endforeach()

set(CODE fixed_array.cpp stack.cpp connection.cpp ticket.cpp pool.cpp client.cpp keeper.cpp meter.cpp gauge.cpp depot.cpp borrower.cpp
         kinds.cpp recorder.cpp geo.cpp plan.cpp chooser.cpp shop.cpp shelf.cpp maker.cpp)
# Both views are built without optimisation or inlining: the implementation
# view so that every call can be hooked, and both so that a skeleton's call
# to replay_not_implemented() isn't a tail call, which would hide the
# function that raised the signal.
if(MSVC)
  set(NO_OPT /Od /Ob0)
else()
  set(NO_OPT -O0 -fno-inline)
  # GCC calls a function it has compiled in the same file with only the stack
  # alignment that function needs (-fipa-stack-alignment, on by default), and
  # a hook that replaces it needs the ABI's 16 bytes: without this, Ubuntu's
  # GCC 13 and 14 called Slots::operator[](int) from Shelf::push with rsp 8
  # off, and its hook faulted on an aligned SSE store.
  if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    list(APPEND NO_OPT -fno-ipa-stack-alignment)
  endif()
endif()

# Production: the shipped program, optimised, with nothing from Replay.
add_executable(production production_main.cpp ${CODE})
target_include_directories(production PRIVATE ${REPLAY_HOME})

foreach(view surface implementation)
  # The code under test on its own first, so that its own errors are INCOMPLETE.
  add_library(code_${view} OBJECT ${CODE})
  target_include_directories(code_${view} PRIVATE ${REPLAY_HOME})
  target_compile_options(code_${view} PRIVATE ${NO_OPT})

  # Each of the recording's imports on its own too, written by build.py.
  file(GLOB IMPORT_CHECKS ${GENERATED_DIR}/import_check_*.cpp)
  add_library(imports_${view} OBJECT ${IMPORT_CHECKS})
  target_include_directories(imports_${view} PRIVATE ${REPLAY_HOME} ${CMAKE_SOURCE_DIR})

  add_executable(${view} ${REPLAY_HOME}/runner.cpp ${REPLAY_HOME}/engine.cpp ${REPLAY_HOME}/symbols.cpp
                 $<TARGET_OBJECTS:code_${view}>)
  target_include_directories(${view} PRIVATE ${REPLAY_HOME} ${CMAKE_SOURCE_DIR} ${GENERATED_DIR})
  target_compile_definitions(${view} PRIVATE "REPLAY_GENERATED=\"replay_generated_${view}.h\"")
  target_compile_options(${view} PRIVATE ${NO_OPT})
  if(MSVC)
    target_compile_options(${view} PRIVATE /Zi)
    target_link_options(${view} PRIVATE /DEBUG /INCREMENTAL:NO /OPT:NOREF /OPT:NOICF)
    target_link_libraries(${view} PRIVATE dbghelp)
  elseif(WIN32)  # MinGW: symbols.cpp names functions from the executable's COFF symbol table
    target_link_libraries(${view} PRIVATE dbghelp)
  elseif(NOT APPLE)
    target_link_options(${view} PRIVATE -rdynamic)  # dladdr() names the executable's functions
    target_link_libraries(${view} PRIVATE dl)
  endif()
endforeach()

# The implementation view intercepts through frida-gum.
target_sources(implementation PRIVATE ${REPLAY_HOME}/intercept.cpp)
target_compile_definitions(implementation PRIVATE REPLAY_INTERCEPT=1)
target_include_directories(implementation PRIVATE ${FRIDA_DEVKIT})
if(MSVC)
  target_link_libraries(implementation PRIVATE ${FRIDA_DEVKIT}/frida-gum.lib)
elseif(WIN32)
  # MinGW can't link frida-gum's MSVC-built library, but can call its C
  # functions in a DLL built from it with MSVC, which goes beside the program.
  target_link_libraries(implementation PRIVATE ${FRIDA_SHIM}/fridashim.lib)
  add_custom_command(TARGET implementation POST_BUILD
                     COMMAND ${CMAKE_COMMAND} -E copy_if_different ${FRIDA_SHIM}/fridashim.dll
                             $<TARGET_FILE_DIR:implementation>)
elseif(APPLE)
  target_link_libraries(implementation PRIVATE ${FRIDA_DEVKIT}/libfrida-gum.a resolv m dl)
else()
  target_link_libraries(implementation PRIVATE ${FRIDA_DEVKIT}/libfrida-gum.a m resolv atomic dl rt pthread)
endif()
